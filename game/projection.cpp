#include "game/projection.h"
#include <cmath>

namespace gk::game {
namespace {
struct Clip { float x, y, w; };

Clip clip(const Matrix& M, V3 p) {
    const float* m = M.m;
    return {m[0] * p.x + m[1] * p.y + m[2] * p.z + m[3],
            m[4] * p.x + m[5] * p.y + m[6] * p.z + m[7],
            m[12] * p.x + m[13] * p.y + m[14] * p.z + m[15]};
}

float len3(float a, float b, float c) { return std::sqrt(a * a + b * b + c * c); }

float angle_diff(float a, float b) { return std::fabs(std::fmod(a - b + 540.0f, 360.0f) - 180.0f); }
} // namespace

bool project(const Matrix& m, V3 p, Screen s, Point& out) {
    const Clip c = clip(m, p);
    if (!(c.w >= kNearW)) return false;
    const float nx = c.x / c.w, ny = c.y / c.w;
    if (!(std::fabs(nx) <= kMaxNdc) || !(std::fabs(ny) <= kMaxNdc)) return false;
    out = {s.w * .5f * (1 + nx), s.h * .5f * (1 - ny)};
    return true;
}

bool project_box(const Matrix& m, V3 lo, V3 hi, Screen s, Rect& out) {
    if (!(lo.x <= hi.x && lo.y <= hi.y && lo.z <= hi.z)) return false;
    Clip corner[8];
    for (int i = 0; i < 8; ++i)
        corner[i] = clip(m, {i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z});
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    int points = 0;
    auto include = [&](Clip c) {
        const float x = s.w * .5f * (1 + c.x / c.w), y = s.h * .5f * (1 - c.y / c.w);
        if (!std::isfinite(x) || !std::isfinite(y)) return;
        x0 = std::fmin(x0, x); y0 = std::fmin(y0, y); x1 = std::fmax(x1, x); y1 = std::fmax(y1, y);
        ++points;
    };
    for (const Clip& c : corner) if (c.w >= kNearW) include(c);
    // Edges that cross the near plane contribute the crossing point.
    for (int i = 0; i < 8; ++i)
        for (int bit : {1, 2, 4}) {
            const int j = i ^ bit;
            if (j < i) continue;
            const Clip a = corner[i], b = corner[j];
            if ((a.w >= kNearW) == (b.w >= kNearW)) continue;
            const float t = (kNearW - a.w) / (b.w - a.w);
            include({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, kNearW});
        }
    if (!points) return false;
    const float lim = kMaxNdc * std::fmax(s.w, s.h);
    if (x1 < -lim || y1 < -lim || x0 > lim || y0 > lim) return false;
    out = {x0, y0, x1 - x0, y1 - y0};
    return true;
}

bool plausible(const Matrix& M, Screen s) {
    const float* m = M.m;
    for (int i = 0; i < 16; ++i)
        if (!std::isfinite(m[i]) || std::fabs(m[i]) > 1e6f) return false;
    const float wl = len3(m[12], m[13], m[14]), xl = len3(m[0], m[1], m[2]), yl = len3(m[4], m[5], m[6]);
    if (!(wl >= .9f && wl <= 1.1f)) return false;
    if (!(xl >= .2f && xl <= 20 && yl >= .2f && yl <= 20)) return false;
    // The projection carries the viewport's aspect: x scale / y scale = h / w.
    if (s.w > 0 && s.h > 0) {
        const float want = s.h / s.w, got = xl / yl;
        if (!(got > want * .85f && got < want * 1.15f)) return false;
    }
    return true;
}

Matrix look(V3 eye, float pitch, float yaw, float fov, Screen s) {
    constexpr float kRad = 3.14159265f / 180.f;
    const float cp = std::cos(pitch * kRad), sp = std::sin(pitch * kRad);
    const V3 f{cp * std::cos(yaw * kRad), cp * std::sin(yaw * kRad), -sp};
    V3 r{f.y, -f.x, 0};                          // forward x up, flattened
    const float rl = length(r);
    r = rl > 1e-6f ? r * (1.f / rl) : V3{std::sin(yaw * kRad), -std::cos(yaw * kRad), 0};
    const V3 u{r.y * f.z - r.z * f.y, r.z * f.x - r.x * f.z, r.x * f.y - r.y * f.x};
    const float fx = 1.f / std::tan(fov * .5f * kRad), fy = s.h > 0 ? fx * s.w / s.h : fx;
    Matrix m;
    const V3 rows[3] = {r * fx, u * fy, f};
    const int at[3] = {0, 4, 12};
    for (int i = 0; i < 3; ++i) {
        m.m[at[i]] = rows[i].x; m.m[at[i] + 1] = rows[i].y; m.m[at[i] + 2] = rows[i].z;
        m.m[at[i] + 3] = -dot(rows[i], eye);
    }
    m.m[8] = f.x; m.m[9] = f.y; m.m[10] = f.z; m.m[11] = -dot(f, eye) - 4;   // depth: unused here
    return m;
}

float focal_px(const Matrix& M, Screen s) {
    const float* m = M.m;
    const float wl = len3(m[12], m[13], m[14]);
    if (!(wl > .5f) || !(s.w > 0)) return -1;
    // Row 0 is the camera's right axis times the horizontal scale; take out
    // any part along the forward axis (an off-centre projection) first.
    const float fx = m[12] / wl, fy = m[13] / wl, fz = m[14] / wl;
    const float along = m[0] * fx + m[1] * fy + m[2] * fz;
    const float scale = len3(m[0] - along * fx, m[1] - along * fy, m[2] - along * fz);
    const float focal = scale * s.w * .5f;
    return std::isfinite(focal) && focal > 1 ? focal : -1;
}

float cone_radius(const Matrix& m, Screen s, float deg) {
    if (!(deg > 0) || !(deg < 89.5f)) return -1;
    const float focal = focal_px(m, s);
    return focal > 0 ? std::tan(deg * 3.14159265f / 180.f) * focal : -1;
}

float forward_error(const Matrix& M, float pitch, float yaw) {
    const float* m = M.m;
    const float fz = std::fmax(-1.f, std::fmin(1.f, m[14]));
    const float my_yaw = std::atan2(m[13], m[12]) * 57.29578f;
    const float my_pitch = -std::asin(fz) * 57.29578f;
    return angle_diff(my_pitch, pitch) + angle_diff(my_yaw, yaw);
}

} // namespace gk::game
