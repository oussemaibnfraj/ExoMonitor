#include "storage.hpp"

#include <iostream>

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
    }
    return db;
}
