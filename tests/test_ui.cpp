#include "daemon/theme.hpp"
#include "daemon/ui.hpp"

#include <cairo.h>
#include <gdk/gdkkeysyms.h>
#include <pango/pango.h>

#include <chrono>
#include <filesystem>
#include <iostream>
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

struct TempDir {
    fs::path path;
    TempDir() {
        std::string tmpl = "/tmp/lyst-ui-test-XXXXXX";
        char* p = mkdtemp(tmpl.data());
        ASSERT(p != nullptr);
        path = p;
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

static void settle() {
    for (int i = 0; i < 4; ++i) {
        while (gtk_events_pending()) gtk_main_iteration_do(FALSE);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

static std::pair<int, int> window_size(lyst::Launcher& l) {
    settle();
    int w = 0, h = 0;
    gtk_window_get_size(GTK_WINDOW(l.window()), &w, &h);
    return {w, h};
}

static lyst::AppEntry synthetic(std::string id, std::string name) {
    lyst::AppEntry e;
    e.id = std::move(id);
    e.name = std::move(name);
    e.original_name = e.name;
    lyst::prepare_search_fields(e);
    return e;
}

static void collect_label_texts(GtkWidget* w, std::vector<std::string>& out) {
    if (GTK_IS_LABEL(w)) {
        const char* t = gtk_label_get_text(GTK_LABEL(w));
        if (t) out.emplace_back(t);
    }
    if (GTK_IS_CONTAINER(w)) {
        GList* children = gtk_container_get_children(GTK_CONTAINER(w));
        for (GList* l = children; l != nullptr; l = l->next) {
            collect_label_texts(GTK_WIDGET(l->data), out);
        }
        g_list_free(children);
    }
}

int main(int argc, char** argv) {
    using namespace lyst;

    // 1. Pure label & pluralization tests (run even without display)
    {
        AppEntry g;
        g.id = "game.desktop";
        g.name = "Game";
        g.categories = "Network;Game;";
        ASSERT(app_detail(g) == "Games");

        AppEntry im;
        im.id = "place.desktop";
        im.name = "Place";
        im.categories = "Network;InstantMessaging;";
        ASSERT(app_detail(im) == "Messaging");

        AppEntry sub;
        sub.id = "tool.desktop";
        sub.name = "Tool";
        sub.subtitle = "Work";
        ASSERT(app_detail(sub) == "Work");

        std::vector<std::pair<size_t, std::string>> plurals = {
            {0, "0 apps"}, {1, "1 app"}, {2, "2 apps"}, {11, "11 apps"}, {42, "42 apps"},
        };
        for (const auto& [n, expected] : plurals) {
            ASSERT(app_count(n) == expected);
        }
    }

    if (!gtk_init_check(&argc, &argv)) {
        std::cout << "test_ui: GTK display unavailable — pure label tests passed, skipping offscreen widget tests\n";
        return 0;
    }

    // 2. Geometry invariance across views, alignment, long queries, small width + large font, smooth fonts
    {
        TempDir dir;
        LauncherOptions opts;
        opts.config_path = dir.path / "config.toml";
        opts.state_path = dir.path / "apps.json";
        opts.offscreen = true;
        opts.monitor_apps = false;

        Launcher launcher(opts);
        launcher.set_visible_for_test(true);
        gtk_widget_show(launcher.window());
        settle();

        auto expected = window_size(launcher);
        ASSERT(expected.first == 640);
        ASSERT(expected.second > 400 && expected.second < 500);

        GtkAdjustment* vadj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(launcher.content_scroller()));
        auto w = launcher.config().window();
        ASSERT(static_cast<int>(gtk_adjustment_get_page_size(vadj)) == w.rows * w.row_height);

        // Switch through every view and confirm fixed geometry
        launcher.settings();
        ASSERT(window_size(launcher) == expected);
        launcher.hidden_view();
        ASSERT(window_size(launcher) == expected);
        launcher.back();
        ASSERT(window_size(launcher) == expected);
        launcher.app_manager();
        ASSERT(window_size(launcher) == expected);
        launcher.back();
        ASSERT(window_size(launcher) == expected);
        launcher.back();
        ASSERT(window_size(launcher) == expected);
        ASSERT(launcher.view() == "main");

        // Icon centers & text columns align with search & editor across paddings
        launcher.catalog().set_entries_for_test({
            synthetic("t3code.desktop", "T3 Code"),
            synthetic("org.telegram.desktop.desktop", "Telegram"),
        });

        auto left_x = [&](GtkWidget* widget) {
            gint x = 0, y = 0;
            gtk_widget_translate_coordinates(widget, launcher.frame(), 0, 0, &x, &y);
            return x;
        };
        auto centre_x = [&](GtkWidget* widget) {
            return left_x(widget) + gtk_widget_get_allocated_width(widget) / 2.0;
        };

        for (int padding : {24, 13}) {
            launcher.config().set_window_int("padding", padding);
            launcher.apply_theme();
            launcher.show_list();
            settle();
            int text_x = left_x(launcher.entry());
            double icon_x = centre_x(launcher.search_icon());
            ASSERT(left_x(launcher.placeholder()) == text_x);

            GList* rows = gtk_container_get_children(GTK_CONTAINER(launcher.listbox()));
            for (GList* l = rows; l != nullptr; l = l->next) {
                GtkWidget* inner = gtk_bin_get_child(GTK_BIN(l->data));
                GList* kids = gtk_container_get_children(GTK_CONTAINER(inner));
                GtkWidget* icon = GTK_WIDGET(kids->data);
                GtkWidget* texts = GTK_WIDGET(kids->next->data);
                ASSERT(centre_x(icon) == icon_x);
                ASSERT(left_x(texts) == text_x);
                ASSERT(left_x(texts) - left_x(icon) - gtk_widget_get_allocated_width(icon) == 16);
                ASSERT(gtk_widget_get_allocated_width(icon) == 26);
                g_list_free(kids);
            }
            g_list_free(rows);

            launcher.edit_app();
            settle();
            ASSERT(left_x(launcher.title()) == text_x);
            ASSERT(centre_x(launcher.back_button()) == icon_x);
            launcher.back();
        }
        launcher.config().set_window_int("padding", 24);
        launcher.apply_theme();

        // Long query and error do not resize panel
        expected = window_size(launcher);
        std::string long_q;
        for (int i = 0; i < 100; ++i) long_q += "unbroken-search-text";
        gtk_entry_set_text(GTK_ENTRY(launcher.entry()), long_q.c_str());
        launcher.message("Detailed error message " + long_q, true);
        ASSERT(window_size(launcher) == expected);
        ASSERT(!gtk_widget_get_visible(launcher.placeholder()));
        ASSERT(gtk_widget_get_visible(launcher.clear_button()));
        ASSERT(!gtk_widget_get_visible(launcher.open_button()));
        ASSERT(!gtk_widget_get_visible(launcher.edit_button()));
        gtk_button_clicked(GTK_BUTTON(launcher.clear_button()));
        ASSERT(gtk_widget_get_visible(launcher.placeholder()));
        ASSERT(!gtk_widget_get_visible(launcher.clear_button()));
        ASSERT(window_size(launcher) == expected);

        // Smooth glyph options applied
        for (GtkWidget* widget : {launcher.entry(), launcher.placeholder(), launcher.hints()}) {
            const cairo_font_options_t* opts_f = gtk_widget_get_font_options(widget);
            ASSERT(opts_f != nullptr);
            ASSERT(cairo_font_options_get_antialias(opts_f) == CAIRO_ANTIALIAS_GRAY);
            ASSERT(cairo_font_options_get_hint_metrics(opts_f) == CAIRO_HINT_METRICS_OFF);
            PangoContext* pctx = gtk_widget_get_pango_context(widget);
            ASSERT(pango_context_get_round_glyph_positions(pctx) == FALSE);
        }

        // Small width + large font keeps full rows and scrolls forms
        launcher.config().set_window_int("width", 440);
        launcher.config().set_window_int("rows", 3);
        launcher.config().set_window_int("row_height", 40);
        launcher.config().set_window_int("font_size", 24);
        launcher.apply_theme();
        launcher.show_list();
        auto small_size = window_size(launcher);
        ASSERT(small_size.first == 440);
        auto sw = launcher.config().window();
        ASSERT(static_cast<int>(gtk_adjustment_get_page_size(vadj)) == sw.rows * theme::result_height(sw));
        launcher.settings();
        ASSERT(window_size(launcher) == small_size);
        ASSERT(gtk_adjustment_get_upper(vadj) > gtk_adjustment_get_page_size(vadj));
    }

    // 3. Keyboard navigation, selection wrap, Russian hardware keycodes, right-click, launch & app editor
    {
        TempDir dir;
        LauncherOptions opts;
        opts.config_path = dir.path / "config.toml";
        opts.state_path = dir.path / "apps.json";
        opts.offscreen = true;
        opts.monitor_apps = false;

        Launcher launcher(opts);
        launcher.set_visible_for_test(true);
        gtk_widget_show(launcher.window());
        settle();

        std::vector<AppEntry> entries;
        for (int i = 0; i < 25; ++i) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "Test %02d", i);
            entries.push_back(synthetic(std::to_string(i) + ".desktop", buf));
        }
        launcher.catalog().set_entries_for_test(entries);
        gtk_entry_set_text(GTK_ENTRY(launcher.entry()), "Test");
        settle();

        // Wrap up -> 24.desktop, survives F2 -> Alt+Left, Ctrl+, -> Done
        launcher.handle_key_press(GDK_KEY_Up, static_cast<GdkModifierType>(0), 0);
        ASSERT(launcher.selected_id() == "24.desktop");
        launcher.handle_key_press(GDK_KEY_F2, static_cast<GdkModifierType>(0), 0);
        ASSERT(launcher.view() == "app_edit");
        launcher.handle_key_press(GDK_KEY_Left, GDK_MOD1_MASK, 0);
        settle();
        ASSERT(launcher.selected_id() == "24.desktop");
        launcher.handle_key_press(GDK_KEY_comma, GDK_CONTROL_MASK, 59);
        ASSERT(launcher.view() == "settings");
        gtk_button_clicked(GTK_BUTTON(launcher.done_button()));
        settle();
        ASSERT(launcher.selected_id() == "24.desktop");
        launcher.handle_key_press(GDK_KEY_Down, static_cast<GdkModifierType>(0), 0);
        ASSERT(launcher.selected_id() == "0.desktop");

        // Tab / Shift+Tab move selection
        launcher.handle_key_press(GDK_KEY_Tab, static_cast<GdkModifierType>(0), 0);
        ASSERT(launcher.selected_id() == "1.desktop");
        launcher.handle_key_press(GDK_KEY_ISO_Left_Tab, GDK_SHIFT_MASK, 0);
        ASSERT(launcher.selected_id() == "0.desktop");

        // Russian layout shortcuts via hardware keycodes (59 = comma, 26 = E)
        launcher.handle_key_press(GDK_KEY_Cyrillic_be, GDK_CONTROL_MASK, 59);
        ASSERT(launcher.view() == "settings");
        launcher.back();
        launcher.handle_key_press(GDK_KEY_Cyrillic_u,
                                  static_cast<GdkModifierType>(GDK_CONTROL_MASK | GDK_SHIFT_MASK), 26);
        ASSERT(launcher.view() == "app_manager");
        launcher.back();

        // Enter launches matched app and hides; unmatched query does not launch
        std::string launched_id;
        launcher.set_launch_hook([&](const AppEntry& e) { launched_id = e.id; });
        gtk_entry_set_text(GTK_ENTRY(launcher.entry()), "not-an-app-xyz");
        launcher.handle_key_press(GDK_KEY_Return, static_cast<GdkModifierType>(0), 0);
        ASSERT(launched_id.empty());
        ASSERT(launcher.visible());
        gtk_entry_set_text(GTK_ENTRY(launcher.entry()), "Test 00");
        launcher.handle_key_press(GDK_KEY_Return, static_cast<GdkModifierType>(0), 0);
        ASSERT(launched_id == "0.desktop");
        ASSERT(!launcher.visible());

        // App editor save, invalid command rejection, Tab stays in editor, Ctrl+S saves, no brand text
        launcher.set_visible_for_test(true);
        gtk_widget_show(launcher.window());
        launcher.catalog().set_entries_for_test({synthetic("google-chrome.desktop", "Google Chrome")});
        launcher.show_list();
        settle();
        auto edit_size = window_size(launcher);
        launcher.edit_app();
        ASSERT(launcher.view() == "app_edit");

        // No brand text anywhere in UI labels
        std::vector<std::string> texts;
        collect_label_texts(launcher.frame(), texts);
        for (const auto& t : texts) ASSERT(t != "Lyst" && t != "lyst" && t != "Луч" && t != "луч");

        // Tab & arrow keys stay with editor fields
        ASSERT(!launcher.handle_key_press(GDK_KEY_Tab, static_cast<GdkModifierType>(0), 0));
        ASSERT(launcher.view() == "app_edit");

        // Invalid command keeps editor open and shows error
        gtk_entry_set_text(GTK_ENTRY(launcher.editor_fields().at("command")), "tool \"unterminated");
        launcher.save_app();
        ASSERT(launcher.view() == "app_edit");
        ASSERT(std::string(gtk_label_get_text(GTK_LABEL(launcher.hints()))).starts_with("Not saved:"));

        // Fix command, edit name/aliases/pin/hide, save via Ctrl+S (Russian keycode 39)
        gtk_entry_set_text(GTK_ENTRY(launcher.editor_fields().at("command")), "");
        gtk_entry_set_text(GTK_ENTRY(launcher.editor_fields().at("name")), "My Browser");
        gtk_entry_set_text(GTK_ENTRY(launcher.editor_fields().at("aliases")), "web-work, work browser; web-work");
        gtk_switch_set_active(GTK_SWITCH(launcher.editor_fields().at("pinned")), TRUE);
        gtk_switch_set_active(GTK_SWITCH(launcher.editor_fields().at("hidden")), TRUE);
        ASSERT(launcher.handle_key_press(GDK_KEY_Cyrillic_yeru, GDK_CONTROL_MASK, 39));
        ASSERT(launcher.view() == "main");
        ASSERT(window_size(launcher) == edit_size);

        Config stored(opts.config_path);
        auto s = stored.app_settings("google-chrome.desktop");
        ASSERT(s.name == "My Browser");
        ASSERT((s.aliases == std::vector<std::string>{"web-work", "work browser"}));
        ASSERT(s.pinned == true && s.hidden == true);
        // Calculator evaluates math expressions, hides app actions, and Enter copies result
        launcher.set_visible_for_test(true);
        gtk_widget_show(launcher.window());
        launcher.show_list();
        std::string copied;
        launcher.set_copy_hook([&](const std::string& val) { copied = val; });
        gtk_entry_set_text(GTK_ENTRY(launcher.entry()), "1920 / 16 * 9");
        settle();
        ASSERT(launcher.calc_result().has_value());
        ASSERT(launcher.calc_result()->raw == "1080");
        ASSERT(!gtk_widget_get_visible(launcher.pin_button()));
        ASSERT(!gtk_widget_get_visible(launcher.edit_button()));
        ASSERT(gtk_widget_get_visible(launcher.open_button()));
        launcher.handle_key_press(GDK_KEY_Return, static_cast<GdkModifierType>(0), 0);
        ASSERT(copied == "1080");
        ASSERT(!launcher.visible());
    }

    std::cout << "test_ui: ALL PASSED\n";
    return 0;
}
