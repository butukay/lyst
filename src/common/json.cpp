#include "json.hpp"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace lyst::json {

const Value* Value::find(std::string_view key) const {
    if (!is_object()) return nullptr;
    for (const auto& [k, v] : as_object()) {
        if (k == key) return &v;
    }
    return nullptr;
}

Value* Value::find(std::string_view key) {
    if (!is_object()) return nullptr;
    for (auto& [k, v] : as_object()) {
        if (k == key) return &v;
    }
    return nullptr;
}

Value& Value::set(std::string key, Value val) {
    if (!is_object()) data = Object{};
    auto& obj = as_object();
    for (auto& [k, v] : obj) {
        if (k == key) {
            v = std::move(val);
            return v;
        }
    }
    obj.emplace_back(std::move(key), std::move(val));
    return obj.back().second;
}

namespace {

void append_utf8(std::string& out, uint32_t cp) {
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

class Parser {
public:
    explicit Parser(std::string_view in) : in_(in) {}

    std::optional<Value> parse_root(std::string* err) {
        skip_ws();
        auto val = parse_value(0);
        if (!val) {
            if (err) *err = err_;
            return std::nullopt;
        }
        skip_ws();
        if (pos_ != in_.size()) {
            if (err) *err = "trailing characters after JSON value";
            return std::nullopt;
        }
        return val;
    }

private:
    static constexpr int kMaxDepth = 64;
    std::string_view in_;
    size_t pos_ = 0;
    std::string err_;

    bool fail(std::string msg) {
        if (err_.empty()) err_ = std::move(msg);
        return false;
    }

    void skip_ws() {
        while (pos_ < in_.size()) {
            char c = in_[pos_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') ++pos_;
            else break;
        }
    }

    std::optional<Value> parse_value(int depth) {
        if (depth > kMaxDepth) {
            fail("maximum nesting depth exceeded");
            return std::nullopt;
        }
        skip_ws();
        if (pos_ >= in_.size()) {
            fail("unexpected end of JSON");
            return std::nullopt;
        }
        char c = in_[pos_];
        if (c == '"') {
            auto s = parse_string();
            if (!s) return std::nullopt;
            return Value(std::move(*s));
        }
        if (c == '{') return parse_object(depth + 1);
        if (c == '[') return parse_array(depth + 1);
        if (c == 't') {
            if (in_.substr(pos_, 4) == "true") { pos_ += 4; return Value(true); }
            fail("invalid token");
            return std::nullopt;
        }
        if (c == 'f') {
            if (in_.substr(pos_, 5) == "false") { pos_ += 5; return Value(false); }
            fail("invalid token");
            return std::nullopt;
        }
        if (c == 'n') {
            if (in_.substr(pos_, 4) == "null") { pos_ += 4; return Value(nullptr); }
            fail("invalid token");
            return std::nullopt;
        }
        if (c == '-' || (c >= '0' && c <= '9')) return parse_number();
        fail("unexpected character in JSON");
        return std::nullopt;
    }

    std::optional<uint32_t> parse_hex4() {
        if (pos_ + 4 > in_.size()) {
            fail("truncated unicode escape");
            return std::nullopt;
        }
        uint32_t val = 0;
        for (int i = 0; i < 4; ++i) {
            char c = in_[pos_++];
            val <<= 4;
            if (c >= '0' && c <= '9') val |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') val |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') val |= static_cast<uint32_t>(c - 'A' + 10);
            else {
                fail("invalid hex digit in unicode escape");
                return std::nullopt;
            }
        }
        return val;
    }

    std::optional<std::string> parse_string() {
        if (pos_ >= in_.size() || in_[pos_] != '"') {
            fail("expected '\"'");
            return std::nullopt;
        }
        ++pos_;
        std::string out;
        while (pos_ < in_.size()) {
            unsigned char c = static_cast<unsigned char>(in_[pos_++]);
            if (c == '"') return out;
            if (c < 0x20) {
                fail("unescaped control character in string");
                return std::nullopt;
            }
            if (c != '\\') {
                out.push_back(static_cast<char>(c));
                continue;
            }
            if (pos_ >= in_.size()) {
                fail("truncated escape sequence");
                return std::nullopt;
            }
            char e = in_[pos_++];
            switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    auto u1 = parse_hex4();
                    if (!u1) return std::nullopt;
                    uint32_t cp = *u1;
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (pos_ + 2 > in_.size() || in_[pos_] != '\\' || in_[pos_ + 1] != 'u') {
                            fail("unpaired high surrogate");
                            return std::nullopt;
                        }
                        pos_ += 2;
                        auto u2 = parse_hex4();
                        if (!u2 || *u2 < 0xDC00 || *u2 > 0xDFFF) {
                            fail("invalid low surrogate");
                            return std::nullopt;
                        }
                        cp = 0x10000 + (((cp - 0xD800) << 10) | (*u2 - 0xDC00));
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        fail("unexpected low surrogate");
                        return std::nullopt;
                    }
                    append_utf8(out, cp);
                    break;
                }
                default:
                    fail("invalid escape sequence");
                    return std::nullopt;
            }
        }
        fail("unterminated string");
        return std::nullopt;
    }

    std::optional<Value> parse_number() {
        size_t start = pos_;
        if (in_[pos_] == '-') ++pos_;
        if (pos_ >= in_.size()) {
            fail("invalid number");
            return std::nullopt;
        }
        if (in_[pos_] == '0') {
            ++pos_;
        } else if (in_[pos_] >= '1' && in_[pos_] <= '9') {
            while (pos_ < in_.size() && in_[pos_] >= '0' && in_[pos_] <= '9') ++pos_;
        } else {
            fail("invalid number");
            return std::nullopt;
        }
        bool is_float = false;
        if (pos_ < in_.size() && in_[pos_] == '.') {
            is_float = true;
            ++pos_;
            if (pos_ >= in_.size() || in_[pos_] < '0' || in_[pos_] > '9') {
                fail("invalid fractional number");
                return std::nullopt;
            }
            while (pos_ < in_.size() && in_[pos_] >= '0' && in_[pos_] <= '9') ++pos_;
        }
        if (pos_ < in_.size() && (in_[pos_] == 'e' || in_[pos_] == 'E')) {
            is_float = true;
            ++pos_;
            if (pos_ < in_.size() && (in_[pos_] == '+' || in_[pos_] == '-')) ++pos_;
            if (pos_ >= in_.size() || in_[pos_] < '0' || in_[pos_] > '9') {
                fail("invalid exponent");
                return std::nullopt;
            }
            while (pos_ < in_.size() && in_[pos_] >= '0' && in_[pos_] <= '9') ++pos_;
        }
        std::string_view token = in_.substr(start, pos_ - start);
        if (!is_float) {
            int64_t ival = 0;
            auto [ptr, ec] = std::from_chars(token.data(), token.data() + token.size(), ival);
            if (ec == std::errc{} && ptr == token.data() + token.size()) {
                return Value(ival);
            }
        }
        std::string buf(token);
        char* end = nullptr;
        double dval = std::strtod(buf.c_str(), &end);
        if (!end || end != buf.c_str() + buf.size() || !std::isfinite(dval)) {
            fail("number out of range");
            return std::nullopt;
        }
        return Value(dval);
    }

    std::optional<Value> parse_array(int depth) {
        ++pos_;  // '['
        Array arr;
        skip_ws();
        if (pos_ < in_.size() && in_[pos_] == ']') {
            ++pos_;
            return Value(std::move(arr));
        }
        while (true) {
            auto elem = parse_value(depth);
            if (!elem) return std::nullopt;
            arr.push_back(std::move(*elem));
            skip_ws();
            if (pos_ >= in_.size()) {
                fail("unterminated array");
                return std::nullopt;
            }
            if (in_[pos_] == ']') {
                ++pos_;
                return Value(std::move(arr));
            }
            if (in_[pos_] != ',') {
                fail("expected ',' or ']' in array");
                return std::nullopt;
            }
            ++pos_;
        }
    }

    std::optional<Value> parse_object(int depth) {
        ++pos_;  // '{'
        Object obj;
        skip_ws();
        if (pos_ < in_.size() && in_[pos_] == '}') {
            ++pos_;
            return Value(std::move(obj));
        }
        while (true) {
            skip_ws();
            auto key = parse_string();
            if (!key) return std::nullopt;
            skip_ws();
            if (pos_ >= in_.size() || in_[pos_] != ':') {
                fail("expected ':' after object key");
                return std::nullopt;
            }
            ++pos_;
            auto val = parse_value(depth);
            if (!val) return std::nullopt;
            bool replaced = false;
            for (auto& [k, v] : obj) {
                if (k == *key) {
                    v = std::move(*val);
                    replaced = true;
                    break;
                }
            }
            if (!replaced) obj.emplace_back(std::move(*key), std::move(*val));
            skip_ws();
            if (pos_ >= in_.size()) {
                fail("unterminated object");
                return std::nullopt;
            }
            if (in_[pos_] == '}') {
                ++pos_;
                return Value(std::move(obj));
            }
            if (in_[pos_] != ',') {
                fail("expected ',' or '}' in object");
                return std::nullopt;
            }
            ++pos_;
        }
    }
};

void write_value(std::string& out, const Value& val, int indent, int level) {
    if (val.is_null()) {
        out += "null";
    } else if (val.is_bool()) {
        out += val.as_bool() ? "true" : "false";
    } else if (val.is_int()) {
        out += std::to_string(val.as_int());
    } else if (val.is_double()) {
        double d = val.as_number();
        if (!std::isfinite(d)) {
            out += "null";
        } else {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%.17g", d);
            out += buf;
        }
    } else if (val.is_string()) {
        out += escape_string(val.as_string());
    } else if (val.is_array()) {
        const auto& arr = val.as_array();
        if (arr.empty()) {
            out += "[]";
            return;
        }
        out.push_back('[');
        for (size_t i = 0; i < arr.size(); ++i) {
            if (i > 0) out.push_back(',');
            if (indent >= 0) {
                out.push_back('\n');
                out.append(static_cast<size_t>((level + 1) * indent), ' ');
            }
            write_value(out, arr[i], indent, level + 1);
        }
        if (indent >= 0) {
            out.push_back('\n');
            out.append(static_cast<size_t>(level * indent), ' ');
        }
        out.push_back(']');
    } else if (val.is_object()) {
        const auto& obj = val.as_object();
        if (obj.empty()) {
            out += "{}";
            return;
        }
        out.push_back('{');
        for (size_t i = 0; i < obj.size(); ++i) {
            if (i > 0) out.push_back(',');
            if (indent >= 0) {
                out.push_back('\n');
                out.append(static_cast<size_t>((level + 1) * indent), ' ');
            }
            out += escape_string(obj[i].first);
            out += (indent >= 0) ? ": " : ":";
            write_value(out, obj[i].second, indent, level + 1);
        }
        if (indent >= 0) {
            out.push_back('\n');
            out.append(static_cast<size_t>(level * indent), ' ');
        }
        out.push_back('}');
    }
}

}  // namespace

std::string escape_string(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 2);
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
    return out;
}

std::optional<Value> parse(std::string_view input, std::string* error) {
    Parser parser(input);
    return parser.parse_root(error);
}

std::string stringify(const Value& value, int indent) {
    std::string out;
    write_value(out, value, indent, 0);
    return out;
}

}  // namespace lyst::json
