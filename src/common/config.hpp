#pragma once

#include "toml.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lyst {

struct WindowConfig {
    int width = 640;
    int rows = 6;
    int radius = 14;
    int padding = 20;
    std::string position = "center";
    int top_margin = 240;
    double opacity = 1.0;
    std::string font = "Adwaita Sans";
    int font_size = 15;
    int row_height = 54;
    std::string monitor;
    bool close_on_focus_loss = false;
};

struct ThemeConfig {
    std::string background = "#14121b";
    std::string surface = "#1c1926";
    std::string selection = "#35303f";
    std::string text = "#e4dfed";
    std::string muted = "#a49caf";
    std::string secondary = "#b7afc4";
    std::string accent = "#c4b5fd";
    std::string border = "#393340";
    std::string hover = "#302b3c";
    std::string success = "#a5c9ad";
    std::string error = "#ef9aa9";
};

struct AppOverride {
    std::string name;
    std::vector<std::string> aliases;
    std::string subtitle;
    bool hidden = false;
    bool has_hidden = false;
    bool pinned = false;
    bool has_pinned = false;
    std::string command;
    std::string cwd;
    std::optional<bool> terminal;
    std::string icon;
};

struct AppSettingsUpdate {
    // nullopt = omit/unchanged; monostate inside optional or explicit clear handled via optional<optional> or flags
    std::optional<std::optional<std::string>> name;
    std::optional<std::optional<std::vector<std::string>>> aliases;
    std::optional<std::optional<std::string>> subtitle;
    std::optional<std::optional<bool>> hidden;
    std::optional<std::optional<bool>> pinned;
    std::optional<std::optional<std::string>> command;
    std::optional<std::optional<std::string>> cwd;
    std::optional<std::optional<bool>> terminal;
    std::optional<std::optional<std::string>> icon;
};

toml::Table default_config_table();
bool is_valid_desktop_id(std::string_view value);
std::vector<std::string> validate_config_table(toml::Table& data);
std::filesystem::path default_config_path();

class Config {
public:
    explicit Config(std::optional<std::filesystem::path> path = std::nullopt);

    const std::filesystem::path& path() const { return path_; }
    const toml::Table& raw() const { return data_; }
    toml::Table& raw() { return data_; }
    const std::vector<std::string>& errors() const { return errors_; }

    WindowConfig window() const;
    ThemeConfig theme() const;
    std::vector<std::string> hidden_apps() const;
    std::vector<std::string> pinned_apps() const;
    std::vector<std::string> favorites() const;
    std::string terminal() const;
    AppOverride app_settings(std::string_view app_id) const;
    bool has_override(std::string_view app_id) const;

    void reload();
    void save();

    void hide(std::string_view app_id);
    void unhide(std::string_view app_id);
    bool move_pinned(std::string_view app_id, const std::vector<std::string>& visible_pinned, int delta);
    void update_app(std::string_view app_id, const toml::Table& raw_values, const std::vector<std::string>& cleared_keys = {});
    void update_app(std::string_view app_id, const AppSettingsUpdate& update);
    void reset_app(std::string_view app_id);

    void set_window_int(std::string_view key, int value);
    void set_window_double(std::string_view key, double value);
    void set_window_string(std::string_view key, std::string value);
    void set_window_bool(std::string_view key, bool value);
    void set_theme_color(std::string_view key, std::string value);
    void set_theme(const ThemeConfig& theme);
    void reset_appearance();

private:
    std::filesystem::path path_;
    toml::Table data_;
    std::vector<std::string> errors_;
};

}  // namespace lyst
