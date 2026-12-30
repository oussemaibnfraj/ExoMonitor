#pragma once

#include "alerts.hpp"
#include "health.hpp"
#include "light.hpp"
#include "observation.hpp"
#include "tha.hpp"

#include <cstdint>
#include <vector>
#include <memory>
#include <optional>
#include <sqlite3.h>

using Database = std::unique_ptr<sqlite3, decltype(&sqlite3_close)>;

Database open_database(const char* path);
bool store_clock_event(sqlite3* db, ReadTime at, bool startup, bool synchronized);
bool prune_history(sqlite3* db, ReadTime now, int history_days = 30, int event_days = 30);
bool store_health(sqlite3* db, const Observation<Health>& observation);
bool store_snapshot(sqlite3* db, const Observation<Result>& tha,
                    const std::optional<Observation<LightResult>>& light);
bool store_motion(sqlite3* db, const Observation<std::uint64_t>& motion);
bool restore_alerts(sqlite3* db, const std::vector<Alert*>& alerts);
bool store_alert(sqlite3* db, const Alert& alert);
