#pragma once

#include <optional>

struct CpuTicks {
    long long busy;
    long long idle;
};

std::optional<double> cpu_percent(CpuTicks previous, CpuTicks current);

struct Health {
    std::optional<double> uptime_s;
    std::optional<double> cpu_pct;
    std::optional<double> cpu_temp_c;
    std::optional<long long> available_ram_bytes;
    std::optional<long long> free_disk_bytes;
    long long sensor_errors = 0;
    long long missed_deadlines = 0;
    long long storage_errors = 0;
};

#ifdef __linux__
std::optional<CpuTicks> read_cpu_ticks();
Health read_health(std::optional<CpuTicks>& previous, const char* disk_path);
#endif
