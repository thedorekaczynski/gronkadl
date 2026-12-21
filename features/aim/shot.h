#pragma once
#include "game/angles.h"
#include <cmath>
#include <cstdint>
#include <initializer_list>

namespace gk::aim {

// A trigger pull can span many commands, including the ones held while the
// turn arrives. Only a change in the gun's shot count starts another draw.
// Without a readable counter the same draw covers the whole press.
class ShotChance {
public:
    void reset() { *this = {}; }

    bool hit(int percent, uintptr_t gun, uint32_t shots, uint32_t (*random)()) {
        if (percent <= 0 || percent >= 100) {
            reset();
            return percent >= 100;
        }
        if (!drawn_ || (gun && gun_ && (gun != gun_ || shots != shots_))) {
            roll_ = random();
            drawn_ = true;
        }
        if (gun) {
            gun_ = gun;
            shots_ = shots;
        }
        return uint64_t(roll_) * 100 < (uint64_t(percent) << 32);
    }

    // Use the same draw throughout the turn, including the side of a miss.
    int side() const { return (roll_ & 1) ? -1 : 1; }

private:
    uintptr_t gun_ = 0;
    uint32_t shots_ = 0, roll_ = 0;
    bool drawn_ = false;
};

// Horizontal silhouette of the predicted collision box. A projectile can
// drop in flight, so clear the box in yaw regardless of its height.
//
// The miss is the smallest turn off the aim that clears the box, measured on
// the screen, not in yaw: a target below the shooter spans a wide yaw while
// its picture stays small, so a yaw-only miss there swings far to one side.
// The box is projected onto the plane facing the aim (a central projection,
// so its corners' hull is exactly what the box covers), and the miss goes out
// past the hull's edge in the screen direction that needs the least turn, on
// the drawn side. `aim` is the point the shot is aimed at for a hit; the box
// moves with it, so a lead raised for drop keeps that raise on the miss.
struct Miss {
    V3 forward{}, right{}, up{};
    V3 origin{}, box_lo{}, box_hi{};   // the padded box, moved with the aim
    float reach = 0;   // the hull's edge in the chosen direction, as a tangent
    float ex = 0, ey = 0;
    int side = 1;

    bool plan(V3 eye, V3 aim, V3 lo, V3 hi, V3 impact, float radius, int direction) {
        if (hi.x < lo.x || hi.y < lo.y || hi.z < lo.z) return false;
        const V3 to = aim - eye;
        const float d = length(to);
        if (!(d > 1e-3f) || !std::isfinite(d)) return false;
        forward = to * (1.f / d);
        // Screen axes: right is level, up completes the frame. Looking
        // straight up or down, any level axis will do.
        V3 r{forward.y, -forward.x, 0};
        float rl = length(r);
        if (rl < 1e-4f) {
            r = {0, -1, 0};
            rl = 1;
        }
        right = r * (1.f / rl);
        up = {right.y * forward.z - right.z * forward.y, right.z * forward.x - right.x * forward.z,
              right.x * forward.y - right.y * forward.x};
        const float pad = std::fmax(0.f, radius);
        const V3 shift = aim - impact;
        const V3 a = lo + shift - V3{pad, pad, pad}, b = hi + shift + V3{pad, pad, pad};
        box_lo = a;
        box_hi = b;
        origin = eye;
        float px[8], py[8];
        int k = 0;
        for (float x : {a.x, b.x})
            for (float y : {a.y, b.y})
                for (float z : {a.z, b.z}) {
                    const V3 v = V3{x, y, z} - eye;
                    const float depth = dot(v, forward);
                    // A corner level with the eye or behind it: the box
                    // wraps the shooter and has no edge to shoot past.
                    if (!(depth > 1.f)) return false;
                    px[k] = dot(v, right) / depth;
                    py[k] = dot(v, up) / depth;
                    ++k;
                }
        side = direction < 0 ? -1 : 1;
        // Out to the drawn side, level through to straight up or down, 15
        // degrees at a time; the least turn wins, level on a tie.
        reach = INFINITY;
        for (int step = 0; step <= 12; ++step) {
            const int deg = step % 2 ? (step + 1) / 2 * 15 : -step / 2 * 15;
            const float t = deg * .01745329f;
            const float cx = side * std::cos(t), cy = std::sin(t);
            float h = -INFINITY;
            for (int i = 0; i < 8; ++i) h = std::fmax(h, px[i] * cx + py[i] * cy);
            if (h < reach - 1e-6f) {
                reach = h;
                ex = cx;
                ey = cy;
            }
        }
        return std::isfinite(reach) && reach > -1.f && reach < 6.f;   // past 80 degrees is no near miss
    }

    // The miss's own margin past the edge, as a tangent: a fifth of the edge,
    // at least a quarter degree.
    float margin() const { return std::fmax(.0043633f, std::fmax(0.f, reach) * .2f); }

    // The direction `beyond` (tangent units) past the hull's edge.
    V3 direction(float beyond) const {
        const float s = reach + beyond;
        const V3 v = forward + right * (ex * s) + up * (ey * s);
        return v * (1.f / length(v));
    }
    V3 direction() const { return direction(margin()); }

    // Whether a shot along the unit `dir` passes the planned box.
    bool clears(V3 dir) const { return !game::ray_box(origin, dir, box_lo, box_hi); }

    game::Angles angles() const {
        const V3 v = direction();
        constexpr float degrees = 57.29578f;
        return {-std::asin(std::fmax(-1.f, std::fmin(1.f, v.z))) * degrees, std::atan2(v.y, v.x) * degrees};
    }
};

} // namespace gk::aim
