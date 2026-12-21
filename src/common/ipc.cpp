#include "ipc.hpp"
#include "shlex.hpp"

#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <stdexcept>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace lyst::ipc {

std::filesystem::path runtime_dir() {
    const char* xdg = std::getenv("XDG_RUNTIME_DIR");
    std::filesystem::path base;
    if (xdg && xdg[0] != '\0') {
        base = xdg;
    } else {
        base = "/tmp/lyst-" + std::to_string(getuid());
    }
    std::filesystem::path dir = base / "lyst";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    struct stat st {};
    if (lstat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid()) {
        throw std::runtime_error("Insecure runtime directory: " + dir.string());
    }
    chmod(dir.c_str(), 0700);
    return dir;
}

std::filesystem::path socket_path() {
    return runtime_dir() / "control.sock";
}

std::filesystem::path state_dir() {
    const char* xdg = std::getenv("XDG_STATE_HOME");
    std::filesystem::path base;
    if (xdg && xdg[0] != '\0') {
        base = xdg;
    } else {
        base = std::filesystem::path(shlex::expand_user("~")) / ".local" / "state";
    }
    return base / "lyst";
}

std::optional<json::Value> request(std::string_view command, int timeout_ms, std::string* error) {
    std::filesystem::path path;
    try {
        path = socket_path();
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return std::nullopt;
    }

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        if (error) *error = std::strerror(errno);
        return std::nullopt;
    }

    struct timeval tv {};
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    struct sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    std::string path_str = path.string();
    if (path_str.size() >= sizeof(addr.sun_path)) {
        close(fd);
        if (error) *error = "socket path too long";
        return std::nullopt;
    }
    std::memcpy(addr.sun_path, path_str.c_str(), path_str.size() + 1);

    if (connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        if (error) *error = std::strerror(errno);
        close(fd);
        return std::nullopt;
    }

    json::Object req;
    req.emplace_back("command", std::string(command));
    std::string payload = json::stringify(json::Value(std::move(req))) + "\n";

    size_t sent = 0;
    while (sent < payload.size()) {
        ssize_t n = send(fd, payload.data() + sent, payload.size() - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            if (error) *error = std::strerror(errno);
            close(fd);
            return std::nullopt;
        }
        sent += static_cast<size_t>(n);
    }

    std::string response;
    char buf[4096];
    while (response.size() < 65536) {
        ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            if (error) *error = std::strerror(errno);
            close(fd);
            return std::nullopt;
        }
        if (n == 0) break;
        response.append(buf, static_cast<size_t>(n));
        if (response.find('\n') != std::string::npos) break;
    }
    close(fd);

    if (response.empty()) {
        if (error) *error = "empty response";
        return std::nullopt;
    }
    return json::parse(response, error);
}

namespace {
std::filesystem::path self_exe_dir() {
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        return std::filesystem::path(buf).parent_path();
    }
    return {};
}
}  // namespace

std::filesystem::path resolve_daemon_binary() {
    if (const char* env = std::getenv("LYST_DAEMON"); env && env[0] != '\0') {
        return env;
    }
    auto dir = self_exe_dir();
    if (!dir.empty()) {
        if (auto p = dir / "lystd"; std::filesystem::exists(p)) return p;
        if (auto p = dir.parent_path() / "libexec" / "lystd"; std::filesystem::exists(p)) return p;
        if (auto p = dir.parent_path() / "bin" / "lystd"; std::filesystem::exists(p)) return p;
    }
    return "lystd";
}

std::filesystem::path resolve_assets_dir() {
    if (const char* env = std::getenv("LYST_ASSETS_DIR"); env && env[0] != '\0') {
        if (std::filesystem::is_directory(env)) return env;
    }
    auto dir = self_exe_dir();
    std::vector<std::filesystem::path> candidates;
    if (!dir.empty()) {
        candidates.push_back(dir / "assets" / "icons");
        candidates.push_back(dir.parent_path() / "assets" / "icons");
        candidates.push_back(dir.parent_path() / "share" / "lyst" / "icons");
        candidates.push_back(dir.parent_path().parent_path() / "assets" / "icons");
    }
    const char* xdg_data = std::getenv("XDG_DATA_HOME");
    std::filesystem::path data_home =
        (xdg_data && xdg_data[0] != '\0') ? std::filesystem::path(xdg_data)
                                          : std::filesystem::path(shlex::expand_user("~")) / ".local" / "share";
    candidates.push_back(data_home / "lyst" / "assets" / "icons");
    candidates.push_back(data_home / "lyst" / "source" / "assets" / "icons");
    candidates.push_back("/usr/local/share/lyst/icons");
    candidates.push_back("/usr/share/lyst/icons");

    for (const auto& c : candidates) {
        std::error_code ec;
        if (std::filesystem::is_directory(c, ec)) return c;
    }
    return {};
}

std::filesystem::path resolve_user_icons_dir() {
    if (const char* env = std::getenv("LYST_USER_ICONS_DIR"); env && env[0] != '\0') {
        return env;
    }
    const char* xdg_cfg = std::getenv("XDG_CONFIG_HOME");
    std::filesystem::path cfg_home =
        (xdg_cfg && xdg_cfg[0] != '\0') ? std::filesystem::path(xdg_cfg)
                                        : std::filesystem::path(shlex::expand_user("~")) / ".config";
    return cfg_home / "lyst" / "icons";
}

void ensure_running() {
    auto state = state_dir();
    std::error_code ec;
    std::filesystem::create_directories(state, ec);

    const char* xdg_cfg = std::getenv("XDG_CONFIG_HOME");
    std::filesystem::path cfg_home =
        (xdg_cfg && xdg_cfg[0] != '\0') ? std::filesystem::path(xdg_cfg)
                                        : std::filesystem::path(shlex::expand_user("~")) / ".config";
    auto unit = cfg_home / "systemd" / "user" / "lyst.service";

    if (std::filesystem::exists(unit, ec)) {
        pid_t pid = fork();
        if (pid == 0) {
            int devnull = open("/dev/null", O_RDWR);
            if (devnull >= 0) {
                dup2(devnull, STDIN_FILENO);
                dup2(devnull, STDOUT_FILENO);
                dup2(devnull, STDERR_FILENO);
                if (devnull > 2) close(devnull);
            }
            execlp("systemctl", "systemctl", "--user", "start", "lyst.service", nullptr);
            _exit(127);
        }
        if (pid > 0) {
            int status = 0;
            // Wait up to 3s for systemctl
            for (int i = 0; i < 60; ++i) {
                pid_t r = waitpid(pid, &status, WNOHANG);
                if (r == pid) {
                    if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
                        for (int j = 0; j < 20; ++j) {
                            if (request("status", 200)) return;
                            std::this_thread::sleep_for(std::chrono::milliseconds(50));
                        }
                    }
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            waitpid(pid, &status, WNOHANG);
        }
    }

    auto daemon_bin = resolve_daemon_binary();
    auto log_path = state / "lyst.log";
    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        int devnull = open("/dev/null", O_RDONLY);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            if (devnull > 2) close(devnull);
        }
        int logfd = open(log_path.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (logfd >= 0) {
            dup2(logfd, STDOUT_FILENO);
            dup2(logfd, STDERR_FILENO);
            if (logfd > 2) close(logfd);
        }
        std::string bin_str = daemon_bin.string();
        execlp(bin_str.c_str(), bin_str.c_str(), nullptr);
        _exit(127);
    }

    for (int i = 0; i < 60; ++i) {
        if (request("status", 200)) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    throw std::runtime_error("Failed to start Lyst daemon. Log: " + log_path.string());
}

DaemonLock::~DaemonLock() {
    release();
}

bool DaemonLock::acquire(const std::filesystem::path& dir, std::string* error) {
    release();
    auto lock_path = dir / "daemon.lock";
    int fd = open(lock_path.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) {
        if (error) *error = std::strerror(errno);
        return false;
    }
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        int err = errno;
        close(fd);
        if (err == EWOULDBLOCK || err == EAGAIN) return false;
        if (error) *error = std::strerror(err);
        return false;
    }
    if (ftruncate(fd, 0) == 0) {
        std::string pid_str = std::to_string(getpid());
        [[maybe_unused]] ssize_t ignored = write(fd, pid_str.data(), pid_str.size());
    }
    fd_ = fd;
    return true;
}

void DaemonLock::release() {
    if (fd_ >= 0) {
        close(fd_);
        fd_ = -1;
    }
}

}  // namespace lyst::ipc
