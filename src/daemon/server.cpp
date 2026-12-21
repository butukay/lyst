#include "server.hpp"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <glib-unix.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace lyst {

namespace {

struct ClientConn {
    int fd = -1;
    guint io_source = 0;
    guint timeout_source = 0;
    std::string buffer;
    ControlServer::Handler* handler = nullptr;
};

void send_all(int fd, std::string_view data) {
    size_t sent = 0;
    while (sent < data.size()) {
        ssize_t n = send(fd, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        sent += static_cast<size_t>(n);
    }
}

void destroy_client(ClientConn* c) {
    if (c->io_source) g_source_remove(c->io_source);
    if (c->timeout_source) g_source_remove(c->timeout_source);
    if (c->fd >= 0) close(c->fd);
    delete c;
}

bool is_known_command(std::string_view cmd) {
    return cmd == "toggle" || cmd == "apps" || cmd == "quit" || cmd == "hide" || cmd == "reload" ||
           cmd == "settings" || cmd == "status";
}

gboolean on_client_timeout(gpointer user_data) {
    auto* c = static_cast<ClientConn*>(user_data);
    c->timeout_source = 0;
    destroy_client(c);
    return G_SOURCE_REMOVE;
}

gboolean on_client_read(gint fd, GIOCondition cond, gpointer user_data) {
    auto* c = static_cast<ClientConn*>(user_data);
    if (cond & (G_IO_ERR | G_IO_NVAL)) {
        c->io_source = 0;
        destroy_client(c);
        return G_SOURCE_REMOVE;
    }

    char buf[4096];
    bool eof = false;
    while (c->buffer.size() < 4096) {
        ssize_t n = recv(fd, buf, std::min(sizeof(buf), 4096 - c->buffer.size()), 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            eof = true;
            break;
        }
        if (n == 0) {
            eof = true;
            break;
        }
        c->buffer.append(buf, static_cast<size_t>(n));
        if (c->buffer.find('\n') != std::string::npos) break;
    }

    bool ready = (c->buffer.find('\n') != std::string::npos) || c->buffer.size() >= 4096 || eof;
    if (!ready) return G_SOURCE_CONTINUE;

    c->io_source = 0;
    if (!c->buffer.empty()) {
        auto parsed = json::parse(c->buffer);
        if (!parsed) {
            // Malformed JSON: ignore gracefully without crashing IPC loop
        } else if (!parsed->is_object()) {
            send_all(fd, "{\"error\":\"expected object\"}\n");
        } else {
            const auto* cmd_val = parsed->find("command");
            if (!cmd_val || !cmd_val->is_string() || !is_known_command(cmd_val->as_string())) {
                send_all(fd, "{\"error\":\"unknown command\"}\n");
            } else {
                try {
                    json::Value resp = (*c->handler)(cmd_val->as_string());
                    std::string out = json::stringify(resp) + "\n";
                    send_all(fd, out);
                } catch (const std::exception& e) {
                    json::Object err;
                    err.emplace_back("error", e.what());
                    std::string out = json::stringify(json::Value(std::move(err))) + "\n";
                    send_all(fd, out);
                }
            }
        }
    }
    destroy_client(c);
    return G_SOURCE_REMOVE;
}

}  // namespace

ControlServer::ControlServer(std::filesystem::path socket_path, Handler handler)
    : socket_path_(std::move(socket_path)), handler_(std::move(handler)) {}

ControlServer::~ControlServer() {
    stop();
}

bool ControlServer::start(std::string* error) {
    unlink(socket_path_.c_str());

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        if (error) *error = std::strerror(errno);
        return false;
    }

    struct sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    std::string p = socket_path_.string();
    if (p.size() >= sizeof(addr.sun_path)) {
        close(fd);
        if (error) *error = "socket path too long";
        return false;
    }
    std::memcpy(addr.sun_path, p.c_str(), p.size() + 1);

    if (bind(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        if (error) *error = std::strerror(errno);
        close(fd);
        return false;
    }
    chmod(socket_path_.c_str(), 0600);

    if (listen(fd, 16) != 0) {
        if (error) *error = std::strerror(errno);
        close(fd);
        unlink(socket_path_.c_str());
        return false;
    }

    server_fd_ = fd;
    source_id_ = g_unix_fd_add(server_fd_, G_IO_IN, &ControlServer::on_accept, this);
    return true;
}

void ControlServer::stop() {
    if (source_id_) {
        g_source_remove(source_id_);
        source_id_ = 0;
    }
    if (server_fd_ >= 0) {
        close(server_fd_);
        server_fd_ = -1;
        unlink(socket_path_.c_str());
    }
}

gboolean ControlServer::on_accept(gint fd, GIOCondition /*cond*/, gpointer user_data) {
    auto* self = static_cast<ControlServer*>(user_data);
    while (true) {
        int client_fd = accept4(fd, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (client_fd < 0) {
            if (errno == EINTR) continue;
            break;
        }
        auto* c = new ClientConn();
        c->fd = client_fd;
        c->handler = &self->handler_;
        c->timeout_source = g_timeout_add_seconds(2, on_client_timeout, c);
        c->io_source = g_unix_fd_add(client_fd, static_cast<GIOCondition>(G_IO_IN | G_IO_HUP | G_IO_ERR),
                                     on_client_read, c);
    }
    return G_SOURCE_CONTINUE;
}

}  // namespace lyst
