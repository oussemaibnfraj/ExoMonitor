#include "pir.hpp"
#include "sensor_file.hpp"

#include <charconv>
#include <iostream>
#include <thread>

#ifdef __linux__
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#endif

std::optional<std::uint64_t> parse_pir_count(std::string_view text) {
    std::uint64_t value{};
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end) return std::nullopt;
    return value;
}

std::uint64_t MotionCounter::observe(std::uint64_t count) {
    const auto delta = previous && count >= *previous ? count - *previous : 0;
    previous = count;
    total += delta;
    return delta;
}

PirMonitor::~PirMonitor() {
    disconnect();
}

void PirMonitor::disconnect() {
#ifdef __linux__
    if (fd >= 0) ::close(fd);
#endif
    fd = -1;
    counter.previous.reset();
}

#ifdef __linux__
std::optional<std::uint64_t> PirMonitor::snapshot() {
    // Rereading status from offset zero acknowledges the sysfs notification.
    char status[8];
    if (::pread(fd, status, sizeof status, 0) < 1 ||
        (status[0] != '0' && status[0] != '1')) return std::nullopt;

    // Several edges can share one wake-up. The counter tracks rising edges only.
    std::string record;
    if (read_record("/sys/class/exosensepi/pir/cnt", record)) return std::nullopt;
    return parse_pir_count(record);
}
#endif

std::uint64_t PirMonitor::wait_until(SamplingClock::time_point deadline) {
#ifdef __linux__
    if (fd < 0) {
        fd = ::open("/sys/class/exosensepi/pir/status", O_RDONLY | O_CLOEXEC);
        if (fd >= 0) {
            if (const auto initial = snapshot()) {
                counter.observe(*initial);
                std::cout << "PIR ready. Waiting for new motion.\n" << std::flush;
                unavailable = false;
            } else {
                disconnect();
            }
        }
    }
    if (fd >= 0) {
        const auto remaining = deadline - SamplingClock::now();
        if (remaining <= SamplingClock::duration::zero()) return 0;
        const auto timeout = std::chrono::ceil<std::chrono::milliseconds>(remaining);
        pollfd event{fd, POLLPRI, 0};
        const int ready = ::poll(&event, 1, static_cast<int>(timeout.count()));
        if (ready == 0 || (ready < 0 && errno == EINTR)) return 0;
        // sysfs can report POLLERR alongside a normal POLLPRI notification.
        if (ready > 0 && (event.revents & POLLPRI)) {
            if (const auto count = snapshot()) return counter.observe(*count);
        }
        disconnect();
    }
    if (!unavailable) std::cerr << "PIR unavailable. Retrying at sampling deadlines.\n";
    unavailable = true;
#endif
    std::this_thread::sleep_until(deadline);
    return 0;
}
