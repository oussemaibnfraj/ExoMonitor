#include "alerts.hpp"

#include <iostream>

void Alert::change(bool open, ReadTime at) {
    if (unsaved) {
        std::cerr << "Storage gap: previous " << kind << " transition for " << channel
                  << " was not saved.\n";
    }
    active = open;
    unsaved = at;
    std::cout << "Alert " << (active ? "opened" : "cleared") << ": " << kind
              << " (" << channel << ")\n" << std::flush;
}

void SensorFault::observe(const ReadError* error, ReadTime at) {
    // Count only observations that support a change from the current state.
    if ((error != nullptr) == alert.active) {
        streak = 0;
        return;
    }
    const int required = alert.active ? 2 : 3;
    if (++streak < required) return;
    streak = 0;
    if (error) {
        alert.trigger = required;
        alert.unit = "failures";
        alert.details = *error == ReadError::unreadable ? "unreadable" : "malformed";
    }
    alert.change(error != nullptr, at);
}

void HighTemperature::observe(std::optional<double> celsius, ReadTime at,
                              SamplingClock::time_point now, bool missed) {
    if (alert.active) {
        pending.reset();
        if (celsius && *celsius < rule.clear) alert.change(false, at);
        return;
    }
    if (missed) pending.reset();
    if (!celsius || *celsius <= rule.high) {
        pending.reset();
        return;
    }
    if (!pending) pending = now;
    if (now - *pending < rule.hold) return;

    pending.reset();
    alert.trigger = *celsius;
    alert.unit = u8"°C";
    alert.change(true, at);
}
