#include "theme.hpp"
#include "common/utf8.hpp"

#include <algorithm>
#include <cstdio>
#include <sstream>

namespace lyst::theme {

const std::vector<ThemePreset>& presets() {
    static const std::vector<ThemePreset> kPresets = {
        {"graphite-lavender", "Graphite Lavender",
         {"#14121b", "#1c1926", "#35303f", "#e4dfed", "#a49caf", "#b7afc4",
          "#c4b5fd", "#393340", "#302b3c", "#a5c9ad", "#ef9aa9"}},
        {"graphite-sage", "Graphite Sage",
         {"#121816", "#19221f", "#2d3a35", "#dfebe7", "#96aaa3", "#aec2bb",
          "#a5c9ba", "#32403b", "#26332e", "#a5c9ad", "#ef9aa9"}},
        {"graphite-ice", "Graphite Ice",
         {"#11151c", "#181e28", "#2b3444", "#dfe7f2", "#95a2b8", "#aebbd0",
          "#a9c8e6", "#303a4b", "#242d3c", "#a5c9ad", "#ef9aa9"}},
        {"catppuccin-mocha", "Catppuccin Mocha",
         {"#1e1e2e", "#262637", "#313244", "#cdd6f4", "#9399b2", "#bac2de",
          "#cba6f7", "#45475a", "#2b2c3d", "#a6e3a1", "#f38ba8"}},
        {"nord", "Nord",
         {"#242933", "#2e3440", "#3b4252", "#eceff4", "#9aa5b8", "#d8dee9",
          "#88c0d0", "#434c5e", "#353c4a", "#a3be8c", "#bf616a"}},
        {"tokyo-night", "Tokyo Night",
         {"#1a1b26", "#222436", "#2f334d", "#c0caf5", "#787c99", "#a9b1d6",
          "#7aa2f7", "#3b4261", "#292e42", "#9ece6a", "#f7768e"}},
        {"rose-pine", "Rosé Pine",
         {"#191724", "#1f1d2e", "#26233a", "#e0def4", "#908caa", "#c4a7e7",
          "#ebbcba", "#403d52", "#2a273f", "#9ccfd8", "#eb6f92"}},
    };
    return kPresets;
}

const ThemePreset* find_preset(std::string_view id) {
    for (const auto& p : presets()) {
        if (p.id == id) return &p;
    }
    return nullptr;
}

std::string detect_preset_id(const ThemeConfig& cur) {
    auto eq = [](std::string_view a, std::string_view b) { return utf8::casefold(a) == utf8::casefold(b); };
    for (const auto& p : presets()) {
        const auto& c = p.colors;
        if (eq(cur.background, c.background) && eq(cur.surface, c.surface) && eq(cur.selection, c.selection) &&
            eq(cur.text, c.text) && eq(cur.accent, c.accent) && eq(cur.border, c.border)) {
            return p.id;
        }
    }
    return "custom";
}

std::string stylesheet(const WindowConfig& w, const ThemeConfig& t) {
    int font = w.font_size;
    int small = std::max(12, std::min(14, font - 2));
    int ctrl = std::min(15, font);
    int inset = w.padding / 2;
    int row_padding = w.padding - inset;
    int radius = (w.radius == 0) ? 0 : std::max(4, std::min(8, w.radius - 6));
    int header_left = std::max(0, w.padding - kHeaderOffset);
    int header_right = std::max(0, inset);
    int footer_left = inset + 6;
    int footer_right = inset;

    char opacity_buf[32];
    std::snprintf(opacity_buf, sizeof(opacity_buf), "%.4g", w.opacity);

    std::ostringstream css;
    css << "#lyst { background: transparent; color: " << t.text << "; font-size: " << font << "px; }\n"
        << "#lyst, #lyst * {\n"
        << "    font-family: \"" << w.font << "\", \"JetBrainsMono Nerd Font\", sans-serif;\n"
        << "    text-shadow: none;\n"
        << "}\n"
        << "#lyst #panel {\n"
        << "    background: alpha(" << t.background << ", " << opacity_buf << ");\n"
        << "    border: 1px solid " << t.border << ";\n"
        << "    border-radius: " << w.radius << "px;\n"
        << "}\n"
        << "#lyst .header {\n"
        << "    padding: 12px " << header_right << "px 12px " << header_left << "px;\n"
        << "    min-height: " << kHeaderIconSize << "px;\n"
        << "}\n"
        << "#lyst .header-title { font-size: " << (ctrl + 1) << "px; font-weight: 500; }\n"
        << "#lyst .search-icon { color: " << t.secondary << "; }\n"
        << "#lyst entry {\n"
        << "    color: " << t.text << "; background: transparent; border: none; box-shadow: none;\n"
        << "    padding: 0; min-height: 28px; caret-color: " << t.accent << "; font-size: " << (font + 2) << "px;\n"
        << "}\n"
        << "#lyst entry selection { background: " << t.selection << "; color: " << t.text << "; }\n"
        << "#lyst .placeholder { color: " << t.muted << "; font-size: " << (font + 2) << "px; }\n"
        << "#lyst separator { background: " << t.border << "; min-height: 1px; opacity: 0.48; }\n"
        << "#lyst button {\n"
        << "    color: " << t.secondary << "; background: transparent; border: none; box-shadow: none;\n"
        << "    border-radius: " << radius << "px; padding: 7px; min-height: 0; min-width: 0;\n"
        << "    outline-color: " << t.accent << "; outline-offset: -1px;\n"
        << "}\n"
        << "#lyst button:hover { color: " << t.text << "; background: " << t.hover << "; }\n"
        << "#lyst button:active { background: " << t.selection << "; }\n"
        << "#lyst button.icon-button:hover { color: " << t.accent << "; }\n"
        << "#lyst scrolledwindow, #lyst viewport, #lyst list,\n"
        << "#lyst scrolledwindow overshoot, #lyst scrolledwindow undershoot {\n"
        << "    border: none; border-radius: 0; background: transparent; box-shadow: none;\n"
        << "}\n"
        << "#lyst .body-viewport { padding: 10px 0; }\n"
        << "#lyst .content { padding: 0 " << inset << "px; }\n"
        << "#lyst row {\n"
        << "    border-radius: " << radius << "px; padding: 0; margin: 0; background: transparent;\n"
        << "    outline: none; border: none; transition: none;\n"
        << "}\n"
        << "#lyst row:selected {\n"
        << "    background: " << t.selection << ";\n"
        << "    box-shadow: inset 0 0 0 1px alpha(" << t.accent << ", 0.16);\n"
        << "}\n"
        << "#lyst .result { padding: 0 " << row_padding << "px; min-height: " << result_height(w) << "px; }\n"
        << "#lyst .app-icon { color: " << t.secondary << "; }\n"
        << "#lyst row:selected .app-icon, #lyst .pin { color: " << t.accent << "; }\n"
        << "#lyst .app-title { color: " << t.text << "; font-size: " << font << "px; font-weight: 500; }\n"
        << "#lyst .calc-title { color: " << t.text << "; font-size: " << (font + 1) << "px; font-weight: 600; }\n"
        << "#lyst .app-detail, #lyst .hint { color: " << t.muted << "; font-size: " << small << "px; }\n"
        << "#lyst row:selected .app-detail { color: " << t.secondary << "; }\n"
        << "#lyst .row-enter { opacity: 0; color: " << t.accent << "; padding: 7px; margin-right: -7px; }\n"
        << "#lyst row:selected .row-enter { opacity: 0.55; }\n"
        << "#lyst row:hover .row-enter { opacity: 0; }\n"
        << "#lyst .app-config { opacity: 0; padding: 7px; margin-right: -7px; }\n"
        << "#lyst row:hover .app-config { opacity: 1; }\n"
        << "#lyst .app-config:hover { color: " << t.accent << "; background: " << t.surface << "; }\n"
        << "#lyst .footer { padding: 10px " << footer_right << "px 10px " << footer_left << "px; min-height: 34px; }\n"
        << "#lyst .shortcut {\n"
        << "    color: " << t.muted << "; background: transparent; border: none;\n"
        << "    padding: 5px 6px 5px 8px; font-size: " << small << "px; font-weight: 400;\n"
        << "    border-radius: " << radius << "px;\n"
        << "}\n"
        << "#lyst .shortcut:hover { color: " << t.text << "; background: alpha(" << t.hover << ", 0.8); }\n"
        << "#lyst .key {\n"
        << "    color: " << t.muted << "; background: alpha(" << t.selection << ", 0.72);\n"
        << "    border: none; border-radius: 4px;\n"
        << "    min-height: 19px; min-width: 21px; padding: 0 5px;\n"
        << "    font-size: " << (small - 2) << "px; font-weight: 500;\n"
        << "}\n"
        << "#lyst .shortcut:hover .key { color: " << t.accent << "; background: " << t.selection << "; }\n"
        << "#lyst .primary {\n"
        << "    color: " << t.background << "; background: " << t.accent << "; font-size: " << (small + 1) << "px;\n"
        << "    font-weight: 600; padding: 6px 16px; border-radius: " << radius << "px;\n"
        << "}\n"
        << "#lyst .primary:hover { background: shade(" << t.accent << ", 1.08); }\n"
        << "#lyst .ghost-button {\n"
        << "    color: " << t.secondary << "; background: transparent; border: 1px solid alpha(" << t.border << ", 0.85);\n"
        << "    border-radius: " << radius << "px; padding: 5px 14px; font-size: " << (small + 1) << "px;\n"
        << "    font-weight: 500; margin-right: 4px;\n"
        << "}\n"
        << "#lyst .ghost-button:hover { color: " << t.text << "; background: " << t.hover << "; }\n"
        << "#lyst .muted { color: " << t.muted << "; }\n"
        << "#lyst .subtitle { color: " << t.secondary << "; font-size: " << (small + 1) << "px; }\n"
        << "#lyst .error { color: " << t.error << "; }\n"
        << "#lyst .settings, #lyst .app-editor { padding: 2px 0 6px; }\n"
        << "#lyst .settings button, #lyst .app-editor button { font-size: " << (ctrl - 1) << "px; }\n"
        << "#lyst .settings-group {\n"
        << "    background: alpha(" << t.surface << ", 0.65); border: 1px solid alpha(" << t.border << ", 0.65);\n"
        << "    border-radius: " << radius << "px; padding: 2px 12px; margin-bottom: 10px;\n"
        << "}\n"
        << "#lyst .settings-row { padding: 6px 0; min-height: 28px; }\n"
        << "#lyst .settings-slider-row { padding: 3px 0; min-height: 28px; }\n"
        << "#lyst .settings-combo button { padding: 4px 10px; min-height: 20px; }\n"
        << "#lyst .settings-actions { margin-top: 2px; }\n"
        << "#lyst .settings-actions button { padding: 7px 12px; }\n"
        << "#lyst .editor-card {\n"
        << "    background: " << t.surface << "; border: 1px solid alpha(" << t.border << ", 0.85);\n"
        << "    border-radius: " << radius << "px; padding: 8px 12px; margin-bottom: 8px;\n"
        << "}\n"
        << "#lyst .editor-group {\n"
        << "    background: alpha(" << t.surface << ", 0.65); border: 1px solid alpha(" << t.border << ", 0.65);\n"
        << "    border-radius: " << radius << "px; padding: 1px 12px; margin-top: 8px;\n"
        << "}\n"
        << "#lyst .editor-row { padding: 3px 0; min-height: 30px; }\n"
        << "#lyst .editor-row .subtitle { padding-left: 6px; }\n"
        << "#lyst .editor-toggle-row { padding: 5px 0; min-height: 24px; }\n"
        << "#lyst .editor-advanced { padding-top: 6px; }\n"
        << "#lyst entry.preference-entry, #lyst combobox button, #lyst .choice {\n"
        << "    background: " << t.surface << "; border: 1px solid " << t.border << ";\n"
        << "    border-radius: " << radius << "px; font-size: " << ctrl << "px; color: " << t.text << ";\n"
        << "    padding: 5px 10px; min-height: 20px;\n"
        << "}\n"
        << "#lyst .choice:hover, #lyst combobox button:hover { background: " << t.hover << "; }\n"
        << "#lyst entry.preference-entry:focus, #lyst .choice:checked { border-color: " << t.accent << "; }\n"
        << "#lyst .choice:checked { background: " << t.selection << "; color: " << t.accent << "; }\n"
        << "#lyst .editor-toggle {\n"
        << "    background: " << t.surface << "; border: 1px solid " << t.border << "; border-radius: 14px;\n"
        << "    box-shadow: none; color: transparent;\n"
        << "}\n"
        << "#lyst .editor-toggle:checked { background: " << t.accent << "; }\n"
        << "#lyst .editor-toggle slider {\n"
        << "    background: " << t.secondary << "; border-radius: 12px; box-shadow: none;\n"
        << "    border: none; margin: 3px; min-width: 16px; min-height: 16px;\n"
        << "}\n"
        << "#lyst .editor-toggle:checked slider { background: " << t.background << "; }\n"
        << "#lyst expander { padding-top: 8px; margin-left: 4px; color: " << t.secondary << "; font-size: " << (small + 1) << "px; }\n"
        << "#lyst .scale-value { color: " << t.secondary << "; font-size: " << small << "px; }\n"
        << "#lyst scale { padding: 6px 8px; }\n"
        << "#lyst scale trough { background: " << t.selection << "; min-height: 4px; border: none; }\n"
        << "#lyst scale highlight { background: " << t.accent << "; border: none; }\n"
        << "#lyst scale slider {\n"
        << "    background: " << t.accent << "; min-width: 14px; min-height: 14px;\n"
        << "    border-radius: 50%; border: none; box-shadow: none; margin: -5px;\n"
        << "}\n"
        << "#lyst scrollbar { background: transparent; border: none; min-width: 4px; }\n"
        << "#lyst scrollbar slider { background: " << t.border << "; min-width: 4px; border-radius: 4px; }\n"
        << "#lyst scrollbar slider:hover { background: " << t.muted << "; }\n"
        << "menu {\n"
        << "    background: " << t.surface << "; color: " << t.text << ";\n"
        << "    border: 1px solid " << t.border << "; border-radius: " << radius << "px;\n"
        << "    padding: 4px; font-family: \"" << w.font << "\", sans-serif; font-size: " << ctrl << "px;\n"
        << "}\n"
        << "menu menuitem { padding: 6px 10px; border-radius: " << std::max(0, radius - 2) << "px; color: " << t.text << "; }\n"
        << "menu menuitem:hover { background: " << t.selection << "; color: " << t.accent << "; }\n";
    return css.str();
}

}  // namespace lyst::theme
