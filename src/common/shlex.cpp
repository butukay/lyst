#include "shlex.hpp"

#include <cstdlib>
#include <pwd.h>
#include <unistd.h>

namespace lyst::shlex {

std::optional<std::vector<std::string>> split(std::string_view input) {
    std::vector<std::string> tokens;
    std::string current;
    bool in_token = false;
    enum class State { Normal, SingleQuote, DoubleQuote };
    State state = State::Normal;

    for (size_t i = 0; i < input.size(); ++i) {
        char c = input[i];
        if (state == State::Normal) {
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                if (in_token) {
                    tokens.push_back(std::move(current));
                    current.clear();
                    in_token = false;
                }
            } else if (c == '\'') {
                state = State::SingleQuote;
                in_token = true;
            } else if (c == '"') {
                state = State::DoubleQuote;
                in_token = true;
            } else if (c == '\\') {
                if (i + 1 >= input.size()) return std::nullopt;
                current.push_back(input[++i]);
                in_token = true;
            } else {
                current.push_back(c);
                in_token = true;
            }
        } else if (state == State::SingleQuote) {
            if (c == '\'') {
                state = State::Normal;
            } else {
                current.push_back(c);
            }
        } else {  // DoubleQuote
            if (c == '"') {
                state = State::Normal;
            } else if (c == '\\') {
                if (i + 1 >= input.size()) return std::nullopt;
                char next = input[i + 1];
                if (next == '"' || next == '\\' || next == '$' || next == '`' || next == '\n') {
                    current.push_back(next);
                    ++i;
                } else {
                    current.push_back('\\');
                }
            } else {
                current.push_back(c);
            }
        }
    }

    if (state != State::Normal) return std::nullopt;
    if (in_token) tokens.push_back(std::move(current));
    return tokens;
}

std::string expand_user(std::string_view path) {
    if (path.empty() || path[0] != '~') return std::string(path);
    if (path.size() > 1 && path[1] != '/') return std::string(path);

    const char* home = std::getenv("HOME");
    std::string home_str;
    if (home && home[0] != '\0') {
        home_str = home;
    } else {
        struct passwd* pw = getpwuid(getuid());
        if (pw && pw->pw_dir) home_str = pw->pw_dir;
    }
    if (home_str.empty()) return std::string(path);
    if (path.size() == 1) return home_str;
    return home_str + std::string(path.substr(1));
}

}  // namespace lyst::shlex
