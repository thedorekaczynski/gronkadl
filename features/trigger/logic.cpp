#include "features/trigger/logic.h"
#include <cmath>

namespace gk::trigger {

int under(const combat::Target* t, int n, V3 eye, game::Angles view, float region, float* distance) {
    if (!(region > 0) || region > 1) return -1;
    const V3 dir = game::forward(view);
    int best = -1;
    float best_d = 0;
    for (int i = 0; i < n; ++i) {
        const V3 c = (t[i].lo + t[i].hi) * .5f;
        V3 half = (t[i].hi - t[i].lo) * .5f;
        half.x = std::fmax(half.x, 8.f);
        half.y = std::fmax(half.y, 8.f);
        half.z = std::fmax(half.z, 8.f);
        half = half * region;
        float d = 0;
        if (!game::ray_box(eye, dir, c - half, c + half, &d)) continue;
        if (best < 0 || d < best_d) { best = i; best_d = d; }
    }
    if (distance) *distance = best >= 0 ? best_d : 0;
    return best;
}

combat::Target ahead(const combat::Target& t, V3 moved, float drop) {
    combat::Target a = t;
    const V3 shift = moved + V3{0, 0, drop};
    a.point = t.point + shift;
    a.lo = t.lo + shift;
    a.hi = t.hi + shift;
    return a;
}

Act Clicker::step(uint32_t target, bool allowed, double now, const Rules& r) {
    if (down_ && (now < down_at_ || now - down_at_ >= r.hold)) {
        down_ = false;
        why_ = "released";
        return Act::Release;
    }
    if (!allowed || !target) {
        seen_ = 0;
        why_ = !allowed ? "paused" : "nothing under the crosshair";
        if (down_) {
            down_ = false;
            return Act::Release;
        }
        return Act::None;
    }
    if (target != seen_ || now < seen_at_) {
        seen_ = target;
        seen_at_ = now;
    }
    if (now - seen_at_ < r.reaction) {
        why_ = "acquisition delay";
        return Act::None;
    }
    if (down_ || (last_ >= 0 && now - last_ < r.interval)) {
        why_ = "between clicks";
        return Act::None;
    }
    down_ = true;
    down_at_ = last_ = now;
    ++presses_;
    why_ = "clicked";
    return Act::Press;
}

void Clicker::undo(Act a) {
    if (a == Act::Press) {
        down_ = false;
        --presses_;
        why_ = "the click couldn't be sent";
    } else if (a == Act::Release) {
        down_ = true;   // still ours to release: tried again next tick
        why_ = "the release couldn't be sent; retrying";
    }
}

} // namespace gk::trigger
