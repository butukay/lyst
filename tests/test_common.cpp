#include "common/calc.hpp"
#include "common/config.hpp"
#include "common/json.hpp"
#include "common/shlex.hpp"
#include "common/toml.hpp"
#include "common/utf8.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <sys/stat.h>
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
        std::string tmpl = "/tmp/lyst-test-common-XXXXXX";
        char* p = mkdtemp(tmpl.data());
        ASSERT(p != nullptr);
        path = p;
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

static std::string read_file(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

static void write_file(const fs::path& p, std::string_view text) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f.write(text.data(), static_cast<std::streamsize>(text.size()));
}

int main() {
    using namespace lyst;

    // 1. JSON tests
    {
        auto v = json::parse(R"({"command":"toggle","n":42,"f":1.5,"ok":true,"arr":[null,"привет"]})");
        ASSERT(v && v->is_object());
        ASSERT(v->find("command")->as_string() == "toggle");
        ASSERT(v->find("n")->as_int() == 42);
        ASSERT(v->find("ok")->as_bool() == true);
        ASSERT(v->find("arr")->as_array()[1].as_string() == "привет");
        auto rt = json::parse(json::stringify(*v));
        ASSERT(rt && *rt == *v);
        ASSERT(!json::parse("{broken"));
    }

    // 2. shlex tests
    {
        auto s = shlex::split(R"(tool --title 'hello world' "$HOME")");
        ASSERT(s && s->size() == 4);
        ASSERT((*s)[0] == "tool" && (*s)[1] == "--title" && (*s)[2] == "hello world" && (*s)[3] == "$HOME");
        ASSERT(!shlex::split("kitty \"unterminated"));
    }

    // 3. UTF-8 & layout translation
    {
        ASSERT(utf8::normalize_search("Ёлка") == "елка");
        auto ru = utf8::normalize_search_cps("сркщьу");
        auto en = utf8::encode(utf8::translate_ru_to_en(ru));
        ASSERT(en == "chrome");
        ASSERT(utf8::initials("New App") == "NA");
        ASSERT(utf8::initials("Chrome") == "CH");
    }

    // 4. Config: missing file uses independent defaults
    {
        TempDir dir;
        auto cfg_path = dir.path / "lyst/config.toml";
        Config cfg(cfg_path);
        ASSERT(cfg.errors().empty());
        ASSERT(cfg.window().width == 640);
        ASSERT(cfg.theme().accent == "#c4b5fd");
        ASSERT(cfg.hidden_apps().empty());
    }

    // 5. Config: theme inherits unset colors
    {
        TempDir dir;
        auto cfg_path = dir.path / "lyst/config.toml";
        write_file(cfg_path, "[theme]\naccent = \"#a9c8e6\"\n");
        Config cfg(cfg_path);
        ASSERT(cfg.errors().empty());
        ASSERT(cfg.theme().accent == "#a9c8e6");
        ASSERT(cfg.theme().background == "#14121b");
    }

    // 6. Config: retired sections dropped & terminal migrates
    {
        TempDir dir;
        auto cfg_path = dir.path / "lyst/config.toml";
        write_file(cfg_path, R"(
[modes]
apps = false
[shell]
terminal = "foot --app-id=work"
timeout = 0
[ai]
api_key = "retired-value"
[apps]
hidden = ["kitty.desktop"]
[apps.overrides."nvim.desktop"]
name = "Редактор"
)");
        Config cfg(cfg_path);
        ASSERT(cfg.errors().empty());
        ASSERT(cfg.terminal() == "foot --app-id=work");
        ASSERT(cfg.raw().size() == 3);
        cfg.save();
        ASSERT(read_file(cfg_path).find("retired-value") == std::string::npos);
        Config reloaded(cfg_path);
        ASSERT(reloaded.app_settings("nvim.desktop").name == "Редактор");
        ASSERT(reloaded.app_settings("kitty.desktop").hidden == true);
    }

    // 7. Config: app terminal precedes older shell.terminal
    {
        TempDir dir;
        auto cfg_path = dir.path / "lyst/config.toml";
        write_file(cfg_path, "[apps]\nterminal = \"foot\"\n[shell]\nterminal = \"kitty\"\n");
        Config cfg(cfg_path);
        ASSERT(cfg.terminal() == "foot");
    }

    // 8. Config: scalar sections repaired and reported
    {
        TempDir dir;
        auto cfg_path = dir.path / "lyst/config.toml";
        write_file(cfg_path, "window = \"oops\"\nai = false\napps = [1]\ntheme = 42\nshell = nan\n");
        Config cfg(cfg_path);
        ASSERT(cfg.errors().size() == 3);
        ASSERT(cfg.window().width == 640);
    }

    // 9. Config: wrong types do not crash or reach runtime
    {
        TempDir dir;
        auto cfg_path = dir.path / "lyst/config.toml";
        write_file(cfg_path, R"(
[window]
width = true
rows = "7"
radius = []
position = {}
font = 3
monitor = false
close_on_focus_loss = "false"
[theme]
accent = "red"
text = []
[apps]
hidden = ["kitty.desktop", 3]
favorites = "kitty.desktop"
terminal = false
)");
        Config cfg(cfg_path);
        ASSERT(cfg.errors().size() == 12);
        ASSERT(cfg.window().width == 640);
        ASSERT(cfg.theme().accent == "#c4b5fd");
        ASSERT(cfg.terminal() == "kitty");
    }

    // 10. Config: nonfinite, out of range, fractional integer values
    {
        for (double bad : {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(),
                           -std::numeric_limits<double>::infinity(), 1e300}) {
            auto tbl = default_config_table();
            for (auto& [k, v] : tbl) {
                if (k == "window") v.set("width", bad);
            }
            auto errs = validate_config_table(tbl);
            ASSERT(!errs.empty());
        }
        TempDir dir;
        auto cfg_path = dir.path / "lyst/config.toml";
        write_file(cfg_path, "[window]\nrows = 4.5\nwidth = 700.0\n");
        Config cfg(cfg_path);
        ASSERT(cfg.window().rows == 6);
        ASSERT(cfg.window().width == 700);
    }

    // 11. Config: invalid font CSS and terminal quoting
    {
        auto tbl = default_config_table();
        for (auto& [k, v] : tbl) {
            if (k == "window") v.set("font", std::string("Sans\"; color:red; /*"));
            if (k == "apps") v.set("terminal", std::string("kitty \""));
        }
        auto errs = validate_config_table(tbl);
        ASSERT(errs.size() == 2);
    }

    // 12. Config: round-trip preserves unknown TOML data, dates/times, and 0600 permissions
    {
        TempDir dir;
        auto cfg_path = dir.path / "lyst/config.toml";
        write_file(cfg_path, R"(
name = "мой лаунчер"
release = 2026-10-28
[window]
width = 860
close_on_focus_loss = true
[theme]
accent = "#a5c9ba"
[custom]
"dotted.key" = { "вложено" = [1, 2, 3], enabled = false }
entries = [{name = "one"}, {name = "two"}]
when = 2026-10-28T10:25:00Z
time = 10:25:00
)");
        Config cfg(cfg_path);
        ASSERT(cfg.errors().empty());
        cfg.hide("kitty.desktop");
        Config reloaded(cfg_path);
        ASSERT(reloaded.errors().empty());
        ASSERT(reloaded.window().width == 860);
        ASSERT(reloaded.window().close_on_focus_loss == true);
        ASSERT(reloaded.hidden_apps() == std::vector<std::string>{"kitty.desktop"});

        // Check custom section survived
        bool found_custom = false;
        for (const auto& [k, v] : reloaded.raw()) {
            if (k == "custom" && v.is_table()) {
                found_custom = true;
                ASSERT(v.find("dotted.key") != nullptr);
                ASSERT(v.find("when")->is_datetime());
                ASSERT(v.find("time")->is_datetime());
            }
        }
        ASSERT(found_custom);

        struct stat st {};
        ASSERT(stat(cfg_path.c_str(), &st) == 0);
        ASSERT((st.st_mode & 0777) == 0600);
    }

    // 12b. Config: save preserves symlinked config.toml (Stow / dotfiles friendly)
    {
        TempDir dir;
        auto target_path = dir.path / "dotfiles/lyst/config.toml";
        auto link_path = dir.path / "home/.config/lyst/config.toml";
        write_file(target_path, "[window]\nwidth = 640\n");
        std::filesystem::create_directories(link_path.parent_path());
        std::filesystem::create_symlink(target_path, link_path);

        Config cfg(link_path);
        cfg.set_window_int("width", 720);

        ASSERT(std::filesystem::is_symlink(link_path));
        ASSERT(std::filesystem::canonical(link_path) == std::filesystem::canonical(target_path));
        ASSERT(Config(target_path).window().width == 720);
    }

    // 13. Config: invalid TOML reported with defaults
    {
        TempDir dir;
        auto cfg_path = dir.path / "lyst/config.toml";
        write_file(cfg_path, "[window\nwidth = 800");
        Config cfg(cfg_path);
        ASSERT(cfg.errors().size() == 1);
        ASSERT(cfg.window().width == 640);
    }

    // 14. Config: app profile round-trip, validation rollback, hide/unhide sync, reset
    {
        TempDir dir;
        auto cfg_path = dir.path / "lyst/config.toml";
        write_file(cfg_path, R"(
[apps.overrides."kitty.desktop"]
name = "Консоль"
aliases = ["term"]
custom_note = { enabled = true }
[apps.overrides."steam.desktop"]
hidden = true
)");
        Config cfg(cfg_path);
        AppSettingsUpdate u;
        u.name = "Терминал";
        u.aliases = std::vector<std::string>{" shell ", "консоль", "shell"};
        u.subtitle = "Рабочая сессия";
        u.pinned = true;
        u.hidden = false;
        u.command = "kitty --title \"Работа\"";
        u.cwd = "~/Projects";
        u.terminal = false;
        u.icon = "utilities-terminal-symbolic";
        cfg.update_app("kitty.desktop", u);

        Config loaded(cfg_path);
        ASSERT(loaded.errors().empty());
        auto s = loaded.app_settings("kitty.desktop");
        ASSERT(s.name == "Терминал");
        ASSERT((s.aliases == std::vector<std::string>{"shell", "консоль"}));
        ASSERT(s.command == "kitty --title \"Работа\"");
        ASSERT(s.terminal.has_value() && *s.terminal == false);
        ASSERT(loaded.app_settings("steam.desktop").hidden == true);

        // Invalid update leaves memory & file unchanged
        std::string before = read_file(cfg_path);
        bool threw = false;
        try {
            AppSettingsUpdate bad;
            bad.command = "kitty \"";
            loaded.update_app("kitty.desktop", bad);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        ASSERT(threw);
        ASSERT(read_file(cfg_path) == before);

        // Invalid desktop ID rejected
        threw = false;
        try {
            loaded.update_app("../kitty.desktop", u);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        ASSERT(threw);

        // Hide / unhide sync
        loaded.hide("kitty.desktop");
        ASSERT(Config(cfg_path).app_settings("kitty.desktop").hidden == true);
        loaded.unhide("kitty.desktop");
        ASSERT(Config(cfg_path).app_settings("kitty.desktop").hidden == false);
        ASSERT(Config(cfg_path).app_settings("kitty.desktop").name == "Терминал");

        // Reset app restores inheritance and preserves other apps
        loaded.reset_app("kitty.desktop");
        Config after_reset(cfg_path);
        ASSERT(!after_reset.has_override("kitty.desktop"));
        ASSERT(after_reset.app_settings("kitty.desktop").name.empty());
        ASSERT(!after_reset.app_settings("kitty.desktop").terminal.has_value());
        ASSERT(after_reset.app_settings("steam.desktop").hidden == true);

        // Pin ordering and moving pinned apps
        AppSettingsUpdate pin;
        pin.pinned = true;
        after_reset.update_app("a.desktop", pin);
        after_reset.update_app("b.desktop", pin);
        after_reset.update_app("c.desktop", pin);
        ASSERT((after_reset.pinned_apps() == std::vector<std::string>{"a.desktop", "b.desktop", "c.desktop"}));
        ASSERT(after_reset.move_pinned("c.desktop", {"a.desktop", "b.desktop", "c.desktop"}, -1));
        ASSERT((Config(cfg_path).pinned_apps() == std::vector<std::string>{"a.desktop", "c.desktop", "b.desktop"}));
        ASSERT(!after_reset.move_pinned("a.desktop", {"a.desktop", "c.desktop", "b.desktop"}, -1));
    }

    // 15. Calculator expression evaluator
    {
        auto c1 = calc::evaluate("1920 / 16 * 9");
        ASSERT(c1 && c1->raw == "1080" && c1->formatted == "1 080");
        auto c2 = calc::evaluate("(1200 + 350) * 1.15");
        ASSERT(c2 && c2->raw == "1782.5" && c2->formatted == "1 782.5");
        auto c3 = calc::evaluate("2^3^2");
        ASSERT(c3 && c3->raw == "512");
        auto c4 = calc::evaluate("100 + 15%");
        ASSERT(c4 && c4->raw == "115");
        auto c5 = calc::evaluate("200 - 20%");
        ASSERT(c5 && c5->raw == "160");
        auto c6 = calc::evaluate("10 % 3");
        ASSERT(c6 && c6->raw == "1");
        auto c7 = calc::evaluate("sqrt(144) + pow(2, 10)");
        ASSERT(c7 && c7->raw == "1036");
        auto c8 = calc::evaluate("0xff + 0b1010");
        ASSERT(c8 && c8->raw == "265");
        auto c9 = calc::evaluate("0.1 + 0.2");
        ASSERT(c9 && c9->raw == "0.3");
        auto c10 = calc::evaluate("2(3 + 4)");
        ASSERT(c10 && c10->raw == "14");
        auto c11 = calc::evaluate("= 42");
        ASSERT(c11 && c11->raw == "42");
        ASSERT(!calc::evaluate("42").has_value());
        ASSERT(!calc::evaluate("chrome").has_value());
        ASSERT(!calc::evaluate("1 / 0").has_value());
        ASSERT(!calc::evaluate("sqrt(-1)").has_value());
    }

    std::cout << "test_common: ALL PASSED\n";
    return 0;
}
