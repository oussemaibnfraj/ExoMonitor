#include "light.hpp"
#include "control.hpp"
#include "observation.hpp"
#include "pir.hpp"
#include "schedule.hpp"
#include "storage.hpp"
#include "tha.hpp"

#include <algorithm>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <string_view>
#include <thread>
#include <vector>

namespace {
bool quiet = false;

bool clock_synchronized() {
#ifdef __linux__
    return std::ifstream("/run/systemd/timesync/synchronized").good();
#else
    return false;
#endif
}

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

// LIVE returns the last completed attempts, including errors, without sampling again.
std::string live_reply(bool synced, const Channel<Result>& tha, const Channel<LightResult>& light) {
    if (!tha.latest) return "503";
    const auto error = [](ReadError e) {
        return e == ReadError::unreadable ? "unreadable" : "malformed";
    };
    std::ostringstream out;
    out << std::setprecision(17) << "200 " << synced << ' '
        << tha.latest->observed_at.time_since_epoch().count() << ' ';
    if (const auto* r = std::get_if<Reading>(&tha.latest->result)) {
        out << r->compensated_temperature_c << ' ' << r->compensated_humidity_pct << ' ' << r->voc_index;
    } else {
        const auto quality = error(std::get<ReadError>(tha.latest->result));
        out << quality << ' ' << quality << ' ' << quality;
    }
    if (!light.latest) return out.str() + " 0 unavailable";
    out << ' ' << light.latest->observed_at.time_since_epoch().count() << ' ';
    if (const auto* lux = std::get_if<double>(&light.latest->result)) out << *lux;
    else out << error(std::get<ReadError>(light.latest->result));
    return out.str();
}

void print_value(const Reading& sample) {
    std::cout << sample.compensated_temperature_c << " C  |  "
              << sample.compensated_humidity_pct << " %RH  |  "
              << "VOC index " << sample.voc_index;
}

void print_value(double lux) {
    std::cout << lux << " lx";
}

#ifdef __linux__
void print_health(const Observation<Health>& observation) {
    const auto& h = observation.result;
    print_read_time(observation.observed_at);
    std::cout << "Health";
    auto field = [](const char* name, auto value, double scale = 1.0) {
        std::cout << "  " << name << '=';
        if (value) std::cout << *value / scale;
        else std::cout << "unavailable";
    };
    field("uptime_s", h.uptime_s);
    field("cpu_pct", h.cpu_pct);
    field("cpu_temp_c", h.cpu_temp_c);
    field("available_ram_MiB", h.available_ram_bytes, 1048576);
    field("free_disk_GiB", h.free_disk_bytes, 1073741824);
    std::cout << "  sensor_errors=" << h.sensor_errors << "  missed_deadlines=" << h.missed_deadlines
              << "  storage_errors=" << h.storage_errors << '\n' << std::flush;
}
#endif

template<class T, class Reader>
SamplingClock::time_point sample(Channel<T>& channel, Reader read_sensor,
                                 const std::string& path, bool timing) {
    using Microseconds = std::chrono::duration<double, std::micro>;
    const auto started = SamplingClock::now();
    const auto reading = read_sensor(path);
    const auto finished = SamplingClock::now();
    channel.latest = Observation<T>{reading};
    const auto& result = channel.latest->result;
    if (!quiet) {
        print_read_time(channel.latest->observed_at);
        std::cout << channel.name << "  ";
    }
    if (const auto* error = std::get_if<ReadError>(&result)) {
        ++channel.errors;
        if (!quiet) std::cout << (*error == ReadError::unreadable ? "Unreadable file" : "Malformed record");
    } else {
        ++channel.samples;
        if (!quiet) print_value(std::get<0>(result));
    }
    if (timing) {
        std::cout << "  late_us=" << Microseconds(started - channel.schedule.next).count()
                  << " read_us=" << Microseconds(finished - started).count();
    }
    if (!quiet) std::cout << '\n' << std::flush;
    channel.schedule.advance(SamplingClock::now());
    return finished;
}

template<class T>
bool number(const char* text, T& value) {
    std::istringstream input(text);
    return (input >> value) && input.eof() && std::isfinite(value);
}
}  // namespace

int main(int argc, char** argv) {
    using namespace std::chrono_literals;
    bool timing = false;
    const char* socket_path = nullptr;
    const char* database_path = nullptr;
    std::optional<HighTemperature> temperature;
    int first = 1;
    const char* usage = "Usage: exo-collector [--timing | --quiet] [--database PATH] "
                        "[--socket PATH | --high-temp HIGH_C CLEAR_C SECONDS] [tha-file [light-file]]\n";
    while (first < argc && std::string_view(argv[first]).substr(0, 2) == "--") {
        const std::string_view option = argv[first++];
        if (option == "--quiet" && !timing) {
            quiet = true;
        } else if (option == "--timing" && !quiet) {
            timing = true;
        } else if (option == "--high-temp" && !temperature && first + 2 < argc) {
            TemperatureRule rule{};
            int seconds;
            if (!number(argv[first], rule.high) || !number(argv[first + 1], rule.clear) ||
                !number(argv[first + 2], seconds) || rule.clear >= rule.high || seconds < 1) {
                std::cerr << "Expected HIGH_C > CLEAR_C and a positive whole number of seconds.\n";
                return 1;
            }
            rule.hold = std::chrono::seconds(seconds);
            temperature.emplace(rule);
            first += 3;
        } else if (option == "--socket" && !socket_path && first < argc) {
            socket_path = argv[first++];
        } else if (option == "--database" && !database_path && first < argc &&
                   argv[first][0] && std::string_view(argv[first]).substr(0, 2) != "--") {
            database_path = argv[first++];
        } else {
            std::cerr << usage;
            return 1;
        }
    }
    const int files = argc - first;
    if (files > 2 || (socket_path && (!database_path || temperature))) {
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

    SensorFault tha_fault("tha"), light_fault("light");
    Control control;
    Settings settings;
    Schedule snapshots{SamplingClock::now() + 10s, 10s};
    if (socket_path) {
        if (!control.start(socket_path, files == 0))
            std::cerr << "Control socket unavailable. Continuing acquisition.\n";
        // Keep unresolved state while disabled. Only enabled rules observe samples.
        temperature.emplace(TemperatureRule{settings.high_c, settings.clear_c, 120s});
    }
    auto apply_settings = [&](const Settings& next) {
        if (next.snapshot_s != settings.snapshot_s) {
            snapshots.period = std::chrono::seconds(next.snapshot_s);
            snapshots.next = SamplingClock::now() + snapshots.period;
        }
        if (settings.high_enabled != next.high_enabled || settings.high_c != next.high_c ||
            settings.clear_c != next.clear_c || settings.hold_s != next.hold_s)
            temperature->pending.reset();
        temperature->rule = {next.high_c, next.clear_c, std::chrono::seconds(next.hold_s)};
        settings = next;
    };
    auto active = [&] {
        return tha_fault.alert.active || light_fault.alert.active ||
            (temperature && (!socket_path || settings.high_enabled) && temperature->alert.active);
    };
    std::vector<Alert*> alerts{&tha_fault.alert, &light_fault.alert};
    if (temperature) alerts.push_back(&temperature->alert);
    Database db(nullptr, sqlite3_close);
    long long storage_errors = 0;
    const auto started_at = std::chrono::floor<std::chrono::milliseconds>(std::chrono::system_clock::now());
    bool synchronized = files != 0 || clock_synchronized();
    bool startup_pending = files == 0;
    auto connect = [&] {
        db = open_database(database_path);
        if (!db) {
            ++storage_errors;
            return;
        }
        Settings saved;
        if (socket_path && !saved.load(db.get())) {
            std::cerr << "Cannot load settings. Will retry.\n";
            db.reset();
            ++storage_errors;
            return;
        }
        if (socket_path) apply_settings(saved);
        if (!restore_alerts(db.get(), alerts)) {
            std::cerr << "Cannot restore alerts: " << sqlite3_errmsg(db.get()) << ". Will retry.\n";
            db.reset();
            ++storage_errors;
            return;
        }
        if (tha_fault.alert.active) tha_fault.streak = 0;
        if (light_fault.alert.active) light_fault.streak = 0;
        if (startup_pending) {
            startup_pending = !store_clock_event(db.get(), started_at, true, synchronized);
            if (startup_pending) ++storage_errors;
        }
    };
    if (database_path) {
        connect();
        if (db) std::cout << "SQLite database opened (schema 5, WAL). Snapshots every " << settings.snapshot_s << " s.\n";
    }

    const auto start = SamplingClock::now();
    Channel<Result> tha{"THA", {start, 1s}, std::nullopt};
    Channel<LightResult> light{"Light", {start, 2s}, std::nullopt};
    const std::function<std::string()> live = [&] {
        return live_reply(files == 0 && synchronized, tha, light);
    };
    snapshots.next = start + snapshots.period;
    Schedule retention{start + 35s, 60s};
#ifdef __linux__
    const bool use_health = files == 0;
    Schedule health{start + 30s, 30s};
    auto previous_cpu = use_health ? read_cpu_ticks() : std::nullopt;
#endif
    auto retry_delay = 1s;
    auto retry_at = start + retry_delay;
    auto alert_retry = start;
    PirMonitor pir;
    while (!stop_requested) {
        auto wake = tha.schedule.next;
        if (control.listening()) wake = std::min(wake, SamplingClock::now() + 100ms);
        if (use_light) wake = std::min(wake, light.schedule.next);
#ifdef __linux__
        if (use_health) wake = std::min(wake, health.next);
#endif
        if (database_path) {
            wake = std::min(wake, snapshots.next);
            wake = std::min(wake, retention.next);
            if (!db) wake = std::min(wake, retry_at);
        }
        if (use_pir) {
            const auto events = pir.wait_until(wake);
            if (events > 0) {
                const Observation<std::uint64_t> motion{events};
                if (db && !store_motion(db.get(), motion)) ++storage_errors;
                if (!quiet) {
                    print_read_time(motion.observed_at);
                    std::cout << "PIR  Motion detected (+" << motion.result << ")\n" << std::flush;
                }
            }
        } else {
            std::this_thread::sleep_until(wake);
        }
        if (stop_requested) break;

        const bool was_active = active();
        if (SamplingClock::now() >= tha.schedule.next) {
            const auto missed = tha.schedule.missed;
            const auto now = sample(tha, read_tha, tha_file, timing);
            const auto& obs = *tha.latest;
            tha_fault.observe(std::get_if<ReadError>(&obs.result), obs.observed_at);
            if (temperature && (!socket_path || settings.high_enabled)) {
                std::optional<double> celsius;
                if (auto* r = std::get_if<Reading>(&obs.result)) celsius = r->compensated_temperature_c;
                temperature->observe(celsius, obs.observed_at, now, tha.schedule.missed != missed);
            }
        }
        if (use_light && !stop_requested && SamplingClock::now() >= light.schedule.next) {
            sample(light, read_light, light_file, timing);
            light_fault.observe(std::get_if<ReadError>(&light.latest->result), light.latest->observed_at);
        }
        if (settings.audible && !was_active && active()) control.notify_alert();
        if (control.listening()) control.poll_request(db.get(), settings, apply_settings, active(), live);
#ifdef __linux__
        if (use_health && !stop_requested && SamplingClock::now() >= health.next) {
            auto metrics = read_health(previous_cpu, database_path ? database_path : ".");
            metrics.sensor_errors = tha.errors + light.errors;
            metrics.missed_deadlines = tha.schedule.missed + light.schedule.missed;
            metrics.storage_errors = storage_errors;
            const Observation<Health> observation{metrics};
            print_health(observation);
            if (db && !store_health(db.get(), observation)) ++storage_errors;
            health.advance(SamplingClock::now());
        }
#endif
        if (!database_path) {
            for (auto* alert : alerts) alert->unsaved.reset();
            continue;
        }
        if (!db && SamplingClock::now() >= retry_at) {
            connect();
            if (db) {
                std::cout << "SQLite database opened after retry. Recording resumed.\n" << std::flush;
            } else {
                retry_delay = std::min(retry_delay * 2, 30s);
                retry_at = SamplingClock::now() + retry_delay;
            }
        }
        if (db && SamplingClock::now() >= alert_retry) {
            for (auto* alert : alerts) {
                if (!alert->unsaved) continue;
                if (!store_alert(db.get(), *alert)) {
                    ++storage_errors;
                    std::cerr << "Alert write failed: " << sqlite3_errmsg(db.get()) << ". Will retry.\n";
                    alert_retry = SamplingClock::now() + 1s;
                    break;
                }
                alert->unsaved.reset();
            }
        }
        if (!stop_requested && SamplingClock::now() >= snapshots.next) {
            const auto before = SamplingClock::now();
            // Keep the original cadence without replaying unavailable intervals.
            if (!db) {
                snapshots.advance(before);
                continue;
            }
            if (startup_pending) {
                startup_pending = !store_clock_event(db.get(), started_at, true, synchronized);
                if (startup_pending) ++storage_errors;
            }
            if (!startup_pending && !synchronized && clock_synchronized()) {
                synchronized = store_clock_event(db.get(), tha.latest->observed_at, false, true);
                if (!synchronized) ++storage_errors;
            }
            const bool saved = store_snapshot(db.get(), *tha.latest, light.latest);
            if (!saved) ++storage_errors;
            const auto after = SamplingClock::now();
            snapshots.advance(after);
            if (timing) {
                std::cout << (saved ? "Snapshot saved" : "Snapshot failed") << "  write_us="
                          << std::chrono::duration<double, std::micro>(after - before).count()
                          << '\n' << std::flush;
            }
        }
        if (!stop_requested && SamplingClock::now() >= retention.next) {
            if (db && synchronized) {
                const auto before = SamplingClock::now();
                const auto now = std::chrono::floor<std::chrono::milliseconds>(
                    std::chrono::system_clock::now());
                const bool ok = prune_history(db.get(), now, settings.history_days, settings.event_days);
                if (!ok) ++storage_errors;
                if (timing) {
                    std::cout << (ok ? "History cleanup finished" : "History cleanup failed")
                              << "  cleanup_us="
                              << std::chrono::duration<double, std::micro>(
                                     SamplingClock::now() - before).count() << '\n' << std::flush;
                }
            }
            retention.advance(SamplingClock::now());
        }
    }
    std::cout << "Stopped.\n";
    tha.summary();
    if (use_light) light.summary();
    if (use_pir) std::cout << "PIR | Motion events: " << pir.total() << '\n';
}
