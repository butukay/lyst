#include "icons.hpp"
#include "common/ipc.hpp"
#include "common/utf8.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <list>
#include <memory>
#include <sys/stat.h>
#include <unordered_map>
#include <vector>

namespace lyst::icons {

namespace {

constexpr double kTau = 6.28318530717958647692;
constexpr size_t kCacheCapacity = 160;

struct AssetMapEntry {
    std::string_view id;
    std::string_view asset;
};

constexpr AssetMapEntry kAppAssets[] = {
    {"google-chrome.desktop", "googlechrome"},
    {"chromium.desktop", "googlechrome"},
    {"org.chromium.chromium.desktop", "googlechrome"},
    {"kitty.desktop", "kitty"},
    {"t3code.desktop", "t3code"},
    {"com.t3tools.t3code.desktop", "t3code"},
    {"t3-code.desktop", "t3code"},
    {"foot.desktop", "foot"},
    {"footclient.desktop", "foot"},
    {"foot-server.desktop", "foot"},
    {"thunar.desktop", "thunar"},
    {"thunar-settings.desktop", "thunar"},
    {"thunar-bulk-rename.desktop", "thunar"},
    {"discord.desktop", "discord"},
    {"com.discordapp.discord.desktop", "discord"},
    {"org.telegram.desktop.desktop", "telegram"},
    {"telegramdesktop.desktop", "telegram"},
    {"telegram-desktop.desktop", "telegram"},
    {"spotify.desktop", "spotify"},
    {"com.spotify.client.desktop", "spotify"},
    {"steam.desktop", "steam"},
    {"com.valvesoftware.steam.desktop", "steam"},
    {"counter-strike 2.desktop", "counterstrike"},
    {"steam_app_730.desktop", "counterstrike"},
    {"cs2.desktop", "counterstrike"},
    {"minecraft-tui.desktop", "minecraft"},
    {"minecraft.desktop", "minecraft"},
    {"minecraft-launcher.desktop", "minecraft"},
    {"com.mojang.minecraft.desktop", "minecraft"},
    {"chatgpt.desktop", "openai"},
    {"com.openai.chatgpt.desktop", "openai"},
    {"nvim.desktop", "neovim"},
    {"neovim.desktop", "neovim"},
    {"io.neovim.nvim.desktop", "neovim"},
    {"vim.desktop", "vim"},
    {"gvim.desktop", "vim"},
    {"cmake-gui.desktop", "cmake"},
    {"htop.desktop", "htop"},
    {"org.prismlauncher.prismlauncher.desktop", "prism"},
    {"org.openrgb.openrgb.desktop", "openrgb"},
};

bool is_openjdk_tool_id(std::string_view lower_id) {
    // Matches (jconsole|jshell)-java\d+-openjdk\.desktop
    std::string_view rest;
    if (lower_id.starts_with("jconsole-java")) {
        rest = lower_id.substr(13);
    } else if (lower_id.starts_with("jshell-java")) {
        rest = lower_id.substr(11);
    } else {
        return false;
    }
    size_t digits = 0;
    while (digits < rest.size() && rest[digits] >= '0' && rest[digits] <= '9') ++digits;
    if (digits == 0) return false;
    return rest.substr(digits) == "-openjdk.desktop";
}

cairo_surface_t* crop_mask(const uint8_t* values, int width, int height) {
    int left = width, right = -1, top = height, bottom = -1;
    for (int y = 0; y < height; ++y) {
        const uint8_t* row = values + static_cast<size_t>(y) * static_cast<size_t>(width);
        for (int x = 0; x < width; ++x) {
            if (row[x] > 3) {
                if (x < left) left = x;
                if (x > right) right = x;
                if (y < top) top = y;
                if (y > bottom) bottom = y;
            }
        }
    }
    if (right < left || bottom < top) return nullptr;

    int out_w = right - left + 1;
    int out_h = bottom - top + 1;
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_A8, out_w, out_h);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return nullptr;
    }
    cairo_surface_flush(surface);
    uint8_t* dst = cairo_image_surface_get_data(surface);
    int dst_stride = cairo_image_surface_get_stride(surface);
    for (int y = 0; y < out_h; ++y) {
        const uint8_t* src_row = values + static_cast<size_t>(y + top) * static_cast<size_t>(width) + left;
        std::memcpy(dst + static_cast<size_t>(y) * static_cast<size_t>(dst_stride), src_row, static_cast<size_t>(out_w));
    }
    cairo_surface_mark_dirty(surface);
    return surface;
}

struct CacheKey {
    std::string path;
    int pixels;
    bool symbolic;
    int64_t mtime_ns = 0;
    int64_t size = 0;
    bool operator==(const CacheKey&) const = default;
};

struct CacheKeyHash {
    size_t operator()(const CacheKey& k) const noexcept {
        size_t h1 = std::hash<std::string>{}(k.path);
        size_t h2 = std::hash<int>{}(k.pixels);
        size_t h3 = std::hash<bool>{}(k.symbolic);
        size_t h4 = std::hash<int64_t>{}(k.mtime_ns);
        size_t h5 = std::hash<int64_t>{}(k.size);
        return h1 ^ (h2 * 0x9e3779b97f4a7c15ULL) ^ (h3 << 1) ^ (h4 * 0x517cc1b727220a95ULL) ^ h5;
    }
};

struct LruCache {
    struct Entry {
        CacheKey key;
        cairo_surface_t* surface;  // may be nullptr (negative cache)
    };
    std::list<Entry> order;
    std::unordered_map<CacheKey, std::list<Entry>::iterator, CacheKeyHash> index;

    ~LruCache() { clear(); }

    void clear() {
        for (auto& e : order) {
            if (e.surface) cairo_surface_destroy(e.surface);
        }
        order.clear();
        index.clear();
    }

    bool get(const CacheKey& key, cairo_surface_t*& out) {
        auto it = index.find(key);
        if (it == index.end()) return false;
        order.splice(order.begin(), order, it->second);
        out = it->second->surface;
        return true;
    }

    cairo_surface_t* put(CacheKey key, cairo_surface_t* surface) {
        if (auto it = index.find(key); it != index.end()) {
            if (it->second->surface) cairo_surface_destroy(it->second->surface);
            it->second->surface = surface;
            order.splice(order.begin(), order, it->second);
            return surface;
        }
        if (order.size() >= kCacheCapacity) {
            auto& back = order.back();
            if (back.surface) cairo_surface_destroy(back.surface);
            index.erase(back.key);
            order.pop_back();
        }
        order.push_front({std::move(key), surface});
        index[order.front().key] = order.begin();
        return surface;
    }
};

LruCache& icon_cache() {
    static LruCache cache;
    return cache;
}

cairo_surface_t* file_mask_cached(const std::string& path, int pixels, bool symbolic) {
    int64_t mtime_ns = 0;
    int64_t fsize = 0;
    struct stat st {};
    if (stat(path.c_str(), &st) == 0) {
        mtime_ns = static_cast<int64_t>(st.st_mtim.tv_sec) * 1'000'000'000LL + st.st_mtim.tv_nsec;
        fsize = static_cast<int64_t>(st.st_size);
    }
    CacheKey key{path, pixels, symbolic, mtime_ns, fsize};
    cairo_surface_t* cached = nullptr;
    if (icon_cache().get(key, cached)) return cached;

    GError* err = nullptr;
    GdkPixbuf* pb = gdk_pixbuf_new_from_file_at_scale(path.c_str(), pixels, pixels, TRUE, &err);
    if (err) g_error_free(err);
    cairo_surface_t* mask = pb ? monochrome_mask(pb, symbolic) : nullptr;
    if (pb) g_object_unref(pb);
    return icon_cache().put(std::move(key), mask);
}

std::string_view mapped_asset_name(std::string_view lower_id) {
    for (const auto& m : kAppAssets) {
        if (m.id == lower_id) return m.asset;
    }
    if (is_openjdk_tool_id(lower_id)) return "java";
    return {};
}

std::optional<std::filesystem::path> find_user_icon(std::string_view lower_id, std::string_view asset_name) {
    std::filesystem::path user_dir = ipc::resolve_user_icons_dir();
    std::error_code ec;
    if (user_dir.empty() || !std::filesystem::is_directory(user_dir, ec)) return std::nullopt;

    std::string stem(lower_id);
    constexpr std::string_view suffix = ".desktop";
    if (stem.ends_with(suffix)) stem.resize(stem.size() - suffix.size());

    std::vector<std::string_view> names;
    if (!lower_id.empty()) names.push_back(lower_id);
    if (!stem.empty()) names.push_back(stem);
    if (!asset_name.empty()) names.push_back(asset_name);

    for (std::string_view base : names) {
        for (std::string_view ext : {".svg", ".png"}) {
            std::filesystem::path candidate = user_dir / (std::string(base) + std::string(ext));
            if (std::filesystem::is_regular_file(candidate, ec)) return candidate;
        }
    }
    return std::nullopt;
}

struct AppIconData {
    AppEntry entry;
};

gboolean on_app_icon_draw(GtkWidget* widget, cairo_t* cr, gpointer user_data) {
    auto* data = static_cast<AppIconData*>(user_data);
    GtkAllocation alloc;
    gtk_widget_get_allocation(widget, &alloc);
    int size = std::min(alloc.width, alloc.height);
    GdkRGBA color{};
    GtkStyleContext* style = gtk_widget_get_style_context(widget);
    gtk_style_context_get_color(style, gtk_widget_get_state_flags(widget), &color);
    int scale = gtk_widget_get_scale_factor(widget);
    int pixels = std::max(96, 4 * size * std::max(1, scale));
    paint_app_icon(cr, data->entry, (alloc.width - size) / 2.0, (alloc.height - size) / 2.0,
                   static_cast<double>(size), {color.red, color.green, color.blue, color.alpha},
                   nullptr, nullptr, pixels);
    return FALSE;
}

void on_app_icon_destroy(gpointer user_data, GClosure*) {
    auto* data = static_cast<AppIconData*>(user_data);
    if (data->entry.icon) g_object_unref(data->entry.icon);
    delete data;
}

struct UiIconData {
    std::string name;
};

gboolean on_ui_icon_draw(GtkWidget* widget, cairo_t* cr, gpointer user_data) {
    auto* data = static_cast<UiIconData*>(user_data);
    GtkAllocation alloc;
    gtk_widget_get_allocation(widget, &alloc);
    int size = std::min(alloc.width, alloc.height);
    GdkRGBA color{};
    GtkStyleContext* style = gtk_widget_get_style_context(widget);
    gtk_style_context_get_color(style, gtk_widget_get_state_flags(widget), &color);
    paint_ui_icon(cr, data->name, (alloc.width - size) / 2.0, (alloc.height - size) / 2.0,
                  static_cast<double>(size), {color.red, color.green, color.blue, color.alpha});
    return FALSE;
}

void on_ui_icon_destroy(gpointer user_data, GClosure*) {
    delete static_cast<UiIconData*>(user_data);
}

}  // namespace

std::optional<std::filesystem::path> application_asset(const AppEntry& entry) {
    if (!entry.icon_override.empty()) return std::nullopt;
    std::string lower_id = utf8::casefold(entry.id);
    std::string_view asset_name = mapped_asset_name(lower_id);

    if (auto user = find_user_icon(lower_id, asset_name)) {
        return user;
    }
    if (asset_name.empty()) return std::nullopt;

    static const std::filesystem::path assets_dir = ipc::resolve_assets_dir();
    if (assets_dir.empty()) return std::nullopt;
    std::filesystem::path path = assets_dir / (std::string(asset_name) + ".svg");
    std::error_code ec;
    if (std::filesystem::is_regular_file(path, ec)) return path;
    return std::nullopt;
}

cairo_surface_t* monochrome_mask(GdkPixbuf* pixbuf, bool alpha_only) {
    if (!pixbuf) return nullptr;
    int width = gdk_pixbuf_get_width(pixbuf);
    int height = gdk_pixbuf_get_height(pixbuf);
    int channels = gdk_pixbuf_get_n_channels(pixbuf);
    int stride = gdk_pixbuf_get_rowstride(pixbuf);
    const uint8_t* src = gdk_pixbuf_read_pixels(pixbuf);
    if (!src || width <= 0 || height <= 0 || channels < 3) return nullptr;

    const size_t total = static_cast<size_t>(width) * static_cast<size_t>(height);
    std::vector<uint8_t> values(total);

    if (alpha_only) {
        for (int y = 0; y < height; ++y) {
            const uint8_t* row = src + static_cast<size_t>(y) * static_cast<size_t>(stride);
            uint8_t* dst = values.data() + static_cast<size_t>(y) * static_cast<size_t>(width);
            for (int x = 0; x < width; ++x) {
                dst[x] = (channels == 4) ? row[x * channels + 3] : 255;
            }
        }
        return crop_mask(values.data(), width, height);
    }

    // Stack-allocated 11x11x11 color bin histogram (255 / 24 = 10 -> 0..10)
    constexpr int kBins = 11;
    std::array<uint32_t, kBins * kBins * kBins> bins{};
    size_t visible_count = 0;

    for (int y = 0; y < height; ++y) {
        const uint8_t* row = src + static_cast<size_t>(y) * static_cast<size_t>(stride);
        for (int x = 0; x < width; ++x) {
            const uint8_t* px = row + x * channels;
            uint8_t a = (channels == 4) ? px[3] : 255;
            if (a > 190) {
                ++visible_count;
                int br = px[0] / 24;
                int bg = px[1] / 24;
                int bb = px[2] / 24;
                bins[static_cast<size_t>((br * kBins + bg) * kBins + bb)]++;
            }
        }
    }

    if (visible_count == 0) {
        for (int y = 0; y < height; ++y) {
            const uint8_t* row = src + static_cast<size_t>(y) * static_cast<size_t>(stride);
            uint8_t* dst = values.data() + static_cast<size_t>(y) * static_cast<size_t>(width);
            for (int x = 0; x < width; ++x) {
                dst[x] = (channels == 4) ? row[x * channels + 3] : 255;
            }
        }
        return crop_mask(values.data(), width, height);
    }

    size_t unique_bins = 0;
    size_t dom_idx = 0;
    uint32_t dom_count = 0;
    for (size_t i = 0; i < bins.size(); ++i) {
        if (bins[i] > 0) {
            ++unique_bins;
            if (bins[i] > dom_count) {
                dom_count = bins[i];
                dom_idx = i;
            }
        }
    }

    if (unique_bins == 1) {
        auto corner_alpha = [&](int x, int y) -> uint8_t {
            if (channels < 4) return 255;
            return src[static_cast<size_t>(y) * static_cast<size_t>(stride) + static_cast<size_t>(x * channels + 3)];
        };
        if (corner_alpha(0, 0) > 240 && corner_alpha(width - 1, 0) > 240 &&
            corner_alpha(0, height - 1) > 240 && corner_alpha(width - 1, height - 1) > 240) {
            return nullptr;
        }
        for (int y = 0; y < height; ++y) {
            const uint8_t* row = src + static_cast<size_t>(y) * static_cast<size_t>(stride);
            uint8_t* dst = values.data() + static_cast<size_t>(y) * static_cast<size_t>(width);
            for (int x = 0; x < width; ++x) {
                dst[x] = (channels == 4) ? row[x * channels + 3] : 255;
            }
        }
        return crop_mask(values.data(), width, height);
    }

    if (static_cast<double>(dom_count) / static_cast<double>(visible_count) >= 0.22) {
        int dom_r = static_cast<int>(dom_idx / (kBins * kBins));
        int dom_g = static_cast<int>((dom_idx / kBins) % kBins);
        int dom_b = static_cast<int>(dom_idx % kBins);

        double sum_r = 0.0, sum_g = 0.0, sum_b = 0.0;
        for (int y = 0; y < height; ++y) {
            const uint8_t* row = src + static_cast<size_t>(y) * static_cast<size_t>(stride);
            for (int x = 0; x < width; ++x) {
                const uint8_t* px = row + x * channels;
                uint8_t a = (channels == 4) ? px[3] : 255;
                if (a > 190 && px[0] / 24 == dom_r && px[1] / 24 == dom_g && px[2] / 24 == dom_b) {
                    sum_r += px[0];
                    sum_g += px[1];
                    sum_b += px[2];
                }
            }
        }
        double bg_r = sum_r / static_cast<double>(dom_count);
        double bg_g = sum_g / static_cast<double>(dom_count);
        double bg_b = sum_b / static_cast<double>(dom_count);

        double peak = 0.0;
        for (int y = 0; y < height; ++y) {
            const uint8_t* row = src + static_cast<size_t>(y) * static_cast<size_t>(stride);
            for (int x = 0; x < width; ++x) {
                const uint8_t* px = row + x * channels;
                uint8_t a = (channels == 4) ? px[3] : 255;
                if (a > 190) {
                    double c = std::max({std::abs(px[0] - bg_r), std::abs(px[1] - bg_g), std::abs(px[2] - bg_b)});
                    if (c > peak) peak = c;
                }
            }
        }
        if (peak == 0.0) peak = 1.0;
        bool opaque_tile = static_cast<double>(visible_count) / static_cast<double>(total) > 0.95;
        double baseline = opaque_tile ? 0.0 : 0.12;

        for (int y = 0; y < height; ++y) {
            const uint8_t* row = src + static_cast<size_t>(y) * static_cast<size_t>(stride);
            uint8_t* dst = values.data() + static_cast<size_t>(y) * static_cast<size_t>(width);
            for (int x = 0; x < width; ++x) {
                const uint8_t* px = row + x * channels;
                uint8_t a = (channels == 4) ? px[3] : 255;
                double c = std::max({std::abs(px[0] - bg_r), std::abs(px[1] - bg_g), std::abs(px[2] - bg_b)});
                double norm = std::min(1.0, c / peak);
                double factor = baseline + (1.0 - baseline) * std::pow(norm, 0.65);
                dst[x] = static_cast<uint8_t>(std::clamp(std::lround(a * factor), 0L, 255L));
            }
        }
    } else {
        double lo = 255.0, hi = 0.0;
        for (int y = 0; y < height; ++y) {
            const uint8_t* row = src + static_cast<size_t>(y) * static_cast<size_t>(stride);
            for (int x = 0; x < width; ++x) {
                const uint8_t* px = row + x * channels;
                uint8_t a = (channels == 4) ? px[3] : 255;
                if (a > 190) {
                    double lum = px[0] * 0.2126 + px[1] * 0.7152 + px[2] * 0.0722;
                    if (lum < lo) lo = lum;
                    if (lum > hi) hi = lum;
                }
            }
        }
        double span = std::max(hi - lo, 1.0);
        for (int y = 0; y < height; ++y) {
            const uint8_t* row = src + static_cast<size_t>(y) * static_cast<size_t>(stride);
            uint8_t* dst = values.data() + static_cast<size_t>(y) * static_cast<size_t>(width);
            for (int x = 0; x < width; ++x) {
                const uint8_t* px = row + x * channels;
                uint8_t a = (channels == 4) ? px[3] : 255;
                double lum = px[0] * 0.2126 + px[1] * 0.7152 + px[2] * 0.0722;
                double norm = std::clamp((lum - lo) / span, 0.0, 1.0);
                double factor = 0.2 + 0.8 * norm;
                dst[x] = static_cast<uint8_t>(std::clamp(std::lround(a * factor), 0L, 255L));
            }
        }
    }

    return crop_mask(values.data(), width, height);
}

cairo_surface_t* load_app_mask(const AppEntry& entry, int pixels, GtkIconTheme* theme) {
    if (auto asset = application_asset(entry)) {
        bool is_svg = (utf8::casefold(asset->extension().string()) == ".svg");
        return file_mask_cached(asset->string(), pixels, is_svg);
    }

    if (entry.icon && G_IS_FILE_ICON(entry.icon)) {
        GFile* file = g_file_icon_get_file(G_FILE_ICON(entry.icon));
        if (file) {
            if (char* p = g_file_get_path(file)) {
                std::string path_str(p);
                g_free(p);
                return file_mask_cached(path_str, pixels, false);
            }
        }
    }

    if (!theme) theme = gtk_icon_theme_get_default();
    if (!theme) return nullptr;

    if (entry.icon && G_IS_THEMED_ICON(entry.icon)) {
        const char* const* names = g_themed_icon_get_names(G_THEMED_ICON(entry.icon));
        if (names) {
            for (size_t i = 0; names[i] != nullptr; ++i) {
                std::string n(names[i]);
                std::string sym = n.ends_with("-symbolic") ? n : (n + "-symbolic");
                GtkIconInfo* info = gtk_icon_theme_lookup_icon(theme, sym.c_str(), pixels, GTK_ICON_LOOKUP_FORCE_SIZE);
                if (info) {
                    const char* fn = gtk_icon_info_get_filename(info);
                    std::string fn_str = fn ? fn : "";
                    g_object_unref(info);
                    if (!fn_str.empty()) return file_mask_cached(fn_str, pixels, true);
                }
            }
        }
    }

    GtkIconInfo* info = nullptr;
    if (entry.icon) {
        info = gtk_icon_theme_lookup_by_gicon(theme, entry.icon, pixels, GTK_ICON_LOOKUP_FORCE_SIZE);
    }
    if (!info) {
        std::string stem = entry.id;
        constexpr std::string_view suffix = ".desktop";
        if (stem.ends_with(suffix)) stem.resize(stem.size() - suffix.size());
        info = gtk_icon_theme_lookup_icon(theme, stem.c_str(), pixels, GTK_ICON_LOOKUP_FORCE_SIZE);
    }
    if (!info) return nullptr;

    const char* fn = gtk_icon_info_get_filename(info);
    if (fn && fn[0] != '\0') {
        std::string fn_str(fn);
        g_object_unref(info);
        std::string stem = std::filesystem::path(fn_str).stem().string();
        bool symbolic = stem.find("-symbolic") != std::string::npos;
        return file_mask_cached(fn_str, pixels, symbolic);
    }

    GError* err = nullptr;
    GdkPixbuf* pb = gtk_icon_info_load_icon(info, &err);
    if (err) g_error_free(err);
    g_object_unref(info);
    if (!pb) return nullptr;
    // Cache under synthetic key so caller can borrow consistently
    cairo_surface_t* mask = monochrome_mask(pb, false);
    g_object_unref(pb);
    return icon_cache().put(CacheKey{"@mem:" + entry.id, pixels, false}, mask);
}

void clear_cache() {
    icon_cache().clear();
}

void paint_app_icon(cairo_t* cr, const AppEntry& entry, double x, double y, double size, Rgba color,
                    cairo_surface_t* mask_override, GtkIconTheme* theme, int pixels) {
    cairo_save(cr);
    cairo_set_source_rgba(cr, color.r, color.g, color.b, color.a);
    cairo_surface_t* mask = mask_override ? mask_override : load_app_mask(entry, pixels, theme);
    if (mask) {
        double mw = static_cast<double>(cairo_image_surface_get_width(mask));
        double mh = static_cast<double>(cairo_image_surface_get_height(mask));
        double extent = std::max(1.0, size - 2.0);
        double scale = extent / std::max(mw, mh);
        cairo_translate(cr, x + (size - mw * scale) / 2.0, y + (size - mh * scale) / 2.0);
        cairo_scale(cr, scale, scale);
        cairo_pattern_t* pattern = cairo_pattern_create_for_surface(mask);
        cairo_pattern_set_filter(pattern, CAIRO_FILTER_BEST);
        cairo_mask(cr, pattern);
        cairo_pattern_destroy(pattern);
    } else {
        std::string init = utf8::initials(entry.name);
        cairo_select_font_face(cr, "Adwaita Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, size * 0.56);
        cairo_text_extents_t ext{};
        cairo_text_extents(cr, init.c_str(), &ext);
        cairo_move_to(cr, x + (size - ext.width) / 2.0 - ext.x_bearing,
                      y + (size - ext.height) / 2.0 - ext.y_bearing);
        cairo_show_text(cr, init.c_str());
    }
    cairo_restore(cr);
}

void paint_ui_icon(cairo_t* cr, std::string_view name, double x, double y, double size, Rgba color) {
    cairo_save(cr);
    cairo_translate(cr, x, y);
    cairo_scale(cr, size / 24.0, size / 24.0);
    cairo_set_source_rgba(cr, color.r, color.g, color.b, color.a);
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_BEST);
    cairo_set_line_width(cr, 1.8);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);

    auto line = [&](std::initializer_list<std::pair<double, double>> pts) {
        bool first = true;
        for (auto [px, py] : pts) {
            if (first) {
                cairo_move_to(cr, px, py);
                first = false;
            } else {
                cairo_line_to(cr, px, py);
            }
        }
        cairo_stroke(cr);
    };
    auto circle = [&](double cx, double cy, double r) {
        cairo_arc(cr, cx, cy, r, 0.0, kTau);
        cairo_stroke(cr);
    };

    if (name == "search") {
        circle(10.5, 10.5, 7.25);
        line({{16, 16}, {21, 21}});
    } else if (name == "settings") {
        for (auto [py, px] : std::initializer_list<std::pair<double, double>>{{5, 8}, {12, 16}, {19, 10}}) {
            line({{3, py}, {px - 2, py}});
            line({{px + 2, py}, {21, py}});
            circle(px, py, 2.0);
        }
    } else if (name == "edit") {
        line({{15, 5}, {19, 9}, {8, 20}, {3, 21}, {4, 16}, {17, 3}, {19, 3}, {21, 5}, {21, 7}, {19, 9}});
    } else if (name == "enter") {
        line({{20, 5}, {20, 14}, {4, 14}});
        line({{9, 9}, {4, 14}, {9, 19}});
    } else if (name == "back") {
        line({{20, 12}, {4, 12}});
        line({{11, 5}, {4, 12}, {11, 19}});
    } else if (name == "close") {
        line({{6, 6}, {18, 18}});
        line({{18, 6}, {6, 18}});
    } else if (name == "pin") {
        line({{8, 3}, {16, 3}, {15, 9}, {18, 13}, {6, 13}, {9, 9}, {8, 3}});
        line({{12, 13}, {12, 21}});
    } else if (name == "calc") {
        // Minimalist rounded calculator / equals glyph
        line({{5, 8.5}, {19, 8.5}});
        line({{5, 15.5}, {19, 15.5}});
    } else if (name == "folder") {
        line({{3, 7}, {3, 18}, {21, 18}, {21, 9}, {11, 9}, {9, 6.5}, {3, 6.5}, {3, 7}});
    }
    cairo_restore(cr);
}

GtkWidget* create_app_icon_widget(const AppEntry& entry, int size) {
    GtkWidget* area = gtk_drawing_area_new();
    gtk_widget_set_size_request(area, size, size);
    gtk_widget_set_valign(area, GTK_ALIGN_CENTER);
    gtk_widget_set_halign(area, GTK_ALIGN_CENTER);
    auto* data = new AppIconData{entry};
    if (data->entry.icon) g_object_ref(data->entry.icon);
    g_object_set_data(G_OBJECT(area), "lyst-app-icon-data", data);
    g_signal_connect_data(area, "draw", G_CALLBACK(on_app_icon_draw), data, on_app_icon_destroy,
                          static_cast<GConnectFlags>(0));
    return area;
}

void update_app_icon_widget(GtkWidget* area, const AppEntry& entry) {
    auto* data = static_cast<AppIconData*>(g_object_get_data(G_OBJECT(area), "lyst-app-icon-data"));
    if (!data) return;
    if (data->entry.icon) g_object_unref(data->entry.icon);
    data->entry = entry;
    if (data->entry.icon) g_object_ref(data->entry.icon);
    gtk_widget_queue_draw(area);
}

GtkWidget* create_ui_icon_widget(std::string_view name, int size) {
    GtkWidget* area = gtk_drawing_area_new();
    gtk_widget_set_size_request(area, size, size);
    gtk_widget_set_valign(area, GTK_ALIGN_CENTER);
    gtk_widget_set_halign(area, GTK_ALIGN_CENTER);
    auto* data = new UiIconData{std::string(name)};
    g_signal_connect_data(area, "draw", G_CALLBACK(on_ui_icon_draw), data, on_ui_icon_destroy,
                          static_cast<GConnectFlags>(0));
    return area;
}

}  // namespace lyst::icons
