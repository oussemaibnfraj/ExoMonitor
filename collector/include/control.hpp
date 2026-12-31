#pragma once

#include "schedule.hpp"
#include <functional>
#include <sqlite3.h>
#include <string>

struct Settings {
    long long revision = 0;
    int snapshot_s = 10, history_days = 30, event_days = 30;
    bool high_enabled = false;
    double high_c = 35, clear_c = 32;
    int hold_s = 120;
    bool audible = false;

    bool load(sqlite3* db);
    bool save(sqlite3* db) const;
    std::string fields() const;
};

// One local request per iteration. Sampling and settings have the same owner.
class Control {
public:
    ~Control();
    bool start(const std::string& path, bool hardware);
    void poll_request(sqlite3* db, const Settings& current,
                      const std::function<void(const Settings&)>& apply, bool alert_active,
                      const std::function<std::string()>& live);
    void notify_alert();
    bool listening() const { return listener >= 0; }
private:
    using Time = SamplingClock::time_point;
    int listener = -1;
    std::string path;
    bool hardware = false;
    int child = -1, clip = -1, seconds = 0;
    bool failed = false;
    Time started{}, expires{}, next_action{}, next_alert{};
    std::string device(const std::string& request, bool alert_active, int& output);
    void finish_capture(bool cancel);
    void discard();
};
