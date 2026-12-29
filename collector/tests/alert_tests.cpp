#include "alerts.hpp"

#include <iostream>

int main() {
    using namespace std::chrono_literals;
    int failures = 0;
    auto check = [&](bool passed, const char* message) {
        if (!passed) {
            std::cerr << message << '\n';
            ++failures;
        }
    };
    SensorFault fault("light");
    const ReadError bad = ReadError::malformed;
    fault.observe(&bad, {});
    fault.observe(&bad, {});
    fault.observe(nullptr, {});
    fault.observe(&bad, {});
    fault.observe(&bad, {});
    check(!fault.alert.active, "Valid read should break the failure streak");
    fault.observe(&bad, ReadTime{10s});
    fault.observe(&bad, ReadTime{12s});
    check(fault.alert.active && fault.alert.unsaved == ReadTime{10s}, "Expected one fault");
    fault.alert.unsaved.reset();
    fault.observe(nullptr, {});
    fault.observe(&bad, {});
    fault.observe(nullptr, {});
    check(fault.alert.active, "Interrupted recovery must not clear a fault");
    fault.observe(nullptr, ReadTime{20s});
    check(!fault.alert.active && fault.alert.unsaved == ReadTime{20s}, "Expected recovery");

    HighTemperature heat({35, 32, 120s});
    auto read = [&](std::chrono::seconds elapsed, std::optional<double> value, bool missed = false) {
        // Simulate wall-clock corrections while monotonic time moves forward.
        heat.observe(value, ReadTime{1000s - elapsed}, SamplingClock::time_point{elapsed}, missed);
    };
    read(0s, 35);
    check(!heat.pending, "Opening threshold is strict");
    read(1s, 36);
    read(120s, std::nullopt);
    check(!heat.pending, "Missing input cancels pending heat");
    read(121s, 36);
    read(241s, 36, true);
    read(360s, 36);
    check(!heat.alert.active, "Skipped reads must restart the hold timer");
    read(361s, 37);
    check(heat.alert.active && heat.alert.trigger == 37, "Expected heat after 120 seconds");
    heat.alert.unsaved.reset();
    read(362s, std::nullopt);
    read(363s, 32);
    check(heat.alert.active && !heat.alert.unsaved, "Unknown or boundary value cleared heat");
    read(364s, 31.99);
    check(!heat.alert.active, "Expected clear below recovery threshold");
    return failures ? 1 : 0;
}
