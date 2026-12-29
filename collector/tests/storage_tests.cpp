#include "schema.hpp"
#include "storage.hpp"

#include <iostream>

namespace {
bool exists(sqlite3* db, const char* sql) {
    sqlite3_stmt* stmt = nullptr;
    const bool found = sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK &&
                       sqlite3_step(stmt) == SQLITE_ROW;
    sqlite3_finalize(stmt);
    if (!found) std::cerr << "Expected a row for " << sql << '\n';
    return found;
}
}  // namespace

int main() {
    using namespace std::chrono_literals;
    sqlite3* handle = nullptr;
    const int rc = sqlite3_open(":memory:", &handle);
    Database db(handle, sqlite3_close);
    if (rc != SQLITE_OK || sqlite3_exec(handle, initial_schema, nullptr, nullptr, nullptr) != SQLITE_OK ||
        sqlite3_exec(handle, alert_schema, nullptr, nullptr, nullptr) != SQLITE_OK ||
        sqlite3_exec(handle, health_schema, nullptr, nullptr, nullptr) != SQLITE_OK ||
        sqlite3_exec(handle, retention_schema, nullptr, nullptr, nullptr) != SQLITE_OK)
        return 1;

    Health health;
    health.cpu_pct = cpu_percent({100, 100}, {125, 175});
    health.free_disk_bytes = 50000000000LL;
    health.sensor_errors = 2;
    if (cpu_percent({100, 100}, {100, 100}) || cpu_percent({100, 100}, {90, 120}) ||
        !store_health(handle, {health, ReadTime{30s}}) ||
        !exists(handle, "SELECT 1 FROM health WHERE observed_at_ms=30000 AND cpu_pct=25 "
                        "AND cpu_temp_c IS NULL AND free_disk_bytes=50000000000 AND sensor_errors=2"))
        return 1;

    const Observation<Result> tha{parse_tha("12 2750 2315 4130 5245 26381 102"), ReadTime{10s}};
    const Observation<LightResult> dark{0.0, ReadTime{10042ms}};
    if (!store_snapshot(handle, tha, dark) ||
        !exists(handle, "SELECT 1 FROM measurements WHERE channel='light' AND value=0 "
                        "AND quality='ok' AND observed_at_ms=10042")) return 1;

    // A short burst must already be committed before the next snapshot.
    if (!store_motion(handle, {3, ReadTime{13s}}) || !sqlite3_get_autocommit(handle) ||
        !exists(handle, "SELECT 1 FROM events WHERE kind='motion' AND channel='pir' "
                        "AND opened_at_ms=13000 AND pulse_count=3")) return 1;

    const char* reject = "CREATE TRIGGER fail_light BEFORE INSERT ON measurements "
                         "WHEN NEW.channel='light' BEGIN SELECT RAISE(ABORT,'test'); END";
    if (sqlite3_exec(handle, reject, nullptr, nullptr, nullptr) != SQLITE_OK ||
        store_snapshot(handle, tha, dark) || !sqlite3_get_autocommit(handle) ||
        !exists(handle, "SELECT 1 WHERE (SELECT count(*) FROM measurements)=4 "
                        "AND (SELECT count(*) FROM events)=1")) return 1;

    // A THA-only read failure produces three gaps and no invented light sample.
    if (!store_snapshot(handle, {ReadError::unreadable, ReadTime{30s}}, std::nullopt) ||
        !exists(handle, "SELECT count(*) FROM measurements WHERE observed_at_ms=30000 "
                        "AND quality='unreadable' AND value IS NULL HAVING count(*)=3")) return 1;

    const auto now = ReadTime{100 * 24h};
    const auto seed = R"sql(
        WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i+1 FROM n WHERE i<260)
        INSERT INTO measurements(channel, observed_at_ms, value, unit, quality)
            SELECT 'old', i, 1, 'lx', 'ok' FROM n;
        INSERT INTO measurements(channel, observed_at_ms, value, unit, quality)
            VALUES ('boundary', 6048000000, 1, 'lx', 'ok');
        INSERT INTO events(kind,channel,severity,opened_at_ms,closed_at_ms)
            VALUES ('sensor_fault','tha','warning',0,NULL),
                   ('sensor_fault','tha','warning',0,7776000000),
                   ('sensor_fault','tha','warning',0,1);
    )sql";
    if (sqlite3_exec(handle, seed, nullptr, nullptr, nullptr) != SQLITE_OK ||
        !prune_history(handle, now) ||
        !exists(handle, "SELECT 1 WHERE (SELECT count(*) FROM measurements)=12 "
                        "AND (SELECT count(*) FROM health)=0 "
                        "AND (SELECT count(*) FROM events)=2 "
                        "AND (SELECT count(*) FROM events WHERE closed_at_ms IS NULL)=1") ||
        !prune_history(handle, now) ||
        !exists(handle, "SELECT 1 WHERE (SELECT count(*) FROM measurements)=1 "
                        "AND (SELECT channel FROM measurements)='boundary'"))
        return 1;
}
