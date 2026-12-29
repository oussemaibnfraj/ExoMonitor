#include "pir.hpp"

#include <iostream>

int main() {
    int failures = 0;
    auto check = [&](bool passed, const char* label) {
        if (!passed) {
            std::cerr << "Failed: " << label << '\n';
            ++failures;
        }
    };
    check(parse_pir_count("0") == 0, "zero is valid");
    check(parse_pir_count("4294967296") == 4294967296ULL, "64-bit kernel counter");
    for (const auto* bad : {"", "-1", "1x", "2 3", "18446744073709551616"}) {
        check(!parse_pir_count(bad), "invalid count");
    }

    MotionCounter counter;
    check(counter.observe(488) == 0, "ignore motion before startup");
    check(counter.observe(489) == 1, "rising edge");
    check(counter.observe(489) == 0, "falling edge");
    check(counter.observe(492) == 3, "multiple rising edges between reads");
    check(counter.observe(0) == 0, "counter reset");
    check(counter.observe(1) == 1, "motion after reset");
    check(counter.total == 5, "session total");
    return failures ? 1 : 0;
}
