#pragma once

#include "sensor_file.hpp"

#include <variant>

inline constexpr char light_path[] = "/sys/class/exosensepi/lux/lux";
using LightResult = std::variant<double, ReadError>;

LightResult parse_light(const std::string& record);
LightResult read_light(const std::string& path);
