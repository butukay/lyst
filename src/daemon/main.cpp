#include "catalog.hpp"
#include "common/config.hpp"
#include "common/ipc.hpp"
#include "server.hpp"
#include "super_tap.hpp"
#include "ui.hpp"

#include <glib-unix.h>
#include <gtk/gtk.h>

#ifdef __GLIBC__
#include <malloc.h>
#endif

#include <csignal>
#include <cstdlib>
#include <iostream>
#include <string_view>

namespace {

int run_list() {
    lyst::Config config;
    lyst::Catalog catalog(config);
    for (const auto& app : catalog.all(/*include_hidden=*/true)) {
        bool is_hidden = catalog.hidden().contains(app.id);
        std::cout << app.id << '\t' << app.name << (is_hidden ? " [hidden]" : "") << '\n';
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
#ifdef __GLIBC__
    // Limit glibc malloc arenas to minimize per-thread virtual/RSS fragmentation.
    mallopt(M_ARENA_MAX, 2);
#endif
    for (int i = 1; i < argc; ++i) {
        std::string_view arg = argv[i];
        if (arg == "--list") {
            return run_list();
        }
        if (arg == "-V" || arg == "--version") {
            std::cout << lyst::ipc::kVersion << "\n";
            return 0;
        }
    }

    std::filesystem::path rt_dir;
    try {
        rt_dir = lyst::ipc::runtime_dir();
    } catch (const std::exception& e) {
        std::cerr << "lystd: " << e.what() << "\n";
        return 1;
    }

    lyst::ipc::DaemonLock lock;
    std::string lock_err;
    if (!lock.acquire(rt_dir, &lock_err)) {
        if (!lock_err.empty()) {
            std::cerr << "lystd: " << lock_err << "\n";
            return 1;
        }
        return 0;  // Another instance is already running
    }

    const char* wl = std::getenv("WAYLAND_DISPLAY");
    const char* x11 = std::getenv("DISPLAY");
    if ((!wl || !wl[0]) && (!x11 || !x11[0])) {
        std::cerr << "lystd: no Wayland or X11 display session\n";
        return 1;
    }

    if (!gtk_init_check(&argc, &argv)) {
        std::cerr << "lystd: failed to initialize GTK\n";
        return 1;
    }

    lyst::Launcher launcher;

    lyst::SuperTap super_tap([&]() { launcher.dispatch("toggle"); });
    super_tap.start();

    lyst::ControlServer server(rt_dir / "control.sock", [&](std::string_view command) {
        if (command != "status") launcher.dispatch(command);
        return launcher.status();
    });

    std::string srv_err;
    if (!server.start(&srv_err)) {
        std::cerr << "lystd: failed to open control socket: " << srv_err << "\n";
        return 1;
    }

    auto on_signal = +[](gpointer data) -> gboolean {
        static_cast<lyst::Launcher*>(data)->dispatch("quit");
        return G_SOURCE_REMOVE;
    };
    guint sigterm = g_unix_signal_add(SIGTERM, on_signal, &launcher);
    guint sigint = g_unix_signal_add(SIGINT, on_signal, &launcher);

    gtk_main();

    g_source_remove(sigterm);
    g_source_remove(sigint);
    super_tap.stop();
    server.stop();
    lock.release();
    return 0;
}
