#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace lyst::calc {

struct Result {
    double value = 0.0;
    std::string raw;        // Copyable plain number (e.g. "1782.5")
    std::string formatted;  // Display number with thin-space grouping (e.g. "1 782.5")
    std::string expression; // Trimmed input expression (without leading '=')
};

// Evaluate a mathematical expression.
// Without a leading '=', requires at least one operator, function call, or base prefix (0x/0b)
// so plain numbers like "2" do not hijack application search.
std::optional<Result> evaluate(std::string_view input);

}  // namespace lyst::calc
