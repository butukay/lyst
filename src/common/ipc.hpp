#pragma once

#include "json.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace lyst::ipc {

inline constexpr const char* kVersion = "0.1.0";

// Secure runtime directory: ${XDG_RUNTIME_DIR:-/tmp/lyst-<uid>}/lyst with mode 0700.
// Throws std::runtime_error if directory is a symlink or owned by another user.
std::filesystem::path runtime_dir();

std::filesystem::path socket_path();
std::filesystem::path state_dir();

// Send a JSON command over control.sock and parse the JSON response.
std::optional<json::Value> request(std::string_view command, int timeout_ms = 3000, std::string* error = nullptr);

// Locate the `lystd` daemon binary adjacent to the current executable or in PATH.
std::filesystem::path resolve_daemon_binary();

// Locate bundled assets/icons directory.
std::filesystem::path resolve_assets_dir();

// Locate user-editable icons directory (${XDG_CONFIG_HOME:-~/.config}/lyst/icons).
std::filesystem::path resolve_user_icons_dir();

// Ensure `lystd` is running (tries systemd user unit first, then detached spawn).
void ensure_running();

// Exclusive non-blocking flock guard for daemon.lock.
class DaemonLock {
public:
    DaemonLock() = default;
    ~DaemonLock();
    DaemonLock(const DaemonLock&) = delete;
    DaemonLock& operator=(const DaemonLock&) = delete;

    // Returns true if lock acquired, false if another daemon holds it.
    bool acquire(const std::filesystem::path& dir, std::string* error = nullptr);
    void release();

private:
    int fd_ = -1;
};

}  // namespace lyst::ipc
