#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lyst::shlex {

// POSIX shell-style word splitting matching Python's shlex.split(s, posix=True).
// Returns std::nullopt on unterminated quotes or trailing escape.
std::optional<std::vector<std::string>> split(std::string_view input);

// Expand leading "~" or "~/..." using $HOME.
std::string expand_user(std::string_view path);

}  // namespace lyst::shlex
