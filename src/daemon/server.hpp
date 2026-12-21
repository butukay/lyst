#pragma once

#include "common/json.hpp"

#include <glib.h>

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace lyst {

// Single-threaded, non-blocking AF_UNIX control socket server integrated into GMainContext.
// Consumes 0% idle CPU and spawns 0 background threads.
class ControlServer {
public:
    using Handler = std::function<json::Value(std::string_view command)>;

    ControlServer(std::filesystem::path socket_path, Handler handler);
    ~ControlServer();

    ControlServer(const ControlServer&) = delete;
    ControlServer& operator=(const ControlServer&) = delete;

    bool start(std::string* error = nullptr);
    void stop();

private:
    static gboolean on_accept(gint fd, GIOCondition cond, gpointer user_data);

    std::filesystem::path socket_path_;
    Handler handler_;
    int server_fd_ = -1;
    guint source_id_ = 0;
};

}  // namespace lyst
