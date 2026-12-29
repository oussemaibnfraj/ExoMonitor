#pragma once

#include "schedule.hpp"

#include <cstdint>
#include <optional>
#include <string_view>

std::optional<std::uint64_t> parse_pir_count(std::string_view text);

struct MotionCounter {
    std::optional<std::uint64_t> previous;
    std::uint64_t total = 0;

    // A new baseline or a counter reset does not imply new motion.
    std::uint64_t observe(std::uint64_t count);
};

class PirMonitor {
public:
    PirMonitor() = default;
    ~PirMonitor();
    PirMonitor(const PirMonitor&) = delete;
    PirMonitor& operator=(const PirMonitor&) = delete;

    // Returns the number of new rising edges, or zero at a sampling deadline.
    std::uint64_t wait_until(SamplingClock::time_point deadline);
    std::uint64_t total() const { return counter.total; }

private:
    int fd = -1;
    MotionCounter counter;
    bool unavailable = false;
    void disconnect();
    std::optional<std::uint64_t> snapshot();
};
