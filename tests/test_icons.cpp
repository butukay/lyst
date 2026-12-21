#include "daemon/icons.hpp"

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <set>
#include <string>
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

struct Pixel {
    uint8_t r, g, b, a;
};

static GdkPixbuf* make_pixbuf(const std::vector<std::vector<Pixel>>& rows) {
    int h = static_cast<int>(rows.size());
    int w = static_cast<int>(rows[0].size());
    auto* data = static_cast<guchar*>(g_malloc(static_cast<size_t>(w * h * 4)));
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t off = static_cast<size_t>((y * w + x) * 4);
            data[off + 0] = rows[y][x].r;
            data[off + 1] = rows[y][x].g;
            data[off + 2] = rows[y][x].b;
            data[off + 3] = rows[y][x].a;
        }
    }
    return gdk_pixbuf_new_from_data(data, GDK_COLORSPACE_RGB, TRUE, 8, w, h, w * 4,
                                    [](guchar* p, gpointer) { g_free(p); }, nullptr);
}

static std::vector<uint8_t> mask_values(cairo_surface_t* mask) {
    cairo_surface_flush(mask);
    int w = cairo_image_surface_get_width(mask);
    int h = cairo_image_surface_get_height(mask);
    int stride = cairo_image_surface_get_stride(mask);
    const uint8_t* data = cairo_image_surface_get_data(mask);
    std::vector<uint8_t> out;
    out.reserve(static_cast<size_t>(w * h));
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) out.push_back(data[y * stride + x]);
    }
    return out;
}

int main() {
    using namespace lyst;
    using namespace lyst::icons;

    // 1. Prominent applications have unique individual bundled SVG vectors
    {
        std::vector<std::pair<std::string, std::string>> expected = {
            {"google-chrome.desktop", "googlechrome"},
            {"discord.desktop", "discord"},
            {"org.telegram.desktop.desktop", "telegram"},
            {"spotify.desktop", "spotify"},
            {"steam.desktop", "steam"},
            {"chatgpt.desktop", "openai"},
            {"Counter-Strike 2.desktop", "counterstrike"},
            {"minecraft-tui.desktop", "minecraft"},
            {"kitty.desktop", "kitty"},
            {"thunar.desktop", "thunar"},
            {"foot.desktop", "foot"},
            {"t3code.desktop", "t3code"},
            {"nvim.desktop", "neovim"},
            {"vim.desktop", "vim"},
            {"org.prismlauncher.PrismLauncher.desktop", "prism"},
            {"org.openrgb.OpenRGB.desktop", "openrgb"},
            {"jconsole-java25-openjdk.desktop", "java"},
        };
        std::set<std::vector<uint8_t>> rendered;
        for (const auto& [app_id, asset] : expected) {
            AppEntry entry;
            entry.id = app_id;
            entry.name = app_id;
            auto path = application_asset(entry);
            ASSERT(path.has_value());
            ASSERT(path->stem() == asset);
            ASSERT(fs::is_regular_file(*path));
            cairo_surface_t* mask = load_app_mask(entry);
            ASSERT(mask != nullptr);
            auto vals = mask_values(mask);
            uint8_t mx = 0;
            for (uint8_t v : vals) mx = std::max(mx, v);
            ASSERT(mx > 200);
            rendered.insert(std::move(vals));
        }
        ASSERT(rendered.size() == expected.size());
    }

    // 2. T3 Code shares lettermark across desktop IDs & override suppresses bundled asset
    {
        AppEntry a;
        a.id = "t3code.desktop";
        a.name = "T3 Code";
        AppEntry b;
        b.id = "com.t3tools.T3Code.desktop";
        b.name = "T3 Code (Beta)";
        auto* m1 = load_app_mask(a);
        auto* m2 = load_app_mask(b);
        ASSERT(m1 != nullptr && m1 == m2);
        ASSERT(cairo_image_surface_get_width(m1) > cairo_image_surface_get_height(m1) * 1.4);

        a.icon_override = "own";
        ASSERT(!application_asset(a).has_value());
    }

    // 3. Wrapper names never steal other app logos
    {
        AppEntry e;
        e.id = "my-tool.desktop";
        e.name = "Code file terminal browser";
        e.executable = "discord-kitty-thunar-wrapper";
        ASSERT(!application_asset(e).has_value());

        AppEntry d;
        d.id = "discord.desktop";
        d.name = "Discord";
        d.executable = "chrome-window-mode";
        ASSERT(application_asset(d)->stem() == "discord");
    }

    // 4. Opaque white background is removed instead of becoming a square
    {
        std::vector<std::vector<Pixel>> rows(8, std::vector<Pixel>(8, {255, 255, 255, 255}));
        for (int y = 2; y < 6; ++y) {
            for (int x = 2; x < 6; ++x) {
                if (x == 3 || x == 4 || y == 3 || y == 4) rows[y][x] = {0, 0, 0, 255};
            }
        }
        GdkPixbuf* pb = make_pixbuf(rows);
        cairo_surface_t* mask = monochrome_mask(pb);
        g_object_unref(pb);
        ASSERT(mask != nullptr);
        ASSERT(cairo_image_surface_get_width(mask) == 4 && cairo_image_surface_get_height(mask) == 4);
        auto v = mask_values(mask);
        ASSERT(v[0] == 0 && v[5] == 255 && v.back() == 0);
        cairo_surface_destroy(mask);
    }

    // 5. Transparent monochrome logo preserves holes and alpha
    {
        std::vector<std::vector<Pixel>> rows(8, std::vector<Pixel>(8, {0, 0, 0, 0}));
        for (int y = 1; y < 7; ++y) {
            for (int x = 1; x < 7; ++x) {
                if (x == 1 || x == 6 || y == 1 || y == 6) rows[y][x] = {200, 100, 50, 255};
            }
        }
        GdkPixbuf* pb = make_pixbuf(rows);
        cairo_surface_t* mask = monochrome_mask(pb);
        g_object_unref(pb);
        ASSERT(mask != nullptr);
        ASSERT(cairo_image_surface_get_width(mask) == 6 && cairo_image_surface_get_height(mask) == 6);
        auto v = mask_values(mask);
        ASSERT(v[0] == 255 && v[7] == 0);
        cairo_surface_destroy(mask);
    }

    // 6. Similar luminance brand colors preserve interior shape
    {
        std::vector<std::vector<Pixel>> rows(6, std::vector<Pixel>(6, {220, 0, 0, 255}));
        for (int y = 1; y < 5; ++y) rows[y][2] = {0, 0, 220, 255};
        GdkPixbuf* pb = make_pixbuf(rows);
        cairo_surface_t* mask = monochrome_mask(pb);
        g_object_unref(pb);
        ASSERT(mask != nullptr);
        ASSERT(cairo_image_surface_get_width(mask) == 1 && cairo_image_surface_get_height(mask) == 4);
        ASSERT((mask_values(mask) == std::vector<uint8_t>{255, 255, 255, 255}));
        cairo_surface_destroy(mask);
    }

    // 7. Flat opaque tile returns nullptr
    {
        std::vector<std::vector<Pixel>> rows(8, std::vector<Pixel>(8, {20, 40, 80, 255}));
        GdkPixbuf* pb = make_pixbuf(rows);
        ASSERT(monochrome_mask(pb) == nullptr);
        g_object_unref(pb);
    }

    // 8. CSS theme color applied without retaining brand color
    {
        AppEntry e;
        e.id = "discord.desktop";
        e.name = "Discord";
        cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 40, 40);
        cairo_t* cr = cairo_create(surf);
        paint_app_icon(cr, e, 4, 4, 32, {0.25, 0.75, 0.5, 1.0});
        cairo_destroy(cr);
        cairo_surface_flush(surf);

        const uint8_t* data = cairo_image_surface_get_data(surf);
        int len = cairo_image_surface_get_stride(surf) * cairo_image_surface_get_height(surf);
        std::vector<int> opaque;
        for (int i = 0; i < len; i += 4) {
            if (data[i + 3] == 255) opaque.push_back(i);
        }
        ASSERT(!opaque.empty());
        int px = opaque[opaque.size() / 2];
        // Cairo ARGB32 on little-endian is BGRA
        ASSERT(std::abs(static_cast<int>(data[px + 2]) - 64) <= 1);
        ASSERT(std::abs(static_cast<int>(data[px + 1]) - 191) <= 1);
        ASSERT(std::abs(static_cast<int>(data[px + 0]) - 128) <= 1);
        cairo_surface_destroy(surf);
    }

    // 9. Desktop FileIcon loads PNG & missing icon paints lettermark
    {
        std::string tmpl = "/tmp/lyst-test-icon-XXXXXX";
        char* d = mkdtemp(tmpl.data());
        ASSERT(d != nullptr);
        fs::path png = fs::path(d) / "actual-app.png";

        std::vector<std::vector<Pixel>> rows(6, std::vector<Pixel>(6, {0, 0, 0, 0}));
        for (int x = 1; x <= 4; ++x) rows[2][x] = {255, 255, 255, 255};
        GdkPixbuf* pb = make_pixbuf(rows);
        ASSERT(gdk_pixbuf_save(pb, png.c_str(), "png", nullptr, nullptr) == TRUE);
        g_object_unref(pb);

        GFile* gf = g_file_new_for_path(png.c_str());
        AppEntry e;
        e.id = "new-app.desktop";
        e.name = "New App";
        e.icon = g_file_icon_new(gf);
        g_object_unref(gf);

        auto* mask = load_app_mask(e, 6);
        ASSERT(mask != nullptr);
        ASSERT(cairo_image_surface_get_width(mask) == 4 && cairo_image_surface_get_height(mask) == 1);
        g_object_unref(e.icon);
        fs::remove_all(d);

        // Lettermark fallback when no icon
        AppEntry missing;
        missing.id = "totally-nonexistent-app-xyz.desktop";
        missing.name = "New App";
        GtkIconTheme* empty_theme = gtk_icon_theme_new();
        ASSERT(load_app_mask(missing, 96, empty_theme) == nullptr);
        cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 30, 30);
        cairo_t* cr = cairo_create(surf);
        paint_app_icon(cr, missing, 0, 0, 30, {1, 1, 1, 1}, nullptr, empty_theme);
        cairo_destroy(cr);
        cairo_surface_flush(surf);
        const uint8_t* data = cairo_image_surface_get_data(surf);
        int len = cairo_image_surface_get_stride(surf) * 30;
        bool any_nonzero = false;
        for (int i = 0; i < len; ++i) {
            if (data[i] != 0) {
                any_nonzero = true;
                break;
            }
        }
        ASSERT(any_nonzero);
        cairo_surface_destroy(surf);
        g_object_unref(empty_theme);
    }

    // 10. Bundled masks cached independently of color
    {
        AppEntry e;
        e.id = "google-chrome.desktop";
        e.name = "Chrome";
        ASSERT(load_app_mask(e) == load_app_mask(e));
    }

    // 11. User icon directory overrides bundled icons by desktop stem
    {
        std::string tmpl = "/tmp/lyst-user-icons-XXXXXX";
        char* ud = mkdtemp(tmpl.data());
        ASSERT(ud != nullptr);
        setenv("LYST_USER_ICONS_DIR", ud, 1);

        fs::path custom_png = fs::path(ud) / "foot.png";
        std::vector<std::vector<Pixel>> rows(6, std::vector<Pixel>(6, {0, 0, 0, 0}));
        for (int x = 1; x <= 4; ++x) rows[3][x] = {255, 255, 255, 255};
        GdkPixbuf* pb = make_pixbuf(rows);
        ASSERT(gdk_pixbuf_save(pb, custom_png.c_str(), "png", nullptr, nullptr) == TRUE);
        g_object_unref(pb);

        AppEntry foot;
        foot.id = "foot.desktop";
        foot.name = "Terminal";
        auto resolved = application_asset(foot);
        ASSERT(resolved.has_value() && *resolved == custom_png);
        auto* mask = load_app_mask(foot, 6);
        ASSERT(mask != nullptr && cairo_image_surface_get_width(mask) == 4 && cairo_image_surface_get_height(mask) == 1);

        unsetenv("LYST_USER_ICONS_DIR");
        fs::remove_all(ud);
    }

    clear_cache();
    std::cout << "test_icons: ALL PASSED\n";
    return 0;
}
