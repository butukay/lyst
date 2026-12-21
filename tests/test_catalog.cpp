#include "common/config.hpp"
#include "daemon/catalog.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <unistd.h>

namespace fs = std::filesystem;

#define ASSERT(cond)                                                                         \
    do {                                                                                     \
        if (!(cond)) {                                                                       \
            std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << ": " #cond << "\n";       \
            std::exit(1);                                                                    \
        }                                                                                    \
    } while (0)

struct TempDir {
    fs::path path;
    TempDir() {
        std::string tmpl = "/tmp/lyst-test-catalog-XXXXXX";
        char* p = mkdtemp(tmpl.data());
        ASSERT(p != nullptr);
        path = p;
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

static lyst::AppEntry make_entry(std::string id, std::string name, std::string exec = "") {
    lyst::AppEntry e;
    e.id = std::move(id);
    e.name = std::move(name);
    e.original_name = e.name;
    e.executable = std::move(exec);
    lyst::prepare_search_fields(e);
    return e;
}

int main() {
    using namespace lyst;

    TempDir dir;
    auto cfg_path = dir.path / "config.toml";
    auto state_path = dir.path / "apps.json";

    auto chrome = make_entry("google-chrome.desktop", "Google Chrome", "google-chrome");
    auto kitty = make_entry("kitty.desktop", "kitty", "kitty");
    auto files = make_entry("thunar.desktop", "Thunar File Manager", "thunar");

    // 1. Hidden apps removed from browse & search
    {
        Config cfg(cfg_path);
        cfg.hide("kitty.desktop");
        Catalog cat(cfg, state_path, false);
        cat.set_entries_for_test({chrome, kitty, files});
        auto browse = cat.search("", 10);
        for (const auto& e : browse) ASSERT(e.id != "kitty.desktop");
        ASSERT(cat.search("kitty").empty());
        ASSERT(cat.all(true).size() == 3);
        cat.set_hidden({});
        ASSERT(cat.search("kitty")[0].id == "kitty.desktop");
    }

    // 2. Favorites order follows config
    {
        std::ofstream f(cfg_path);
        f << "[apps]\nfavorites = [\"thunar.desktop\", \"kitty.desktop\"]\n";
        f.close();
        Config cfg(cfg_path);
        Catalog cat(cfg, state_path, false);
        cat.set_entries_for_test({chrome, kitty, files});
        auto res = cat.search("", 10);
        ASSERT(res[0].id == "thunar.desktop");
        ASSERT(res[1].id == "kitty.desktop");
    }

    // 3. Russian aliases & wrong keyboard layout (QWERTY <-> ЙЦУКЕН)
    {
        Config cfg(dir.path / "default.toml");
        Catalog cat(cfg, state_path, false);
        cat.set_entries_for_test({chrome, kitty, files});
        for (std::string_view q : {"браузер", "хром", "chr", "сркщьу"}) {
            auto r = cat.search(q);
            ASSERT(!r.empty() && r[0].id == "google-chrome.desktop");
        }
        ASSERT(cat.search("файлы")[0].id == "thunar.desktop");
        ASSERT(cat.search("терминал")[0].id == "kitty.desktop");
    }

    // 4. Exact name beats subsequence
    {
        auto exact = make_entry("code.desktop", "Code");
        auto fuzzy = make_entry("other.desktop", "Cool Dev");
        auto s1 = match_score(exact, "code");
        auto s2 = match_score(fuzzy, "code");
        ASSERT(s1 && s2 && *s1 > *s2);
    }

    // 5. Primary app beats helper for semantic alias
    {
        Config cfg(dir.path / "default.toml");
        Catalog cat(cfg, state_path, false);
        auto helper = make_entry("thunar-bulk-rename.desktop", "Bulk Rename", "thunar");
        cat.set_entries_for_test({helper, files});
        ASSERT(cat.search("файлы")[0].id == "thunar.desktop");
    }

    // 6. Launch records usage, persists history, recent comes first
    {
        Config cfg(dir.path / "default.toml");
        Catalog cat(cfg, state_path, false);
        auto launch_files = files;
        launch_files.command = "thunar";
        cat.set_entries_for_test({chrome, kitty, launch_files});

        std::vector<std::string> spawned_argv;
        std::string spawned_cwd;
        cat.set_spawn_hook([&](const std::vector<std::string>& argv, const std::string& cwd) {
            spawned_argv = argv;
            spawned_cwd = cwd;
        });

        cat.launch(cat.search("thunar")[0]);
        ASSERT((spawned_argv == std::vector<std::string>{"thunar"}));
        ASSERT(cat.search("")[0].id == "thunar.desktop");

        // Reloaded catalog reads persisted apps.json
        Catalog cat2(cfg, state_path, false);
        cat2.set_entries_for_test({chrome, kitty, files});
        ASSERT(cat2.search("")[0].id == "thunar.desktop");
    }

    // 7. Exec field code expansion without shell
    {
        auto expanded = expand_desktop_exec("nvim --servername='hello world' %F %% %c %k %i",
                                            "Neovim", "/usr/share/applications/nvim.desktop", "nvim");
        std::vector<std::string> expected{
            "nvim", "--servername=hello world", "%", "Neovim",
            "/usr/share/applications/nvim.desktop", "--icon", "nvim",
        };
        ASSERT(expanded == expected);
    }

    // 8. Invalid history JSON does not prevent startup
    {
        auto broken_state = dir.path / "broken.json";
        std::ofstream f(broken_state);
        f << "{broken";
        f.close();
        Config cfg(dir.path / "default.toml");
        Catalog cat(cfg, broken_state, false);
        cat.set_entries_for_test({chrome, kitty, files});
        ASSERT(cat.all().size() == 3);
    }

    // 9. Custom name, aliases, pin precedence, custom terminal launch args
    {
        auto custom_cfg_path = dir.path / "custom.toml";
        std::ofstream f(custom_cfg_path);
        f << "[apps]\nterminal = \"kitty --class custom-terminal\"\n";
        f.close();
        Config cfg(custom_cfg_path);
        Catalog cat(cfg, dir.path / "custom_apps.json", false);

        auto c = chrome;
        c.name = "Работа";
        c.original_name = "Google Chrome";
        c.aliases = {"веб", "kitty"};
        c.subtitle = "Профиль офиса";
        c.pinned = true;
        prepare_search_fields(c);

        auto k = kitty;
        k.command = "tool --title 'hello world' '$HOME'";
        k.cwd = "~/Documents";
        k.terminal = true;
        prepare_search_fields(k);

        cat.set_entries_for_test({c, k, files});

        ASSERT(cat.search("Работа")[0].id == "google-chrome.desktop");
        ASSERT(cat.search("Google Chrome")[0].id == "google-chrome.desktop");
        ASSERT(cat.search("веб")[0].id == "google-chrome.desktop");
        ASSERT(cat.search("kitty")[0].id == "google-chrome.desktop");  // alias weight 1.4 > name 1.2

        // Pinned precedes recent, but search relevance beats pin
        ASSERT(cat.search("")[0].id == "google-chrome.desktop");
        ASSERT(cat.search("thunar")[0].id == "thunar.desktop");

        // Custom launch with terminal wrapper
        std::vector<std::string> argv_out;
        std::string cwd_out;
        cat.set_spawn_hook([&](const std::vector<std::string>& argv, const std::string& cwd) {
            argv_out = argv;
            cwd_out = cwd;
        });
        cat.launch(k);
        std::vector<std::string> expected_argv{
            "kitty", "--class", "custom-terminal", "-e", "tool", "--title", "hello world", "$HOME"};
        ASSERT(argv_out == expected_argv);
        ASSERT(cwd_out.ends_with("/Documents"));
    }

    // 10. Explicit pin order in config.toml controls pinned app order
    {
        auto pin_cfg_path = dir.path / "pins.toml";
        std::ofstream f(pin_cfg_path);
        f << "[apps]\npinned = [\"thunar.desktop\", \"kitty.desktop\", \"google-chrome.desktop\"]\n";
        f.close();
        Config cfg(pin_cfg_path);
        Catalog cat(cfg, dir.path / "pins_apps.json", false);
        auto c = chrome; c.pinned = true;
        auto k = kitty; k.pinned = true;
        auto t = files; t.pinned = true;
        cat.set_entries_for_test({c, k, t});
        auto r = cat.search("", 10);
        ASSERT(r[0].id == "thunar.desktop" && r[1].id == "kitty.desktop" && r[2].id == "google-chrome.desktop");
    }

    std::cout << "test_catalog: ALL PASSED\n";
    return 0;
}
