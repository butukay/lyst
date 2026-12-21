#include "toml.hpp"
#include "json.hpp"
#include "utf8.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace lyst::toml {

const Value* Value::find(std::string_view key) const {
    if (!is_table()) return nullptr;
    for (const auto& [k, v] : as_table()) {
        if (k == key) return &v;
    }
    return nullptr;
}

Value* Value::find(std::string_view key) {
    if (!is_table()) return nullptr;
    for (auto& [k, v] : as_table()) {
        if (k == key) return &v;
    }
    return nullptr;
}

Value& Value::set(std::string key, Value val) {
    if (!is_table()) data = Table{};
    auto& tbl = as_table();
    for (auto& [k, v] : tbl) {
        if (k == key) {
            v = std::move(val);
            return v;
        }
    }
    tbl.emplace_back(std::move(key), std::move(val));
    return tbl.back().second;
}

bool Value::erase(std::string_view key) {
    if (!is_table()) return false;
    auto& tbl = as_table();
    for (auto it = tbl.begin(); it != tbl.end(); ++it) {
        if (it->first == key) {
            tbl.erase(it);
            return true;
        }
    }
    return false;
}

bool Value::operator==(const Value& other) const {
    if (data.index() != other.data.index()) return false;
    if (is_double()) {
        double a = as_double();
        double b = other.as_double();
        if (std::isnan(a) && std::isnan(b)) return true;
        return a == b;
    }
    if (is_table()) {
        const auto& a = as_table();
        const auto& b = other.as_table();
        if (a.size() != b.size()) return false;
        for (const auto& [k, v] : a) {
            const Value* ov = other.find(k);
            if (!ov || !(*ov == v)) return false;
        }
        return true;
    }
    return data == other.data;
}

namespace {

bool is_bare_key_char(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
}

Value* find_in_table(Table& tbl, std::string_view key) {
    for (auto& [k, v] : tbl) {
        if (k == key) return &v;
    }
    return nullptr;
}

Value& insert_in_table(Table& tbl, std::string key, Value val) {
    for (auto& [k, v] : tbl) {
        if (k == key) {
            v = std::move(val);
            return v;
        }
    }
    tbl.emplace_back(std::move(key), std::move(val));
    return tbl.back().second;
}

class Parser {
public:
    explicit Parser(std::string_view in) : in_(in) {}

    std::optional<Table> parse_document(std::string* error) {
        Table root;
        Table* current = &root;
        while (pos_ < in_.size()) {
            skip_ws_and_comments(true);
            if (pos_ >= in_.size()) break;

            if (in_[pos_] == '[') {
                bool is_array_table = (pos_ + 1 < in_.size() && in_[pos_ + 1] == '[');
                pos_ += is_array_table ? 2 : 1;
                skip_inline_ws();
                auto path = parse_key_path();
                if (!path) return fail_doc(error);
                skip_inline_ws();
                if (is_array_table) {
                    if (pos_ + 1 >= in_.size() || in_[pos_] != ']' || in_[pos_ + 1] != ']') {
                        fail("expected ']]' to close array table header");
                        return fail_doc(error);
                    }
                    pos_ += 2;
                } else {
                    if (pos_ >= in_.size() || in_[pos_] != ']') {
                        fail("expected ']' to close table header");
                        return fail_doc(error);
                    }
                    ++pos_;
                }
                if (!expect_line_end()) return fail_doc(error);

                Table* target = navigate_header(root, *path, is_array_table);
                if (!target) return fail_doc(error);
                current = target;
            } else {
                auto path = parse_key_path();
                if (!path) return fail_doc(error);
                skip_inline_ws();
                if (pos_ >= in_.size() || in_[pos_] != '=') {
                    fail("expected '=' after key");
                    return fail_doc(error);
                }
                ++pos_;
                skip_inline_ws();
                auto val = parse_value(0);
                if (!val) return fail_doc(error);
                if (!expect_line_end()) return fail_doc(error);
                if (!assign_path(*current, *path, std::move(*val))) return fail_doc(error);
            }
        }
        return root;
    }

private:
    static constexpr int kMaxDepth = 64;
    std::string_view in_;
    size_t pos_ = 0;
    size_t line_ = 1;
    std::string err_;

    std::nullopt_t fail_doc(std::string* error) {
        if (error) *error = err_.empty() ? "TOML syntax error" : err_;
        return std::nullopt;
    }

    bool fail(std::string msg) {
        if (err_.empty()) {
            err_ = "line " + std::to_string(line_) + ": " + std::move(msg);
        }
        return false;
    }

    void skip_inline_ws() {
        while (pos_ < in_.size() && (in_[pos_] == ' ' || in_[pos_] == '\t')) ++pos_;
    }

    void skip_ws_and_comments(bool allow_newlines) {
        while (pos_ < in_.size()) {
            char c = in_[pos_];
            if (c == ' ' || c == '\t') {
                ++pos_;
            } else if (allow_newlines && c == '\r') {
                ++pos_;
                if (pos_ < in_.size() && in_[pos_] == '\n') ++pos_;
                ++line_;
            } else if (allow_newlines && c == '\n') {
                ++pos_;
                ++line_;
            } else if (c == '#') {
                while (pos_ < in_.size() && in_[pos_] != '\n') ++pos_;
            } else {
                break;
            }
        }
    }

    bool expect_line_end() {
        skip_inline_ws();
        if (pos_ < in_.size() && in_[pos_] == '#') {
            while (pos_ < in_.size() && in_[pos_] != '\n') ++pos_;
        }
        if (pos_ >= in_.size()) return true;
        if (in_[pos_] == '\r') {
            ++pos_;
            if (pos_ < in_.size() && in_[pos_] == '\n') ++pos_;
            ++line_;
            return true;
        }
        if (in_[pos_] == '\n') {
            ++pos_;
            ++line_;
            return true;
        }
        return fail("unexpected trailing token on line");
    }

    Table* navigate_header(Table& root, const std::vector<std::string>& path, bool is_array_table) {
        Table* cur = &root;
        for (size_t i = 0; i < path.size(); ++i) {
            bool last = (i + 1 == path.size());
            Value* existing = find_in_table(*cur, path[i]);
            if (!last) {
                if (!existing) {
                    Value& created = insert_in_table(*cur, path[i], Value(Table{}));
                    cur = &created.as_table();
                } else if (existing->is_table()) {
                    cur = &existing->as_table();
                } else if (existing->is_array() && !existing->as_array().empty() &&
                           existing->as_array().back().is_table()) {
                    cur = &existing->as_array().back().as_table();
                } else {
                    fail("key conflict in table header");
                    return nullptr;
                }
            } else if (is_array_table) {
                if (!existing) {
                    Array arr;
                    arr.emplace_back(Table{});
                    Value& created = insert_in_table(*cur, path[i], Value(std::move(arr)));
                    return &created.as_array().back().as_table();
                }
                if (!existing->is_array()) {
                    fail("cannot redefine non-array as array of tables");
                    return nullptr;
                }
                existing->as_array().emplace_back(Table{});
                return &existing->as_array().back().as_table();
            } else {
                if (!existing) {
                    Value& created = insert_in_table(*cur, path[i], Value(Table{}));
                    return &created.as_table();
                }
                if (!existing->is_table()) {
                    fail("cannot redefine non-table as table");
                    return nullptr;
                }
                return &existing->as_table();
            }
        }
        return cur;
    }

    bool assign_path(Table& table, const std::vector<std::string>& path, Value value) {
        Table* cur = &table;
        for (size_t i = 0; i + 1 < path.size(); ++i) {
            Value* existing = find_in_table(*cur, path[i]);
            if (!existing) {
                Value& created = insert_in_table(*cur, path[i], Value(Table{}));
                cur = &created.as_table();
            } else if (existing->is_table()) {
                cur = &existing->as_table();
            } else {
                return fail("dotted key conflicts with non-table value");
            }
        }
        if (find_in_table(*cur, path.back()) != nullptr) {
            return fail("duplicate key '" + path.back() + "'");
        }
        insert_in_table(*cur, path.back(), std::move(value));
        return true;
    }

    std::optional<std::vector<std::string>> parse_key_path() {
        std::vector<std::string> path;
        while (true) {
            skip_inline_ws();
            auto seg = parse_single_key();
            if (!seg) return std::nullopt;
            path.push_back(std::move(*seg));
            skip_inline_ws();
            if (pos_ < in_.size() && in_[pos_] == '.') {
                ++pos_;
                continue;
            }
            break;
        }
        return path;
    }

    std::optional<std::string> parse_single_key() {
        if (pos_ >= in_.size()) {
            fail("expected key");
            return std::nullopt;
        }
        char c = in_[pos_];
        if (c == '"') return parse_basic_string(false);
        if (c == '\'') return parse_literal_string(false);
        size_t start = pos_;
        while (pos_ < in_.size() && is_bare_key_char(in_[pos_])) ++pos_;
        if (pos_ == start) {
            fail("invalid key");
            return std::nullopt;
        }
        return std::string(in_.substr(start, pos_ - start));
    }

    std::optional<uint32_t> parse_hex(int digits) {
        if (pos_ + static_cast<size_t>(digits) > in_.size()) {
            fail("truncated hex escape");
            return std::nullopt;
        }
        uint32_t v = 0;
        for (int i = 0; i < digits; ++i) {
            char c = in_[pos_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
            else {
                fail("invalid hex digit");
                return std::nullopt;
            }
        }
        if ((v >= 0xD800 && v <= 0xDFFF) || v > 0x10FFFF) {
            fail("invalid unicode scalar value");
            return std::nullopt;
        }
        return v;
    }

    std::optional<std::string> parse_basic_string(bool allow_multiline) {
        if (allow_multiline && in_.substr(pos_, 3) == "\"\"\"") {
            pos_ += 3;
            if (pos_ < in_.size() && in_[pos_] == '\r') {
                ++pos_;
                if (pos_ < in_.size() && in_[pos_] == '\n') ++pos_;
                ++line_;
            } else if (pos_ < in_.size() && in_[pos_] == '\n') {
                ++pos_;
                ++line_;
            }
            std::string out;
            while (pos_ < in_.size()) {
                if (in_.substr(pos_, 3) == "\"\"\"") {
                    pos_ += 3;
                    // Handle up to 2 extra quotes before closing delimiter
                    int extra = 0;
                    while (extra < 2 && pos_ < in_.size() && in_[pos_] == '"') {
                        out.push_back('"');
                        ++pos_;
                        ++extra;
                    }
                    return out;
                }
                char c = in_[pos_++];
                if (c == '\n') {
                    ++line_;
                    out.push_back('\n');
                } else if (c == '\\') {
                    // Line-ending backslash trims whitespace/newlines
                    size_t save = pos_;
                    while (pos_ < in_.size() && (in_[pos_] == ' ' || in_[pos_] == '\t')) ++pos_;
                    if (pos_ < in_.size() && (in_[pos_] == '\n' || in_[pos_] == '\r')) {
                        while (pos_ < in_.size() &&
                               (in_[pos_] == ' ' || in_[pos_] == '\t' || in_[pos_] == '\r' || in_[pos_] == '\n')) {
                            if (in_[pos_] == '\n') ++line_;
                            ++pos_;
                        }
                        continue;
                    }
                    pos_ = save;
                    if (!parse_escape(out)) return std::nullopt;
                } else {
                    out.push_back(c);
                }
            }
            fail("unterminated multiline basic string");
            return std::nullopt;
        }

        ++pos_;  // '"'
        std::string out;
        while (pos_ < in_.size()) {
            unsigned char c = static_cast<unsigned char>(in_[pos_++]);
            if (c == '"') return out;
            if (c == '\n' || c == '\r' || (c < 0x20 && c != '\t')) {
                fail("invalid character in basic string");
                return std::nullopt;
            }
            if (c == '\\') {
                if (!parse_escape(out)) return std::nullopt;
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
        fail("unterminated basic string");
        return std::nullopt;
    }

    bool parse_escape(std::string& out) {
        if (pos_ >= in_.size()) return fail("truncated escape");
        char e = in_[pos_++];
        switch (e) {
            case 'b': out.push_back('\b'); return true;
            case 't': out.push_back('\t'); return true;
            case 'n': out.push_back('\n'); return true;
            case 'f': out.push_back('\f'); return true;
            case 'r': out.push_back('\r'); return true;
            case '"': out.push_back('"'); return true;
            case '\\': out.push_back('\\'); return true;
            case 'u': {
                auto cp = parse_hex(4);
                if (!cp) return false;
                utf8::append_cp(out, *cp);
                return true;
            }
            case 'U': {
                auto cp = parse_hex(8);
                if (!cp) return false;
                utf8::append_cp(out, *cp);
                return true;
            }
            default:
                return fail("invalid escape sequence");
        }
    }

    std::optional<std::string> parse_literal_string(bool allow_multiline) {
        if (allow_multiline && in_.substr(pos_, 3) == "'''") {
            pos_ += 3;
            if (pos_ < in_.size() && in_[pos_] == '\r') {
                ++pos_;
                if (pos_ < in_.size() && in_[pos_] == '\n') ++pos_;
                ++line_;
            } else if (pos_ < in_.size() && in_[pos_] == '\n') {
                ++pos_;
                ++line_;
            }
            std::string out;
            while (pos_ < in_.size()) {
                if (in_.substr(pos_, 3) == "'''") {
                    pos_ += 3;
                    int extra = 0;
                    while (extra < 2 && pos_ < in_.size() && in_[pos_] == '\'') {
                        out.push_back('\'');
                        ++pos_;
                        ++extra;
                    }
                    return out;
                }
                char c = in_[pos_++];
                if (c == '\n') ++line_;
                out.push_back(c);
            }
            fail("unterminated multiline literal string");
            return std::nullopt;
        }

        ++pos_;  // '\''
        std::string out;
        while (pos_ < in_.size()) {
            unsigned char c = static_cast<unsigned char>(in_[pos_++]);
            if (c == '\'') return out;
            if (c == '\n' || c == '\r' || (c < 0x20 && c != '\t')) {
                fail("invalid character in literal string");
                return std::nullopt;
            }
            out.push_back(static_cast<char>(c));
        }
        fail("unterminated literal string");
        return std::nullopt;
    }

    std::optional<Value> parse_value(int depth) {
        if (depth > kMaxDepth) {
            fail("maximum nesting depth exceeded");
            return std::nullopt;
        }
        if (pos_ >= in_.size()) {
            fail("expected value");
            return std::nullopt;
        }
        char c = in_[pos_];
        if (c == '"') {
            auto s = parse_basic_string(true);
            if (!s) return std::nullopt;
            return Value(std::move(*s));
        }
        if (c == '\'') {
            auto s = parse_literal_string(true);
            if (!s) return std::nullopt;
            return Value(std::move(*s));
        }
        if (c == '[') return parse_array(depth + 1);
        if (c == '{') return parse_inline_table(depth + 1);

        // Read scalar token until delimiter
        size_t start = pos_;
        while (pos_ < in_.size()) {
            char ch = in_[pos_];
            if (ch == ',' || ch == ']' || ch == '}' || ch == '#' || ch == '\n' || ch == '\r') break;
            // Allow space inside RFC 3339 date-time ("2026-10-28 10:25:00")
            if (ch == ' ' || ch == '\t') {
                if (pos_ - start == 10 && in_[start + 4] == '-' && in_[start + 7] == '-' &&
                    pos_ + 1 < in_.size() && std::isdigit(static_cast<unsigned char>(in_[pos_ + 1]))) {
                    ++pos_;
                    continue;
                }
                break;
            }
            ++pos_;
        }
        std::string_view token = utf8::trim_view(in_.substr(start, pos_ - start));
        if (token.empty()) {
            fail("expected value");
            return std::nullopt;
        }
        return parse_scalar(token);
    }

    std::optional<Value> parse_scalar(std::string_view token) {
        if (token == "true") return Value(true);
        if (token == "false") return Value(false);
        if (token == "inf" || token == "+inf") return Value(std::numeric_limits<double>::infinity());
        if (token == "-inf") return Value(-std::numeric_limits<double>::infinity());
        if (token == "nan" || token == "+nan" || token == "-nan") return Value(std::numeric_limits<double>::quiet_NaN());

        // Date / Time / DateTime check
        auto is_dig = [](char c) { return c >= '0' && c <= '9'; };
        if (token.size() >= 8 && is_dig(token[0]) && is_dig(token[1]) && token[2] == ':' &&
            is_dig(token[3]) && is_dig(token[4]) && token[5] == ':') {
            return Value(DateTime{std::string(token)});
        }
        if (token.size() >= 10 && is_dig(token[0]) && is_dig(token[1]) && is_dig(token[2]) && is_dig(token[3]) &&
            token[4] == '-' && is_dig(token[5]) && is_dig(token[6]) && token[7] == '-' &&
            is_dig(token[8]) && is_dig(token[9])) {
            return Value(DateTime{std::string(token)});
        }

        // Remove TOML underscores for numeric parsing
        std::string clean;
        clean.reserve(token.size());
        for (size_t i = 0; i < token.size(); ++i) {
            if (token[i] == '_') {
                if (i == 0 || i + 1 == token.size()) {
                    fail("invalid underscore in number");
                    return std::nullopt;
                }
                continue;
            }
            clean.push_back(token[i]);
        }

        // Base-prefixed integers (0x, 0o, 0b)
        if (clean.size() > 2 && clean[0] == '0' && (clean[1] == 'x' || clean[1] == 'o' || clean[1] == 'b')) {
            int base = (clean[1] == 'x') ? 16 : (clean[1] == 'o') ? 8 : 2;
            int64_t ival = 0;
            auto [ptr, ec] = std::from_chars(clean.data() + 2, clean.data() + clean.size(), ival, base);
            if (ec == std::errc{} && ptr == clean.data() + clean.size()) return Value(ival);
            fail("invalid integer literal");
            return std::nullopt;
        }

        bool looks_float = (clean.find('.') != std::string::npos || clean.find('e') != std::string::npos ||
                            clean.find('E') != std::string::npos);
        if (!looks_float) {
            std::string_view sv = clean;
            if (!sv.empty() && sv[0] == '+') sv.remove_prefix(1);
            int64_t ival = 0;
            auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), ival);
            if (ec == std::errc{} && ptr == sv.data() + sv.size()) return Value(ival);
            if (ec == std::errc::result_out_of_range) {
                // Overflow into double so validator handles out-of-range numbers gracefully
                char* end = nullptr;
                double d = std::strtod(clean.c_str(), &end);
                if (end == clean.c_str() + clean.size()) return Value(d);
            }
            fail("invalid integer literal");
            return std::nullopt;
        }

        char* end = nullptr;
        double dval = std::strtod(clean.c_str(), &end);
        if (!end || end != clean.c_str() + clean.size()) {
            fail("invalid floating-point literal");
            return std::nullopt;
        }
        return Value(dval);
    }

    std::optional<Value> parse_array(int depth) {
        ++pos_;  // '['
        Array arr;
        while (true) {
            skip_ws_and_comments(true);
            if (pos_ >= in_.size()) {
                fail("unterminated array");
                return std::nullopt;
            }
            if (in_[pos_] == ']') {
                ++pos_;
                return Value(std::move(arr));
            }
            auto elem = parse_value(depth);
            if (!elem) return std::nullopt;
            arr.push_back(std::move(*elem));
            skip_ws_and_comments(true);
            if (pos_ >= in_.size()) {
                fail("unterminated array");
                return std::nullopt;
            }
            if (in_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (in_[pos_] == ']') {
                ++pos_;
                return Value(std::move(arr));
            }
            fail("expected ',' or ']' in array");
            return std::nullopt;
        }
    }

    std::optional<Value> parse_inline_table(int depth) {
        ++pos_;  // '{'
        Table tbl;
        skip_inline_ws();
        if (pos_ < in_.size() && in_[pos_] == '}') {
            ++pos_;
            return Value(std::move(tbl));
        }
        while (true) {
            skip_inline_ws();
            auto path = parse_key_path();
            if (!path) return std::nullopt;
            skip_inline_ws();
            if (pos_ >= in_.size() || in_[pos_] != '=') {
                fail("expected '=' in inline table");
                return std::nullopt;
            }
            ++pos_;
            skip_inline_ws();
            auto val = parse_value(depth);
            if (!val) return std::nullopt;
            if (!assign_path(tbl, *path, std::move(*val))) return std::nullopt;
            skip_inline_ws();
            if (pos_ >= in_.size()) {
                fail("unterminated inline table");
                return std::nullopt;
            }
            if (in_[pos_] == '}') {
                ++pos_;
                return Value(std::move(tbl));
            }
            if (in_[pos_] != ',') {
                fail("expected ',' or '}' in inline table");
                return std::nullopt;
            }
            ++pos_;
        }
    }
};

}  // namespace

std::optional<Table> parse(std::string_view input, std::string* error) {
    Parser parser(input);
    return parser.parse_document(error);
}

std::string format_key(std::string_view key) {
    if (!key.empty() && std::all_of(key.begin(), key.end(), is_bare_key_char)) {
        return std::string(key);
    }
    return json::escape_string(key);
}

std::string format_value(const Value& value) {
    if (value.is_string()) {
        return json::escape_string(value.as_string());
    }
    if (value.is_bool()) {
        return value.as_bool() ? "true" : "false";
    }
    if (value.is_int()) {
        return std::to_string(value.as_int());
    }
    if (value.is_double()) {
        double d = value.as_double();
        if (std::isnan(d)) return "nan";
        if (std::isinf(d)) return d > 0 ? "inf" : "-inf";
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.17g", d);
        std::string s(buf);
        if (s.find('.') == std::string::npos && s.find('e') == std::string::npos && s.find('E') == std::string::npos) {
            s += ".0";
        }
        return s;
    }
    if (value.is_datetime()) {
        return value.as_datetime().raw;
    }
    if (value.is_array()) {
        std::string out = "[";
        const auto& arr = value.as_array();
        for (size_t i = 0; i < arr.size(); ++i) {
            if (i > 0) out += ", ";
            out += format_value(arr[i]);
        }
        out.push_back(']');
        return out;
    }
    if (value.is_table()) {
        const auto& tbl = value.as_table();
        if (tbl.empty()) return "{  }";
        std::string out = "{ ";
        for (size_t i = 0; i < tbl.size(); ++i) {
            if (i > 0) out += ", ";
            out += format_key(tbl[i].first);
            out += " = ";
            out += format_value(tbl[i].second);
        }
        out += " }";
        return out;
    }
    return "\"\"";
}

}  // namespace lyst::toml
