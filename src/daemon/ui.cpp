#include "ui.hpp"
#include "common/ipc.hpp"
#include "common/shlex.hpp"
#include "common/utf8.hpp"
#include "icons.hpp"
#include "sway_ipc.hpp"
#include "theme.hpp"

#include <cairo.h>
#include <gtk-layer-shell/gtk-layer-shell.h>
#include <pango/pango.h>

#ifdef __GLIBC__
#include <malloc.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <unordered_set>

namespace lyst {

namespace {

struct SearchViewMeta {
    const char* placeholder;
    const char* action;
};

SearchViewMeta search_view_meta(std::string_view view) {
    if (view == "app_manager") return {"All applications, including hidden…", "Edit"};
    if (view == "hidden") return {"Search hidden applications…", "Restore"};
    return {"Search applications…", "Open"};
}

struct CategoryLabel {
    std::string_view key;
    const char* label;
};

constexpr CategoryLabel kCategories[] = {
    {"WebBrowser", "Browser"},
    {"TerminalEmulator", "Terminal"},
    {"FileManager", "Files"},
    {"Game", "Games"},
    {"Chat", "Messaging"},
    {"InstantMessaging", "Messaging"},
    {"IRCClient", "Messaging"},
    {"Email", "Mail"},
    {"Graphics", "Graphics"},
    {"Development", "Development"},
    {"TextEditor", "Editor"},
    {"Music", "Music"},
    {"Video", "Video"},
    {"Audio", "Audio"},
    {"AudioVideo", "Multimedia"},
    {"Settings", "Settings"},
    {"Office", "Office"},
    {"Network", "Network"},
    {"System", "System"},
    {"Utility", "Utilities"},
};

void add_css_class(GtkWidget* w, const char* cls) {
    if (cls && cls[0]) gtk_style_context_add_class(gtk_widget_get_style_context(w), cls);
}

GtkWidget* smooth_text(GtkWidget* widget) {
    cairo_font_options_t* opts = cairo_font_options_create();
    cairo_font_options_set_antialias(opts, CAIRO_ANTIALIAS_GRAY);
    cairo_font_options_set_hint_style(opts, CAIRO_HINT_STYLE_SLIGHT);
    cairo_font_options_set_hint_metrics(opts, CAIRO_HINT_METRICS_OFF);
    gtk_widget_set_font_options(widget, opts);
    cairo_font_options_destroy(opts);
    if (PangoContext* ctx = gtk_widget_get_pango_context(widget)) {
        pango_context_set_round_glyph_positions(ctx, FALSE);
    }
    return widget;
}

GtkWidget* make_label(std::string_view text = "", const char* css = nullptr, float xalign = 0.0f,
                      bool truncate = false) {
    std::string s(text);
    GtkWidget* item = smooth_text(gtk_label_new(s.c_str()));
    gtk_label_set_xalign(GTK_LABEL(item), xalign);
    add_css_class(item, css);
    if (truncate) {
        gtk_label_set_ellipsize(GTK_LABEL(item), PANGO_ELLIPSIZE_END);
        gtk_label_set_width_chars(GTK_LABEL(item), 1);
    }
    return item;
}

GtkWidget* make_box(GtkOrientation orient = GTK_ORIENTATION_HORIZONTAL, int spacing = 0, const char* css = nullptr) {
    GtkWidget* item = gtk_box_new(orient, spacing);
    add_css_class(item, css);
    return item;
}

struct CallbackBox {
    std::function<void()> fn;
};

void invoke_cb(GtkWidget*, gpointer data) {
    auto* cb = static_cast<CallbackBox*>(data);
    if (cb && cb->fn) cb->fn();
}

void destroy_cb(gpointer data, GClosure*) {
    delete static_cast<CallbackBox*>(data);
}

void connect_clicked(GtkWidget* btn, std::function<void()> fn) {
    auto* cb = new CallbackBox{std::move(fn)};
    g_signal_connect_data(btn, "clicked", G_CALLBACK(invoke_cb), cb, destroy_cb, static_cast<GConnectFlags>(0));
}

GtkWidget* make_icon_button(std::string_view icon, const char* tooltip, std::function<void()> cb,
                            const char* css = "icon-button", int size = 18) {
    GtkWidget* item = gtk_button_new();
    gtk_widget_set_can_focus(item, FALSE);
    gtk_widget_set_valign(item, GTK_ALIGN_CENTER);
    gtk_container_add(GTK_CONTAINER(item), icons::create_ui_icon_widget(icon, size));
    gtk_widget_set_tooltip_text(item, tooltip);
    if (AtkObject* acc = gtk_widget_get_accessible(item)) atk_object_set_name(acc, tooltip);
    add_css_class(item, css);
    connect_clicked(item, std::move(cb));
    return item;
}

GtkWidget* make_text_button(const char* title, std::function<void()> cb, const char* css = nullptr) {
    GtkWidget* item = gtk_button_new();
    gtk_container_add(GTK_CONTAINER(item), make_label(title, nullptr, 0.5f));
    add_css_class(item, css);
    connect_clicked(item, std::move(cb));
    return item;
}

GtkWidget* make_shortcut_button(GtkWidget* title_w, GtkWidget* key_w, std::function<void()> cb,
                                const char* extra_css = nullptr) {
    GtkWidget* item = gtk_button_new();
    gtk_widget_set_can_focus(item, FALSE);
    gtk_widget_set_valign(item, GTK_ALIGN_CENTER);
    add_css_class(item, "shortcut");
    add_css_class(item, extra_css);
    GtkWidget* content = make_box(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(content), title_w, FALSE, FALSE, 0);
    GtkWidget* cap = make_box(GTK_ORIENTATION_HORIZONTAL, 0, "key");
    gtk_box_pack_start(GTK_BOX(cap), key_w, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(content), cap, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(item), content);
    connect_clicked(item, std::move(cb));
    return item;
}

}  // namespace

std::string app_detail(const AppEntry& entry) {
    if (!entry.subtitle.empty()) return entry.subtitle;
    std::unordered_set<std::string_view> cats;
    size_t start = 0;
    while (start <= entry.categories.size()) {
        size_t semi = entry.categories.find(';', start);
        std::string_view part = (semi == std::string::npos) ? std::string_view(entry.categories).substr(start)
                                                            : std::string_view(entry.categories).substr(start, semi - start);
        if (!part.empty()) cats.insert(part);
        if (semi == std::string::npos) break;
        start = semi + 1;
    }
    for (const auto& c : kCategories) {
        if (cats.contains(c.key)) return c.label;
    }
    return entry.id;
}

std::string app_count(size_t count) {
    return std::to_string(count) + (count == 1 ? " app" : " apps");
}

bool Launcher::is_search_view(std::string_view v) {
    return v == "main" || v == "app_manager" || v == "hidden";
}

std::string Launcher::format_setting(std::string_view key, double value) {
    char buf[32];
    if (key == "opacity") {
        std::snprintf(buf, sizeof(buf), "%.0f%%", value * 100.0);
    } else if (key == "rows") {
        std::snprintf(buf, sizeof(buf), "%.0f", value);
    } else {
        std::snprintf(buf, sizeof(buf), "%.0f px", value);
    }
    return buf;
}

Launcher::Launcher(LauncherOptions options)
    : options_(std::move(options)), config_(options_.config_path) {
    if (!std::filesystem::exists(config_.path())) {
        try {
            config_.save();
        } catch (...) {
        }
    }
    catalog_ = std::make_unique<Catalog>(config_, options_.state_path);

    css_ = gtk_css_provider_new();
    if (options_.offscreen) {
        window_ = gtk_offscreen_window_new();
    } else {
        window_ = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    }
    gtk_window_set_title(GTK_WINDOW(window_), "Launcher");
    gtk_widget_set_name(window_, "lyst");
    gtk_window_set_decorated(GTK_WINDOW(window_), FALSE);
    gtk_window_set_resizable(GTK_WINDOW(window_), FALSE);
    gtk_widget_set_app_paintable(window_, TRUE);
    if (GdkVisual* rgba = gdk_screen_get_rgba_visual(gtk_widget_get_screen(window_))) {
        gtk_widget_set_visual(window_, rgba);
    }

    auto on_delete = +[](GtkWidget*, GdkEvent*, gpointer data) -> gboolean {
        static_cast<Launcher*>(data)->hide();
        return TRUE;
    };
    auto on_key = +[](GtkWidget*, GdkEventKey* ev, gpointer data) -> gboolean {
        return static_cast<Launcher*>(data)->handle_key_press(
                   ev->keyval, static_cast<GdkModifierType>(ev->state), ev->hardware_keycode)
                   ? TRUE
                   : FALSE;
    };
    auto on_focus_out = +[](GtkWidget*, GdkEventFocus*, gpointer data) -> gboolean {
        auto* self = static_cast<Launcher*>(data);
        if (self->visible_ && self->config_.window().close_on_focus_loss) {
            self->hide();
        }
        return FALSE;
    };
    g_signal_connect(window_, "delete-event", G_CALLBACK(on_delete), this);
    g_signal_connect(window_, "key-press-event", G_CALLBACK(on_key), this);
    g_signal_connect(window_, "focus-out-event", G_CALLBACK(on_focus_out), this);

    if (!options_.offscreen && gtk_layer_is_supported()) {
        gtk_layer_init_for_window(GTK_WINDOW(window_));
        gtk_layer_set_namespace(GTK_WINDOW(window_), "lyst");
        gtk_layer_set_layer(GTK_WINDOW(window_), GTK_LAYER_SHELL_LAYER_OVERLAY);
        gtk_layer_set_keyboard_mode(GTK_WINDOW(window_), GTK_LAYER_SHELL_KEYBOARD_MODE_EXCLUSIVE);
        gtk_layer_set_exclusive_zone(GTK_WINDOW(window_), 0);
    } else if (!options_.offscreen) {
        gtk_window_set_position(GTK_WINDOW(window_), GTK_WIN_POS_CENTER);
        gtk_window_set_keep_above(GTK_WINDOW(window_), TRUE);
    }

    gtk_style_context_add_provider_for_screen(gtk_widget_get_screen(window_), GTK_STYLE_PROVIDER(css_),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

    frame_ = make_box(GTK_ORIENTATION_VERTICAL);
    gtk_widget_set_name(frame_, "panel");
    gtk_container_add(GTK_CONTAINER(window_), frame_);

    build_header();
    gtk_box_pack_start(GTK_BOX(frame_), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 0);

    content_scroller_ = gtk_scrolled_window_new(nullptr, nullptr);
    add_css_class(content_scroller_, "body-viewport");
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(content_scroller_), GTK_POLICY_EXTERNAL, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(content_scroller_), FALSE);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(content_scroller_), FALSE);
    content_ = make_box(GTK_ORIENTATION_VERTICAL, 0, "content");
    gtk_container_add(GTK_CONTAINER(content_scroller_), content_);
    gtk_box_pack_start(GTK_BOX(frame_), content_scroller_, TRUE, TRUE, 0);

    gtk_box_pack_start(GTK_BOX(frame_), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 0);
    build_footer();

    gtk_widget_show_all(frame_);
    apply_theme();
    if (options_.offscreen) {
        show_list();
    } else {
        set_view("main");
#ifdef __GLIBC__
        malloc_trim(0);
#endif
    }

    if (options_.monitor_apps) {
        app_monitor_ = g_app_info_monitor_get();
        auto on_apps_changed = +[](GAppInfoMonitor*, gpointer data) {
            auto* self = static_cast<Launcher*>(data);
            self->catalog_->reload(self->config_);
            if (self->visible_ && is_search_view(self->view_)) {
                self->render(self->selected_id());
            }
        };
        app_monitor_handler_ = g_signal_connect(app_monitor_, "changed", G_CALLBACK(on_apps_changed), this);
    }
}

Launcher::~Launcher() {
    if (app_monitor_ && app_monitor_handler_) {
        g_signal_handler_disconnect(app_monitor_, app_monitor_handler_);
        g_object_unref(app_monitor_);
        app_monitor_ = nullptr;
    }
    if (window_ && css_) {
        gtk_style_context_remove_provider_for_screen(gtk_widget_get_screen(window_), GTK_STYLE_PROVIDER(css_));
    }
    if (window_) {
        gtk_widget_destroy(window_);
        window_ = nullptr;
    }
    if (css_) {
        g_object_unref(css_);
        css_ = nullptr;
    }
}

void Launcher::build_header() {
    GtkWidget* header = make_box(GTK_ORIENTATION_HORIZONTAL, theme::kIconTextGap - theme::kHeaderOffset, "header");
    search_icon_ = icons::create_ui_icon_widget("search", 20);
    gtk_widget_set_size_request(search_icon_, theme::kHeaderIconSize, 20);
    add_css_class(search_icon_, "search-icon");
    back_button_ = make_icon_button("back", "Back · Alt+←", [this]() { back(); }, "icon-button", 20);
    gtk_box_pack_start(GTK_BOX(header), search_icon_, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(header), back_button_, FALSE, FALSE, 0);

    entry_ = smooth_text(gtk_entry_new());
    gtk_entry_set_has_frame(GTK_ENTRY(entry_), FALSE);
    gtk_entry_set_width_chars(GTK_ENTRY(entry_), 1);
    gtk_entry_set_max_width_chars(GTK_ENTRY(entry_), 1);
    gtk_widget_set_hexpand(entry_, TRUE);
    auto on_changed = +[](GtkEditable*, gpointer data) {
        auto* self = static_cast<Launcher*>(data);
        if (is_search_view(self->view_)) self->render();
    };
    auto on_activate = +[](GtkEntry*, gpointer data) { static_cast<Launcher*>(data)->activate(); };
    query_handler_ = g_signal_connect(entry_, "changed", G_CALLBACK(on_changed), this);
    g_signal_connect(entry_, "activate", G_CALLBACK(on_activate), this);

    search_overlay_ = gtk_overlay_new();
    gtk_container_add(GTK_CONTAINER(search_overlay_), entry_);
    placeholder_ = make_label("", "placeholder", 0.0f, true);
    gtk_widget_set_valign(placeholder_, GTK_ALIGN_CENTER);
    gtk_overlay_add_overlay(GTK_OVERLAY(search_overlay_), placeholder_);
    gtk_overlay_set_overlay_pass_through(GTK_OVERLAY(search_overlay_), placeholder_, TRUE);
    gtk_box_pack_start(GTK_BOX(header), search_overlay_, TRUE, TRUE, 0);

    title_ = make_label("", "header-title", 0.0f, true);
    gtk_box_pack_start(GTK_BOX(header), title_, TRUE, TRUE, 0);

    clear_button_ = make_icon_button("close", "Clear search", [this]() { clear_query(); });
    settings_button_ = make_icon_button("settings", "Settings · Ctrl+,", [this]() { settings(); }, "icon-button", 19);
    gtk_box_pack_start(GTK_BOX(header), clear_button_, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(header), settings_button_, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(frame_), header, FALSE, FALSE, 0);
}

void Launcher::build_footer() {
    GtkWidget* footer = make_box(GTK_ORIENTATION_HORIZONTAL, 4, "footer");
    hints_ = make_label("", "hint", 0.0f, true);
    gtk_box_pack_start(GTK_BOX(footer), hints_, TRUE, TRUE, 0);

    move_button_ = make_shortcut_button(make_label("Move"), make_label("^↑↓", nullptr, 0.5f),
                                        [this]() { move_pin(-1); });
    gtk_widget_set_tooltip_text(move_button_, "Reorder pinned app · Ctrl+↑ / Ctrl+↓");
    pin_text_ = make_label("Pin");
    pin_button_ = make_shortcut_button(pin_text_, make_label("^P", nullptr, 0.5f),
                                       [this]() { toggle_pin(); });
    edit_button_ = make_shortcut_button(make_label("Edit"), make_label("^E", nullptr, 0.5f),
                                        [this]() { edit_app(); });
    action_text_ = make_label();
    open_button_ = make_shortcut_button(action_text_, icons::create_ui_icon_widget("enter", 12),
                                        [this]() { activate(); });
    reset_button_ = make_text_button(
        "Reset",
        [this]() {
            if (view_ == "app_edit") reset_app();
            else if (view_ == "settings") reset_settings();
        },
        "ghost-button");
    done_button_ = make_text_button(
        "Done",
        [this]() {
            if (view_ == "app_edit") save_app();
            else back();
        },
        "primary");

    for (GtkWidget* item : {move_button_, pin_button_, edit_button_, open_button_, reset_button_, done_button_}) {
        gtk_box_pack_start(GTK_BOX(footer), item, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(frame_), footer, FALSE, FALSE, 0);
}

void Launcher::apply_theme() {
    WindowConfig w = config_.window();
    ThemeConfig t = config_.theme();
    std::string css_text = theme::stylesheet(w, t);
    gtk_css_provider_load_from_data(css_, css_text.c_str(), static_cast<gssize>(css_text.size()), nullptr);

    gtk_widget_set_size_request(frame_, w.width, -1);
    int body_height = w.rows * theme::result_height(w);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(content_scroller_), -1);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(content_scroller_), -1);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(content_scroller_), body_height);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(content_scroller_), body_height);
    gtk_window_resize(GTK_WINDOW(window_), w.width, 1);

    if (!options_.offscreen && gtk_layer_is_layer_window(GTK_WINDOW(window_))) {
        for (GtkLayerShellEdge edge : {GTK_LAYER_SHELL_EDGE_TOP, GTK_LAYER_SHELL_EDGE_BOTTOM,
                                       GTK_LAYER_SHELL_EDGE_LEFT, GTK_LAYER_SHELL_EDGE_RIGHT}) {
            gtk_layer_set_anchor(GTK_WINDOW(window_), edge, FALSE);
            gtk_layer_set_margin(GTK_WINDOW(window_), edge, 0);
        }
        if (w.position != "center") {
            GtkLayerShellEdge edge =
                (w.position == "top") ? GTK_LAYER_SHELL_EDGE_TOP : GTK_LAYER_SHELL_EDGE_BOTTOM;
            gtk_layer_set_anchor(GTK_WINDOW(window_), edge, TRUE);
            gtk_layer_set_margin(GTK_WINDOW(window_), edge, w.top_margin);
        }
    }
}

void Launcher::choose_monitor() {
    if (options_.offscreen || !gtk_layer_is_layer_window(GTK_WINDOW(window_))) return;
    GdkDisplay* display = gdk_display_get_default();
    if (!display) return;

    GdkMonitor* monitor = nullptr;
    std::string requested = config_.window().monitor;
    if (auto rect = query_sway_output_origin(requested)) {
        int n = gdk_display_get_n_monitors(display);
        for (int i = 0; i < n; ++i) {
            GdkMonitor* m = gdk_display_get_monitor(display, i);
            GdkRectangle geom{};
            gdk_monitor_get_geometry(m, &geom);
            if (geom.x == rect->x && geom.y == rect->y) {
                monitor = m;
                break;
            }
        }
    }
    if (!monitor) {
        if (GdkSeat* seat = gdk_display_get_default_seat(display)) {
            if (GdkDevice* pointer = gdk_seat_get_pointer(seat)) {
                gint x = 0, y = 0;
                gdk_device_get_position(pointer, nullptr, &x, &y);
                monitor = gdk_display_get_monitor_at_point(display, x, y);
            }
        }
    }
    gtk_layer_set_monitor(GTK_WINDOW(window_), monitor);
}

void Launcher::dispatch(std::string_view command) {
    if (command == "toggle") {
        if (visible_) hide();
        else show();
    } else if (command == "apps") {
        if (!visible_) {
            show();
        } else if (view_ != "main") {
            trail_.clear();
            show_list();
        }
    } else if (command == "hide") {
        hide();
    } else if (command == "reload") {
        reload();
        trail_.clear();
        show_list();
    } else if (command == "settings") {
        if (!visible_) show();
        settings();
    } else if (command == "quit") {
        hide();
        gtk_main_quit();
    }
}

json::Value Launcher::status() const {
    json::Object obj;
    obj.emplace_back("visible", visible_);
    obj.emplace_back("view", view_);
    const char* q = entry_ ? gtk_entry_get_text(GTK_ENTRY(entry_)) : "";
    obj.emplace_back("query", q ? std::string(q) : std::string());
    obj.emplace_back("results", static_cast<int64_t>(results_.size()));
    obj.emplace_back("selected", static_cast<int64_t>(selected_));
    json::Array errs;
    for (const auto& e : config_.errors()) errs.emplace_back(e);
    obj.emplace_back("config_errors", std::move(errs));
    return json::Value(std::move(obj));
}

void Launcher::reload() {
    config_.reload();
    catalog_ = std::make_unique<Catalog>(config_, options_.state_path);
    apply_theme();
}

void Launcher::show() {
    reload();
    choose_monitor();
    trail_.clear();
    show_list();
    visible_ = true;
    gtk_widget_show(window_);
    if (!options_.offscreen) {
        gtk_window_present(GTK_WINDOW(window_));
    }
    gtk_widget_grab_focus(entry_);
    if (!config_.errors().empty()) {
        message("Check settings in config.toml", true);
    }
}

void Launcher::hide() {
    visible_ = false;
    gtk_widget_hide(window_);
    // Release transient rows/forms while hidden so idle memory stays minimal.
    clear_content();
#ifdef __GLIBC__
    malloc_trim(0);
#endif
}

int Launcher::total_rows() const {
    return static_cast<int>(results_.size()) + (calc_result_.has_value() ? 1 : 0);
}

const AppEntry* Launcher::selected_app() const {
    int offset = calc_result_.has_value() ? 1 : 0;
    int app_idx = selected_ - offset;
    if (app_idx >= 0 && static_cast<size_t>(app_idx) < results_.size()) {
        return &results_[static_cast<size_t>(app_idx)];
    }
    return nullptr;
}

std::optional<std::string> Launcher::selected_id() const {
    if (const AppEntry* app = selected_app()) return app->id;
    return std::nullopt;
}

void Launcher::remember(std::optional<std::string> selected) {
    const char* q = gtk_entry_get_text(GTK_ENTRY(entry_));
    trail_.push_back({view_, q ? std::string(q) : std::string(), selected ? std::move(selected) : selected_id()});
}

void Launcher::back() {
    if (trail_.empty()) return;
    TrailItem item = std::move(trail_.back());
    trail_.pop_back();
    if (item.view == "settings") {
        settings(/*remember_trail=*/false);
    } else {
        show_list(item.view, item.query, item.selected_id);
    }
}

void Launcher::message(std::string_view text, bool error) {
    std::string s(text);
    gtk_label_set_text(GTK_LABEL(hints_), s.c_str());
    gtk_widget_set_tooltip_text(hints_, error ? s.c_str() : nullptr);
    GtkStyleContext* style = gtk_widget_get_style_context(hints_);
    if (error) gtk_style_context_add_class(style, "error");
    else gtk_style_context_remove_class(style, "error");
}

void Launcher::set_view(std::string_view view, std::string_view title, std::string_view query) {
    view_ = std::string(view);
    bool searching = is_search_view(view_);
    gtk_widget_set_visible(search_icon_, view_ == "main");
    gtk_widget_set_visible(settings_button_, view_ == "main");
    gtk_widget_set_visible(back_button_, view_ != "main");
    gtk_widget_set_visible(search_overlay_, searching);
    gtk_widget_set_visible(title_, !searching);
    std::string title_str(title);
    gtk_label_set_text(GTK_LABEL(title_), title_str.c_str());
    bool is_form = (view_ == "app_edit" || view_ == "settings");
    gtk_widget_set_visible(reset_button_, is_form);
    gtk_widget_set_visible(done_button_, is_form);
    gtk_widget_set_tooltip_text(
        reset_button_, view_ == "app_edit" ? "Restore default name, icon, and launch settings"
                                           : "Restore default theme and window settings");
    gtk_widget_hide(move_button_);
    gtk_widget_hide(pin_button_);
    gtk_widget_hide(edit_button_);
    gtk_widget_hide(open_button_);

    g_signal_handler_block(entry_, query_handler_);
    std::string q_str(query);
    gtk_entry_set_text(GTK_ENTRY(entry_), q_str.c_str());
    gtk_editable_set_position(GTK_EDITABLE(entry_), -1);
    g_signal_handler_unblock(entry_, query_handler_);

    gtk_widget_set_visible(clear_button_, searching && !query.empty());
    if (!searching) clear_content();
}

void Launcher::show_list(std::string_view view, std::string_view query, std::optional<std::string> selected) {
    set_view(view, "", query);
    auto meta = search_view_meta(view_);
    gtk_label_set_text(GTK_LABEL(placeholder_), meta.placeholder);
    if (AtkObject* acc = gtk_widget_get_accessible(entry_)) atk_object_set_name(acc, meta.placeholder);
    gtk_label_set_text(GTK_LABEL(action_text_), meta.action);
    if (AtkObject* acc = gtk_widget_get_accessible(open_button_)) atk_object_set_name(acc, meta.action);
    render(std::move(selected));
    gtk_entry_grab_focus_without_selecting(GTK_ENTRY(entry_));
}

void Launcher::app_manager() {
    if (view_ != "app_manager") {
        remember();
        show_list("app_manager");
    }
}

void Launcher::hidden_view() {
    if (view_ != "hidden") {
        remember();
        show_list("hidden");
    }
}

void Launcher::clear_query() {
    gtk_entry_set_text(GTK_ENTRY(entry_), "");
    gtk_widget_grab_focus(entry_);
}

void Launcher::clear_content() {
    GList* children = gtk_container_get_children(GTK_CONTAINER(content_));
    for (GList* l = children; l != nullptr; l = l->next) {
        gtk_widget_destroy(GTK_WIDGET(l->data));
    }
    g_list_free(children);
    results_.clear();
    calc_result_.reset();
    selected_ = 0;
    listbox_ = nullptr;
    editor_fields_.clear();
    if (GtkAdjustment* vadj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(content_scroller_))) {
        gtk_adjustment_set_value(vadj, 0.0);
    }
}

void Launcher::render(std::optional<std::string> selected) {
    clear_content();
    const char* raw_q = gtk_entry_get_text(GTK_ENTRY(entry_));
    std::string query = raw_q ? raw_q : "";
    gtk_widget_set_visible(placeholder_, query.empty());
    gtk_widget_set_visible(clear_button_, !query.empty());

    auto all_apps = catalog_->all(/*include_hidden=*/true);
    if (view_ == "main") {
        calc_result_ = calc::evaluate(query);
        results_ = catalog_->search(query, all_apps.size());
    } else {
        calc_result_.reset();
        std::unordered_set<std::string> empty_hidden;
        auto apps = utf8::trim_view(query).empty() ? all_apps : catalog_->search(query, all_apps.size(), &empty_hidden);
        if (view_ == "hidden") {
            std::vector<AppEntry> only_hidden;
            for (auto& e : apps) {
                if (catalog_->hidden().contains(e.id)) only_hidden.push_back(std::move(e));
            }
            results_ = std::move(only_hidden);
        } else {
            results_ = std::move(apps);
        }
    }

    if (results_.empty() && calc_result_) {
        message("Calculator");
    } else {
        message(app_count(results_.size()));
    }
    int count = total_rows();
    if (count == 0) {
        update_footer_actions();
        const char* text = "No applications available";
        if (!utf8::trim_view(query).empty()) text = "No matching applications";
        else if (view_ == "hidden") text = "No hidden applications";

        GtkWidget* empty = make_box(GTK_ORIENTATION_VERTICAL, 12);
        gtk_widget_set_valign(empty, GTK_ALIGN_CENTER);
        GtkWidget* icon = icons::create_ui_icon_widget("search", 28);
        add_css_class(icon, "muted");
        gtk_box_pack_start(GTK_BOX(empty), icon, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(empty), make_label(text, "subtitle", 0.5f), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(content_), empty, TRUE, TRUE, 0);
    } else {
        listbox_ = gtk_list_box_new();
        gtk_list_box_set_selection_mode(GTK_LIST_BOX(listbox_), GTK_SELECTION_SINGLE);
        gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(listbox_), TRUE);

        auto on_row_activated = +[](GtkListBox*, GtkListBoxRow* row, gpointer data) {
            static_cast<Launcher*>(data)->activate(gtk_list_box_row_get_index(row));
        };
        auto on_row_selected = +[](GtkListBox*, GtkListBoxRow* row, gpointer data) {
            if (row) {
                auto* self = static_cast<Launcher*>(data);
                self->selected_ = gtk_list_box_row_get_index(row);
                self->update_footer_actions();
            }
        };
        auto on_button_press = +[](GtkWidget*, GdkEventButton* ev, gpointer data) -> gboolean {
            return static_cast<Launcher*>(data)->handle_list_button_press(ev->button, ev->y) ? TRUE : FALSE;
        };
        g_signal_connect(listbox_, "row-activated", G_CALLBACK(on_row_activated), this);
        g_signal_connect(listbox_, "row-selected", G_CALLBACK(on_row_selected), this);
        g_signal_connect(listbox_, "button-press-event", G_CALLBACK(on_button_press), this);

        gtk_box_pack_start(GTK_BOX(content_), listbox_, FALSE, FALSE, 0);

        int offset = 0;
        if (calc_result_) {
            add_calc_row(*calc_result_);
            offset = 1;
        }
        for (size_t i = 0; i < results_.size(); ++i) {
            add_row(results_[i], static_cast<int>(i));
            if (selected && results_[i].id == *selected) {
                selected_ = static_cast<int>(i) + offset;
            }
        }
        GtkListBoxRow* row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(listbox_), selected_);
        if (row) {
            gtk_list_box_select_row(GTK_LIST_BOX(listbox_), row);
            update_footer_actions();
            if (selected_ > 0) {
                struct RevealCtx {
                    Launcher* self;
                    gulong handler_id;
                };
                auto* ctx = new RevealCtx{this, 0};
                auto on_alloc = +[](GtkWidget* widget, GdkRectangle*, gpointer data) {
                    auto* c = static_cast<RevealCtx*>(data);
                    g_signal_handler_disconnect(widget, c->handler_id);
                    c->self->reveal(widget);
                    delete c;
                };
                ctx->handler_id = g_signal_connect(row, "size-allocate", G_CALLBACK(on_alloc), ctx);
            }
        }
    }
    gtk_widget_show_all(content_);
}

void Launcher::add_calc_row(const calc::Result& calc) {
    GtkWidget* row = gtk_list_box_row_new();
    gtk_widget_set_can_focus(row, FALSE);
    GtkWidget* inner = make_box(GTK_ORIENTATION_HORIZONTAL, theme::kIconTextGap, "result");

    GtkWidget* icon = icons::create_ui_icon_widget("calc", theme::kAppIconSize);
    add_css_class(icon, "app-icon");
    gtk_box_pack_start(GTK_BOX(inner), icon, FALSE, FALSE, 0);

    GtkWidget* texts = make_box(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_valign(texts, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(texts), make_label(calc.formatted, "calc-title", 0.0f, true), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(texts), make_label(calc.expression, "app-detail", 0.0f, true), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(inner), texts, TRUE, TRUE, 0);

    GtkWidget* enter_hint = icons::create_ui_icon_widget("enter", 14);
    add_css_class(enter_hint, "row-enter");
    gtk_box_pack_start(GTK_BOX(inner), enter_hint, FALSE, FALSE, 0);

    gtk_container_add(GTK_CONTAINER(row), inner);
    gtk_container_add(GTK_CONTAINER(listbox_), row);
}

void Launcher::add_row(const AppEntry& entry, int index) {
    GtkWidget* row = gtk_list_box_row_new();
    gtk_widget_set_can_focus(row, FALSE);
    GtkWidget* inner = make_box(GTK_ORIENTATION_HORIZONTAL, theme::kIconTextGap, "result");

    GtkWidget* image = icons::create_app_icon_widget(entry, theme::kAppIconSize);
    add_css_class(image, "app-icon");
    gtk_box_pack_start(GTK_BOX(inner), image, FALSE, FALSE, 0);

    GtkWidget* texts = make_box(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_valign(texts, GTK_ALIGN_CENTER);
    std::string detail = app_detail(entry);
    if (view_ == "hidden") {
        detail = entry.id;
    } else if (view_ == "app_manager" && !entry.aliases.empty()) {
        std::ostringstream oss;
        for (size_t i = 0; i < entry.aliases.size(); ++i) {
            if (i > 0) oss << ", ";
            oss << entry.aliases[i];
        }
        detail = oss.str();
    }
    gtk_box_pack_start(GTK_BOX(texts), make_label(entry.name, "app-title", 0.0f, true), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(texts), make_label(detail, "app-detail", 0.0f, true), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(inner), texts, TRUE, TRUE, 0);

    if (view_ == "app_manager" && catalog_->hidden().contains(entry.id)) {
        gtk_box_pack_start(GTK_BOX(inner), make_label("Hidden", "app-detail"), FALSE, FALSE, 0);
    }
    if (entry.pinned) {
        GtkWidget* mark = icons::create_ui_icon_widget("pin", 16);
        add_css_class(mark, "pin");
        gtk_widget_set_tooltip_text(mark, "Pinned");
        gtk_box_pack_start(GTK_BOX(inner), mark, FALSE, FALSE, 0);
    }
    if (view_ != "app_manager") {
        GtkWidget* slot = gtk_overlay_new();
        GtkWidget* edit = make_icon_button(
            "edit", "Edit application · ^E",
            [this, index]() {
                if (index >= 0 && static_cast<size_t>(index) < results_.size()) {
                    AppEntry copy = results_[static_cast<size_t>(index)];
                    edit_app(&copy);
                }
            },
            "app-config", 16);
        gtk_container_add(GTK_CONTAINER(slot), edit);
        GtkWidget* enter_hint = icons::create_ui_icon_widget("enter", 14);
        add_css_class(enter_hint, "row-enter");
        gtk_overlay_add_overlay(GTK_OVERLAY(slot), enter_hint);
        gtk_overlay_set_overlay_pass_through(GTK_OVERLAY(slot), enter_hint, TRUE);
        gtk_box_pack_start(GTK_BOX(inner), slot, FALSE, FALSE, 0);
    }

    gtk_container_add(GTK_CONTAINER(row), inner);
    gtk_container_add(GTK_CONTAINER(listbox_), row);
}

bool Launcher::handle_list_button_press(guint button, double y) {
    if (button != GDK_BUTTON_SECONDARY || !listbox_) return false;
    GtkListBoxRow* row = gtk_list_box_get_row_at_y(GTK_LIST_BOX(listbox_), static_cast<gint>(y));
    if (!row) return false;
    int idx = gtk_list_box_row_get_index(row);
    int offset = calc_result_.has_value() ? 1 : 0;
    int app_idx = idx - offset;
    if (app_idx < 0 || static_cast<size_t>(app_idx) >= results_.size()) return false;
    AppEntry copy = results_[static_cast<size_t>(app_idx)];
    edit_app(&copy);
    return true;
}

void Launcher::reveal(GtkWidget* row) {
    GtkAdjustment* adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(content_scroller_));
    if (!adj || !row) return;
    GtkAllocation alloc{};
    gtk_widget_get_allocation(row, &alloc);
    gtk_adjustment_clamp_page(adj, alloc.y, alloc.y + alloc.height);
}

void Launcher::move_selection(int delta) {
    int n = total_rows();
    if (n == 0 || !listbox_) return;
    int next = ((selected_ + delta) % n + n) % n;
    GtkListBoxRow* row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(listbox_), next);
    if (row) {
        gtk_list_box_select_row(GTK_LIST_BOX(listbox_), row);
        reveal(GTK_WIDGET(row));
    }
}

void Launcher::activate(std::optional<int> index) {
    int idx = index.value_or(selected_);
    int n = total_rows();
    if (idx < 0 || idx >= n) return;

    if (calc_result_ && idx == 0) {
        std::string raw = calc_result_->raw;
        if (copy_hook_) {
            copy_hook_(raw);
        } else if (GdkDisplay* display = gdk_display_get_default()) {
            GtkClipboard* cb = gtk_clipboard_get_for_display(display, GDK_SELECTION_CLIPBOARD);
            gtk_clipboard_set_text(cb, raw.c_str(), static_cast<gint>(raw.size()));
            gtk_clipboard_store(cb);
        }
        hide();
        return;
    }

    int app_idx = idx - (calc_result_.has_value() ? 1 : 0);
    if (app_idx < 0 || static_cast<size_t>(app_idx) >= results_.size()) return;
    AppEntry entry = results_[static_cast<size_t>(app_idx)];
    if (view_ == "app_manager") {
        edit_app(&entry);
    } else if (view_ == "hidden") {
        change_visibility(entry, false);
    } else if (view_ == "main") {
        try {
            if (launch_hook_) {
                launch_hook_(entry);
            } else {
                GdkAppLaunchContext* ctx = gdk_display_get_app_launch_context(gdk_display_get_default());
                catalog_->launch(entry, G_APP_LAUNCH_CONTEXT(ctx));
                if (ctx) g_object_unref(ctx);
            }
            hide();
        } catch (const std::exception& e) {
            message(std::string("Failed to launch: ") + e.what(), true);
        }
    }
}

void Launcher::update_footer_actions() {
    bool is_calc = (view_ == "main" && calc_result_.has_value() && selected_ == 0);
    const AppEntry* app = selected_app();

    if (is_calc) {
        gtk_widget_set_visible(move_button_, FALSE);
        gtk_widget_set_visible(pin_button_, FALSE);
        gtk_widget_set_visible(edit_button_, FALSE);
        gtk_label_set_text(GTK_LABEL(action_text_), "Copy");
        gtk_widget_set_visible(open_button_, TRUE);
        return;
    }

    if (view_ == "main") {
        gtk_widget_set_visible(open_button_, FALSE);
        gtk_widget_set_visible(pin_button_, app != nullptr);
        gtk_widget_set_visible(edit_button_, app != nullptr);
        if (app && pin_text_) {
            gtk_label_set_text(GTK_LABEL(pin_text_), app->pinned ? "Unpin" : "Pin");
        }
        const char* raw_q = entry_ ? gtk_entry_get_text(GTK_ENTRY(entry_)) : "";
        bool empty_query = !raw_q || utf8::trim_view(raw_q).empty();
        int pinned_count = 0;
        for (const auto& e : results_) {
            if (e.pinned) ++pinned_count;
        }
        gtk_widget_set_visible(move_button_, app && empty_query && app->pinned && pinned_count >= 2);
    } else {
        gtk_widget_set_visible(move_button_, FALSE);
        gtk_widget_set_visible(pin_button_, FALSE);
        gtk_widget_set_visible(edit_button_, FALSE);
        auto meta = search_view_meta(view_);
        gtk_label_set_text(GTK_LABEL(action_text_), meta.action);
        gtk_widget_set_visible(open_button_, !results_.empty());
    }
}

void Launcher::move_pin(int delta) {
    if (view_ != "main") return;
    const char* raw_q = entry_ ? gtk_entry_get_text(GTK_ENTRY(entry_)) : "";
    if (raw_q && !utf8::trim_view(raw_q).empty()) return;

    const AppEntry* entry = selected_app();
    if (!entry || !entry->pinned) return;

    std::vector<std::string> visible_pinned;
    for (const auto& e : results_) {
        if (e.pinned) visible_pinned.push_back(e.id);
    }
    std::string id = entry->id;
    try {
        if (!config_.move_pinned(id, visible_pinned, delta)) return;
    } catch (const std::exception& e) {
        message(std::string("Failed to save: ") + e.what(), true);
        return;
    }
    catalog_ = std::make_unique<Catalog>(config_, options_.state_path);
    render(id);
}

void Launcher::toggle_pin(const AppEntry* entry_ptr) {
    AppEntry entry;
    if (entry_ptr) {
        entry = *entry_ptr;
    } else {
        const AppEntry* sel = selected_app();
        if (!sel) return;
        entry = *sel;
    }
    bool next_pinned = !entry.pinned;
    try {
        AppSettingsUpdate u;
        u.pinned = next_pinned;
        config_.update_app(entry.id, u);
    } catch (const std::exception& e) {
        message(std::string("Failed to save: ") + e.what(), true);
        return;
    }
    catalog_ = std::make_unique<Catalog>(config_, options_.state_path);
    render(entry.id);
}

void Launcher::change_visibility(const AppEntry& entry, bool hidden) {
    std::string id = entry.id;
    std::string name = entry.name;
    try {
        if (hidden) config_.hide(id);
        else config_.unhide(id);
    } catch (const std::exception& e) {
        message(std::string("Failed to save: ") + e.what(), true);
        return;
    }
    catalog_ = std::make_unique<Catalog>(config_, options_.state_path);
    render(id);
    message(hidden ? (name + " hidden · Ctrl+Shift+H") : (name + " restored to search"));
}

void Launcher::edit_app(const AppEntry* entry_ptr) {
    AppEntry entry;
    if (entry_ptr) {
        entry = *entry_ptr;
    } else {
        const AppEntry* sel = selected_app();
        if (!sel) return;
        entry = *sel;
    }

    if (view_ != "app_edit") {
        remember(entry.id);
    }
    set_view("app_edit", "App Settings");
    editing_id_ = entry.id;

    GtkWidget* form = make_box(GTK_ORIENTATION_VERTICAL, 0, "app-editor");
    GtkWidget* heading = make_box(GTK_ORIENTATION_HORIZONTAL, 14, "editor-card");
    GtkWidget* image = icons::create_app_icon_widget(entry, theme::kAppIconSize);
    add_css_class(image, "app-icon");
    gtk_box_pack_start(GTK_BOX(heading), image, FALSE, FALSE, 0);

    std::string orig_name = entry.original_name.empty() ? entry.name : entry.original_name;
    GtkWidget* head_texts = make_box(GTK_ORIENTATION_VERTICAL, 1);
    gtk_widget_set_valign(head_texts, GTK_ALIGN_CENTER);
    GtkWidget* title = make_label(orig_name, "app-title", 0.0f, true);
    gtk_box_pack_start(GTK_BOX(head_texts), title, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(head_texts), make_label(entry.id, "app-detail", 0.0f, true), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(heading), head_texts, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(form), heading, FALSE, FALSE, 0);

    AppOverride values = config_.app_settings(entry.id);
    editor_fields_.clear();

    auto add_text_field = [&](GtkWidget* parent, const char* key, const char* label_txt, const std::string& ph,
                              int max_len, const std::string& initial, const char* tooltip = nullptr) {
        GtkWidget* row = make_box(GTK_ORIENTATION_HORIZONTAL, 14, "editor-row");
        GtkWidget* caption = make_label(label_txt, "subtitle");
        gtk_widget_set_size_request(caption, 96, -1);
        gtk_box_pack_start(GTK_BOX(row), caption, FALSE, FALSE, 0);

        GtkWidget* field = smooth_text(gtk_entry_new());
        if (AtkObject* acc = gtk_widget_get_accessible(field)) atk_object_set_name(acc, label_txt);
        add_css_class(field, "preference-entry");
        gtk_entry_set_width_chars(GTK_ENTRY(field), 1);
        gtk_entry_set_max_width_chars(GTK_ENTRY(field), 1);
        gtk_entry_set_max_length(GTK_ENTRY(field), max_len);
        gtk_widget_set_hexpand(field, TRUE);
        gtk_entry_set_placeholder_text(GTK_ENTRY(field), ph.c_str());
        gtk_entry_set_text(GTK_ENTRY(field), initial.c_str());
        if (tooltip) gtk_widget_set_tooltip_text(field, tooltip);
        auto on_act = +[](GtkEntry*, gpointer data) { static_cast<Launcher*>(data)->save_app(); };
        g_signal_connect(field, "activate", G_CALLBACK(on_act), this);

        gtk_box_pack_start(GTK_BOX(row), field, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(parent), row, FALSE, FALSE, 0);
        editor_fields_[key] = field;
    };

    std::string aliases_joined;
    for (size_t i = 0; i < values.aliases.size(); ++i) {
        if (i > 0) aliases_joined += ", ";
        aliases_joined += values.aliases[i];
    }

    add_text_field(form, "name", "Title", orig_name, 200, values.name.empty() ? orig_name : values.name);
    add_text_field(form, "subtitle", "Subtitle", "Automatic by category", 200, values.subtitle);

    // Icon field with live preview + file chooser button
    {
        GtkWidget* row = make_box(GTK_ORIENTATION_HORIZONTAL, 14, "editor-row");
        GtkWidget* caption = make_label("Icon", "subtitle");
        gtk_widget_set_size_request(caption, 96, -1);
        gtk_box_pack_start(GTK_BOX(row), caption, FALSE, FALSE, 0);

        GtkWidget* input_box = make_box(GTK_ORIENTATION_HORIZONTAL, 6);
        GtkWidget* field = smooth_text(gtk_entry_new());
        if (AtkObject* acc = gtk_widget_get_accessible(field)) atk_object_set_name(acc, "Icon");
        add_css_class(field, "preference-entry");
        gtk_entry_set_width_chars(GTK_ENTRY(field), 1);
        gtk_entry_set_max_width_chars(GTK_ENTRY(field), 1);
        gtk_entry_set_max_length(GTK_ENTRY(field), 4096);
        gtk_widget_set_hexpand(field, TRUE);
        gtk_entry_set_placeholder_text(GTK_ENTRY(field), "Theme icon name or SVG / PNG path");
        gtk_entry_set_text(GTK_ENTRY(field), values.icon.c_str());
        auto on_act = +[](GtkEntry*, gpointer data) { static_cast<Launcher*>(data)->save_app(); };
        g_signal_connect(field, "activate", G_CALLBACK(on_act), this);

        // Live-update top card icon preview as user edits or picks an icon
        struct IconPreviewCtx {
            GtkWidget* preview;
            AppEntry base_entry;
        };
        auto* pctx = new IconPreviewCtx{image, entry};
        if (pctx->base_entry.icon) g_object_ref(pctx->base_entry.icon);
        auto on_icon_changed = +[](GtkEditable* editable, gpointer data) {
            auto* c = static_cast<IconPreviewCtx*>(data);
            const char* raw = gtk_entry_get_text(GTK_ENTRY(editable));
            std::string ov = utf8::trim(raw ? raw : "");
            AppEntry updated = c->base_entry;
            updated.icon_override = ov;
            GIcon* custom_icon = nullptr;
            if (!ov.empty()) {
                if (ov.find('/') != std::string::npos || ov[0] == '~') {
                    std::string expanded = shlex::expand_user(ov);
                    std::filesystem::path p(expanded);
                    if (p.is_relative()) p = std::filesystem::path(shlex::expand_user("~")) / p;
                    GFile* gf = g_file_new_for_path(p.c_str());
                    custom_icon = g_file_icon_new(gf);
                    g_object_unref(gf);
                } else {
                    custom_icon = g_themed_icon_new(ov.c_str());
                }
                updated.icon = custom_icon;
            }
            icons::update_app_icon_widget(c->preview, updated);
            if (custom_icon) g_object_unref(custom_icon);
        };
        auto destroy_pctx = +[](gpointer data, GClosure*) {
            auto* c = static_cast<IconPreviewCtx*>(data);
            if (c->base_entry.icon) g_object_unref(c->base_entry.icon);
            delete c;
        };
        g_signal_connect_data(field, "changed", G_CALLBACK(on_icon_changed), pctx, destroy_pctx,
                              static_cast<GConnectFlags>(0));

        GtkWidget* browse = make_icon_button(
            "folder", "Choose SVG / PNG icon",
            [this, field]() {
                GtkWidget* dialog = gtk_file_chooser_dialog_new(
                    "Choose Icon", GTK_WINDOW(window_), GTK_FILE_CHOOSER_ACTION_OPEN,
                    "Cancel", GTK_RESPONSE_CANCEL, "Select", GTK_RESPONSE_ACCEPT, nullptr);
                GtkFileFilter* filter = gtk_file_filter_new();
                gtk_file_filter_set_name(filter, "Icons (SVG, PNG, WebP)");
                gtk_file_filter_add_pattern(filter, "*.svg");
                gtk_file_filter_add_pattern(filter, "*.png");
                gtk_file_filter_add_pattern(filter, "*.webp");
                gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dialog), filter);
                auto icons_dir = ipc::resolve_user_icons_dir();
                std::error_code ec;
                if (!std::filesystem::is_directory(icons_dir, ec)) {
                    icons_dir = ipc::resolve_assets_dir();
                }
                if (!icons_dir.empty() && std::filesystem::is_directory(icons_dir, ec)) {
                    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dialog), icons_dir.c_str());
                }
                if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
                    if (char* chosen = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog))) {
                        gtk_entry_set_text(GTK_ENTRY(field), chosen);
                        g_free(chosen);
                    }
                }
                gtk_widget_destroy(dialog);
            },
            "choice", 16);

        gtk_box_pack_start(GTK_BOX(input_box), field, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(input_box), browse, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), input_box, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(form), row, FALSE, FALSE, 0);
        editor_fields_["icon"] = field;
    }

    GtkWidget* toggles = make_box(GTK_ORIENTATION_VERTICAL, 0, "editor-group");
    auto add_switch = [&](const char* key, const char* label_txt, bool active) {
        GtkWidget* row = make_box(GTK_ORIENTATION_HORIZONTAL, 14, "editor-toggle-row");
        gtk_box_pack_start(GTK_BOX(row), make_label(label_txt, "subtitle"), TRUE, TRUE, 0);
        GtkWidget* sw = gtk_switch_new();
        if (AtkObject* acc = gtk_widget_get_accessible(sw)) atk_object_set_name(acc, label_txt);
        gtk_widget_set_valign(sw, GTK_ALIGN_CENTER);
        add_css_class(sw, "editor-toggle");
        gtk_switch_set_active(GTK_SWITCH(sw), active ? TRUE : FALSE);
        gtk_box_pack_end(GTK_BOX(row), sw, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(toggles), row, FALSE, FALSE, 0);
        editor_fields_[key] = sw;
    };
    add_switch("pinned", "Pin", values.pinned);
    gtk_box_pack_start(GTK_BOX(toggles), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 0);
    add_switch("hidden", "Hide", values.hidden);
    gtk_box_pack_start(GTK_BOX(form), toggles, FALSE, FALSE, 0);

    GtkWidget* advanced = gtk_expander_new("More");
    GtkWidget* more = make_box(GTK_ORIENTATION_VERTICAL, 0, "editor-advanced");
    add_text_field(more, "aliases", "Aliases", "web, browser, work", 4096, aliases_joined,
                   "Separate search keywords with commas");
    add_text_field(more, "command", "Command", entry.executable.empty() ? "Default command" : entry.executable, 4096,
                   values.command, "Executable and launch arguments");
    add_text_field(more, "cwd", "Working dir", "Application default", 4096, values.cwd);

    GtkWidget* term_row = make_box(GTK_ORIENTATION_HORIZONTAL, 14, "editor-row");
    GtkWidget* term_cap = make_label("Terminal", "subtitle");
    gtk_widget_set_size_request(term_cap, 96, -1);
    gtk_box_pack_start(GTK_BOX(term_row), term_cap, FALSE, FALSE, 0);
    GtkWidget* term = gtk_combo_box_text_new();
    if (AtkObject* acc = gtk_widget_get_accessible(term)) atk_object_set_name(acc, "Terminal");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(term), "inherit", "Application default");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(term), "true", "Run in terminal");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(term), "false", "No terminal");
    const char* active_id = !values.terminal.has_value() ? "inherit" : (*values.terminal ? "true" : "false");
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(term), active_id);
    gtk_widget_set_hexpand(term, TRUE);
    gtk_box_pack_start(GTK_BOX(term_row), term, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(more), term_row, FALSE, FALSE, 0);
    editor_fields_["terminal"] = term;

    gtk_container_add(GTK_CONTAINER(advanced), more);
    gtk_box_pack_start(GTK_BOX(form), advanced, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(content_), form, FALSE, FALSE, 0);

    message("");
    gtk_widget_show_all(content_);
    if (GtkAdjustment* vadj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(content_scroller_))) {
        gtk_adjustment_set_value(vadj, 0.0);
    }
    gtk_entry_grab_focus_without_selecting(GTK_ENTRY(editor_fields_["name"]));
    gtk_editable_set_position(GTK_EDITABLE(editor_fields_["name"]), -1);
}

void Launcher::save_app() {
    if (view_ != "app_edit") return;
    auto text_of = [&](const char* key) {
        const char* t = gtk_entry_get_text(GTK_ENTRY(editor_fields_.at(key)));
        return utf8::trim(t ? t : "");
    };

    AppSettingsUpdate update;
    update.name = text_of("name");
    update.subtitle = text_of("subtitle");
    update.command = text_of("command");
    update.cwd = text_of("cwd");
    update.icon = text_of("icon");

    std::vector<std::string> aliases;
    std::string raw_aliases = text_of("aliases");
    size_t start = 0;
    while (start <= raw_aliases.size()) {
        size_t sep = raw_aliases.find_first_of(",;", start);
        std::string_view part = (sep == std::string::npos) ? std::string_view(raw_aliases).substr(start)
                                                           : std::string_view(raw_aliases).substr(start, sep - start);
        std::string trimmed = utf8::trim(part);
        if (!trimmed.empty()) aliases.push_back(std::move(trimmed));
        if (sep == std::string::npos) break;
        start = sep + 1;
    }
    update.aliases = std::move(aliases);
    update.hidden = gtk_switch_get_active(GTK_SWITCH(editor_fields_.at("hidden"))) != FALSE;
    update.pinned = gtk_switch_get_active(GTK_SWITCH(editor_fields_.at("pinned"))) != FALSE;

    const char* term_id = gtk_combo_box_get_active_id(GTK_COMBO_BOX(editor_fields_.at("terminal")));
    std::string term_str = term_id ? term_id : "inherit";
    if (term_str == "inherit") update.terminal = std::optional<bool>(std::nullopt);
    else update.terminal = std::optional<bool>(term_str == "true");

    try {
        config_.update_app(editing_id_, update);
    } catch (const std::exception& e) {
        std::string msg = e.what();
        auto nl = msg.find('\n');
        if (nl != std::string::npos) msg = msg.substr(0, nl);
        auto colon = msg.find(": ");
        if (colon != std::string::npos) msg = msg.substr(colon + 2);
        message("Not saved: " + msg, true);
        return;
    }
    catalog_ = std::make_unique<Catalog>(config_, options_.state_path);
    back();
    message("Application settings saved");
}

void Launcher::reset_app() {
    if (view_ != "app_edit") return;
    std::string app_id = editing_id_;
    try {
        config_.reset_app(app_id);
    } catch (const std::exception& e) {
        message(std::string("Failed to reset: ") + e.what(), true);
        return;
    }
    catalog_ = std::make_unique<Catalog>(config_, options_.state_path);
    auto all_apps = catalog_->all(/*include_hidden=*/true);
    for (const auto& item : all_apps) {
        if (item.id == app_id) {
            edit_app(&item);
            return;
        }
    }
    back();
}

void Launcher::reset_settings() {
    if (view_ != "settings") return;
    try {
        config_.reset_appearance();
    } catch (const std::exception& e) {
        message(std::string("Failed to reset: ") + e.what(), true);
        return;
    }
    apply_theme();
    view_.clear();
    settings(/*remember_trail=*/false);
}

void Launcher::settings(bool remember_trail) {
    if (view_ == "settings") return;
    if (remember_trail) {
        if (view_ == "app_edit") back();
        remember();
    }
    set_view("settings", "Settings");

    GtkWidget* container = make_box(GTK_ORIENTATION_VERTICAL, 0, "settings");
    WindowConfig w = config_.window();

    // Group 1: Appearance & Behavior (Theme dropdown, Position dropdown, Focus toggle)
    GtkWidget* appearance = make_box(GTK_ORIENTATION_VERTICAL, 0, "settings-group");

    // Theme dropdown
    {
        GtkWidget* row = make_box(GTK_ORIENTATION_HORIZONTAL, 14, "settings-row");
        gtk_box_pack_start(GTK_BOX(row), make_label("Theme", "subtitle"), TRUE, TRUE, 0);

        GtkWidget* combo = gtk_combo_box_text_new();
        add_css_class(combo, "settings-combo");
        gtk_widget_set_size_request(combo, 200, -1);
        if (AtkObject* acc = gtk_widget_get_accessible(combo)) atk_object_set_name(acc, "Theme");

        std::string active_id = theme::detect_preset_id(config_.theme());
        for (const auto& preset : theme::presets()) {
            gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), preset.id.c_str(), preset.name.c_str());
        }
        if (active_id == "custom") {
            gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), "custom", "Custom");
        }
        gtk_combo_box_set_active_id(GTK_COMBO_BOX(combo), active_id.c_str());

        auto on_theme_changed = +[](GtkComboBox* box, gpointer data) {
            const char* id = gtk_combo_box_get_active_id(box);
            if (id && std::string_view(id) != "custom") {
                static_cast<Launcher*>(data)->update_theme_preset(id);
            }
        };
        g_signal_connect(combo, "changed", G_CALLBACK(on_theme_changed), this);
        gtk_box_pack_end(GTK_BOX(row), combo, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(appearance), row, FALSE, FALSE, 0);
    }

    gtk_box_pack_start(GTK_BOX(appearance), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 0);

    // Close on focus loss switch
    {
        GtkWidget* row = make_box(GTK_ORIENTATION_HORIZONTAL, 14, "settings-row");
        gtk_box_pack_start(GTK_BOX(row), make_label("Close on focus loss", "subtitle"), TRUE, TRUE, 0);
        GtkWidget* sw = gtk_switch_new();
        if (AtkObject* acc = gtk_widget_get_accessible(sw)) atk_object_set_name(acc, "Close on focus loss");
        gtk_widget_set_valign(sw, GTK_ALIGN_CENTER);
        add_css_class(sw, "editor-toggle");
        gtk_switch_set_active(GTK_SWITCH(sw), w.close_on_focus_loss ? TRUE : FALSE);
        auto on_sw = +[](GtkSwitch*, gboolean state, gpointer data) -> gboolean {
            static_cast<Launcher*>(data)->update_setting_bool("close_on_focus_loss", state != FALSE);
            return FALSE;
        };
        g_signal_connect(sw, "state-set", G_CALLBACK(on_sw), this);
        gtk_box_pack_end(GTK_BOX(row), sw, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(appearance), row, FALSE, FALSE, 0);
    }

    gtk_box_pack_start(GTK_BOX(container), appearance, FALSE, FALSE, 0);

    // Group 2: Layout sliders
    GtkWidget* layout = make_box(GTK_ORIENTATION_VERTICAL, 0, "settings-group");
    struct SliderSpec {
        const char* title;
        const char* key;
        double lo;
        double hi;
        double step;
        double current;
        bool is_float;
    };
    SliderSpec sliders[] = {
        {"Width", "width", 440, 1400, 10, static_cast<double>(w.width), false},
        {"Radius", "radius", 0, 40, 1, static_cast<double>(w.radius), false},
        {"Opacity", "opacity", 0.5, 1.0, 0.01, w.opacity, true},
        {"Rows", "rows", 3, 12, 1, static_cast<double>(w.rows), false},
    };
    for (size_t i = 0; i < 4; ++i) {
        const auto& s = sliders[i];
        GtkWidget* row = make_box(GTK_ORIENTATION_HORIZONTAL, 14, "settings-slider-row");
        GtkWidget* caption = make_label(s.title, "subtitle");
        gtk_widget_set_size_request(caption, 86, -1);
        gtk_box_pack_start(GTK_BOX(row), caption, FALSE, FALSE, 0);

        GtkWidget* scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, s.lo, s.hi, s.step);
        gtk_range_set_value(GTK_RANGE(scale), s.current);
        gtk_scale_set_draw_value(GTK_SCALE(scale), FALSE);
        gtk_scale_set_digits(GTK_SCALE(scale), s.is_float ? 2 : 0);
        if (AtkObject* acc = gtk_widget_get_accessible(scale)) atk_object_set_name(acc, s.title);

        GtkWidget* val_label = make_label(format_setting(s.key, s.current), "scale-value", 1.0f);
        gtk_widget_set_size_request(val_label, 52, -1);

        struct ScaleCtx {
            Launcher* self;
            std::string key;
            GtkWidget* label;
            bool is_float;
        };
        auto* ctx = new ScaleCtx{this, s.key, val_label, s.is_float};
        auto on_val_changed = +[](GtkRange* range, gpointer data) {
            auto* c = static_cast<ScaleCtx*>(data);
            double v = gtk_range_get_value(range);
            if (c->is_float) {
                double rounded = std::round(v * 100.0) / 100.0;
                gtk_label_set_text(GTK_LABEL(c->label), format_setting(c->key, rounded).c_str());
                c->self->update_setting_double("window", c->key, rounded);
            } else {
                int rounded = static_cast<int>(std::lround(v));
                gtk_label_set_text(GTK_LABEL(c->label), format_setting(c->key, rounded).c_str());
                c->self->update_setting_int("window", c->key, rounded);
            }
        };
        auto destroy_ctx = +[](gpointer data, GClosure*) { delete static_cast<ScaleCtx*>(data); };
        g_signal_connect_data(scale, "value-changed", G_CALLBACK(on_val_changed), ctx, destroy_ctx,
                              static_cast<GConnectFlags>(0));

        gtk_box_pack_start(GTK_BOX(row), scale, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(row), val_label, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(layout), row, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(container), layout, FALSE, FALSE, 0);

    // Group 3: App management actions
    GtkWidget* actions = make_box(GTK_ORIENTATION_HORIZONTAL, 10, "settings-actions");
    gtk_box_set_homogeneous(GTK_BOX(actions), TRUE);
    gtk_box_pack_start(GTK_BOX(actions), make_text_button("All applications", [this]() { app_manager(); }, "choice"), TRUE,
                       TRUE, 0);
    gtk_box_pack_start(GTK_BOX(actions), make_text_button("Hidden applications", [this]() { hidden_view(); }, "choice"),
                       TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(container), actions, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(content_), container, FALSE, FALSE, 0);
    message("");
    gtk_widget_show_all(content_);
}

void Launcher::update_setting_int(std::string_view /*section*/, std::string_view key, int value) {
    try {
        config_.set_window_int(key, value);
    } catch (const std::exception& e) {
        message(std::string("Failed to save: ") + e.what(), true);
        return;
    }
    apply_theme();
}

void Launcher::update_setting_double(std::string_view /*section*/, std::string_view key, double value) {
    try {
        config_.set_window_double(key, value);
    } catch (const std::exception& e) {
        message(std::string("Failed to save: ") + e.what(), true);
        return;
    }
    apply_theme();
}

void Launcher::update_setting_string(std::string_view key, std::string value) {
    try {
        config_.set_window_string(key, std::move(value));
    } catch (const std::exception& e) {
        message(std::string("Failed to save: ") + e.what(), true);
        return;
    }
    apply_theme();
}

void Launcher::update_setting_bool(std::string_view key, bool value) {
    try {
        config_.set_window_bool(key, value);
    } catch (const std::exception& e) {
        message(std::string("Failed to save: ") + e.what(), true);
        return;
    }
    apply_theme();
}

void Launcher::update_theme_preset(std::string_view preset_id) {
    const auto* preset = theme::find_preset(preset_id);
    if (!preset) return;
    try {
        config_.set_theme(preset->colors);
    } catch (const std::exception& e) {
        message(std::string("Failed to save: ") + e.what(), true);
        return;
    }
    apply_theme();
}

bool Launcher::handle_key_press(guint keyval, GdkModifierType state, guint16 hardware_keycode) {
    const char* raw_name = gdk_keyval_name(keyval);
    std::string key = raw_name ? raw_name : "";
    std::string key_low = utf8::casefold(key);
    bool ctrl = (state & GDK_CONTROL_MASK) != 0;
    bool shift = (state & GDK_SHIFT_MASK) != 0;
    bool alt = (state & GDK_MOD1_MASK) != 0;

    if (key == "Escape") {
        hide();
    } else if (alt && key == "Left") {
        back();
    } else if (view_ == "app_edit") {
        if (ctrl && (key_low == "s" || hardware_keycode == 39)) {
            save_app();
        } else {
            return false;
        }
    } else if (ctrl && (key == "comma" || hardware_keycode == 59)) {
        settings();
    } else if (view_ == "settings") {
        return false;
    } else if (key == "F2" || (ctrl && (key_low == "e" || hardware_keycode == 26))) {
        if (ctrl && shift) app_manager();
        else edit_app();
    } else if (ctrl && (key_low == "p" || hardware_keycode == 33)) {
        if (view_ == "main" && !results_.empty()) toggle_pin();
    } else if (ctrl && (key_low == "h" || hardware_keycode == 43)) {
        if (shift) {
            hidden_view();
        } else if (view_ != "hidden") {
            if (const AppEntry* sel = selected_app()) {
                AppEntry copy = *sel;
                change_visibility(copy, true);
            }
        }
    } else if (key == "Tab" || key == "ISO_Left_Tab") {
        if (view_ != "main") back();
        else move_selection((shift || key == "ISO_Left_Tab") ? -1 : 1);
    } else if (key == "Down" || key == "Up") {
        if ((ctrl || alt) && view_ == "main") {
            move_pin(key == "Down" ? 1 : -1);
        } else {
            move_selection(key == "Down" ? 1 : -1);
        }
    } else if (key == "Return" || key == "KP_Enter") {
        activate();
    } else {
        return false;
    }
    return true;
}

}  // namespace lyst
