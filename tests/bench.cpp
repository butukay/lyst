#include "common/calc.hpp"
#include "common/config.hpp"
#include "daemon/catalog.hpp"
#include "daemon/icons.hpp"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <string>
#include <unistd.h>
#include <vector>

using Clock = std::chrono::steady_clock;

static double elapsed_us(Clock::time_point t0, Clock::time_point t1) {
    return std::chrono::duration<double, std::micro>(t1 - t0).count();
}

int main() {
    using namespace lyst;

    // 1. Catalog::search() benchmark over 250 synthetic desktop apps
    {
        std::string tmpl = "/tmp/lyst-bench-XXXXXX";
        char* d = mkdtemp(tmpl.data());
        Config cfg(std::filesystem::path(d) / "config.toml");
        Catalog cat(cfg, std::filesystem::path(d) / "apps.json", false);

        std::vector<AppEntry> entries;
        entries.reserve(250);
        const char* samples[] = {
            "Google Chrome", "Firefox", "Terminal", "Minecraft", "Discord",
            "Telegram", "Spotify", "Steam", "Counter-Strike 2", "Neovim",
        };
        for (int i = 0; i < 250; ++i) {
            AppEntry e;
            e.id = "app-" + std::to_string(i) + ".desktop";
            e.name = std::string(samples[i % 10]) + " " + std::to_string(i);
            e.original_name = e.name;
            e.executable = "bin-" + std::to_string(i);
            e.categories = "Utility;Development;";
            e.description = "Sample desktop application entry for benchmark";
            prepare_search_fields(e);
            entries.push_back(std::move(e));
        }
        cat.set_entries_for_test(std::move(entries));

        const char* queries[] = {"mine", "сркщьу", "терминал", "disc", "spot", "cs2"};
        constexpr int kIters = 1000;
        volatile size_t sink = 0;
        auto t0 = Clock::now();
        for (int i = 0; i < kIters; ++i) {
            auto r = cat.search(queries[i % 6], 8);
            sink += r.size();
        }
        auto t1 = Clock::now();
        (void)sink;
        std::printf("  Catalog::search (250 apps, EN+RU+layout):  %6.1f us / query\n",
                    elapsed_us(t0, t1) / kIters);
        std::filesystem::remove_all(d);
    }

    // 2. calc::evaluate() benchmark
    {
        const char* exprs[] = {"1920 / 16 * 9", "(1200 + 350) * 1.15", "100 + 15%", "sqrt(144) + 2^10"};
        constexpr int kIters = 20000;
        volatile double sink = 0;
        auto t0 = Clock::now();
        for (int i = 0; i < kIters; ++i) {
            if (auto r = calc::evaluate(exprs[i % 4])) sink += r->value;
        }
        auto t1 = Clock::now();
        (void)sink;
        std::printf("  calc::evaluate (expressions):              %6.2f us / eval\n",
                    elapsed_us(t0, t1) / kIters);
    }

    // 3. icons::monochrome_mask() benchmark (96x96 RGBA multicolored artwork)
    {
        constexpr int W = 96, H = 96;
        auto* pixels = static_cast<guchar*>(g_malloc(W * H * 4));
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                size_t off = static_cast<size_t>((y * W + x) * 4);
                bool inside = (x > 20 && x < 76 && y > 20 && y < 76);
                pixels[off + 0] = inside ? 90 : 250;
                pixels[off + 1] = inside ? 120 : 250;
                pixels[off + 2] = inside ? 220 : 250;
                pixels[off + 3] = 255;
            }
        }
        GdkPixbuf* pb = gdk_pixbuf_new_from_data(pixels, GDK_COLORSPACE_RGB, TRUE, 8, W, H, W * 4,
                                                 [](guchar* p, gpointer) { g_free(p); }, nullptr);
        constexpr int kIters = 500;
        auto t0 = Clock::now();
        for (int i = 0; i < kIters; ++i) {
            cairo_surface_t* mask = icons::monochrome_mask(pb, false);
            if (mask) cairo_surface_destroy(mask);
        }
        auto t1 = Clock::now();
        g_object_unref(pb);
        std::printf("  icons::monochrome_mask (96x96 RGBA):       %6.1f us / icon\n",
                    elapsed_us(t0, t1) / kIters);
    }

    return 0;
}
