#include "light.hpp"
#include "observation.hpp"
#include "pir.hpp"
#include "schedule.hpp"
#include "storage.hpp"
#include "tha.hpp"

#include <algorithm>
#include <csignal>
#include <cstdint>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <optional>
#include <string_view>
#include <thread>

namespace {
volatile std::sig_atomic_t stop_requested = 0;

void request_stop(int) {
    stop_requested = 1;
}

void print_read_time(ReadTime observed_at) {
    using namespace std::chrono;
    const auto whole_seconds = floor<seconds>(observed_at);
    const auto time = system_clock::to_time_t(whole_seconds);
    const auto ms = (observed_at - whole_seconds).count();
    std::cout << std::put_time(std::gmtime(&time), "%FT%T")
              << '.' << std::setfill('0') << std::setw(3) << ms << "Z  ";
}

template<class T>
struct Channel {
    const char* name;
    Schedule schedule;
    std::optional<Observation<T>> latest;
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

template<class T, class Reader>
void sample(Channel<T>& channel, Reader read_sensor, const std::string& path, bool timing) {
    using Microseconds = std::chrono::duration<double, std::micro>;
    const auto started = SamplingClock::now();
    const auto reading = read_sensor(path);
    const auto finished = SamplingClock::now();
    channel.latest = Observation<T>{reading};
    const auto& result = channel.latest->result;
    print_read_time(channel.latest->observed_at);
    std::cout << channel.name << "  ";
    if (const auto* error = std::get_if<ReadError>(&result)) {
        ++channel.errors;
        std::cout << (*error == ReadError::unreadable ? "Unreadable file" : "Malformed record");
    } else {
        ++channel.samples;
        print_value(std::get<0>(result));
    }
    if (timing) {
        std::cout << "  late_us=" << Microseconds(started - channel.schedule.next).count()
                  << " read_us=" << Microseconds(finished - started).count();
    }
    std::cout << '\n' << std::flush;
    channel.schedule.advance(SamplingClock::now());
}
}  // namespace

int main(int argc, char** argv) {
    using namespace std::chrono_literals;
    bool timing = false;
    const char* database_path = nullptr;
    int first = 1;
    const char* usage = "Usage: exo-collector [--timing] [--database PATH] [tha-file [light-file]]\n";
    while (first < argc && std::string_view(argv[first]).substr(0, 2) == "--") {
        const std::string_view option = argv[first++];
        if (option == "--timing") {
            timing = true;
        } else if (option == "--database" && !database_path && first < argc &&
                   argv[first][0] && std::string_view(argv[first]).substr(0, 2) != "--") {
            database_path = argv[first++];
        } else {
            std::cerr << usage;
            return 1;
        }
    }
    const int files = argc - first;
    if (files > 2) {
        std::cerr << usage;
        return 1;
    }
    // A single fixture keeps the original THA-only mode, without accessing hardware.
    const std::string tha_file = files > 0 ? argv[first] : tha_path;
    const std::string light_file = files == 2 ? argv[first + 1] : light_path;
    const bool use_light = files != 1;
    const bool use_pir = files == 0;
    std::signal(SIGINT, request_stop);
    std::signal(SIGTERM, request_stop);

    std::cout << "UTC read times. THA (1 s): " << tha_file << '\n';
    if (use_light) std::cout << "Light (2 s): " << light_file << '\n';
    std::cout << std::fixed << std::setprecision(2);

    Database db(nullptr, sqlite3_close);
    if (database_path) {
        db = open_database(database_path);
        if (db) std::cout << "SQLite database opened (schema 1, WAL). Snapshots every 10 s.\n";
    }

    const auto start = SamplingClock::now();
    Channel<Result> tha{"THA", {start, 1s}, std::nullopt};
    Channel<LightResult> light{"Light", {start, 2s}, std::nullopt};
    Schedule snapshots{start + 10s, 10s};
    auto retry_delay = 1s;
    auto retry_at = start + retry_delay;
    PirMonitor pir;
    while (!stop_requested) {
        auto wake = tha.schedule.next;
        if (use_light) wake = std::min(wake, light.schedule.next);
        if (database_path) {
            wake = std::min(wake, snapshots.next);
            if (!db) wake = std::min(wake, retry_at);
        }
        if (use_pir) {
            const auto events = pir.wait_until(wake);
            if (events > 0) {
                const Observation<std::uint64_t> motion{events};
                if (db) store_motion(db.get(), motion);
                print_read_time(motion.observed_at);
                std::cout << "PIR  Motion detected (+" << motion.result << ")\n" << std::flush;
            }
        } else {
            std::this_thread::sleep_until(wake);
        }
        if (stop_requested) break;

        if (SamplingClock::now() >= tha.schedule.next) {
            sample(tha, read_tha, tha_file, timing);
        }
        if (use_light && !stop_requested && SamplingClock::now() >= light.schedule.next) {
            sample(light, read_light, light_file, timing);
        }
        if (!database_path || stop_requested) continue;
        if (!db && SamplingClock::now() >= retry_at) {
            db = open_database(database_path);
            if (db) {
                std::cout << "SQLite database opened after retry. Recording resumed.\n" << std::flush;
            } else {
                retry_delay = std::min(retry_delay * 2, 30s);
                retry_at = SamplingClock::now() + retry_delay;
            }
        }
        if (!stop_requested && SamplingClock::now() >= snapshots.next) {
            const auto before = SamplingClock::now();
            // Keep the original cadence without replaying unavailable intervals.
            if (!db) {
                snapshots.advance(before);
                continue;
            }
            const bool saved = store_snapshot(db.get(), *tha.latest, light.latest);
            const auto after = SamplingClock::now();
            snapshots.advance(after);
            if (timing) {
                std::cout << (saved ? "Snapshot saved" : "Snapshot failed") << "  write_us="
                          << std::chrono::duration<double, std::micro>(after - before).count()
                          << '\n' << std::flush;
            }
        }
    }
    std::cout << "Stopped.\n";
    tha.summary();
    if (use_light) light.summary();
    if (use_pir) std::cout << "PIR | Motion events: " << pir.total() << '\n';
}
