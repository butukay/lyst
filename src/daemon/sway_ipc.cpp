#include "sway_ipc.hpp"
#include "common/json.hpp"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace lyst {

namespace {

bool read_exact(int fd, void* dst, size_t n) {
    uint8_t* p = static_cast<uint8_t*>(dst);
    size_t got = 0;
    while (got < n) {
        ssize_t r = recv(fd, p + got, n - got, 0);
        if (r <= 0) return false;
        got += static_cast<size_t>(r);
    }
    return true;
}

}  // namespace

std::optional<MonitorRect> query_sway_output_origin(std::string_view requested_name) {
    const char* sock_env = std::getenv("SWAYSOCK");
    if (!sock_env || sock_env[0] == '\0') return std::nullopt;

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return std::nullopt;

    struct timeval tv {};
    tv.tv_sec = 0;
    tv.tv_usec = 200000;  // 200 ms timeout
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    struct sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    size_t len = std::strlen(sock_env);
    if (len >= sizeof(addr.sun_path)) {
        close(fd);
        return std::nullopt;
    }
    std::memcpy(addr.sun_path, sock_env, len + 1);

    if (connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        close(fd);
        return std::nullopt;
    }

    // Sway/i3 IPC header: "i3-ipc" (6 bytes) + payload_len (uint32) + msg_type (uint32 = 3 GET_OUTPUTS)
    uint8_t header[14];
    std::memcpy(header, "i3-ipc", 6);
    uint32_t zero = 0;
    uint32_t msg_type = 3;  // IPC_GET_OUTPUTS
    std::memcpy(header + 6, &zero, 4);
    std::memcpy(header + 10, &msg_type, 4);

    if (send(fd, header, sizeof(header), MSG_NOSIGNAL) != static_cast<ssize_t>(sizeof(header))) {
        close(fd);
        return std::nullopt;
    }

    uint8_t resp_hdr[14];
    if (!read_exact(fd, resp_hdr, sizeof(resp_hdr)) || std::memcmp(resp_hdr, "i3-ipc", 6) != 0) {
        close(fd);
        return std::nullopt;
    }

    uint32_t resp_len = 0;
    std::memcpy(&resp_len, resp_hdr + 6, 4);
    if (resp_len == 0 || resp_len > 1024 * 1024) {
        close(fd);
        return std::nullopt;
    }

    std::string body(resp_len, '\0');
    if (!read_exact(fd, body.data(), resp_len)) {
        close(fd);
        return std::nullopt;
    }
    close(fd);

    auto parsed = json::parse(body);
    if (!parsed || !parsed->is_array()) return std::nullopt;

    for (const auto& item : parsed->as_array()) {
        if (!item.is_object()) continue;
        bool match = false;
        if (!requested_name.empty()) {
            const auto* name = item.find("name");
            match = name && name->is_string() && name->as_string() == requested_name;
        } else {
            const auto* focused = item.find("focused");
            match = focused && focused->is_bool() && focused->as_bool();
        }
        if (match) {
            const auto* rect = item.find("rect");
            if (rect && rect->is_object()) {
                const auto* x = rect->find("x");
                const auto* y = rect->find("y");
                if (x && x->is_number() && y && y->is_number()) {
                    return MonitorRect{static_cast<int>(x->as_number()), static_cast<int>(y->as_number())};
                }
            }
        }
    }
    return std::nullopt;
}

}  // namespace lyst
