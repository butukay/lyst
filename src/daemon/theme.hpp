#pragma once

#include "common/config.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace lyst::theme {

inline constexpr int kAppIconSize = 26;
inline constexpr int kIconTextGap = 16;
inline constexpr int kHeaderIconSize = 34;
inline constexpr int kHeaderOffset = (kHeaderIconSize - kAppIconSize) / 2;

struct ThemePreset {
    std::string id;
    std::string name;
    ThemeConfig colors;
};

const std::vector<ThemePreset>& presets();
std::string detect_preset_id(const ThemeConfig& current);
const ThemePreset* find_preset(std::string_view id);

inline int result_height(const WindowConfig& w) {
    return (w.row_height > 3 * w.font_size) ? w.row_height : (3 * w.font_size);
}

std::string stylesheet(const WindowConfig& w, const ThemeConfig& t);

}  // namespace lyst::theme
