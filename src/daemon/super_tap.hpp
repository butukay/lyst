#pragma once

#include <glib.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace lyst {

// Zero-thread, zero-extra-process Sway bare-Super tap detector integrated into GMainContext.
// Uses kernel-side EVIOCSMASK filtering + $SWAYSOCK binding subscription so lystd wakes
// ONLY on Super/mouse-button/scroll events (0.00% idle CPU, ~0 KB RAM overhead).
class SuperTap {
public:
    using Callback = std::function<void()>;

    explicit SuperTap(Callback on_tap);
    ~SuperTap();

    SuperTap(const SuperTap&) = delete;
    SuperTap& operator=(const SuperTap&) = delete;

    // Starts watching $SWAYSOCK + /dev/input/event* if $SWAYSOCK is set.
    // Returns false quietly on non-Sway sessions or if connection fails.
    bool start();
    void stop();
    bool active() const { return ipc_fd_ >= 0; }

private:
    struct HeldKey {
        int fd;
        uint16_t code;
        bool operator==(const HeldKey&) const = default;
    };
    struct HeldKeyHash {
        size_t operator()(const HeldKey& k) const noexcept {
            return (static_cast<size_t>(k.fd) << 16) ^ k.code;
        }
    };
    struct StartState {
        HeldKey key;
        int64_t when_us;
    };
    struct EvdevDev {
        int fd = -1;
        guint source_id = 0;
        std::string path;
    };

    void scan_devices();
    void close_device(int fd);
    void drain_evdev(int only_fd);  // only_fd < 0 drains all devices
    void handle_ipc_data();

    static gboolean on_ipc_ready(gint fd, GIOCondition cond, gpointer user_data);
    static gboolean on_evdev_ready(gint fd, GIOCondition cond, gpointer user_data);

    Callback on_tap_;
    int ipc_fd_ = -1;
    guint ipc_source_ = 0;
    std::string ipc_buf_;

    std::unordered_map<int, EvdevDev> devices_;
    std::unordered_set<HeldKey, HeldKeyHash> held_;
    std::optional<StartState> start_;
    std::optional<int64_t> last_tap_us_;
};

}  // namespace lyst
