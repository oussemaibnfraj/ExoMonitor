#include "control.hpp"

#include <cmath>
#include <cstring>
#include <cstdint>
#include <iomanip>
#include <memory>
#include <sstream>

using namespace std::chrono_literals;
using Statement = std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)>;

bool Settings::load(sqlite3* db) {
    sqlite3_stmt* raw = nullptr;
    const char* sql = "SELECT revision,snapshot_s,history_days,event_days,high_enabled,"
                      "high_c,clear_c,hold_s,audible FROM settings WHERE id=1";
    if (sqlite3_prepare_v2(db, sql, -1, &raw, nullptr) != SQLITE_OK) return false;
    Statement stmt(raw, sqlite3_finalize);
    if (sqlite3_step(raw) != SQLITE_ROW) return false;
    *this = {sqlite3_column_int64(raw, 0), sqlite3_column_int(raw, 1),
             sqlite3_column_int(raw, 2), sqlite3_column_int(raw, 3),
             sqlite3_column_int(raw, 4) != 0, sqlite3_column_double(raw, 5),
             sqlite3_column_double(raw, 6), sqlite3_column_int(raw, 7),
             sqlite3_column_int(raw, 8) != 0};
    return true;
}

bool Settings::save(sqlite3* db) const {
    const char* sql = "UPDATE settings SET revision=?,snapshot_s=?,history_days=?,event_days=?,"
                      "high_enabled=?,high_c=?,clear_c=?,hold_s=?,audible=? WHERE id=1 AND revision=?";
    sqlite3_stmt* raw = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &raw, nullptr) != SQLITE_OK) return false;
    Statement stmt(raw, sqlite3_finalize);
    sqlite3_bind_int64(raw, 1, revision);
    sqlite3_bind_int(raw, 2, snapshot_s);
    sqlite3_bind_int(raw, 3, history_days);
    sqlite3_bind_int(raw, 4, event_days);
    sqlite3_bind_int(raw, 5, high_enabled);
    sqlite3_bind_double(raw, 6, high_c);
    sqlite3_bind_double(raw, 7, clear_c);
    sqlite3_bind_int(raw, 8, hold_s);
    sqlite3_bind_int(raw, 9, audible);
    sqlite3_bind_int64(raw, 10, revision - 1);
    return sqlite3_step(raw) == SQLITE_DONE && sqlite3_changes(db) == 1;
}

std::string Settings::fields() const {
    std::ostringstream out;
    out << revision << ' ' << snapshot_s << ' ' << history_days << ' ' << event_days << ' '
        << high_enabled << ' ' << std::setprecision(17) << high_c << ' ' << clear_c << ' '
        << hold_s << ' ' << audible;
    return out.str();
}

#ifdef __linux__
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {
bool output_ms(const char* file, int value) {
    std::ofstream out(file);
    out << value << '\n';
    out.close();
    return !out.fail();
}
constexpr auto led = "/sys/class/exosensepi/led/status";
constexpr auto buzzer = "/sys/class/exosensepi/buzzer/beep";

bool parse(std::istream& in, Settings& s) {
    return (in >> s.revision >> s.snapshot_s >> s.history_days >> s.event_days >>
            s.high_enabled >> s.high_c >> s.clear_c >> s.hold_s >> s.audible) && in.eof() &&
           s.revision >= 0 && s.revision < INT64_MAX &&
           s.snapshot_s >= 1 && s.snapshot_s <= 300 &&
           s.history_days >= 1 && s.history_days <= 90 &&
           s.event_days >= 1 && s.event_days <= 365 &&
           std::isfinite(s.high_c) && std::isfinite(s.clear_c) &&
           s.clear_c >= -40 && s.clear_c < s.high_c && s.high_c <= 125 &&
           s.hold_s >= 1 && s.hold_s <= 86400;
}
}

bool Control::start(const std::string& name, bool live) {
    hardware = live;
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (name.empty() || name.size() >= sizeof(addr.sun_path)) return false;
    name.copy(addr.sun_path, name.size());
    listener = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (listener < 0) return false;
    // systemd owns the private runtime directory. Only replace stale sockets.
    struct stat st{};
    if (lstat(name.c_str(), &st) == 0 && S_ISSOCK(st.st_mode)) unlink(name.c_str());
    if (bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr))) return false;
    path = name;
    return chmod(name.c_str(), 0660) == 0 && listen(listener, 4) == 0;
}

void Control::discard() {
    if (clip >= 0) close(clip);
    clip = -1;
    failed = false;
}

void Control::finish_capture(bool cancel) {
    if (child < 0) return;
    int status = 0;
    auto result = waitpid(child, &status, WNOHANG);
    if (result < 0 && errno == EINTR) return;
    if (result == 0) {
        if (!cancel && SamplingClock::now() < started + std::chrono::seconds(seconds) + 2s) return;
        kill(child, SIGKILL);
        while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
    }
    child = -1;
    if (!output_ms(led, 0)) std::cerr << "Capture indicator reset failed\n";
    struct stat info{};
    if (result <= 0 || !WIFEXITED(status) || WEXITSTATUS(status) ||
        fstat(clip, &info) || info.st_size != seconds * 48000 * 2) {
        discard();
        failed = true;
    } else {
        expires = SamplingClock::now() + 5min;
    }
}

Control::~Control() {
    finish_capture(true);
    discard();
    if (listener >= 0) close(listener);
    if (!path.empty()) unlink(path.c_str());
}

void Control::notify_alert() {
    auto now = SamplingClock::now();
    if (hardware && child < 0 && now >= next_alert) {
        if (!output_ms(buzzer, 100)) std::cerr << "Alert beep failed\n";
        next_alert = now + 1min;
        next_action = now + 2s;
    }
}

std::string Control::device(const std::string& request, bool alert_active, int& output) {
    const auto now = SamplingClock::now();
    if (request == "STATUS") {
        if (child >= 0) return "200 recording " + std::to_string(seconds);
        if (failed) return "200 failed 0";
        if (clip < 0) return "200 empty 0";
        return "200 ready " + std::to_string(std::chrono::ceil<std::chrono::seconds>(expires-now).count());
    }
    if (child >= 0) return "409";
    if (request == "DELETE") {
        discard();
        return "200 empty";
    }
    if (request == "AUDIO") {
        if (clip < 0) return "404";
        // Re-open read-only and transfer a descriptor, never stream to a slow client here.
        output = open(("/proc/self/fd/" + std::to_string(clip)).c_str(), O_RDONLY | O_CLOEXEC);
        return output < 0 ? "503" : "200 audio";
    }
    if (!hardware) return "503";
    if (now < next_action) return "429";
    if (request == "BEEP" || request == "BLINK") {
        if (alert_active) return "409";
        next_action = now + 2s;
        const bool ok = request == "BEEP" ? output_ms(buzzer, 100) :
                        output_ms("/sys/class/exosensepi/led/blink", 1000);
        return ok ? "200 sent" : "503";
    }
    int duration;
    std::string action;
    std::istringstream input(request);
    if (!(input >> action >> duration) || action != "RECORD" || !input.eof() ||
        duration < 1 || duration > 60) return "422";
    int previous = -1;
    if (!(std::ifstream(led) >> previous) || previous != 0) return "409";
    next_action = now + 2s;
    int fd = memfd_create("exo-pcm", MFD_CLOEXEC);
    if (fd < 0) return "503";
    if (!output_ms(led, 1)) {
        close(fd);
        return "503";
    }
    // Fixed arguments, no shell. arecord emits at most 60 s of 48 kHz mono PCM.
    std::string length = std::to_string(duration);
    const char* args[] = {"/usr/bin/arecord", "-q", "-D", "plughw:exosensepimic,0",
                          "-f", "S16_LE", "-c", "1", "-r", "48000", "-t", "raw",
                          "-d", length.c_str(), nullptr};
    posix_spawn_file_actions_t actions;
    int rc = posix_spawn_file_actions_init(&actions);
    pid_t pid = -1;
    if (!rc) {
        rc = posix_spawn_file_actions_adddup2(&actions, fd, STDOUT_FILENO);
        if (!rc) rc = posix_spawn(&pid, args[0], &actions, nullptr,
                                 const_cast<char**>(args), environ);
        posix_spawn_file_actions_destroy(&actions);
    }
    if (rc) {
        close(fd);
        output_ms(led, 0);
        return "503";
    }
    discard();
    clip = fd;
    child = pid;
    seconds = duration;
    started = now;
    return "200 recording";
}

void Control::poll_request(sqlite3* db, const Settings& current,
                           const std::function<void(const Settings&)>& apply, bool active,
                           const std::function<std::string()>& live) {
    finish_capture(false);
    if (clip >= 0 && child < 0 && SamplingClock::now() >= expires) discard();
    int peer = accept4(listener, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (peer < 0) return;
    char buffer[256];
    pollfd ready{peer, POLLIN, 0};
    poll(&ready, 1, 2);
    const auto size = recv(peer, buffer, sizeof(buffer), MSG_TRUNC);
    std::string reply = "422";
    int output = -1;
    if (size > 0 && size <= static_cast<ssize_t>(sizeof(buffer))) {
        std::string request(buffer, size);
        if (request == "LIVE") {
            reply = live();
        } else if (request == "GET") {
            reply = db ? "200 " + current.fields() : "503";
        } else if (request.rfind("PUT ", 0) == 0) {
            Settings candidate;
            std::istringstream in(request.substr(4));
            if (!db) reply = "503";
            else if (!parse(in, candidate)) reply = "422";
            else if (candidate.revision != current.revision) reply = "409";
            else {
                ++candidate.revision;
                if (candidate.save(db)) {
                    apply(candidate);
                    reply = "200 " + candidate.fields();
                } else reply = "503";
            }
        } else reply = device(request, active, output);
    }
    iovec data{reply.data(), reply.size()};
    msghdr message{};
    message.msg_iov = &data;
    message.msg_iovlen = 1;
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int))]{};
    if (output >= 0) {
        message.msg_control = control;
        message.msg_controllen = sizeof(control);
        auto header = CMSG_FIRSTHDR(&message);
        header->cmsg_level = SOL_SOCKET;
        header->cmsg_type = SCM_RIGHTS;
        header->cmsg_len = CMSG_LEN(sizeof(int));
        std::memcpy(CMSG_DATA(header), &output, sizeof(output));
    }
    sendmsg(peer, &message, MSG_NOSIGNAL);
    if (output >= 0) close(output);
    close(peer);
}
#else
Control::~Control() = default;
bool Control::start(const std::string&, bool) { return false; }
void Control::notify_alert() {}
void Control::poll_request(sqlite3*, const Settings&, const std::function<void(const Settings&)>&,
                           bool, const std::function<std::string()>&) {}
#endif
