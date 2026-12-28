#include "tha.hpp"

#include <ctime>
#include <iomanip>
#include <iostream>

int main(int argc, char** argv) {
    if (argc > 2) {
        std::cerr << "Usage: exo-read [record-file]\n";
        return 1;
    }
    const char* path = argc == 2 ? argv[1] : "/sys/class/exosensepi/tha/temp_rh_voc";
    const auto result = read_tha(path);
    const auto now = std::time(nullptr);
    const auto* sample = std::get_if<Reading>(&result);
    auto& out = sample ? std::cout : std::cerr;
    out << std::put_time(std::gmtime(&now), "%FT%TZ") << " source=" << path;
    if (!sample) {
        const bool unreadable = std::get<ReadError>(result) == ReadError::unreadable;
        out << (unreadable ? " quality=unreadable\n" : " quality=malformed\n");
        return unreadable ? 2 : 3;
    }
    out << " quality=parsed calibration=unverified\n" << std::fixed << std::setprecision(2)
        << "Temperature (deg C) raw=" << sample->raw_temperature_c
        << " compensated=" << sample->compensated_temperature_c << '\n'
        << "Humidity (%RH) raw=" << sample->raw_humidity_pct
        << " compensated=" << sample->compensated_humidity_pct << '\n'
        << "VOC raw=" << sample->raw_voc << " index=" << sample->voc_index
        << " (unverified, requires continuous 1 s sampling)\n";
}
