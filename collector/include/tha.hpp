#pragma once

#include "sensor_file.hpp"

#include <string>
#include <variant>

inline constexpr char tha_path[] = "/sys/class/exosensepi/tha/temp_rh_voc";

struct Reading {
    int thermal_factor;
    double raw_temperature_c;
    double compensated_temperature_c;
    double raw_humidity_pct;
    double compensated_humidity_pct;
    int raw_voc;
    int voc_index;
};

using Result = std::variant<Reading, ReadError>;

Result parse_tha(const std::string& record);
Result read_tha(const std::string& path);
