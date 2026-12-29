#pragma once

#include "observation.hpp"
#include "schedule.hpp"
#include "sensor_file.hpp"

#include <optional>

struct Alert {
    const char* kind;
    const char* channel;
    bool active = false;
    std::optional<ReadTime> unsaved = std::nullopt;
    double trigger = 0;
    const char* unit = "";
    const char* details = "";

    void change(bool open, ReadTime at);
};

struct SensorFault {
    explicit SensorFault(const char* channel) : alert{"sensor_fault", channel} {}
    Alert alert;
    int streak = 0;
    void observe(const ReadError* error, ReadTime at);
};

struct TemperatureRule {
    double high;
    double clear;
    std::chrono::seconds hold;
};

struct HighTemperature {
    explicit HighTemperature(TemperatureRule settings) : rule(settings) {}
    TemperatureRule rule;
    Alert alert{"high_temperature", "temperature"};
    std::optional<SamplingClock::time_point> pending;

    void observe(std::optional<double> celsius, ReadTime at, SamplingClock::time_point now,
                 bool missed);
};
