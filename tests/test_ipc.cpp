#include "common/ipc.hpp"
#include "common/json.hpp"
#include "daemon/server.hpp"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <future>
#include <iostream>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;

#define ASSERT(cond)                                                                         \
    do {                                                                                     \
        if (!(cond)) {                                                                       \
            std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << ": " #cond << "\n";       \
            std::exit(1);                                                                    \
        }                                                                                    \
    } while (0)

static std::optional<lyst::json::Value> send_raw(const fs::path& sock_path, std::string_view payload) {
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    ASSERT(fd >= 0);
    struct timeval tv {2, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    struct sockaddr_un addr {};
    addr.sun_family = AF_UNIX;
    std::string p = sock_path.string();
    std::memcpy(addr.sun_path, p.c_str(), p.size() + 1);
    ASSERT(connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) == 0);
    [[maybe_unused]] ssize_t n = send(fd, payload.data(), payload.size(), MSG_NOSIGNAL);

    std::string resp;
    char buf[4096];
    while (true) {
        ssize_t r = recv(fd, buf, sizeof(buf), 0);
        if (r <= 0) break;
        resp.append(buf, static_cast<size_t>(r));
        if (resp.find('\n') != std::string::npos) break;
    }
    close(fd);
    if (resp.empty()) return std::nullopt;
    return lyst::json::parse(resp);
}

int main() {
    using namespace lyst;

    std::string tmpl = "/tmp/lyst-ipc-test-XXXXXX";
    char* tmp = mkdtemp(tmpl.data());
    ASSERT(tmp != nullptr);
    fs::path temp_dir(tmp);
    setenv("XDG_RUNTIME_DIR", tmp, 1);

    auto rt_dir = ipc::runtime_dir();
    auto sock = rt_dir / "control.sock";

    ipc::DaemonLock lock;
    ASSERT(lock.acquire(rt_dir));

    // Duplicate lock must fail without unlinking active socket
    {
        ipc::DaemonLock dup;
        ASSERT(!dup.acquire(rt_dir));
    }

    GMainContext* ctx = g_main_context_default();
    GMainLoop* loop = g_main_loop_new(ctx, FALSE);

    bool visible = false;
    std::vector<std::string> actions;

    ControlServer server(sock, [&](std::string_view cmd) -> json::Value {
        if (cmd != "status") {
            actions.emplace_back(cmd);
            if (cmd == "toggle") visible = !visible;
            else if (cmd == "apps" || cmd == "settings") visible = true;
            else if (cmd == "hide") visible = false;
            else if (cmd == "quit") g_main_loop_quit(loop);
        }
        json::Object obj;
        obj.emplace_back("running", true);
        obj.emplace_back("visible", visible);
        json::Array arr;
        for (const auto& a : actions) arr.emplace_back(a);
        obj.emplace_back("actions", std::move(arr));
        return json::Value(std::move(obj));
    });

    ASSERT(server.start());

    // Check private permissions (0700 dir, 0600 socket)
    struct stat st_dir {}, st_sock {};
    ASSERT(stat(rt_dir.c_str(), &st_dir) == 0 && (st_dir.st_mode & 0777) == 0700);
    ASSERT(stat(sock.c_str(), &st_sock) == 0 && (st_sock.st_mode & 0777) == 0600);

    std::thread loop_thread([&]() { g_main_loop_run(loop); });

    // 1. Toggle, apps, hide without stopping server
    {
        auto r = ipc::request("status");
        ASSERT(r && r->find("visible")->as_bool() == false);
        r = ipc::request("toggle");
        ASSERT(r && r->find("visible")->as_bool() == true);
        r = ipc::request("toggle");
        ASSERT(r && r->find("visible")->as_bool() == false);
        r = ipc::request("apps");
        ASSERT(r && r->find("visible")->as_bool() == true);
        r = ipc::request("hide");
        ASSERT(r && r->find("visible")->as_bool() == false);
    }

    // 2. Retired & unknown commands rejected
    {
        for (std::string_view bad : {"ai", "shell", "not-an-action"}) {
            auto r = ipc::request(bad);
            ASSERT(r && r->find("error") != nullptr);
        }
    }

    // 3. Malformed payloads do not kill IPC loop
    {
        for (std::string_view payload : {"[]\n", "null\n", "\"hello\"\n", "42\n", "not json\n"}) {
            (void)send_raw(sock, payload);
            auto st = ipc::request("status");
            ASSERT(st && st->find("running")->as_bool() == true);
        }
    }

    // 4. 20 concurrent toggles serialized cleanly without lost toggles
    {
        std::vector<std::future<std::optional<json::Value>>> futs;
        for (int i = 0; i < 20; ++i) {
            futs.push_back(std::async(std::launch::async, []() { return ipc::request("toggle", 3000); }));
        }
        for (auto& f : futs) {
            auto r = f.get();
            ASSERT(r && r->find("error") == nullptr);
        }
        auto st = ipc::request("status");
        ASSERT(st && st->find("visible")->as_bool() == false);
        ASSERT(st->find("actions")->as_array().size() == 24);  // 4 earlier + 20 concurrent
    }

    // 5. Quit stops loop, stop() unlinks socket, lock release allows re-acquire
    {
        auto r = ipc::request("quit");
        ASSERT(r && r->find("running")->as_bool() == true);
    }

    loop_thread.join();
    g_main_loop_unref(loop);
    server.stop();
    ASSERT(!fs::exists(sock));
    lock.release();

    ipc::DaemonLock lock2;
    ASSERT(lock2.acquire(rt_dir));
    lock2.release();

    fs::remove_all(temp_dir);
    std::cout << "test_ipc: ALL PASSED\n";
    return 0;
}
