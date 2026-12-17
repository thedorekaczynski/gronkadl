#include "game/angles.h"
#include <cmath>

namespace gk::game {

namespace {
constexpr float kRad = 3.14159265f / 180.f;
constexpr float kDeg = 180.f / 3.14159265f;
bool finite3(V3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
} // namespace

float wrap180(float d) {
    if (!std::isfinite(d)) return d;
    d = std::fmod(d, 360.f);
    if (d > 180) d -= 360;
    if (d <= -180) d += 360;
    return d;
}

void rebase_move(float from_yaw, float to_yaw, float& forward, float& left) {
    const float d = wrap180(from_yaw - to_yaw) * kRad;
    const float f = forward * std::cos(d) - left * std::sin(d);
    const float l = forward * std::sin(d) + left * std::cos(d);
    const float scale = std::fmax(1.f, std::fmax(std::fabs(f), std::fabs(l)));
    forward = std::fabs(f) < 1e-6f ? 0 : f / scale;
    left = std::fabs(l) < 1e-6f ? 0 : l / scale;
}

V3 forward(Angles a) {
    const float cp = std::cos(a.pitch * kRad);
    return {cp * std::cos(a.yaw * kRad), cp * std::sin(a.yaw * kRad), -std::sin(a.pitch * kRad)};
}

bool angles_to(V3 from, V3 to, Angles& out) {
    const V3 d = to - from;
    if (!finite3(d) || dot(d, d) < 1e-8f) return false;
    const float flat = std::sqrt(d.x * d.x + d.y * d.y);
    out.yaw = std::atan2(d.y, d.x) * kDeg;
    out.pitch = -std::atan2(d.z, flat) * kDeg;
    return std::isfinite(out.pitch) && std::isfinite(out.yaw);
}

Angles delta(Angles a, Angles b) { return {wrap180(b.pitch - a.pitch), wrap180(b.yaw - a.yaw)}; }

float off_axis(V3 eye, Angles view, V3 to) {
    const V3 d = to - eye;
    const float n = length(d);
    if (!(n > 1e-4f)) return NAN;
    const float c = dot(forward(view), d) / n;
    return std::acos(c < -1 ? -1.f : c > 1 ? 1.f : c) * kDeg;
}

bool ray_box(V3 o, V3 dir, V3 lo, V3 hi, float* distance) {
    float near_t = 0, far_t = 1e30f;
    const float os[3] = {o.x, o.y, o.z}, ds[3] = {dir.x, dir.y, dir.z};
    const float ls[3] = {lo.x, lo.y, lo.z}, hs[3] = {hi.x, hi.y, hi.z};
    for (int i = 0; i < 3; ++i) {
        if (std::fabs(ds[i]) < 1e-9f) {
            if (os[i] < ls[i] || os[i] > hs[i]) return false;   // parallel and outside the slab
            continue;
        }
        float t0 = (ls[i] - os[i]) / ds[i], t1 = (hs[i] - os[i]) / ds[i];
        if (t0 > t1) { const float t = t0; t0 = t1; t1 = t; }
        if (t0 > near_t) near_t = t0;
        if (t1 < far_t) far_t = t1;
        if (near_t > far_t) return false;
    }
    if (distance) *distance = near_t;
    return true;
}

} // namespace gk::game
