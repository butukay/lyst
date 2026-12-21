#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace lyst::utf8 {

// Decode UTF-8 into Unicode codepoints (replaces invalid sequences with U+FFFD).
std::vector<char32_t> decode(std::string_view s);
void append_cp(std::string& out, char32_t cp);
std::string encode(const std::vector<char32_t>& cps);

// Lowercase / casefold a single codepoint (ASCII, Latin-1/Extended, Cyrillic, Greek).
// Maps 'ё'/'Ё' to 'е' when fold_yo is true.
char32_t casefold_cp(char32_t cp, bool fold_yo = false);

// Normalize string for search: casefold + 'ё' -> 'е'.
std::string normalize_search(std::string_view s);
std::vector<char32_t> normalize_search_cps(std::string_view s);

// Casefold string (without 'ё' -> 'е', for locale-neutral alphabetical sort).
std::string casefold(std::string_view s);

// Bidirectional QWERTY <-> Russian ЙЦУКЕН keyboard layout mapping on normalized codepoints.
std::vector<char32_t> translate_en_to_ru(const std::vector<char32_t>& cps);
std::vector<char32_t> translate_ru_to_en(const std::vector<char32_t>& cps);

// True if codepoint is alphanumeric (ASCII, Latin, Cyrillic, digits).
bool is_alnum(char32_t cp);

// True if codepoint is Unicode whitespace.
bool is_space(char32_t cp);

// Trim leading/trailing ASCII/Unicode whitespace.
std::string_view trim_view(std::string_view s);
std::string trim(std::string_view s);

// True if UTF-8 string contains any ASCII control character (< 0x20).
bool has_control_char(std::string_view s);

// Count UTF-8 codepoints.
size_t codepoint_length(std::string_view s);

// First N codepoints uppercase (for icon lettermark fallback).
std::string initials(std::string_view name);

}  // namespace lyst::utf8
