#include "super_tap.hpp"
#include "common/json.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <glib-unix.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace lyst {

namespace {

constexpr int64_t kTapMaxUs = 200'000;
constexpr uint16_t kKeyLeftMeta = 125;

int64_t monotonic_us() {
    struct timespec ts {};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1'000'000 + ts.tv_nsec / 1000;
}

bool is_tap_command(std::string_view cmd) {
    return cmd == "nop lyst-tap";
}

bool set_evdev_mask(int fd, uint32_t ev_type, const std::vector<uint32_t>& codes) {
    if (codes.empty()) return true;
    uint32_t max_code = *std::max_element(codes.begin(), codes.end());
    constexpr size_t kWordBits = 8 * sizeof(unsigned long);
    std::vector<unsigned long> bits(max_code / kWordBits + 1, 0);
    for (uint32_t code : codes) {
        bits[code / kWordBits] |= (1UL << (code % kWordBits));
    }
    struct input_mask mask {};
    mask.type = ev_type;
    mask.codes_size = static_cast<uint32_t>(bits.size() * sizeof(unsigned long));
    mask.codes_ptr = reinterpret_cast<uint64_t>(bits.data());
    return ioctl(fd, EVIOCSMASK, &mask) == 0;
}

}  // namespace

SuperTap::SuperTap(Callback on_tap) : on_tap_(std::move(on_tap)) {}

SuperTap::~SuperTap() {
    stop();
}

bool SuperTap::start() {
    stop();
    const char* sock_env = std::getenv("SWAYSOCK");
    if (!sock_env || sock_env[0] == '\0') return false;

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;

    struct sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    size_t len = std::strlen(sock_env);
    if (len >= sizeof(addr.sun_path)) {
        close(fd);
        return false;
    }
    std::memcpy(addr.sun_path, sock_env, len + 1);

    if (connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        close(fd);
        return false;
    }

    // Subscribe to ["binding","input"] (i3-ipc type 2 = IPC_SUBSCRIBE)
    constexpr std::string_view topics = R"(["binding","input"])";
    uint8_t header[14];
    std::memcpy(header, "i3-ipc", 6);
    uint32_t payload_len = static_cast<uint32_t>(topics.size());
    uint32_t msg_type = 2;
    std::memcpy(header + 6, &payload_len, 4);
    std::memcpy(header + 10, &msg_type, 4);

    std::string req(reinterpret_cast<const char*>(header), sizeof(header));
    req.append(topics);

    size_t sent = 0;
    while (sent < req.size()) {
        ssize_t n = send(fd, req.data() + sent, req.size() - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return false;
        }
        sent += static_cast<size_t>(n);
    }

    ipc_fd_ = fd;
    ipc_source_ = g_unix_fd_add(ipc_fd_, static_cast<GIOCondition>(G_IO_IN | G_IO_HUP | G_IO_ERR),
                                &SuperTap::on_ipc_ready, this);
    scan_devices();
    return true;
}

void SuperTap::stop() {
    if (ipc_source_) {
        g_source_remove(ipc_source_);
        ipc_source_ = 0;
    }
    if (ipc_fd_ >= 0) {
        close(ipc_fd_);
        ipc_fd_ = -1;
    }
    ipc_buf_.clear();
    for (auto& [_, dev] : devices_) {
        if (dev.source_id) g_source_remove(dev.source_id);
        if (dev.fd >= 0) close(dev.fd);
    }
    devices_.clear();
    held_.clear();
    start_.reset();
    last_tap_us_.reset();
}

void SuperTap::scan_devices() {
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator("/dev/input", ec)) {
        std::string name = entry.path().filename().string();
        if (!name.starts_with("event")) continue;
        std::string path = entry.path().string();
        bool already = false;
        for (const auto& [_, d] : devices_) {
            if (d.path == path) {
                already = true;
                break;
            }
        }
        if (already) continue;

        int fd = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;

        std::vector<uint32_t> key_codes = {kKeyLeftMeta};
        for (uint32_t btn = 0x110; btn < 0x120; ++btn) key_codes.push_back(btn);

        int clock_id = CLOCK_MONOTONIC;
        bool ok = set_evdev_mask(fd, EV_KEY, key_codes) &&
                  set_evdev_mask(fd, EV_REL, {6, 8, 11, 12}) &&
                  set_evdev_mask(fd, EV_SYN, {EV_SYN, EV_KEY, EV_REL}) &&
                  ioctl(fd, EVIOCSCLOCKID, &clock_id) == 0;
        if (!ok) {
            close(fd);
            continue;
        }

        guint src = g_unix_fd_add(fd, static_cast<GIOCondition>(G_IO_IN | G_IO_HUP | G_IO_ERR),
                                  &SuperTap::on_evdev_ready, this);
        devices_[fd] = EvdevDev{fd, src, std::move(path)};
    }
}

void SuperTap::close_device(int fd) {
    auto it = devices_.find(fd);
    if (it != devices_.end()) {
        if (it->second.source_id) g_source_remove(it->second.source_id);
        if (it->second.fd >= 0) close(it->second.fd);
        devices_.erase(it);
    }
    for (auto hit = held_.begin(); hit != held_.end();) {
        if (hit->fd == fd) hit = held_.erase(hit);
        else ++hit;
    }
    start_.reset();
    last_tap_us_.reset();
}

void SuperTap::drain_evdev(int only_fd) {
    struct RawEv {
        int64_t when_us;
        int fd;
        uint16_t type;
        uint16_t code;
        int32_t value;
    };
    std::vector<RawEv> events;
    std::vector<int> fds;
    if (only_fd >= 0) {
        if (devices_.contains(only_fd)) fds.push_back(only_fd);
    } else {
        fds.reserve(devices_.size());
        for (const auto& [fd, _] : devices_) fds.push_back(fd);
    }

    std::vector<int> dead_fds;
    struct input_event buf[64];
    for (int fd : fds) {
        while (true) {
            ssize_t n = read(fd, buf, sizeof(buf));
            if (n < 0) {
                if (errno == EINTR) continue;
                if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                dead_fds.push_back(fd);
                break;
            }
            if (n == 0) {
                dead_fds.push_back(fd);
                break;
            }
            size_t count = static_cast<size_t>(n) / sizeof(struct input_event);
            for (size_t i = 0; i < count; ++i) {
                const auto& ev = buf[i];
                if (ev.type != EV_SYN || ev.code == SYN_DROPPED) {
                    int64_t when = static_cast<int64_t>(ev.time.tv_sec) * 1'000'000 + ev.time.tv_usec;
                    events.push_back({when, fd, ev.type, ev.code, ev.value});
                }
            }
        }
    }

    for (int fd : dead_fds) close_device(fd);

    std::stable_sort(events.begin(), events.end(),
                     [](const RawEv& a, const RawEv& b) { return a.when_us < b.when_us; });

    for (const auto& ev : events) {
        HeldKey key{ev.fd, ev.code};
        if (ev.type == EV_SYN) {
            for (auto hit = held_.begin(); hit != held_.end();) {
                if (hit->fd == ev.fd) hit = held_.erase(hit);
                else ++hit;
            }
            start_.reset();
            last_tap_us_.reset();
        } else if (ev.type == EV_REL) {
            start_.reset();
        } else if (ev.type == EV_KEY) {
            bool is_super_l = (ev.code == kKeyLeftMeta);
            if (ev.value == 1) {
                if (is_super_l) last_tap_us_.reset();
                if (is_super_l && held_.empty()) {
                    start_ = StartState{key, ev.when_us};
                } else {
                    start_.reset();
                }
                held_.insert(key);
            } else if (ev.value == 0) {
                held_.erase(key);
                if (start_ && start_->key == key) {
                    if (is_super_l && (ev.when_us - start_->when_us) <= kTapMaxUs) {
                        last_tap_us_ = ev.when_us;
                    }
                    start_.reset();
                }
            }
        }
    }
}

void SuperTap::handle_ipc_data() {
    // Drain kernel evdev events first so release timestamps are up to date before processing Sway binding events.
    drain_evdev(-1);

    char buf[8192];
    while (true) {
        ssize_t n = recv(ipc_fd_, buf, sizeof(buf), 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            stop();
            return;
        }
        if (n == 0) {
            stop();
            return;
        }
        ipc_buf_.append(buf, static_cast<size_t>(n));
    }

    while (ipc_buf_.size() >= 14) {
        if (std::memcmp(ipc_buf_.data(), "i3-ipc", 6) != 0) {
            stop();
            return;
        }
        uint32_t length = 0;
        std::memcpy(&length, ipc_buf_.data() + 6, 4);
        size_t total = 14 + static_cast<size_t>(length);
        if (ipc_buf_.size() < total) break;

        std::string_view payload(ipc_buf_.data() + 14, length);
        auto parsed = json::parse(payload);
        ipc_buf_.erase(0, total);
        if (!parsed || !parsed->is_object()) continue;

        if (const auto* ok = parsed->find("success"); ok && ok->is_bool() && !ok->as_bool()) {
            stop();
            return;
        }
        if (const auto* ch = parsed->find("change"); ch && ch->is_string() && ch->as_string() == "added") {
            if (parsed->find("input") != nullptr) scan_devices();
        }
        if (const auto* binding = parsed->find("binding"); binding && binding->is_object()) {
            if (const auto* cmd = binding->find("command"); cmd && cmd->is_string() && is_tap_command(cmd->as_string())) {
                if (last_tap_us_) {
                    int64_t tap_us = *last_tap_us_;
                    last_tap_us_.reset();
                    if (monotonic_us() - tap_us <= kTapMaxUs && on_tap_) {
                        on_tap_();
                    }
                }
            }
        }
    }
}

gboolean SuperTap::on_ipc_ready(gint /*fd*/, GIOCondition cond, gpointer user_data) {
    auto* self = static_cast<SuperTap*>(user_data);
    if (cond & (G_IO_ERR | G_IO_HUP | G_IO_NVAL)) {
        self->stop();
        return G_SOURCE_REMOVE;
    }
    self->handle_ipc_data();
    return self->ipc_fd_ >= 0 ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

gboolean SuperTap::on_evdev_ready(gint fd, GIOCondition cond, gpointer user_data) {
    auto* self = static_cast<SuperTap*>(user_data);
    if (cond & (G_IO_ERR | G_IO_HUP | G_IO_NVAL)) {
        self->close_device(fd);
        return G_SOURCE_REMOVE;
    }
    self->drain_evdev(fd);
    return self->devices_.contains(fd) ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

}  // namespace lyst
