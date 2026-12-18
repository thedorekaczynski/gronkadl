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
struct Miss {
    float center = 0, edge = 0;
    int side = 1;

    bool plan(V3 eye, V3 lo, V3 hi, float radius, int direction) {
        const V3 mid = (lo + hi) * .5f - eye;
        if (hi.x < lo.x || hi.y < lo.y || !std::isfinite(mid.x) || !std::isfinite(mid.y)) return false;
        const float pad = std::fmax(0.f, radius);
        const float dx = (hi.x - lo.x) * .5f + pad;
        const float dy = (hi.y - lo.y) * .5f + pad;
        // Inside the footprint there's no clear side to shoot past.
        if (std::fabs(mid.x) <= dx && std::fabs(mid.y) <= dy) return false;
        constexpr float degrees = 57.29578f;
        center = std::atan2(mid.y, mid.x) * degrees;
        side = direction;
        edge = 0;
        for (float x : {-dx, dx}) {
            for (float y : {-dy, dy}) {
                const float yaw = std::atan2(mid.y + y, mid.x + x) * degrees;
                edge = std::fmax(edge, side * game::wrap180(yaw - center));
            }
        }
        return edge < 90.f;
    }

    float yaw() const { return game::wrap180(center + side * (edge + margin())); }
    float margin() const { return std::fmax(.25f, edge * .2f); }
    bool clear(float yaw) const { return side * game::wrap180(yaw - center) > edge; }
};

} // namespace gk::aim
