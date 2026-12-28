#include "tha.hpp"

#include <cmath>
#include <iostream>

int main() {
    int failures = 0;
    auto check = [&](bool passed, const char* label) {
        if (!passed) {
            std::cerr << "Failed: " << label << '\n';
            ++failures;
        }
    };
    const auto result = read_tha("synthetic-tha.txt");
    const auto* r = std::get_if<Reading>(&result);
    check(r && r->thermal_factor == 12 && r->raw_temperature_c == 27.5 &&
          std::abs(r->compensated_temperature_c - 23.15) < 1e-6 &&
          std::abs(r->raw_humidity_pct - 41.30) < 1e-6 &&
          std::abs(r->compensated_humidity_pct - 52.45) < 1e-6 &&
          r->raw_voc == 26381 && r->voc_index == 102, "field order and units");

    const auto cold = parse_tha("0\t-125 -250 0 0 0 0\r\n");
    const auto* c = std::get_if<Reading>(&cold);
    check(c && c->raw_temperature_c == -1.25 && c->raw_humidity_pct == 0, "negative and zero");

    for (const auto* record : {"", "1 2 3 4 5 6", "1 2 x 4 5 6 7", "1 2 3 4 5 6 7x",
                               "1 2 3 4 5 6 7 8", "1 2 3 4 5 6 9999999999999"}) {
        const auto invalid = parse_tha(record);
        const auto* error = std::get_if<ReadError>(&invalid);
        check(error && *error == ReadError::malformed, record);
    }
    const auto missing = read_tha("nonexistent/tha");
    const auto* error = std::get_if<ReadError>(&missing);
    check(error && *error == ReadError::unreadable, "missing file");
    return failures ? 1 : 0;
}
