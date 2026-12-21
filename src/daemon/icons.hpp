#pragma once

#include "catalog.hpp"

#include <cairo.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gtk/gtk.h>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace lyst::icons {

struct Rgba {
    double r = 1.0;
    double g = 1.0;
    double b = 1.0;
    double a = 1.0;
};

// Resolve bundled monochrome SVG logo for explicit desktop IDs (never if icon_override is set).
std::optional<std::filesystem::path> application_asset(const AppEntry& entry);

// Extract a cropped CAIRO_FORMAT_A8 alpha mask from a GdkPixbuf.
// Caller owns returned cairo_surface_t* (or nullptr if flat opaque tile / empty).
cairo_surface_t* monochrome_mask(GdkPixbuf* pixbuf, bool alpha_only = false);

// Return a cached (borrowed, owned by LRU cache; ref if keeping across cache evictions) A8 mask.
// Call cairo_surface_reference if storing long-term.
cairo_surface_t* load_app_mask(const AppEntry& entry, int pixels = 96, GtkIconTheme* theme = nullptr);

// Clear the icon LRU cache (e.g. on reload or tests).
void clear_cache();

// Paint application icon or lettermark fallback in a single RGBA theme color.
void paint_app_icon(cairo_t* cr, const AppEntry& entry, double x, double y, double size, Rgba color,
                    cairo_surface_t* mask_override = nullptr, GtkIconTheme* theme = nullptr, int pixels = 96);

// Paint a 24x24 vector stroke UI icon ("search", "settings", "edit", "enter", "back", "close", "pin").
void paint_ui_icon(cairo_t* cr, std::string_view name, double x, double y, double size, Rgba color);

// GTK3 DrawingArea widgets
GtkWidget* create_app_icon_widget(const AppEntry& entry, int size = 23);
void update_app_icon_widget(GtkWidget* area, const AppEntry& entry);
GtkWidget* create_ui_icon_widget(std::string_view name, int size = 18);

}  // namespace lyst::icons
