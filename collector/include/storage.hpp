#pragma once

#include <memory>
#include <sqlite3.h>

using Database = std::unique_ptr<sqlite3, decltype(&sqlite3_close)>;

Database open_database(const char* path);
