// core/base.h - the value types every layer shares: points, rects, colours,
// 3-vectors. Header-only, no Windows, no game.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstddef>

namespace gk {

struct Point {
    float x = 0, y = 0;
    Point operator+(Point o) const { return {x + o.x, y + o.y}; }
    Point operator-(Point o) const { return {x - o.x, y - o.y}; }
    Point operator*(float k) const { return {x * k, y * k}; }
};

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    bool contains(Point p) const { return p.x >= x && p.y >= y && p.x < x + w && p.y < y + h; }
    float r() const { return x + w; }
    float b() const { return y + h; }
    Point center() const { return {x + w * .5f, y + h * .5f}; }
    bool empty() const { return w <= 0 || h <= 0; }
};

inline Rect intersect(Rect a, Rect b) {
    const float x = std::max(a.x, b.x), y = std::max(a.y, b.y);
    return {x, y, std::max(0.f, std::min(a.r(), b.r()) - x), std::max(0.f, std::min(a.b(), b.b()) - y)};
}
// The smallest rect holding both.
inline Rect unite(Rect a, Rect b) {
    const float x = std::min(a.x, b.x), y = std::min(a.y, b.y);
    return {x, y, std::max(a.r(), b.r()) - x, std::max(a.b(), b.b()) - y};
}
inline Rect inset(Rect r, float dx, float dy) { return {r.x + dx, r.y + dy, r.w - 2 * dx, r.h - 2 * dy}; }
inline Rect inset(Rect r, float d) { return inset(r, d, d); }
inline Rect expand(Rect r, float d) { return inset(r, -d, -d); }

struct Color {
    float r = 1, g = 1, b = 1, a = 1;
    bool operator==(const Color&) const = default;
};
// 0xRRGGBB
constexpr Color rgb(unsigned c, float a = 1) {
    return {((c >> 16) & 255) / 255.f, ((c >> 8) & 255) / 255.f, (c & 255) / 255.f, a};
}
inline Color alpha(Color c, float a) { c.a *= a; return c; }
inline Color mix(Color a, Color b, float t) {
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
}
inline unsigned to_rgb(Color c) {
    auto q = [](float v) { return (unsigned)std::lround(std::clamp(v, 0.f, 1.f) * 255); };
    return q(c.r) << 16 | q(c.g) << 8 | q(c.b);
}

inline float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }

struct V3 {
    float x = 0, y = 0, z = 0;
    V3 operator+(V3 o) const { return {x + o.x, y + o.y, z + o.z}; }
    V3 operator-(V3 o) const { return {x - o.x, y - o.y, z - o.z}; }
    V3 operator*(float k) const { return {x * k, y * k, z * k}; }
};
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float length(V3 v) { return std::sqrt(dot(v, v)); }
inline float distance(V3 a, V3 b) { return length(a - b); }

// The game's own: client.dll turns metres ("8m" in VData) into units by
// dividing by 0.0254 (67 sites in client.dll). The 37.7358 often quoted
// appears nowhere in the game.
constexpr float kUnitsPerMetre = 1 / .0254f;

} // namespace gk
