#include "health.hpp"

std::optional<double> cpu_percent(CpuTicks previous, CpuTicks current) {
    const auto busy = current.busy - previous.busy;
    const auto idle = current.idle - previous.idle;
    if (busy < 0 || idle < 0 || busy + idle == 0) return std::nullopt;
    return 100.0 * busy / (busy + idle);
}

#ifdef __linux__
#include <fstream>
#include <sstream>
#include <string>
#include <sys/statvfs.h>

std::optional<CpuTicks> read_cpu_ticks() {
    std::ifstream stat("/proc/stat");
    std::string label;
    long long user, nice, system, idle, iowait, irq, softirq, steal;
    if (!(stat >> label >> user >> nice >> system >> idle >> iowait >> irq >> softirq >> steal)
        || label != "cpu") return std::nullopt;
    // Guest time is already included in user and nice. Count I/O wait as idle.
    return CpuTicks{user + nice + system + irq + softirq + steal, idle + iowait};
}

Health read_health(std::optional<CpuTicks>& previous, const char* disk_path) {
    Health result;
    const auto current = read_cpu_ticks();
    if (previous && current) result.cpu_pct = cpu_percent(*previous, *current);
    previous = current;

    double uptime;
    if (std::ifstream("/proc/uptime") >> uptime) result.uptime_s = uptime;

    std::ifstream memory("/proc/meminfo");
    std::string line;
    while (std::getline(memory, line)) {
        if (line.rfind("MemAvailable:", 0) != 0) continue;
        std::istringstream field(line);
        std::string key, unit;
        long long kb;
        if ((field >> key >> kb >> unit) && unit == "kB") result.available_ram_bytes = kb * 1024;
        break;
    }

    std::string type;
    long long millidegrees;
    if ((std::ifstream("/sys/class/thermal/thermal_zone0/type") >> type) &&
        type == "cpu-thermal" &&
        (std::ifstream("/sys/class/thermal/thermal_zone0/temp") >> millidegrees))
        result.cpu_temp_c = millidegrees / 1000.0;

    struct statvfs fs{};
    if (statvfs(disk_path, &fs) == 0)
        result.free_disk_bytes = static_cast<long long>(fs.f_bavail) * fs.f_frsize;
    return result;
}
#endif
