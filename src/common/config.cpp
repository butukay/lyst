#include "config.hpp"
#include "shlex.hpp"
#include "utf8.hpp"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>

namespace lyst {

namespace {

toml::Value* find_key(toml::Table& t, std::string_view k) {
    for (auto& [key, val] : t) {
        if (key == k) return &val;
    }
    return nullptr;
}

const toml::Value* find_key(const toml::Table& t, std::string_view k) {
    for (const auto& [key, val] : t) {
        if (key == k) return &val;
    }
    return nullptr;
}

toml::Value& set_key(toml::Table& t, std::string k, toml::Value v) {
    for (auto& [key, val] : t) {
        if (key == k) {
            val = std::move(v);
            return val;
        }
    }
    t.emplace_back(std::move(k), std::move(v));
    return t.back().second;
}

bool erase_key(toml::Table& t, std::string_view k) {
    for (auto it = t.begin(); it != t.end(); ++it) {
        if (it->first == k) {
            t.erase(it);
            return true;
        }
    }
    return false;
}

void merge_tables(toml::Table& base, const toml::Table& overlay) {
    for (const auto& [key, val] : overlay) {
        toml::Value* existing = find_key(base, key);
        if (existing && existing->is_table() && val.is_table()) {
            merge_tables(existing->as_table(), val.as_table());
        } else {
            set_key(base, key, val);
        }
    }
}

bool is_hex_color(std::string_view s) {
    if (s.size() != 7 || s[0] != '#') return false;
    for (size_t i = 1; i < 7; ++i) {
        char c = s[i];
        bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!ok) return false;
    }
    return true;
}

bool is_valid_font_name(std::string_view s) {
    if (s.empty()) return false;
    auto cps = utf8::decode(s);
    for (char32_t cp : cps) {
        if (utf8::is_alnum(cp) || cp == U'_' || cp == U' ' || cp == U',' || cp == U'.' || cp == U'-') continue;
        return false;
    }
    return true;
}

std::vector<std::string> validate_app_profiles(toml::Table& apps) {
    std::vector<std::string> errors;
    toml::Value* ov_val = find_key(apps, "overrides");
    if (!ov_val) {
        set_key(apps, "overrides", toml::Value(toml::Table{}));
        return errors;
    }
    if (!ov_val->is_table()) {
        *ov_val = toml::Value(toml::Table{});
        errors.push_back("apps.overrides: expected a table of application overrides");
        return errors;
    }

    auto& profiles = ov_val->as_table();
    std::vector<std::string> remove_ids;
    for (auto& [app_id, profile_val] : profiles) {
        std::string prefix = "apps.overrides." + app_id;
        if (!is_valid_desktop_id(app_id) || !profile_val.is_table()) {
            remove_ids.push_back(app_id);
            errors.push_back(prefix + ": expected a desktop ID and settings table");
            continue;
        }
        auto& profile = profile_val.as_table();

        auto check_str = [&](std::string_view key, size_t limit) {
            toml::Value* v = find_key(profile, key);
            if (!v) return;
            if (!v->is_string() || utf8::codepoint_length(v->as_string()) > limit || utf8::has_control_char(v->as_string())) {
                erase_key(profile, key);
                errors.push_back(prefix + "." + std::string(key) + ": expected string up to " + std::to_string(limit) +
                                 " characters without control characters");
            }
        };
        check_str("name", 200);
        check_str("subtitle", 200);
        check_str("command", 4096);
        check_str("cwd", 4096);
        check_str("icon", 4096);

        for (std::string_view key : {"hidden", "pinned", "terminal"}) {
            toml::Value* v = find_key(profile, key);
            if (v && !v->is_bool()) {
                erase_key(profile, key);
                errors.push_back(prefix + "." + std::string(key) + ": expected true or false");
            }
        }

        if (toml::Value* al = find_key(profile, "aliases")) {
            bool ok = al->is_array() && al->as_array().size() <= 64;
            toml::Array deduped;
            if (ok) {
                for (const auto& item : al->as_array()) {
                    if (!item.is_string() || utf8::has_control_char(item.as_string())) {
                        ok = false;
                        break;
                    }
                    std::string trimmed = utf8::trim(item.as_string());
                    size_t len = utf8::codepoint_length(trimmed);
                    if (len == 0 || len > 200) {
                        ok = false;
                        break;
                    }
                    bool exists = false;
                    for (const auto& d : deduped) {
                        if (d.as_string() == trimmed) {
                            exists = true;
                            break;
                        }
                    }
                    if (!exists) deduped.emplace_back(std::move(trimmed));
                }
            }
            if (!ok) {
                erase_key(profile, "aliases");
                errors.push_back(prefix + ".aliases: expected a list of non-empty search aliases");
            } else {
                *al = toml::Value(std::move(deduped));
            }
        }

        if (toml::Value* cmd = find_key(profile, "command")) {
            if (cmd->is_string() && !utf8::trim_view(cmd->as_string()).empty()) {
                auto split = shlex::split(cmd->as_string());
                if (!split || split->empty()) {
                    erase_key(profile, "command");
                    errors.push_back(prefix + ".command: fix quoting in launch command");
                }
            }
        }
    }
    for (const auto& id : remove_ids) erase_key(profiles, id);
    return errors;
}

}  // namespace

toml::Table default_config_table() {
    toml::Table window{
        {"width", int64_t{640}},
        {"rows", int64_t{6}},
        {"radius", int64_t{14}},
        {"padding", int64_t{20}},
        {"position", std::string("center")},
        {"top_margin", int64_t{240}},
        {"opacity", 1.0},
        {"font", std::string("Adwaita Sans")},
        {"font_size", int64_t{15}},
        {"row_height", int64_t{54}},
        {"monitor", std::string("")},
        {"close_on_focus_loss", false},
    };
    toml::Table theme{
        {"background", std::string("#14121b")},
        {"surface", std::string("#1c1926")},
        {"selection", std::string("#35303f")},
        {"text", std::string("#e4dfed")},
        {"muted", std::string("#a49caf")},
        {"secondary", std::string("#b7afc4")},
        {"accent", std::string("#c4b5fd")},
        {"border", std::string("#393340")},
        {"hover", std::string("#302b3c")},
        {"success", std::string("#a5c9ad")},
        {"error", std::string("#ef9aa9")},
    };
    toml::Array favorites{
        std::string("google-chrome.desktop"),
        std::string("kitty.desktop"),
        std::string("thunar.desktop"),
        std::string("discord.desktop"),
        std::string("org.telegram.desktop.desktop"),
        std::string("spotify.desktop"),
        std::string("steam.desktop"),
        std::string("chatgpt.desktop"),
    };
    toml::Table apps{
        {"hidden", toml::Array{}},
        {"pinned", toml::Array{}},
        {"favorites", std::move(favorites)},
        {"terminal", std::string("kitty")},
        {"overrides", toml::Table{}},
    };
    return toml::Table{
        {"window", std::move(window)},
        {"theme", std::move(theme)},
        {"apps", std::move(apps)},
    };
}

bool is_valid_desktop_id(std::string_view value) {
    constexpr std::string_view suffix = ".desktop";
    if (value.size() < suffix.size() || value.size() > 512) return false;
    if (value.substr(value.size() - suffix.size()) != suffix) return false;
    if (value.find('/') != std::string_view::npos || value.find('\\') != std::string_view::npos) return false;
    if (utf8::has_control_char(value)) return false;
    return true;
}

std::vector<std::string> validate_config_table(toml::Table& data) {
    std::vector<std::string> errors;
    toml::Table defaults = default_config_table();

    auto reset = [&](std::string_view section, std::string_view key, std::string_view expected) {
        errors.push_back(std::string(section) + "." + std::string(key) + ": " + std::string(expected));
        const toml::Value* def_sec = find_key(defaults, section);
        const toml::Value* def_val = find_key(def_sec->as_table(), key);
        set_key(find_key(data, section)->as_table(), std::string(key), *def_val);
    };

    for (const auto& [sec_name, def_sec_val] : defaults) {
        toml::Value* sec = find_key(data, sec_name);
        if (!sec || !sec->is_table()) {
            errors.push_back(sec_name + ": expected TOML section [" + sec_name + "]");
            set_key(data, sec_name, def_sec_val);
        } else {
            for (const auto& [k, v] : def_sec_val.as_table()) {
                if (!find_key(sec->as_table(), k)) {
                    set_key(sec->as_table(), k, v);
                }
            }
        }
    }

    auto check_number = [&](std::string_view section, std::string_view key, double lo, double hi, bool integer) {
        toml::Table& sec = find_key(data, section)->as_table();
        toml::Value* v = find_key(sec, key);
        bool valid = v && v->is_number();
        double num = 0.0;
        if (valid) {
            num = v->as_number();
            valid = std::isfinite(num) && num >= lo && num <= hi;
            if (valid && integer) {
                valid = (std::floor(num) == num);
            }
        }
        if (!valid) {
            std::ostringstream oss;
            oss << "expected " << (integer ? "integer " : "") << lo << "–" << hi;
            reset(section, key, oss.str());
        } else if (integer) {
            *v = toml::Value(static_cast<int64_t>(num));
        }
    };

    auto check_string = [&](std::string_view section, std::string_view key, bool allow_empty, size_t max_len) {
        toml::Table& sec = find_key(data, section)->as_table();
        toml::Value* v = find_key(sec, key);
        bool valid = v && v->is_string() && utf8::codepoint_length(v->as_string()) <= max_len &&
                     !utf8::has_control_char(v->as_string()) &&
                     (allow_empty || !utf8::trim_view(v->as_string()).empty());
        if (!valid) {
            reset(section, key, "expected string without control characters");
        }
    };

    check_number("window", "width", 440, 1400, true);
    check_number("window", "rows", 3, 12, true);
    check_number("window", "radius", 0, 40, true);
    check_number("window", "padding", 12, 40, true);
    check_number("window", "font_size", 11, 24, true);
    check_number("window", "row_height", 40, 80, true);
    check_number("window", "top_margin", 0, 1600, true);
    check_number("window", "opacity", 0.5, 1.0, false);

    auto& w = find_key(data, "window")->as_table();
    if (auto* pos = find_key(w, "position");
        !pos || !pos->is_string() ||
        (pos->as_string() != "center" && pos->as_string() != "top" && pos->as_string() != "bottom")) {
        reset("window", "position", "expected center, top, or bottom");
    }

    check_string("window", "font", false, 200);
    check_string("window", "monitor", true, 200);
    if (auto* font = find_key(w, "font"); !font || !font->is_string() || !is_valid_font_name(font->as_string())) {
        reset("window", "font", "expected font family name without CSS syntax");
    }
    if (auto* cofl = find_key(w, "close_on_focus_loss"); !cofl || !cofl->is_bool()) {
        reset("window", "close_on_focus_loss", "expected true or false");
    }

    auto& t = find_key(data, "theme")->as_table();
    const auto& def_theme = find_key(defaults, "theme")->as_table();
    for (const auto& [k, _] : def_theme) {
        auto* v = find_key(t, k);
        if (!v || !v->is_string() || !is_hex_color(v->as_string())) {
            reset("theme", k, "expected #RRGGBB color");
        }
    }

    auto& apps = find_key(data, "apps")->as_table();
    for (std::string_view key : {"hidden", "pinned", "favorites"}) {
        auto* v = find_key(apps, key);
        bool ok = v && v->is_array();
        toml::Array deduped;
        if (ok) {
            for (const auto& item : v->as_array()) {
                if (!item.is_string() || !is_valid_desktop_id(item.as_string())) {
                    ok = false;
                    break;
                }
                bool exists = false;
                for (const auto& d : deduped) {
                    if (d.as_string() == item.as_string()) {
                        exists = true;
                        break;
                    }
                }
                if (!exists) deduped.push_back(item);
            }
        }
        if (!ok) {
            reset("apps", key, "expected list of desktop IDs, e.g. kitty.desktop");
        } else {
            *v = toml::Value(std::move(deduped));
        }
    }

    auto ov_errors = validate_app_profiles(apps);
    errors.insert(errors.end(), ov_errors.begin(), ov_errors.end());

    check_string("apps", "terminal", false, 4096);
    if (auto* term = find_key(apps, "terminal"); term && term->is_string()) {
        auto split = shlex::split(term->as_string());
        if (!split || split->empty()) {
            reset("apps", "terminal", "expected terminal command with valid quoting");
        }
    }

    return errors;
}

std::filesystem::path default_config_path() {
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    std::filesystem::path base;
    if (xdg && xdg[0] != '\0') {
        base = xdg;
    } else {
        base = std::filesystem::path(shlex::expand_user("~")) / ".config";
    }
    return base / "lyst" / "config.toml";
}

Config::Config(std::optional<std::filesystem::path> path)
    : path_(path ? std::move(*path) : default_config_path()), data_(default_config_table()) {
    reload();
}

void Config::reload() {
    data_ = default_config_table();
    errors_.clear();

    std::ifstream file(path_, std::ios::binary);
    if (file.is_open()) {
        std::ostringstream ss;
        ss << file.rdbuf();
        std::string parse_err;
        auto parsed = toml::parse(ss.str(), &parse_err);
        if (!parsed) {
            errors_.push_back(parse_err);
        } else {
            toml::Table raw = std::move(*parsed);
            // Drop retired sections; migrate shell.terminal -> apps.terminal.
            erase_key(raw, "modes");
            erase_key(raw, "ai");
            std::optional<toml::Value> legacy_terminal;
            if (auto* sh = find_key(raw, "shell")) {
                if (sh->is_table()) {
                    if (auto* term = find_key(sh->as_table(), "terminal")) {
                        legacy_terminal = *term;
                    }
                }
            }
            erase_key(raw, "shell");

            toml::Value* apps_val = find_key(raw, "apps");
            if (!apps_val) {
                apps_val = &set_key(raw, "apps", toml::Value(toml::Table{}));
            }
            if (apps_val->is_table()) {
                erase_key(apps_val->as_table(), "icon_style");
                if (legacy_terminal && !find_key(apps_val->as_table(), "terminal")) {
                    set_key(apps_val->as_table(), "terminal", *legacy_terminal);
                }
            }
            merge_tables(data_, raw);
        }
    } else if (std::filesystem::exists(path_)) {
        errors_.push_back("Failed to read config: " + path_.string());
    }

    auto val_errors = validate_config_table(data_);
    errors_.insert(errors_.end(), val_errors.begin(), val_errors.end());
}

void Config::save() {
    auto val_errors = validate_config_table(data_);
    errors_.insert(errors_.end(), val_errors.begin(), val_errors.end());

    std::error_code ec;
    std::filesystem::path target_path = path_;
    if (std::filesystem::is_symlink(path_, ec) && !ec) {
        auto resolved = std::filesystem::canonical(path_, ec);
        if (!ec && !resolved.empty()) {
            target_path = std::move(resolved);
        }
        ec.clear();
    }

    std::filesystem::create_directories(target_path.parent_path(), ec);
    if (ec) {
        throw std::runtime_error("Cannot create config directory: " + ec.message());
    }

    std::ostringstream out;
    out << "# Lyst launcher configuration\n"
        << "# Save this file — changes apply automatically on the next open.\n\n";

    // Root scalar keys before first table header
    for (const auto& [k, v] : data_) {
        if (!v.is_table()) {
            out << toml::format_key(k) << " = " << toml::format_value(v) << "\n";
        }
    }
    for (const auto& [sec_name, sec_val] : data_) {
        if (!sec_val.is_table()) continue;
        out << "[" << toml::format_key(sec_name) << "]\n";
        for (const auto& [k, v] : sec_val.as_table()) {
            if (sec_name == "apps" && k == "overrides" && v.is_table() && !v.as_table().empty()) {
                continue;
            }
            out << toml::format_key(k) << " = " << toml::format_value(v) << "\n";
        }
        out << "\n";
        if (sec_name == "apps") {
            if (const auto* ov = find_key(sec_val.as_table(), "overrides"); ov && ov->is_table()) {
                for (const auto& [app_id, prof_val] : ov->as_table()) {
                    if (!prof_val.is_table()) continue;
                    out << "[apps.overrides." << toml::format_key(app_id) << "]\n";
                    for (const auto& [pk, pv] : prof_val.as_table()) {
                        out << toml::format_key(pk) << " = " << toml::format_value(pv) << "\n";
                    }
                    out << "\n";
                }
            }
        }
    }

    std::string content = out.str();
    std::string tmpl = (target_path.parent_path() / ".config-XXXXXX").string();
    std::vector<char> tmpl_buf(tmpl.begin(), tmpl.end());
    tmpl_buf.push_back('\0');

    int fd = mkstemp(tmpl_buf.data());
    if (fd < 0) {
        throw std::runtime_error(std::string("mkstemp failed: ") + std::strerror(errno));
    }
    std::string temp_path(tmpl_buf.data());

    // Ensure 0600 permissions
    fchmod(fd, 0600);

    size_t written = 0;
    while (written < content.size()) {
        ssize_t n = write(fd, content.data() + written, content.size() - written);
        if (n < 0) {
            if (errno == EINTR) continue;
            int err = errno;
            close(fd);
            unlink(temp_path.c_str());
            throw std::runtime_error(std::string("write failed: ") + std::strerror(err));
        }
        written += static_cast<size_t>(n);
    }
    if (fsync(fd) != 0) {
        int err = errno;
        close(fd);
        unlink(temp_path.c_str());
        throw std::runtime_error(std::string("fsync failed: ") + std::strerror(err));
    }
    close(fd);

    if (rename(temp_path.c_str(), target_path.c_str()) != 0) {
        int err = errno;
        unlink(temp_path.c_str());
        throw std::runtime_error(std::string("rename failed: ") + std::strerror(err));
    }
}

WindowConfig Config::window() const {
    WindowConfig w;
    const auto* sec = find_key(data_, "window");
    if (!sec || !sec->is_table()) return w;
    const auto& tbl = sec->as_table();
    auto get_i = [&](std::string_view k, int def) {
        const auto* v = find_key(tbl, k);
        return (v && v->is_number()) ? static_cast<int>(v->as_number()) : def;
    };
    auto get_d = [&](std::string_view k, double def) {
        const auto* v = find_key(tbl, k);
        return (v && v->is_number()) ? v->as_number() : def;
    };
    auto get_s = [&](std::string_view k, std::string def) {
        const auto* v = find_key(tbl, k);
        return (v && v->is_string()) ? v->as_string() : def;
    };
    auto get_b = [&](std::string_view k, bool def) {
        const auto* v = find_key(tbl, k);
        return (v && v->is_bool()) ? v->as_bool() : def;
    };
    w.width = get_i("width", w.width);
    w.rows = get_i("rows", w.rows);
    w.radius = get_i("radius", w.radius);
    w.padding = get_i("padding", w.padding);
    w.position = get_s("position", w.position);
    w.top_margin = get_i("top_margin", w.top_margin);
    w.opacity = get_d("opacity", w.opacity);
    w.font = get_s("font", w.font);
    w.font_size = get_i("font_size", w.font_size);
    w.row_height = get_i("row_height", w.row_height);
    w.monitor = get_s("monitor", w.monitor);
    w.close_on_focus_loss = get_b("close_on_focus_loss", w.close_on_focus_loss);
    return w;
}

ThemeConfig Config::theme() const {
    ThemeConfig t;
    const auto* sec = find_key(data_, "theme");
    if (!sec || !sec->is_table()) return t;
    const auto& tbl = sec->as_table();
    auto get_s = [&](std::string_view k, std::string def) {
        const auto* v = find_key(tbl, k);
        return (v && v->is_string()) ? v->as_string() : def;
    };
    t.background = get_s("background", t.background);
    t.surface = get_s("surface", t.surface);
    t.selection = get_s("selection", t.selection);
    t.text = get_s("text", t.text);
    t.muted = get_s("muted", t.muted);
    t.secondary = get_s("secondary", t.secondary);
    t.accent = get_s("accent", t.accent);
    t.border = get_s("border", t.border);
    t.hover = get_s("hover", t.hover);
    t.success = get_s("success", t.success);
    t.error = get_s("error", t.error);
    return t;
}

std::vector<std::string> Config::hidden_apps() const {
    std::vector<std::string> out;
    const auto* apps = find_key(data_, "apps");
    if (!apps || !apps->is_table()) return out;
    const auto* arr = find_key(apps->as_table(), "hidden");
    if (!arr || !arr->is_array()) return out;
    for (const auto& item : arr->as_array()) {
        if (item.is_string()) out.push_back(item.as_string());
    }
    return out;
}

std::vector<std::string> Config::pinned_apps() const {
    std::vector<std::string> out;
    const auto* apps = find_key(data_, "apps");
    if (!apps || !apps->is_table()) return out;
    const auto* arr = find_key(apps->as_table(), "pinned");
    if (!arr || !arr->is_array()) return out;
    for (const auto& item : arr->as_array()) {
        if (item.is_string()) out.push_back(item.as_string());
    }
    return out;
}

std::vector<std::string> Config::favorites() const {
    std::vector<std::string> out;
    const auto* apps = find_key(data_, "apps");
    if (!apps || !apps->is_table()) return out;
    const auto* arr = find_key(apps->as_table(), "favorites");
    if (!arr || !arr->is_array()) return out;
    for (const auto& item : arr->as_array()) {
        if (item.is_string()) out.push_back(item.as_string());
    }
    return out;
}

std::string Config::terminal() const {
    const auto* apps = find_key(data_, "apps");
    if (!apps || !apps->is_table()) return "kitty";
    const auto* t = find_key(apps->as_table(), "terminal");
    return (t && t->is_string()) ? t->as_string() : "kitty";
}

bool Config::has_override(std::string_view app_id) const {
    const auto* apps = find_key(data_, "apps");
    if (!apps || !apps->is_table()) return false;
    const auto* ov = find_key(apps->as_table(), "overrides");
    if (!ov || !ov->is_table()) return false;
    return find_key(ov->as_table(), app_id) != nullptr;
}

AppOverride Config::app_settings(std::string_view app_id) const {
    AppOverride s;
    for (const auto& h : hidden_apps()) {
        if (h == app_id) {
            s.hidden = true;
            break;
        }
    }
    for (const auto& p : pinned_apps()) {
        if (p == app_id) {
            s.pinned = true;
            break;
        }
    }
    const auto* apps = find_key(data_, "apps");
    if (!apps || !apps->is_table()) return s;
    const auto* ov = find_key(apps->as_table(), "overrides");
    if (!ov || !ov->is_table()) return s;
    const auto* prof = find_key(ov->as_table(), app_id);
    if (!prof || !prof->is_table()) return s;
    const auto& tbl = prof->as_table();

    if (const auto* v = find_key(tbl, "name"); v && v->is_string()) s.name = v->as_string();
    if (const auto* v = find_key(tbl, "subtitle"); v && v->is_string()) s.subtitle = v->as_string();
    if (const auto* v = find_key(tbl, "command"); v && v->is_string()) s.command = v->as_string();
    if (const auto* v = find_key(tbl, "cwd"); v && v->is_string()) s.cwd = v->as_string();
    if (const auto* v = find_key(tbl, "icon"); v && v->is_string()) s.icon = v->as_string();
    if (const auto* v = find_key(tbl, "pinned"); v && v->is_bool()) {
        s.pinned = v->as_bool();
        s.has_pinned = true;
    }
    if (const auto* v = find_key(tbl, "hidden"); v && v->is_bool()) {
        s.hidden = v->as_bool();
        s.has_hidden = true;
    }
    if (const auto* v = find_key(tbl, "terminal"); v && v->is_bool()) s.terminal = v->as_bool();
    if (const auto* v = find_key(tbl, "aliases"); v && v->is_array()) {
        for (const auto& item : v->as_array()) {
            if (item.is_string()) s.aliases.push_back(item.as_string());
        }
    }
    return s;
}

void Config::hide(std::string_view app_id) {
    if (!is_valid_desktop_id(app_id)) {
        throw std::invalid_argument("Expected an application desktop ID");
    }
    auto& apps = find_key(data_, "apps")->as_table();
    auto& hidden = find_key(apps, "hidden")->as_array();
    bool exists = false;
    for (const auto& item : hidden) {
        if (item.is_string() && item.as_string() == app_id) {
            exists = true;
            break;
        }
    }
    if (!exists) hidden.emplace_back(std::string(app_id));
    if (auto* ov = find_key(apps, "overrides"); ov && ov->is_table()) {
        if (auto* prof = find_key(ov->as_table(), app_id); prof && prof->is_table()) {
            set_key(prof->as_table(), "hidden", toml::Value(true));
        }
    }
    save();
}

void Config::unhide(std::string_view app_id) {
    if (!is_valid_desktop_id(app_id)) {
        throw std::invalid_argument("Expected an application desktop ID");
    }
    auto& apps = find_key(data_, "apps")->as_table();
    auto& hidden = find_key(apps, "hidden")->as_array();
    hidden.erase(
        std::remove_if(hidden.begin(), hidden.end(),
                       [&](const toml::Value& v) { return v.is_string() && v.as_string() == app_id; }),
        hidden.end());
    if (auto* ov = find_key(apps, "overrides"); ov && ov->is_table()) {
        if (auto* prof = find_key(ov->as_table(), app_id); prof && prof->is_table()) {
            set_key(prof->as_table(), "hidden", toml::Value(false));
        }
    }
    save();
}

void Config::update_app(std::string_view app_id, const toml::Table& raw_values,
                        const std::vector<std::string>& cleared_keys) {
    if (!is_valid_desktop_id(app_id)) {
        throw std::invalid_argument("Expected a desktop ID and application settings");
    }
    toml::Table candidate = data_;
    auto& apps = find_key(candidate, "apps")->as_table();
    auto* ov = find_key(apps, "overrides");
    if (!ov || !ov->is_table()) {
        ov = &set_key(apps, "overrides", toml::Value(toml::Table{}));
    }
    auto* prof = find_key(ov->as_table(), app_id);
    if (!prof || !prof->is_table()) {
        prof = &set_key(ov->as_table(), std::string(app_id), toml::Value(toml::Table{}));
    }
    for (const auto& ck : cleared_keys) {
        erase_key(prof->as_table(), ck);
    }
    for (const auto& [k, v] : raw_values) {
        set_key(prof->as_table(), k, v);
    }
    auto errs = validate_app_profiles(apps);
    if (!errs.empty()) {
        std::ostringstream oss;
        for (size_t i = 0; i < errs.size(); ++i) {
            if (i > 0) oss << "\n";
            oss << errs[i];
        }
        throw std::invalid_argument(oss.str());
    }

    // Sync apps.hidden if "hidden" was specified in raw_values
    if (const auto* h = find_key(raw_values, "hidden")) {
        auto& hidden = find_key(apps, "hidden")->as_array();
        hidden.erase(
            std::remove_if(hidden.begin(), hidden.end(),
                           [&](const toml::Value& v) { return v.is_string() && v.as_string() == app_id; }),
            hidden.end());
        if (h->is_bool() && h->as_bool()) {
            hidden.emplace_back(std::string(app_id));
        }
    }

    // Sync apps.pinned order if "pinned" was specified in raw_values
    if (const auto* p = find_key(raw_values, "pinned")) {
        auto& pinned = find_key(apps, "pinned")->as_array();
        if (p->is_bool() && p->as_bool()) {
            bool exists = false;
            for (const auto& item : pinned) {
                if (item.is_string() && item.as_string() == app_id) {
                    exists = true;
                    break;
                }
            }
            if (!exists) pinned.emplace_back(std::string(app_id));
        } else {
            pinned.erase(
                std::remove_if(pinned.begin(), pinned.end(),
                               [&](const toml::Value& v) { return v.is_string() && v.as_string() == app_id; }),
                pinned.end());
        }
    }

    toml::Table previous = std::move(data_);
    data_ = std::move(candidate);
    try {
        save();
    } catch (...) {
        data_ = std::move(previous);
        throw;
    }
}

void Config::update_app(std::string_view app_id, const AppSettingsUpdate& u) {
    toml::Table vals;
    std::vector<std::string> cleared;
    auto handle_str = [&](const char* key, const std::optional<std::optional<std::string>>& opt) {
        if (!opt) return;
        if (!*opt) cleared.emplace_back(key);
        else vals.emplace_back(key, toml::Value(**opt));
    };
    auto handle_bool = [&](const char* key, const std::optional<std::optional<bool>>& opt) {
        if (!opt) return;
        if (!*opt) cleared.emplace_back(key);
        else vals.emplace_back(key, toml::Value(**opt));
    };
    handle_str("name", u.name);
    handle_str("subtitle", u.subtitle);
    handle_str("command", u.command);
    handle_str("cwd", u.cwd);
    handle_str("icon", u.icon);
    handle_bool("hidden", u.hidden);
    handle_bool("pinned", u.pinned);
    handle_bool("terminal", u.terminal);
    if (u.aliases) {
        if (!*u.aliases) {
            cleared.emplace_back("aliases");
        } else {
            toml::Array arr;
            for (const auto& a : **u.aliases) arr.emplace_back(a);
            vals.emplace_back("aliases", toml::Value(std::move(arr)));
        }
    }
    update_app(app_id, vals, cleared);
}

void Config::reset_app(std::string_view app_id) {
    if (!is_valid_desktop_id(app_id)) {
        throw std::invalid_argument("Expected an application desktop ID");
    }
    toml::Table previous = data_;
    auto& apps = find_key(data_, "apps")->as_table();
    if (auto* ov = find_key(apps, "overrides"); ov && ov->is_table()) {
        erase_key(ov->as_table(), app_id);
    }
    auto& hidden = find_key(apps, "hidden")->as_array();
    hidden.erase(
        std::remove_if(hidden.begin(), hidden.end(),
                       [&](const toml::Value& v) { return v.is_string() && v.as_string() == app_id; }),
        hidden.end());
    auto& pinned = find_key(apps, "pinned")->as_array();
    pinned.erase(
        std::remove_if(pinned.begin(), pinned.end(),
                       [&](const toml::Value& v) { return v.is_string() && v.as_string() == app_id; }),
        pinned.end());
    try {
        save();
    } catch (...) {
        data_ = std::move(previous);
        throw;
    }
}

bool Config::move_pinned(std::string_view app_id, const std::vector<std::string>& visible_pinned, int delta) {
    if (!is_valid_desktop_id(app_id) || delta == 0 || visible_pinned.size() < 2) return false;
    auto it = std::find(visible_pinned.begin(), visible_pinned.end(), app_id);
    if (it == visible_pinned.end()) return false;
    int idx = static_cast<int>(it - visible_pinned.begin());
    int target = idx + delta;
    if (target < 0 || target >= static_cast<int>(visible_pinned.size())) return false;

    std::vector<std::string> reordered = visible_pinned;
    std::swap(reordered[static_cast<size_t>(idx)], reordered[static_cast<size_t>(target)]);

    // Preserve any non-visible pinned IDs at the end
    for (const auto& existing : pinned_apps()) {
        if (std::find(reordered.begin(), reordered.end(), existing) == reordered.end()) {
            reordered.push_back(existing);
        }
    }

    toml::Table previous = data_;
    auto& apps = find_key(data_, "apps")->as_table();
    toml::Array arr;
    for (const auto& id : reordered) arr.emplace_back(id);
    set_key(apps, "pinned", toml::Value(std::move(arr)));
    try {
        save();
    } catch (...) {
        data_ = std::move(previous);
        throw;
    }
    return true;
}

void Config::set_window_int(std::string_view key, int value) {
    toml::Table previous = data_;
    set_key(find_key(data_, "window")->as_table(), std::string(key), toml::Value(static_cast<int64_t>(value)));
    try {
        save();
    } catch (...) {
        data_ = std::move(previous);
        throw;
    }
}

void Config::set_window_double(std::string_view key, double value) {
    toml::Table previous = data_;
    set_key(find_key(data_, "window")->as_table(), std::string(key), toml::Value(value));
    try {
        save();
    } catch (...) {
        data_ = std::move(previous);
        throw;
    }
}

void Config::set_window_string(std::string_view key, std::string value) {
    toml::Table previous = data_;
    set_key(find_key(data_, "window")->as_table(), std::string(key), toml::Value(std::move(value)));
    try {
        save();
    } catch (...) {
        data_ = std::move(previous);
        throw;
    }
}

void Config::set_window_bool(std::string_view key, bool value) {
    toml::Table previous = data_;
    set_key(find_key(data_, "window")->as_table(), std::string(key), toml::Value(value));
    try {
        save();
    } catch (...) {
        data_ = std::move(previous);
        throw;
    }
}

void Config::set_theme_color(std::string_view key, std::string value) {
    toml::Table previous = data_;
    set_key(find_key(data_, "theme")->as_table(), std::string(key), toml::Value(std::move(value)));
    try {
        save();
    } catch (...) {
        data_ = std::move(previous);
        throw;
    }
}

void Config::set_theme(const ThemeConfig& t) {
    toml::Table previous = data_;
    auto& tbl = find_key(data_, "theme")->as_table();
    set_key(tbl, "background", toml::Value(t.background));
    set_key(tbl, "surface", toml::Value(t.surface));
    set_key(tbl, "selection", toml::Value(t.selection));
    set_key(tbl, "text", toml::Value(t.text));
    set_key(tbl, "muted", toml::Value(t.muted));
    set_key(tbl, "secondary", toml::Value(t.secondary));
    set_key(tbl, "accent", toml::Value(t.accent));
    set_key(tbl, "border", toml::Value(t.border));
    set_key(tbl, "hover", toml::Value(t.hover));
    set_key(tbl, "success", toml::Value(t.success));
    set_key(tbl, "error", toml::Value(t.error));
    try {
        save();
    } catch (...) {
        data_ = std::move(previous);
        throw;
    }
}

void Config::reset_appearance() {
    toml::Table previous = data_;
    toml::Table defaults = default_config_table();
    set_key(data_, "window", *find_key(defaults, "window"));
    set_key(data_, "theme", *find_key(defaults, "theme"));
    try {
        save();
    } catch (...) {
        data_ = std::move(previous);
        throw;
    }
}

}  // namespace lyst
