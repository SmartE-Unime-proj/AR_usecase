#include "diagnostics/log.hpp"

#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <mutex>

namespace btxr::log {
namespace {

std::atomic<Level> g_level{Level::Info};
std::mutex g_write_mutex;

void append_escaped(std::string& out, std::string_view s) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (c < 0x20 || c == 0x7f) {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", c);
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
    }
    out.push_back('"');
}

template <typename T>
void append_number(std::string& out, T v) {
    char buf[64];
    auto [end, ec] = std::to_chars(buf, buf + sizeof buf, v);
    if (ec == std::errc{}) {
        out.append(buf, end);
    } else {
        out += "null";
    }
}

void append_value(std::string& out, const Value& value) {
    std::visit(
        [&out](const auto& v) {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, std::nullptr_t>) {
                out += "null";
            } else if constexpr (std::is_same_v<T, bool>) {
                out += v ? "true" : "false";
            } else if constexpr (std::is_same_v<T, double>) {
                if (std::isfinite(v)) {
                    append_number(out, v);
                } else {
                    out += "null";
                }
            } else if constexpr (std::is_same_v<T, std::string>) {
                append_escaped(out, v);
            } else {
                append_number(out, v);
            }
        },
        value);
}

std::string utc_timestamp_now() {
    using namespace std::chrono;
    auto now = system_clock::now();
    auto ms = duration_cast<milliseconds>(now.time_since_epoch()).count() % 1000;
    std::time_t t = system_clock::to_time_t(now);
    std::tm tm{};
    gmtime_r(&t, &tm);
    char buf[96]; // Generous: GCC cannot bound the tm fields.
    std::snprintf(buf, sizeof buf, "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", tm.tm_year + 1900, tm.tm_mon + 1,
                  tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, static_cast<int>(ms));
    return buf;
}

} // namespace

std::string utc_timestamp() {
    return utc_timestamp_now();
}

std::optional<Level> parse_level(std::string_view name) {
    if (name == "debug")
        return Level::Debug;
    if (name == "info")
        return Level::Info;
    if (name == "warn" || name == "warning")
        return Level::Warn;
    if (name == "error")
        return Level::Error;
    return std::nullopt;
}

std::string_view level_name(Level level) {
    switch (level) {
    case Level::Debug:
        return "debug";
    case Level::Info:
        return "info";
    case Level::Warn:
        return "warn";
    case Level::Error:
        return "error";
    }
    return "info";
}

void set_level(Level level) {
    g_level.store(level, std::memory_order_relaxed);
}

bool enabled(Level level) {
    return static_cast<int>(level) >= static_cast<int>(g_level.load(std::memory_order_relaxed));
}

std::string format_record(std::string_view timestamp, Level level, std::string_view component,
                          std::string_view event, std::initializer_list<Field> fields) {
    std::string out;
    out.reserve(160);
    out += "{\"timestamp\":";
    append_escaped(out, timestamp);
    out += ",\"level\":";
    append_escaped(out, level_name(level));
    out += ",\"component\":";
    append_escaped(out, component);
    out += ",\"event\":";
    append_escaped(out, event);
    for (const Field& f : fields) {
        out.push_back(',');
        append_escaped(out, f.key);
        out.push_back(':');
        append_value(out, f.value);
    }
    out.push_back('}');
    return out;
}

void write(Level level, std::string_view component, std::string_view event,
           std::initializer_list<Field> fields) {
    if (!enabled(level)) {
        return;
    }
    std::string line = format_record(utc_timestamp_now(), level, component, event, fields);
    line.push_back('\n');
    std::lock_guard lock(g_write_mutex);
    std::fwrite(line.data(), 1, line.size(), stderr);
    std::fflush(stderr);
}

} // namespace btxr::log
