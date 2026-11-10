#pragma once

#include <chrono>
#include <cmath>

namespace btxr {

using Clock = std::chrono::steady_clock;
using TimePoint = Clock::time_point;
using Millis = std::chrono::milliseconds;

struct Vec2 {
    double x = 0.0;
    double y = 0.0;

    friend bool operator==(const Vec2&, const Vec2&) = default;
};

inline Vec2 operator+(Vec2 a, Vec2 b) {
    return {a.x + b.x, a.y + b.y};
}
inline Vec2 operator-(Vec2 a, Vec2 b) {
    return {a.x - b.x, a.y - b.y};
}
inline Vec2 operator*(Vec2 a, double s) {
    return {a.x * s, a.y * s};
}
inline double length(Vec2 v) {
    return std::hypot(v.x, v.y);
}

// Axis-aligned rectangle; units depend on context (pixels or normalized).
struct Rect {
    double left = 0.0;
    double top = 0.0;
    double width = 1.0;
    double height = 1.0;

    double right() const { return left + width; }
    double bottom() const { return top + height; }
    Vec2 center() const { return {left + width / 2.0, top + height / 2.0}; }
    bool contains(Vec2 p) const { return p.x >= left && p.x <= right() && p.y >= top && p.y <= bottom(); }

    friend bool operator==(const Rect&, const Rect&) = default;
};

struct Color {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;

    Color with_alpha(float alpha) const { return {r, g, b, alpha}; }
};

enum class Severity { Normal, Info, Warning, Critical, Unknown };

// Client-controlled palette (spec 5.7).
inline Color severity_color(Severity severity) {
    switch (severity) {
    case Severity::Normal:
        return {0.20f, 0.85f, 0.35f, 1.0f};
    case Severity::Info:
        return {0.25f, 0.60f, 1.00f, 1.0f};
    case Severity::Warning:
        return {1.00f, 0.72f, 0.10f, 1.0f};
    case Severity::Critical:
        return {1.00f, 0.25f, 0.20f, 1.0f};
    case Severity::Unknown:
        break;
    }
    return {0.62f, 0.62f, 0.62f, 1.0f};
}

} // namespace btxr
