#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace lyst::toml {

struct DateTime {
    std::string raw;
    bool operator==(const DateTime& o) const = default;
};

struct Value;
using Array = std::vector<Value>;
using Table = std::vector<std::pair<std::string, Value>>;

struct Value {
    using Storage = std::variant<bool, int64_t, double, std::string, DateTime, Array, Table>;
    Storage data{Table{}};

    Value() = default;
    Value(bool v) : data(v) {}
    Value(int v) : data(static_cast<int64_t>(v)) {}
    Value(int64_t v) : data(v) {}
    Value(double v) : data(v) {}
    Value(const char* v) : data(std::string(v)) {}
    Value(std::string v) : data(std::move(v)) {}
    Value(std::string_view v) : data(std::string(v)) {}
    Value(DateTime v) : data(std::move(v)) {}
    Value(Array v) : data(std::move(v)) {}
    Value(Table v) : data(std::move(v)) {}

    bool is_bool() const { return std::holds_alternative<bool>(data); }
    bool is_int() const { return std::holds_alternative<int64_t>(data); }
    bool is_double() const { return std::holds_alternative<double>(data); }
    bool is_number() const { return is_int() || is_double(); }
    bool is_string() const { return std::holds_alternative<std::string>(data); }
    bool is_datetime() const { return std::holds_alternative<DateTime>(data); }
    bool is_array() const { return std::holds_alternative<Array>(data); }
    bool is_table() const { return std::holds_alternative<Table>(data); }

    bool as_bool() const { return std::get<bool>(data); }
    int64_t as_int() const { return std::get<int64_t>(data); }
    double as_double() const { return std::get<double>(data); }
    double as_number() const { return is_int() ? static_cast<double>(as_int()) : std::get<double>(data); }
    const std::string& as_string() const { return std::get<std::string>(data); }
    const DateTime& as_datetime() const { return std::get<DateTime>(data); }
    const Array& as_array() const { return std::get<Array>(data); }
    Array& as_array() { return std::get<Array>(data); }
    const Table& as_table() const { return std::get<Table>(data); }
    Table& as_table() { return std::get<Table>(data); }

    const Value* find(std::string_view key) const;
    Value* find(std::string_view key);
    Value& set(std::string key, Value val);
    bool erase(std::string_view key);

    bool operator==(const Value& other) const;
};

std::optional<Table> parse(std::string_view input, std::string* error = nullptr);
std::string format_key(std::string_view key);
std::string format_value(const Value& value);

}  // namespace lyst::toml
