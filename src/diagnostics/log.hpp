#pragma once

// Structured JSON Lines logging (spec 19). One object per line on stderr.
//
// Never pass raw tokens, Authorization headers, or secret environment
// variable contents to this API.

#include <concepts>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

namespace btxr::log {

enum class Level { Debug, Info, Warn, Error };

std::optional<Level> parse_level(std::string_view name);
std::string_view level_name(Level level);

using Value = std::variant<std::nullptr_t, bool, std::int64_t, std::uint64_t, double, std::string>;

struct Field {
    std::string_view key;
    Value value;

    Field(std::string_view k, std::nullptr_t) : key(k), value(nullptr) {}
    Field(std::string_view k, bool v) : key(k), value(v) {}
    template <std::signed_integral T>
    Field(std::string_view k, T v) : key(k), value(static_cast<std::int64_t>(v)) {}
    template <std::unsigned_integral T>
        requires(!std::same_as<T, bool>)
    Field(std::string_view k, T v) : key(k), value(static_cast<std::uint64_t>(v)) {}
    Field(std::string_view k, double v) : key(k), value(v) {}
    Field(std::string_view k, float v) : key(k), value(static_cast<double>(v)) {}
    Field(std::string_view k, const char* v) : key(k), value(std::string(v)) {}
    Field(std::string_view k, std::string_view v) : key(k), value(std::string(v)) {}
    Field(std::string_view k, const std::string& v) : key(k), value(v) {}
};

// Current UTC time as in the records, e.g. "2026-11-09T11:40:00.124Z".
std::string utc_timestamp();

void set_level(Level level);
bool enabled(Level level);

// Serializes one record without the trailing newline (exposed for tests).
std::string format_record(std::string_view timestamp, Level level, std::string_view component,
                          std::string_view event, std::initializer_list<Field> fields);

void write(Level level, std::string_view component, std::string_view event,
           std::initializer_list<Field> fields = {});

inline void debug(std::string_view c, std::string_view e, std::initializer_list<Field> f = {}) {
    write(Level::Debug, c, e, f);
}
inline void info(std::string_view c, std::string_view e, std::initializer_list<Field> f = {}) {
    write(Level::Info, c, e, f);
}
inline void warn(std::string_view c, std::string_view e, std::initializer_list<Field> f = {}) {
    write(Level::Warn, c, e, f);
}
inline void error(std::string_view c, std::string_view e, std::initializer_list<Field> f = {}) {
    write(Level::Error, c, e, f);
}

} // namespace btxr::log
