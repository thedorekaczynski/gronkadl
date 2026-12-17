#pragma once
#include "features/combat/incoming.h"
#include <algorithm>
#include <cmath>

namespace gk::combat {

// One segment of projectile motion relative to the victim's feet. The
// closest point is an endpoint, a projection onto a rounded cap or the
// closest horizontal approach to the vertical axis.
struct Sweep {
    V3 a, delta;
    float lo, hi, radius;

    Sweep(V3 from, V3 to, const incoming::Body& b, float size)
        : a(from), delta(to - from), lo(b.low + b.radius),
          hi(std::max(lo, b.high - b.radius)), radius(b.radius + size) {}

    float squared(float t) const {
        V3 p = a + delta * t;
        p.z -= std::clamp(p.z, lo, hi);
        return dot(p, p);
    }
    float closest() const {
        float best = 0, d = squared(0);
        auto consider = [&](float t) {
            if (!(t > 0 && t <= 1)) return;
            const float candidate = squared(t);
            if (candidate < d) { best = t; d = candidate; }
        };
        consider(1);
        const float xy = delta.x * delta.x + delta.y * delta.y;
        if (xy > 0) consider(-(a.x * delta.x + a.y * delta.y) / xy);
        if (delta.z != 0) {
            const float n = dot(delta, delta);
            consider((lo * delta.z - dot(a, delta)) / n);
            consider((hi * delta.z - dot(a, delta)) / n);
        }
        return best;
    }
    float gap() const { return std::sqrt(squared(closest())) - radius; }
    float first() const {
        const float r2 = radius * radius;
        if (squared(0) <= r2) return 0;
        float left = 0, right = closest();
        if (!(squared(right) <= r2)) return -1;
        // Only bisect the one interval containing first contact.
        for (int i = 0; i < 14; ++i) {
            const float mid = (left + right) * .5f;
            if (squared(mid) <= r2) right = mid;
            else left = mid;
        }
        return right;
    }
};

} // namespace gk::combat
