#pragma once

#include <chrono>

using SamplingClock = std::chrono::steady_clock;

struct Schedule {
    SamplingClock::time_point next;
    std::chrono::seconds period;
    long long missed = 0;

    // Advance from the scheduled time so read latency never accumulates.
    void advance(SamplingClock::time_point finished) {
        const auto skipped = (finished - next) / period;
        next += (skipped + 1) * period;
        missed += skipped;
    }
};
