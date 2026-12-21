#pragma once

#include "catalog.hpp"
#include "common/calc.hpp"
#include "common/config.hpp"
#include "common/json.hpp"

#include <gtk/gtk.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace lyst {

struct LauncherOptions {
    std::optional<std::filesystem::path> config_path;
    std::optional<std::filesystem::path> state_path;
    bool offscreen = false;
    bool monitor_apps = true;
};

std::string app_detail(const AppEntry& entry);
std::string app_count(size_t count);

class Launcher {
public:
    explicit Launcher(LauncherOptions options = {});
    ~Launcher();

    Launcher(const Launcher&) = delete;
    Launcher& operator=(const Launcher&) = delete;

    void dispatch(std::string_view command);
    json::Value status() const;

    void reload();
    void apply_theme();
    void show();
    void hide();

    void show_list(std::string_view view = "main", std::string_view query = "",
                   std::optional<std::string> selected_id = std::nullopt);
    void render(std::optional<std::string> selected_id = std::nullopt);
    void settings(bool remember_trail = true);
    void app_manager();
    void hidden_view();
    void edit_app(const AppEntry* entry = nullptr);
    void save_app();
    void reset_app();
    void reset_settings();
    void back();
    void clear_query();
    void activate(std::optional<int> index = std::nullopt);
    void move_selection(int delta);
    void change_visibility(const AppEntry& entry, bool hidden);
    void toggle_pin(const AppEntry* entry = nullptr);
    void move_pin(int delta);
    void message(std::string_view text, bool error = false);

    // Public state accessors (also used by automated offscreen UI tests)
    bool visible() const { return visible_; }
    void set_visible_for_test(bool v) { visible_ = v; }
    const std::string& view() const { return view_; }
    const std::vector<AppEntry>& results() const { return results_; }
    const std::optional<calc::Result>& calc_result() const { return calc_result_; }
    int selected() const { return selected_; }
    std::optional<std::string> selected_id() const;
    const std::string& editing_id() const { return editing_id_; }
    size_t trail_size() const { return trail_.size(); }

    Config& config() { return config_; }
    Catalog& catalog() { return *catalog_; }

    GtkWidget* window() const { return window_; }
    GtkWidget* frame() const { return frame_; }
    GtkWidget* entry() const { return entry_; }
    GtkWidget* placeholder() const { return placeholder_; }
    GtkWidget* search_icon() const { return search_icon_; }
    GtkWidget* back_button() const { return back_button_; }
    GtkWidget* title() const { return title_; }
    GtkWidget* clear_button() const { return clear_button_; }
    GtkWidget* settings_button() const { return settings_button_; }
    GtkWidget* hints() const { return hints_; }
    GtkWidget* pin_button() const { return pin_button_; }
    GtkWidget* edit_button() const { return edit_button_; }
    GtkWidget* open_button() const { return open_button_; }
    GtkWidget* reset_button() const { return reset_button_; }
    GtkWidget* done_button() const { return done_button_; }
    GtkWidget* content_scroller() const { return content_scroller_; }
    GtkWidget* content() const { return content_; }
    GtkWidget* listbox() const { return listbox_; }
    const std::unordered_map<std::string, GtkWidget*>& editor_fields() const { return editor_fields_; }

    // Event handlers exposed for synthetic event testing
    bool handle_key_press(guint keyval, GdkModifierType state, guint16 hardware_keycode);
    bool handle_list_button_press(guint button, double y);

    // Optional hooks for tests
    void set_launch_hook(std::function<void(const AppEntry&)> hook) { launch_hook_ = std::move(hook); }
    void set_copy_hook(std::function<void(const std::string&)> hook) { copy_hook_ = std::move(hook); }

private:
    struct TrailItem {
        std::string view;
        std::string query;
        std::optional<std::string> selected_id;
    };

    void build_header();
    void build_footer();
    void choose_monitor();
    void remember(std::optional<std::string> selected = std::nullopt);
    void set_view(std::string_view view, std::string_view title = "", std::string_view query = "");
    void clear_content();
    void add_calc_row(const calc::Result& calc);
    void add_row(const AppEntry& entry, int app_index);
    const AppEntry* selected_app() const;
    int total_rows() const;
    void update_footer_actions();
    void reveal(GtkWidget* row);
    void update_setting_int(std::string_view section, std::string_view key, int value);
    void update_setting_double(std::string_view section, std::string_view key, double value);
    void update_setting_string(std::string_view key, std::string value);
    void update_setting_bool(std::string_view key, bool value);
    void update_theme_preset(std::string_view preset_id);

    static bool is_search_view(std::string_view v);
    static std::string format_setting(std::string_view key, double value);

    LauncherOptions options_;
    Config config_;
    std::unique_ptr<Catalog> catalog_;
    bool visible_ = false;
    std::string view_ = "main";
    std::vector<TrailItem> trail_;
    std::vector<AppEntry> results_;
    std::optional<calc::Result> calc_result_;
    int selected_ = 0;
    std::string editing_id_;

    GtkCssProvider* css_ = nullptr;
    GtkWidget* window_ = nullptr;
    GtkWidget* frame_ = nullptr;
    GtkWidget* search_icon_ = nullptr;
    GtkWidget* back_button_ = nullptr;
    GtkWidget* entry_ = nullptr;
    gulong query_handler_ = 0;
    GtkWidget* search_overlay_ = nullptr;
    GtkWidget* placeholder_ = nullptr;
    GtkWidget* title_ = nullptr;
    GtkWidget* clear_button_ = nullptr;
    GtkWidget* settings_button_ = nullptr;
    GtkWidget* content_scroller_ = nullptr;
    GtkWidget* content_ = nullptr;
    GtkWidget* listbox_ = nullptr;
    GtkWidget* hints_ = nullptr;
    GtkWidget* move_button_ = nullptr;
    GtkWidget* pin_text_ = nullptr;
    GtkWidget* pin_button_ = nullptr;
    GtkWidget* edit_button_ = nullptr;
    GtkWidget* action_text_ = nullptr;
    GtkWidget* open_button_ = nullptr;
    GtkWidget* reset_button_ = nullptr;
    GtkWidget* done_button_ = nullptr;

    std::unordered_map<std::string, GtkWidget*> editor_fields_;
    GAppInfoMonitor* app_monitor_ = nullptr;
    gulong app_monitor_handler_ = 0;
    std::function<void(const AppEntry&)> launch_hook_;
    std::function<void(const std::string&)> copy_hook_;
};

}  // namespace lyst
