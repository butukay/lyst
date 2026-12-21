#include "calc.hpp"
#include "utf8.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace lyst::calc {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kE = 2.71828182845904523536;
constexpr double kTau = 6.28318530717958647692;
constexpr int kMaxDepth = 64;

enum class TokKind {
    Number,
    Ident,
    Plus,
    Minus,
    Star,
    Slash,
    Percent,
    Caret,
    LParen,
    RParen,
    Comma,
    End,
};

struct Token {
    TokKind kind = TokKind::End;
    double number = 0.0;
    std::string text;
};

struct LexResult {
    std::vector<Token> tokens;
    bool has_math_signal = false;  // operator, function, parens, 0x/0b, or constant with op
    bool ok = true;
};

LexResult tokenize(std::string_view in) {
    LexResult res;
    size_t i = 0;
    while (i < in.size()) {
        unsigned char c = static_cast<unsigned char>(in[i]);
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            ++i;
            continue;
        }
        // UTF-8 × (U+00D7 = C3 97) and ÷ (U+00F7 = C3 B7) and − (U+2212 = E2 88 92)
        if (c == 0xC3 && i + 1 < in.size()) {
            unsigned char c1 = static_cast<unsigned char>(in[i + 1]);
            if (c1 == 0x97) {
                res.tokens.push_back({TokKind::Star, 0.0, "*"});
                res.has_math_signal = true;
                i += 2;
                continue;
            }
            if (c1 == 0xB7) {
                res.tokens.push_back({TokKind::Slash, 0.0, "/"});
                res.has_math_signal = true;
                i += 2;
                continue;
            }
        }
        if (c == 0xE2 && i + 2 < in.size() && static_cast<unsigned char>(in[i + 1]) == 0x88 &&
            static_cast<unsigned char>(in[i + 2]) == 0x92) {
            res.tokens.push_back({TokKind::Minus, 0.0, "-"});
            res.has_math_signal = true;
            i += 3;
            continue;
        }

        if (c == '+') { res.tokens.push_back({TokKind::Plus, 0.0, "+"}); res.has_math_signal = true; ++i; continue; }
        if (c == '-') { res.tokens.push_back({TokKind::Minus, 0.0, "-"}); res.has_math_signal = true; ++i; continue; }
        if (c == '*') {
            if (i + 1 < in.size() && in[i + 1] == '*') {
                res.tokens.push_back({TokKind::Caret, 0.0, "**"});
                i += 2;
            } else {
                res.tokens.push_back({TokKind::Star, 0.0, "*"});
                ++i;
            }
            res.has_math_signal = true;
            continue;
        }
        if (c == '/') { res.tokens.push_back({TokKind::Slash, 0.0, "/"}); res.has_math_signal = true; ++i; continue; }
        if (c == '%') { res.tokens.push_back({TokKind::Percent, 0.0, "%"}); res.has_math_signal = true; ++i; continue; }
        if (c == '^') { res.tokens.push_back({TokKind::Caret, 0.0, "^"}); res.has_math_signal = true; ++i; continue; }
        if (c == '(') { res.tokens.push_back({TokKind::LParen, 0.0, "("}); res.has_math_signal = true; ++i; continue; }
        if (c == ')') { res.tokens.push_back({TokKind::RParen, 0.0, ")"}); res.has_math_signal = true; ++i; continue; }
        if (c == ',') { res.tokens.push_back({TokKind::Comma, 0.0, ","}); ++i; continue; }

        // Numbers (decimal, 0x hex, 0b binary)
        if ((c >= '0' && c <= '9') || (c == '.' && i + 1 < in.size() && in[i + 1] >= '0' && in[i + 1] <= '9')) {
            if (c == '0' && i + 2 < in.size() && (in[i + 1] == 'x' || in[i + 1] == 'X')) {
                size_t start = i + 2;
                i = start;
                uint64_t v = 0;
                int digits = 0;
                while (i < in.size()) {
                    char h = in[i];
                    if (h == '_') { ++i; continue; }
                    int d = -1;
                    if (h >= '0' && h <= '9') d = h - '0';
                    else if (h >= 'a' && h <= 'f') d = h - 'a' + 10;
                    else if (h >= 'A' && h <= 'F') d = h - 'A' + 10;
                    else break;
                    v = (v << 4) | static_cast<uint64_t>(d);
                    ++digits;
                    ++i;
                }
                if (digits == 0) { res.ok = false; return res; }
                res.tokens.push_back({TokKind::Number, static_cast<double>(v), ""});
                res.has_math_signal = true;
                continue;
            }
            if (c == '0' && i + 2 < in.size() && (in[i + 1] == 'b' || in[i + 1] == 'B')) {
                i += 2;
                uint64_t v = 0;
                int digits = 0;
                while (i < in.size()) {
                    char b = in[i];
                    if (b == '_') { ++i; continue; }
                    if (b == '0' || b == '1') {
                        v = (v << 1) | static_cast<uint64_t>(b - '0');
                        ++digits;
                        ++i;
                    } else {
                        break;
                    }
                }
                if (digits == 0) { res.ok = false; return res; }
                res.tokens.push_back({TokKind::Number, static_cast<double>(v), ""});
                res.has_math_signal = true;
                continue;
            }

            std::string buf;
            bool seen_dot = false;
            bool seen_exp = false;
            while (i < in.size()) {
                char ch = in[i];
                if (ch == '_') { ++i; continue; }
                if (ch >= '0' && ch <= '9') {
                    buf.push_back(ch);
                    ++i;
                } else if (ch == '.' && !seen_dot && !seen_exp) {
                    seen_dot = true;
                    buf.push_back(ch);
                    ++i;
                } else if ((ch == 'e' || ch == 'E') && !seen_exp && !buf.empty()) {
                    size_t next = i + 1;
                    if (next < in.size() && (in[next] == '+' || in[next] == '-')) ++next;
                    if (next < in.size() && in[next] >= '0' && in[next] <= '9') {
                        seen_exp = true;
                        buf.push_back(ch);
                        ++i;
                        if (in[i] == '+' || in[i] == '-') buf.push_back(in[i++]);
                    } else {
                        break;
                    }
                } else {
                    break;
                }
            }
            char* end = nullptr;
            double val = std::strtod(buf.c_str(), &end);
            if (!end || end != buf.c_str() + buf.size() || !std::isfinite(val)) {
                res.ok = false;
                return res;
            }
            res.tokens.push_back({TokKind::Number, val, ""});
            continue;
        }

        // Identifiers (constants and functions)
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
            size_t start = i;
            while (i < in.size() &&
                   ((in[i] >= 'a' && in[i] <= 'z') || (in[i] >= 'A' && in[i] <= 'Z') ||
                    (in[i] >= '0' && in[i] <= '9'))) {
                ++i;
            }
            std::string id(in.substr(start, i - start));
            for (char& ch : id) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            res.tokens.push_back({TokKind::Ident, 0.0, std::move(id)});
            continue;
        }

        res.ok = false;
        return res;
    }
    res.tokens.push_back({TokKind::End, 0.0, ""});
    return res;
}

struct TermVal {
    double value = 0.0;
    bool is_percent = false;
};

class Parser {
public:
    explicit Parser(const std::vector<Token>& toks) : toks_(toks) {}

    std::optional<double> parse() {
        auto v = parse_expr(0);
        if (!v || peek().kind != TokKind::End || !std::isfinite(*v)) return std::nullopt;
        return v;
    }

private:
    const std::vector<Token>& toks_;
    size_t pos_ = 0;

    const Token& peek(size_t offset = 0) const {
        size_t idx = std::min(pos_ + offset, toks_.size() - 1);
        return toks_[idx];
    }

    const Token& consume() {
        const Token& t = peek();
        if (pos_ + 1 < toks_.size()) ++pos_;
        return t;
    }

    std::optional<double> parse_expr(int depth) {
        if (depth > kMaxDepth) return std::nullopt;
        auto lhs_term = parse_term(depth + 1);
        if (!lhs_term) return std::nullopt;
        double lhs = lhs_term->value;

        while (peek().kind == TokKind::Plus || peek().kind == TokKind::Minus) {
            TokKind op = consume().kind;
            auto rhs_term = parse_term(depth + 1);
            if (!rhs_term) return std::nullopt;
            // Support natural percentage math: "100 + 15%" -> 115, "200 - 20%" -> 160
            double delta = rhs_term->is_percent ? (lhs * rhs_term->value) : rhs_term->value;
            lhs = (op == TokKind::Plus) ? (lhs + delta) : (lhs - delta);
            if (!std::isfinite(lhs)) return std::nullopt;
        }
        return lhs;
    }

    std::optional<TermVal> parse_term(int depth) {
        if (depth > kMaxDepth) return std::nullopt;
        auto lhs = parse_power(depth + 1);
        if (!lhs) return std::nullopt;
        TermVal acc = *lhs;

        while (true) {
            TokKind k = peek().kind;
            if (k == TokKind::Star || k == TokKind::Slash) {
                consume();
                auto rhs = parse_power(depth + 1);
                if (!rhs) return std::nullopt;
                if (k == TokKind::Star) {
                    acc.value *= rhs->value;
                } else {
                    if (rhs->value == 0.0) return std::nullopt;
                    acc.value /= rhs->value;
                }
                acc.is_percent = false;
                if (!std::isfinite(acc.value)) return std::nullopt;
            } else if (k == TokKind::Percent) {
                // Binary modulo only if followed by a primary expression; otherwise postfix % was already consumed
                // inside parse_postfix.
                TokKind next = peek(1).kind;
                if (next == TokKind::Number || next == TokKind::Ident || next == TokKind::LParen ||
                    next == TokKind::Plus || next == TokKind::Minus) {
                    consume();
                    auto rhs = parse_power(depth + 1);
                    if (!rhs || rhs->value == 0.0) return std::nullopt;
                    acc.value = std::fmod(acc.value, rhs->value);
                    acc.is_percent = false;
                    if (!std::isfinite(acc.value)) return std::nullopt;
                } else {
                    break;
                }
            } else if (k == TokKind::LParen || k == TokKind::Ident) {
                // Implicit multiplication: 2(3+4), 2pi, (2+1)(3+1)
                auto rhs = parse_power(depth + 1);
                if (!rhs) return std::nullopt;
                acc.value *= rhs->value;
                acc.is_percent = false;
                if (!std::isfinite(acc.value)) return std::nullopt;
            } else {
                break;
            }
        }
        return acc;
    }

    std::optional<TermVal> parse_power(int depth) {
        if (depth > kMaxDepth) return std::nullopt;
        auto base = parse_unary(depth + 1);
        if (!base) return std::nullopt;
        if (peek().kind == TokKind::Caret) {
            consume();
            auto exp = parse_power(depth + 1);  // right-associative
            if (!exp) return std::nullopt;
            double v = std::pow(base->value, exp->value);
            if (!std::isfinite(v)) return std::nullopt;
            return TermVal{v, false};
        }
        return base;
    }

    std::optional<TermVal> parse_unary(int depth) {
        if (depth > kMaxDepth) return std::nullopt;
        if (peek().kind == TokKind::Plus) {
            consume();
            return parse_unary(depth + 1);
        }
        if (peek().kind == TokKind::Minus) {
            consume();
            auto v = parse_unary(depth + 1);
            if (!v) return std::nullopt;
            return TermVal{-v->value, v->is_percent};
        }
        return parse_postfix(depth + 1);
    }

    std::optional<TermVal> parse_postfix(int depth) {
        auto val = parse_primary(depth + 1);
        if (!val) return std::nullopt;
        TermVal out{*val, false};
        // Postfix '%' when NOT followed by an operand (so "10 % 3" stays modulo, while "15%" / "100 + 15%" is percent)
        if (peek().kind == TokKind::Percent) {
            TokKind next = peek(1).kind;
            bool is_modulo = (next == TokKind::Number || next == TokKind::Ident || next == TokKind::LParen);
            if (!is_modulo) {
                consume();
                out.value /= 100.0;
                out.is_percent = true;
            }
        }
        return out;
    }

    std::optional<double> parse_primary(int depth) {
        if (depth > kMaxDepth) return std::nullopt;
        const Token& t = peek();
        if (t.kind == TokKind::Number) {
            consume();
            return t.number;
        }
        if (t.kind == TokKind::LParen) {
            consume();
            auto v = parse_expr(depth + 1);
            if (!v || peek().kind != TokKind::RParen) return std::nullopt;
            consume();
            return v;
        }
        if (t.kind == TokKind::Ident) {
            std::string name = consume().text;
            if (peek().kind == TokKind::LParen) {
                consume();
                std::vector<double> args;
                if (peek().kind != TokKind::RParen) {
                    while (true) {
                        auto arg = parse_expr(depth + 1);
                        if (!arg) return std::nullopt;
                        args.push_back(*arg);
                        if (peek().kind == TokKind::Comma) {
                            consume();
                            continue;
                        }
                        break;
                    }
                }
                if (peek().kind != TokKind::RParen) return std::nullopt;
                consume();
                return eval_func(name, args);
            }
            if (name == "pi") return kPi;
            if (name == "e") return kE;
            if (name == "tau") return kTau;
            return std::nullopt;
        }
        return std::nullopt;
    }

    static std::optional<double> eval_func(std::string_view name, const std::vector<double>& args) {
        if (args.size() == 1) {
            double x = args[0];
            if (name == "sqrt") return (x >= 0.0) ? std::optional<double>(std::sqrt(x)) : std::nullopt;
            if (name == "abs") return std::fabs(x);
            if (name == "sin") return std::sin(x);
            if (name == "cos") return std::cos(x);
            if (name == "tan") return std::tan(x);
            if (name == "ln" || name == "log") return (x > 0.0) ? std::optional<double>(std::log(x)) : std::nullopt;
            if (name == "log10") return (x > 0.0) ? std::optional<double>(std::log10(x)) : std::nullopt;
            if (name == "log2") return (x > 0.0) ? std::optional<double>(std::log2(x)) : std::nullopt;
            if (name == "exp") return std::exp(x);
            if (name == "floor") return std::floor(x);
            if (name == "ceil") return std::ceil(x);
            if (name == "round") return std::round(x);
            return std::nullopt;
        }
        if (args.size() == 2) {
            if (name == "pow") return std::pow(args[0], args[1]);
            if (name == "min") return std::min(args[0], args[1]);
            if (name == "max") return std::max(args[0], args[1]);
            return std::nullopt;
        }
        return std::nullopt;
    }
};

std::string format_raw(double v) {
    if (v == 0.0) return "0";  // normalize -0
    double rounded = std::round(v);
    if (std::fabs(v) < 1e15 && std::fabs(v - rounded) <= 1e-11 * std::max(1.0, std::fabs(v))) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.0f", rounded);
        return buf;
    }
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.12g", v);
    return buf;
}

std::string format_display(const std::string& raw) {
    // Only group digits for non-scientific numbers with >= 4 integer digits
    if (raw.find('e') != std::string::npos || raw.find('E') != std::string::npos) return raw;
    size_t start = (!raw.empty() && raw[0] == '-') ? 1 : 0;
    size_t dot = raw.find('.');
    size_t int_end = (dot == std::string::npos) ? raw.size() : dot;
    size_t int_len = int_end - start;
    if (int_len < 4) return raw;

    std::string out;
    if (start == 1) out.push_back('-');
    for (size_t i = 0; i < int_len; ++i) {
        if (i > 0 && (int_len - i) % 3 == 0) out.push_back(' ');
        out.push_back(raw[start + i]);
    }
    if (dot != std::string::npos) out.append(raw.substr(dot));
    return out;
}

}  // namespace

std::optional<Result> evaluate(std::string_view input) {
    std::string_view trimmed = utf8::trim_view(input);
    if (trimmed.empty() || trimmed.size() > 256) return std::nullopt;

    bool explicit_eq = false;
    if (trimmed[0] == '=') {
        explicit_eq = true;
        trimmed = utf8::trim_view(trimmed.substr(1));
        if (trimmed.empty()) return std::nullopt;
    }

    LexResult lex = tokenize(trimmed);
    if (!lex.ok || lex.tokens.size() <= 1) return std::nullopt;
    if (!explicit_eq && !lex.has_math_signal) return std::nullopt;

    Parser parser(lex.tokens);
    auto val = parser.parse();
    if (!val || !std::isfinite(*val)) return std::nullopt;

    double v = (*val == 0.0) ? 0.0 : *val;
    std::string raw = format_raw(v);
    std::string formatted = format_display(raw);
    return Result{v, std::move(raw), std::move(formatted), std::string(trimmed)};
}

}  // namespace lyst::calc
