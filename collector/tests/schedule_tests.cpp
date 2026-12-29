#include "schedule.hpp"

#include <iostream>

int main() {
    using namespace std::chrono_literals;
    const SamplingClock::time_point start{};
    Schedule tha{start, 1s};
    Schedule light{start, 2s};

    for (int i = 0; i < 1000; ++i) {
        const auto now = start + i * 1s;
        if (tha.next != now || light.next != now + (i % 2) * 1s) {
            std::cerr << "Sampling drift at second " << i << '\n';
            return 1;
        }
        tha.advance(now + 20ms);
        if (light.next <= now) light.advance(now + 45ms);
    }
    if (tha.missed || light.missed) return 1;

    tha = {start, 1s};
    light = {start, 2s};
    tha.advance(start + 999ms);
    if (tha.missed != 0 || tha.next != start + 1s) return 1;
    tha.advance(start + 2s);
    if (tha.missed != 1 || tha.next != start + 3s) return 1;

    // One pause, two different numbers of missed ticks. Neither catches up in bursts.
    tha = {start, 1s};
    tha.advance(start + 3500ms);
    light.advance(start + 3500ms);
    if (tha.missed != 3 || light.missed != 1 ||
        tha.next != start + 4s || light.next != start + 4s) return 1;
}
