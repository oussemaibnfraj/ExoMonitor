#include "storage.hpp"
#include "schema.hpp"

#include <iostream>
#include <limits>
#include <string>

namespace {
using Statement = std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)>;

Statement prepare(sqlite3* db, const char* sql) {
    sqlite3_stmt* stmt = nullptr;
    sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr);
    return Statement(stmt, sqlite3_finalize);
}

bool insert_measurement(sqlite3_stmt* stmt, const char* channel, ReadTime time,
                        const char* unit, std::optional<double> value, const ReadError* error) {
    const char* quality = !error ? "ok" :
                          *error == ReadError::unreadable ? "unreadable" : "malformed";
    return sqlite3_reset(stmt) == SQLITE_OK &&
           sqlite3_bind_text(stmt, 1, channel, -1, SQLITE_STATIC) == SQLITE_OK &&
           sqlite3_bind_int64(stmt, 2, time.time_since_epoch().count()) == SQLITE_OK &&
           (value ? sqlite3_bind_double(stmt, 3, *value) : sqlite3_bind_null(stmt, 3)) == SQLITE_OK &&
           sqlite3_bind_text(stmt, 4, unit, -1, SQLITE_STATIC) == SQLITE_OK &&
           sqlite3_bind_text(stmt, 5, quality, -1, SQLITE_STATIC) == SQLITE_OK &&
           sqlite3_step(stmt) == SQLITE_DONE;
}

bool insert_tha(sqlite3_stmt* stmt, const Observation<Result>& tha) {
    const auto* reading = std::get_if<Reading>(&tha.result);
    const auto* error = std::get_if<ReadError>(&tha.result);
    const auto insert = [&](const char* channel, const char* unit, auto field) {
        std::optional<double> value;
        if (reading) value = reading->*field;
        return insert_measurement(stmt, channel, tha.observed_at, unit, value, error);
    };
    return insert("temperature", u8"°C", &Reading::compensated_temperature_c) &&
           insert("humidity", "%RH", &Reading::compensated_humidity_pct) &&
           insert("voc_index", "index", &Reading::voc_index);
}

// Each query below returns exactly one non-null value.
bool query(sqlite3* db, const char* sql, std::string& value) {
    const auto read = [](void* output, int, char** fields, char**) {
        *static_cast<std::string*>(output) = fields[0];
        return 0;
    };
    value.clear();
    return sqlite3_exec(db, sql, read, &value, nullptr) == SQLITE_OK && !value.empty();
}

std::string initialize(sqlite3* db) {
    if (sqlite3_busy_timeout(db, 100) != SQLITE_OK) return sqlite3_errmsg(db);
    std::string version;
    if (!query(db, "PRAGMA user_version", version)) return sqlite3_errmsg(db);
    if (version.size() != 1 || version < "0" || version > "5")
        return "unsupported schema version " + version;

    std::string tables;
    if (!query(db, "SELECT count(*) FROM sqlite_schema WHERE type='table' "
                   "AND name IN ('measurements','events')", tables)) return sqlite3_errmsg(db);
    if (version != "0" && tables != "2") return "missing ExoMonitor tables";
    if (version == "0") {
        std::string empty;
        if (!query(db, "SELECT NOT EXISTS(SELECT 1 FROM sqlite_schema)", empty))
            return sqlite3_errmsg(db);
        if (empty != "1") return "unrecognized non-empty database";
    }

    std::string mode;
    if (!query(db, "PRAGMA journal_mode=WAL", mode)) return sqlite3_errmsg(db);
    if (mode != "wal") return "WAL unavailable";
    if (version == "0" && sqlite3_exec(db, initial_schema, nullptr, nullptr, nullptr) != SQLITE_OK) {
        // Closing the connection rolls back the unfinished schema transaction.
        return sqlite3_errmsg(db);
    }
    if ((version == "0" || version == "1") &&
        sqlite3_exec(db, alert_schema, nullptr, nullptr, nullptr) != SQLITE_OK)
        return sqlite3_errmsg(db);
    if (version < "3" &&
        sqlite3_exec(db, health_schema, nullptr, nullptr, nullptr) != SQLITE_OK)
        return sqlite3_errmsg(db);
    if (version < "4" && sqlite3_exec(db, retention_schema, nullptr, nullptr, nullptr) != SQLITE_OK)
        return sqlite3_errmsg(db);
    if (version < "5" && sqlite3_exec(db, settings_schema, nullptr, nullptr, nullptr) != SQLITE_OK)
        return sqlite3_errmsg(db);
    return {};
}
}  // namespace

Database open_database(const char* path) {
    sqlite3* handle = nullptr;
    const int result = sqlite3_open_v2(path, &handle,
                                      SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    // SQLite can return a handle even when opening the database fails.
    Database db(handle, sqlite3_close);
    if (result != SQLITE_OK) {
        std::cerr << "Cannot open database " << path << ": "
                  << (db ? sqlite3_errmsg(db.get()) : sqlite3_errstr(result))
                  << ". Continuing without storage. Will retry.\n";
        db.reset();
    } else if (const auto error = initialize(db.get()); !error.empty()) {
        std::cerr << "Cannot initialize database " << path << ": " << error
                  << ". Continuing without storage. Will retry.\n";
        db.reset();
    }
    return db;
}

bool store_clock_event(sqlite3* db, ReadTime at, bool startup, bool synchronized) {
    // Point events have equal opening and closing times, so retention can expire them.
    auto stmt = prepare(db, "INSERT INTO events(kind,channel,severity,opened_at_ms,closed_at_ms,details)"
                            " VALUES(?1,'collector','info',?2,?2,?3)");
    if (stmt &&
        sqlite3_bind_text(stmt.get(), 1, startup ? "startup" : "clock_sync", -1, SQLITE_STATIC) == SQLITE_OK &&
        sqlite3_bind_int64(stmt.get(), 2, at.time_since_epoch().count()) == SQLITE_OK &&
        sqlite3_bind_text(stmt.get(), 3, synchronized ? "UTC synchronized" : "UTC uncertain", -1,
                          SQLITE_STATIC) == SQLITE_OK && sqlite3_step(stmt.get()) == SQLITE_DONE) {
        std::cout << "Recorded " << (startup ? "startup" : "clock sync")
                  << " event " << sqlite3_last_insert_rowid(db)
                  << (synchronized ? " (UTC synchronized)" : " (UTC uncertain)") << '\n' << std::flush;
        return true;
    }
    std::cerr << "Clock event not saved: " << sqlite3_errmsg(db) << '\n';
    return false;
}

bool prune_history(sqlite3* db, ReadTime now, int history_days, int event_days) {
    using namespace std::chrono_literals;
    constexpr int batch_size = 256;
    const auto prune = [&](const char* sql, ReadTime cutoff) {
        auto stmt = prepare(db, sql);
        if (stmt &&
            sqlite3_bind_int64(stmt.get(), 1, cutoff.time_since_epoch().count()) == SQLITE_OK &&
            sqlite3_bind_int(stmt.get(), 2, batch_size) == SQLITE_OK &&
            sqlite3_step(stmt.get()) == SQLITE_DONE) return true;
        std::cerr << "History cleanup failed: " << sqlite3_errmsg(db) << '\n';
        return false;
    };

    // Each delete commits separately. LIMIT in the subquery works without
    // SQLite's optional DELETE LIMIT build flag.
    const auto recent_cutoff = now - history_days * 24h;
    return prune("DELETE FROM measurements WHERE id IN (SELECT id FROM measurements "
                 "WHERE observed_at_ms < ? ORDER BY observed_at_ms, id LIMIT ?)", recent_cutoff) &&
           prune("DELETE FROM health WHERE id IN (SELECT id FROM health "
                 "WHERE observed_at_ms < ? ORDER BY observed_at_ms, id LIMIT ?)", recent_cutoff) &&
           prune("DELETE FROM events WHERE id IN (SELECT id FROM events "
                 "WHERE (closed_at_ms IS NOT NULL OR kind = 'motion') "
                 "AND COALESCE(closed_at_ms, opened_at_ms) < ? "
                 "ORDER BY COALESCE(closed_at_ms, opened_at_ms), id LIMIT ?)", now - event_days * 24h);
}

bool store_health(sqlite3* db, const Observation<Health>& observation) {
    auto stmt = prepare(db, "INSERT INTO health(observed_at_ms,uptime_s,cpu_pct,cpu_temp_c,"
                            "available_ram_bytes,free_disk_bytes,sensor_errors,missed_deadlines,"
                            "storage_errors) VALUES(?,?,?,?,?,?,?,?,?)");
    const auto& h = observation.result;
    // Unbound parameters on a fresh statement are SQL NULL.
    if (stmt &&
        sqlite3_bind_int64(stmt.get(), 1, observation.observed_at.time_since_epoch().count()) == SQLITE_OK &&
        (!h.uptime_s || sqlite3_bind_double(stmt.get(), 2, *h.uptime_s) == SQLITE_OK) &&
        (!h.cpu_pct || sqlite3_bind_double(stmt.get(), 3, *h.cpu_pct) == SQLITE_OK) &&
        (!h.cpu_temp_c || sqlite3_bind_double(stmt.get(), 4, *h.cpu_temp_c) == SQLITE_OK) &&
        (!h.available_ram_bytes || sqlite3_bind_int64(stmt.get(), 5, *h.available_ram_bytes) == SQLITE_OK) &&
        (!h.free_disk_bytes || sqlite3_bind_int64(stmt.get(), 6, *h.free_disk_bytes) == SQLITE_OK) &&
        sqlite3_bind_int64(stmt.get(), 7, h.sensor_errors) == SQLITE_OK &&
        sqlite3_bind_int64(stmt.get(), 8, h.missed_deadlines) == SQLITE_OK &&
        sqlite3_bind_int64(stmt.get(), 9, h.storage_errors) == SQLITE_OK &&
        sqlite3_step(stmt.get()) == SQLITE_DONE) return true;
    std::cerr << "Health not saved: " << sqlite3_errmsg(db) << '\n';
    return false;
}

bool restore_alerts(sqlite3* db, const std::vector<Alert*>& alerts) {
    auto stmt = prepare(db, "SELECT kind,channel FROM events WHERE closed_at_ms IS NULL "
                            "AND kind IN ('sensor_fault','high_temperature')");
    if (!stmt) return false;
    int rc;
    while ((rc = sqlite3_step(stmt.get())) == SQLITE_ROW) {
        const std::string kind(reinterpret_cast<const char*>(sqlite3_column_text(stmt.get(), 0)));
        const std::string channel(reinterpret_cast<const char*>(sqlite3_column_text(stmt.get(), 1)));
        for (auto* alert : alerts) {
            // A transition observed before the database reconnected is newer.
            if (alert->unsaved || kind != alert->kind || channel != alert->channel) continue;
            alert->active = true;
            std::cout << "Restored " << kind << " (" << channel << ")\n";
        }
    }
    return rc == SQLITE_DONE;
}

bool store_alert(sqlite3* db, const Alert& alert) {
    const char* sql = alert.active
        ? "INSERT INTO events(kind,channel,opened_at_ms,severity,trigger_value,unit,details)"
          " VALUES(?,?,?,'warning',?,?,?) ON CONFLICT DO NOTHING"
        : "UPDATE events SET closed_at_ms=?3 WHERE kind=?1 AND channel=?2 AND closed_at_ms IS NULL";
    auto stmt = prepare(db, sql);
    if (!stmt ||
        sqlite3_bind_text(stmt.get(), 1, alert.kind, -1, SQLITE_STATIC) != SQLITE_OK ||
        sqlite3_bind_text(stmt.get(), 2, alert.channel, -1, SQLITE_STATIC) != SQLITE_OK ||
        sqlite3_bind_int64(stmt.get(), 3, alert.unsaved->time_since_epoch().count()) != SQLITE_OK)
        return false;
    if (alert.active &&
        (sqlite3_bind_double(stmt.get(), 4, alert.trigger) != SQLITE_OK ||
         sqlite3_bind_text(stmt.get(), 5, alert.unit, -1, SQLITE_STATIC) != SQLITE_OK ||
         sqlite3_bind_text(stmt.get(), 6, alert.details, -1, SQLITE_STATIC) != SQLITE_OK))
        return false;
    return sqlite3_step(stmt.get()) == SQLITE_DONE;
}

bool store_snapshot(sqlite3* db, const Observation<Result>& tha,
                    const std::optional<Observation<LightResult>>& light) {
    auto stmt = prepare(db, "INSERT INTO measurements(channel,observed_at_ms,value,unit,quality)"
                            " VALUES(?,?,?,?,?)");
    bool ok = stmt && sqlite3_exec(db, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr) == SQLITE_OK &&
              insert_tha(stmt.get(), tha);
    if (ok && light) {
        std::optional<double> lux;
        if (const auto* value = std::get_if<double>(&light->result)) lux = *value;
        ok = insert_measurement(stmt.get(), "light", light->observed_at, "lx", lux,
                                std::get_if<ReadError>(&light->result));
    }
    if (ok && sqlite3_exec(db, "COMMIT", nullptr, nullptr, nullptr) == SQLITE_OK) return true;

    std::cerr << "Snapshot not saved: " << sqlite3_errmsg(db) << '\n';
    if (!sqlite3_get_autocommit(db)) sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr);
    return false;
}

bool store_motion(sqlite3* db, const Observation<std::uint64_t>& motion) {
    if (motion.result > std::numeric_limits<sqlite3_int64>::max()) {
        std::cerr << "Motion not saved: pulse count exceeds SQLite integer range\n";
        return false;
    }
    // A delta is a point event. Its time is when the counter was observed.
    auto stmt = prepare(db, "INSERT INTO events(kind,channel,severity,opened_at_ms,pulse_count)"
                            " VALUES('motion','pir','info',?,?)");
    if (stmt &&
        sqlite3_bind_int64(stmt.get(), 1, motion.observed_at.time_since_epoch().count()) == SQLITE_OK &&
        sqlite3_bind_int64(stmt.get(), 2, static_cast<sqlite3_int64>(motion.result)) == SQLITE_OK &&
        sqlite3_step(stmt.get()) == SQLITE_DONE) return true;
    std::cerr << "Motion not saved: " << sqlite3_errmsg(db) << '\n';
    return false;
}
