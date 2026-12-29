#pragma once

#include "light.hpp"
#include "observation.hpp"
#include "tha.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <sqlite3.h>

using Database = std::unique_ptr<sqlite3, decltype(&sqlite3_close)>;

Database open_database(const char* path);
bool store_snapshot(sqlite3* db, const Observation<Result>& tha,
                    const std::optional<Observation<LightResult>>& light);
bool store_motion(sqlite3* db, const Observation<std::uint64_t>& motion);
