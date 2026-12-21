#include "utf8.hpp"

#include <cctype>

namespace lyst::utf8 {

std::vector<char32_t> decode(std::string_view s) {
    std::vector<char32_t> out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            out.push_back(c);
            ++i;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) {
            unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
            if ((c1 & 0xC0) == 0x80) {
                char32_t cp = ((c & 0x1F) << 6) | (c1 & 0x3F);
                out.push_back(cp >= 0x80 ? cp : 0xFFFD);
                i += 2;
            } else {
                out.push_back(0xFFFD);
                ++i;
            }
        } else if ((c & 0xF0) == 0xE0 && i + 2 < s.size()) {
            unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
            unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
            if ((c1 & 0xC0) == 0x80 && (c2 & 0xC0) == 0x80) {
                char32_t cp = ((c & 0x0F) << 12) | ((c1 & 0x3F) << 6) | (c2 & 0x3F);
                out.push_back(cp >= 0x800 ? cp : 0xFFFD);
                i += 3;
            } else {
                out.push_back(0xFFFD);
                ++i;
            }
        } else if ((c & 0xF8) == 0xF0 && i + 3 < s.size()) {
            unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
            unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
            unsigned char c3 = static_cast<unsigned char>(s[i + 3]);
            if ((c1 & 0xC0) == 0x80 && (c2 & 0xC0) == 0x80 && (c3 & 0xC0) == 0x80) {
                char32_t cp = ((c & 0x07) << 18) | ((c1 & 0x3F) << 12) | ((c2 & 0x3F) << 6) | (c3 & 0x3F);
                out.push_back((cp >= 0x10000 && cp <= 0x10FFFF) ? cp : 0xFFFD);
                i += 4;
            } else {
                out.push_back(0xFFFD);
                ++i;
            }
        } else {
            out.push_back(0xFFFD);
            ++i;
        }
    }
    return out;
}

void append_cp(std::string& out, char32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

std::string encode(const std::vector<char32_t>& cps) {
    std::string out;
    out.reserve(cps.size());
    for (char32_t cp : cps) append_cp(out, cp);
    return out;
}

char32_t casefold_cp(char32_t cp, bool fold_yo) {
    // ASCII
    if (cp >= U'A' && cp <= U'Z') return cp + 32;
    // Cyrillic А-Я (U+0410..U+042F -> U+0430..U+044F)
    if (cp >= 0x0410 && cp <= 0x042F) return cp + 0x20;
    // Cyrillic Ё (U+0401) / ё (U+0451)
    if (cp == 0x0401 || cp == 0x0451) return fold_yo ? 0x0435 : 0x0451;
    // Cyrillic extensions U+0400..U+040F -> U+0450..U+045F
    if (cp >= 0x0400 && cp <= 0x040F) return cp + 0x50;
    // Latin-1 Supplement uppercase U+00C0..U+00D6, U+00D8..U+00DE
    if ((cp >= 0x00C0 && cp <= 0x00D6) || (cp >= 0x00D8 && cp <= 0x00DE)) return cp + 0x20;
    // Greek uppercase U+0391..U+03A1, U+03A3..U+03AB
    if ((cp >= 0x0391 && cp <= 0x03A1) || (cp >= 0x03A3 && cp <= 0x03AB)) return cp + 0x20;
    return cp;
}

namespace {
char32_t upper_cp(char32_t cp) {
    if (cp >= U'a' && cp <= U'z') return cp - 32;
    if (cp >= 0x0430 && cp <= 0x044F) return cp - 0x20;
    if (cp == 0x0451) return 0x0401;
    if (cp >= 0x0450 && cp <= 0x045F) return cp - 0x50;
    if ((cp >= 0x00E0 && cp <= 0x00F6) || (cp >= 0x00F8 && cp <= 0x00FE)) return cp - 0x20;
    return cp;
}

constexpr char32_t kEnLayout[] = U"qwertyuiop[]asdfghjkl;'zxcvbnm,.";
constexpr char32_t kRuLayout[] = U"йцукенгшщзхъфывапролджэячсмитьбю";
static_assert(sizeof(kEnLayout) == sizeof(kRuLayout));
constexpr size_t kLayoutLen = (sizeof(kEnLayout) / sizeof(char32_t)) - 1;
}  // namespace

std::vector<char32_t> normalize_search_cps(std::string_view s) {
    auto cps = decode(s);
    for (auto& cp : cps) cp = casefold_cp(cp, /*fold_yo=*/true);
    return cps;
}

std::string normalize_search(std::string_view s) {
    return encode(normalize_search_cps(s));
}

std::string casefold(std::string_view s) {
    auto cps = decode(s);
    for (auto& cp : cps) cp = casefold_cp(cp, /*fold_yo=*/false);
    return encode(cps);
}

std::vector<char32_t> translate_en_to_ru(const std::vector<char32_t>& cps) {
    std::vector<char32_t> out;
    out.reserve(cps.size());
    for (char32_t cp : cps) {
        char32_t mapped = cp;
        for (size_t i = 0; i < kLayoutLen; ++i) {
            if (kEnLayout[i] == cp) {
                mapped = kRuLayout[i];
                break;
            }
        }
        out.push_back(mapped);
    }
    return out;
}

std::vector<char32_t> translate_ru_to_en(const std::vector<char32_t>& cps) {
    std::vector<char32_t> out;
    out.reserve(cps.size());
    for (char32_t cp : cps) {
        char32_t mapped = cp;
        for (size_t i = 0; i < kLayoutLen; ++i) {
            if (kRuLayout[i] == cp) {
                mapped = kEnLayout[i];
                break;
            }
        }
        out.push_back(mapped);
    }
    return out;
}

bool is_alnum(char32_t cp) {
    if ((cp >= U'0' && cp <= U'9') || (cp >= U'a' && cp <= U'z') || (cp >= U'A' && cp <= U'Z')) return true;
    if (cp >= 0x0400 && cp <= 0x04FF) return true;  // Cyrillic
    if ((cp >= 0x00C0 && cp <= 0x024F) && cp != 0x00D7 && cp != 0x00F7) return true;  // Latin extended
    if (cp >= 0x0370 && cp <= 0x03FF) return true;  // Greek
    return false;
}

bool is_space(char32_t cp) {
    return cp == U' ' || cp == U'\t' || cp == U'\n' || cp == U'\r' || cp == U'\f' || cp == U'\v' || cp == 0x00A0;
}

std::string_view trim_view(std::string_view s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\n' || s[start] == '\r')) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\n' || s[end - 1] == '\r')) {
        --end;
    }
    return s.substr(start, end - start);
}

std::string trim(std::string_view s) {
    return std::string(trim_view(s));
}

bool has_control_char(std::string_view s) {
    for (unsigned char c : s) {
        if (c < 32) return true;
    }
    return false;
}

size_t codepoint_length(std::string_view s) {
    size_t count = 0;
    for (unsigned char c : s) {
        if ((c & 0xC0) != 0x80) ++count;
    }
    return count;
}

std::string initials(std::string_view name) {
    auto cps = decode(name);
    std::vector<std::vector<char32_t>> words;
    std::vector<char32_t> cur;
    for (char32_t cp : cps) {
        if (is_space(cp)) {
            if (!cur.empty()) {
                words.push_back(std::move(cur));
                cur.clear();
            }
        } else {
            cur.push_back(cp);
        }
    }
    if (!cur.empty()) words.push_back(std::move(cur));
    if (words.empty()) return "?";
    std::string out;
    if (words.size() > 1) {
        append_cp(out, upper_cp(words[0][0]));
        append_cp(out, upper_cp(words[1][0]));
    } else {
        append_cp(out, upper_cp(words[0][0]));
        if (words[0].size() > 1) append_cp(out, upper_cp(words[0][1]));
    }
    return out;
}

}  // namespace lyst::utf8
