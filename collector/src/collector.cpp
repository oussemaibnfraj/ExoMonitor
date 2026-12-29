#include "light.hpp"
#include "schedule.hpp"
#include "tha.hpp"

#include <algorithm>
#include <csignal>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <thread>

namespace {
volatile std::sig_atomic_t stop_requested = 0;

void request_stop(int) {
    stop_requested = 1;
}

void print_read_time() {
    using namespace std::chrono;
    const auto now = system_clock::now();
    const auto whole_seconds = floor<seconds>(now);
    const auto time = system_clock::to_time_t(whole_seconds);
    const auto ms = duration_cast<milliseconds>(now - whole_seconds).count();
    std::cout << std::put_time(std::gmtime(&time), "%FT%T")
              << '.' << std::setfill('0') << std::setw(3) << ms << "Z  ";
}

struct Channel {
    const char* name;
    Schedule schedule;
    long long samples = 0;
    long long errors = 0;

    void summary() const {
        std::cout << name << " | Samples: " << samples << " | Errors: " << errors
                  << " | Missed deadlines: " << schedule.missed << '\n';
    }
};

void print_value(const Reading& sample) {
    std::cout << sample.compensated_temperature_c << " C  |  "
              << sample.compensated_humidity_pct << " %RH  |  "
              << "VOC index " << sample.voc_index;
}

void print_value(double lux) {
    std::cout << lux << " lx";
}

template<class T>
void report(Channel& channel, const std::variant<T, ReadError>& result) {
    print_read_time();
    std::cout << channel.name << "  ";
    if (const auto* value = std::get_if<T>(&result)) {
        ++channel.samples;
        print_value(*value);
    } else {
        ++channel.errors;
        const auto error = std::get<ReadError>(result);
        std::cout << (error == ReadError::unreadable ? "Unreadable file" : "Malformed record");
    }
    std::cout << '\n' << std::flush;
    channel.schedule.advance(SamplingClock::now());
}
}  // namespace

int main(int argc, char** argv) {
    using namespace std::chrono_literals;
    if (argc > 3) {
        std::cerr << "Usage: exo-collector [tha-file [light-file]]\n";
        return 1;
    }
    // A single fixture keeps the original THA-only mode, without accessing hardware.
    const std::string tha_file = argc > 1 ? argv[1] : tha_path;
    const std::string light_file = argc == 3 ? argv[2] : light_path;
    const bool use_light = argc != 2;
    std::signal(SIGINT, request_stop);
    std::signal(SIGTERM, request_stop);

    std::cout << "UTC read times. THA (1 s): " << tha_file << '\n';
    if (use_light) std::cout << "Light (2 s): " << light_file << '\n';
    std::cout << std::fixed << std::setprecision(2);

    const auto start = SamplingClock::now();
    Channel tha{"THA", {start, 1s}};
    Channel light{"Light", {start, 2s}};
    while (!stop_requested) {
        const auto wake = use_light ? std::min(tha.schedule.next, light.schedule.next)
                                    : tha.schedule.next;
        std::this_thread::sleep_until(wake);
        if (stop_requested) break;

        if (SamplingClock::now() >= tha.schedule.next) {
            report(tha, read_tha(tha_file));
        }
        if (use_light && !stop_requested && SamplingClock::now() >= light.schedule.next) {
            report(light, read_light(light_file));
        }
    }
    std::cout << "Stopped.\n";
    tha.summary();
    if (use_light) light.summary();
}
