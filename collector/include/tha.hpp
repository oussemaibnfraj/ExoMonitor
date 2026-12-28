#pragma once

#include <string>
#include <variant>

struct Reading {
    int thermal_factor;
    double raw_temperature_c;
    double compensated_temperature_c;
    double raw_humidity_pct;
    double compensated_humidity_pct;
    int raw_voc;
    int voc_index;
};

enum class ReadError { unreadable, malformed };
using Result = std::variant<Reading, ReadError>;

Result parse_tha(const std::string& record);
Result read_tha(const std::string& path);
