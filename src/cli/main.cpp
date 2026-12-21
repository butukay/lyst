#include "common/config.hpp"
#include "common/ipc.hpp"
#include "common/json.hpp"

#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
#include <unistd.h>
#include <vector>

namespace {

void print_usage() {
    std::cout << "usage: lyst [-h] [--version] [command] [app_id]\n\n"
              << "Lyst — minimal Wayland application launcher\n\n"
              << "commands:\n"
              << "  toggle              open or close the launcher (default)\n"
              << "  apps                open the application search list\n"
              << "  close               hide the launcher window\n"
              << "  settings            open settings\n"
              << "  list                list desktop IDs and names\n"
              << "  hide <app_id>       hide an application from search\n"
              << "  unhide <app_id>     restore a hidden application\n"
              << "  config              print path to config.toml (creating if absent)\n"
              << "  reload              reload config.toml and desktop catalog\n"
              << "  status              print daemon status JSON\n"
              << "  doctor              print environment diagnostics JSON\n"
              << "  quit                stop the background daemon\n"
              << "  daemon              run the resident daemon in the foreground\n";
}

int cmd_doctor() {
    lyst::Config config;
    lyst::json::Object result;
    result.emplace_back("version", lyst::ipc::kVersion);
    result.emplace_back("config", config.path().string());
    const char* session = std::getenv("XDG_SESSION_TYPE");
    result.emplace_back("session", session ? lyst::json::Value(session) : lyst::json::Value(nullptr));
    const char* display = std::getenv("WAYLAND_DISPLAY");
    result.emplace_back("display", display ? std::string(display) : std::string());
    result.emplace_back("daemon_binary", lyst::ipc::resolve_daemon_binary().string());
    result.emplace_back("assets_dir", lyst::ipc::resolve_assets_dir().string());

    auto status = lyst::ipc::request("status");
    if (status) {
        result.emplace_back("launcher", std::move(*status));
    } else {
        result.emplace_back("launcher", "stopped");
    }

    lyst::json::Array errs;
    for (const auto& e : config.errors()) errs.emplace_back(e);
    result.emplace_back("config_errors", std::move(errs));

    std::cout << lyst::json::stringify(lyst::json::Value(std::move(result)), 2) << "\n";
    return 0;
}

int exec_daemon(const char* arg) {
    auto bin = lyst::ipc::resolve_daemon_binary();
    std::string bin_str = bin.string();
    if (arg) {
        execlp(bin_str.c_str(), bin_str.c_str(), arg, nullptr);
    } else {
        execlp(bin_str.c_str(), bin_str.c_str(), nullptr);
    }
    std::cerr << "lyst: failed to exec " << bin_str << "\n";
    return 1;
}

}  // namespace

int main(int argc, char** argv) {
    std::string command = "toggle";
    std::string app_id;

    int positional = 0;
    for (int i = 1; i < argc; ++i) {
        std::string_view arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            print_usage();
            return 0;
        }
        if (arg == "-V" || arg == "--version") {
            std::cout << lyst::ipc::kVersion << "\n";
            return 0;
        }
        if (!arg.empty() && arg[0] == '-') {
            std::cerr << "lyst: unknown option: " << arg << "\n";
            return 2;
        }
        if (positional == 0) {
            command = std::string(arg);
        } else if (positional == 1) {
            app_id = std::string(arg);
        } else {
            std::cerr << "lyst: unexpected argument: " << arg << "\n";
            return 2;
        }
        ++positional;
    }

    try {
        if (command == "daemon") return exec_daemon(nullptr);
        if (command == "list") return exec_daemon("--list");
        if (command == "doctor") return cmd_doctor();

        if (command == "hide" || command == "unhide") {
            if (app_id.empty()) {
                std::cerr << "lyst: desktop ID required (see: lyst list)\n";
                return 2;
            }
            lyst::Config config;
            if (command == "hide") config.hide(app_id);
            else config.unhide(app_id);
            (void)lyst::ipc::request("reload");
            return 0;
        }

        if (command == "config") {
            lyst::Config config;
            if (!std::filesystem::exists(config.path())) config.save();
            std::cout << config.path().string() << "\n";
            return 0;
        }

        if (command != "toggle" && command != "apps" && command != "quit" && command != "close" &&
            command != "status" && command != "reload" && command != "settings") {
            std::cerr << "lyst: unknown command '" << command << "'\n";
            print_usage();
            return 2;
        }

        std::string ipc_cmd = (command == "close") ? "hide" : command;
        auto result = lyst::ipc::request(ipc_cmd);
        if (!result) {
            if (ipc_cmd == "quit" || ipc_cmd == "hide") return 0;
            if (ipc_cmd == "status") {
                std::cout << "{\"running\": false}\n";
                return 1;
            }
            lyst::ipc::ensure_running();
            std::string err;
            result = lyst::ipc::request(ipc_cmd, 3000, &err);
            if (!result) {
                std::cerr << "lyst: " << err << "\n";
                return 1;
            }
        }

        bool has_error = result->is_object() && result->find("error") != nullptr;
        if (ipc_cmd == "status" || has_error) {
            std::cout << lyst::json::stringify(*result, 2) << "\n";
        }
        return has_error ? 1 : 0;
    } catch (const std::exception& e) {
        std::cerr << "lyst: " << e.what() << "\n";
        return 1;
    }
}
