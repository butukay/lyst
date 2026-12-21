#pragma once

#include <optional>
#include <string_view>

namespace lyst {

struct MonitorRect {
    int x = 0;
    int y = 0;
};

// Query Sway directly over $SWAYSOCK binary IPC (no swaymsg subprocess).
// Returns the rect origin of the requested output (or focused output if requested is empty).
std::optional<MonitorRect> query_sway_output_origin(std::string_view requested_name);

}  // namespace lyst
