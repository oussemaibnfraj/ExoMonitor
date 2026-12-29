#include "storage.hpp"
#include "schema.hpp"

#include <iostream>
#include <string>

namespace {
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
    if (version != "0" && version != "1") return "unsupported schema version " + version;

    std::string tables;
    if (!query(db, "SELECT count(*) FROM sqlite_schema WHERE type='table' "
                   "AND name IN ('measurements','events')", tables)) return sqlite3_errmsg(db);
    if (version == "1" && tables != "2") return "missing ExoMonitor tables";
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
                  << ". Continuing without storage.\n";
        db.reset();
    } else if (const auto error = initialize(db.get()); !error.empty()) {
        std::cerr << "Cannot initialize database " << path << ": " << error
                  << ". Continuing without storage.\n";
        db.reset();
    }
    return db;
}
