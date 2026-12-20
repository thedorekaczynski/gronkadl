#include "features/combat/landing.h"
#include "features/combat/sweep.h"
#include "game/angles.h"
#include <algorithm>
#include <cmath>

namespace gk::combat::landing {

bool Bomb::observe(const game::Unit& u, float clock, float tick, float age, Contact& out) {
    out = {};
    if (!u.handle || !u.owner || !u.enemy || u.dormant || !(u.born > 0 && clock >= u.born &&
        tick > 0 && tick < .1f && age >= 0) || !std::isfinite(clock + age + length(u.origin))) {
        *this = {};
        return false;
    }
    if (handle != u.handle || owner != u.owner || born != u.born || clock < last || clock - last > 2.5f * tick) {
        *this = {u.handle, u.owner, u.born, clock, 0, 0, u.origin};
        return false;
    }
    if (clock > last) {
        if (length(u.origin - at) > .5f) {
            moving = last;
            stopped = clock;
            at = u.origin;
        }
        last = clock;
    }
    // Allow two complete updates at rest. Bracket the instant of contact
    // between the last two distinct positions, without restarting the fuse.
    if (!moving || clock - stopped < 2 * tick || length(u.origin - at) > .5f) return false;
    out = {at, moving - clock - age, stopped - clock - age};
    return true;
}

bool stake(const game::fired::Shot& shot, const game::ballistics::Flight& f, float age,
           Trace trace, Contact& out) {
    out = {};
    if (!shot.as_bullet || shot.removed || !trace || !f.valid() || f.spread != 0 ||
        !(age >= 0 && age < threats::kAhead && f.tick > 0) ||
        !std::isfinite(length(shot.origin) + length(shot.angles))) return false;
    const V3 dir = game::forward({shot.angles.x, shot.angles.y});
    float end = threats::kAhead;
    if (f.range > 0) end = std::min(end, f.range / f.speed);
    if (f.lifetime > 0) end = std::min(end, f.lifetime);
    if (end <= age) return false;
    // Limit the chord's vertical error (g * dt^2 / 8) to one unit.
    // Trace from launch so an earlier obstruction cannot be skipped.
    const float step = f.gravity > 0 ? std::sqrt(8.f / f.gravity) : end;
    float a = 0;
    V3 p = game::ballistics::at(f, shot.origin, dir, a);
    for (int i = 0; i < 10 && a < end; ++i) {
        const float b = std::min(end, a + step);
        const V3 q = game::ballistics::at(f, shot.origin, dir, b);
        float fraction = -1;
        if (!trace(p, q, fraction) || !(fraction >= 0 && fraction <= 1)) return false;
        if (fraction < 1) {
            const float when = a + (b - a) * fraction - age;
            if (when <= f.tick) return false;
            out = {p + (q - p) * fraction, when - f.tick, when + f.tick};
            return true;
        }
        p = q;
        a = b;
    }
    return false;
}

bool predict(const game::threats::Threat& t, const Contact& c, float radius,
             const threats::Victim& v, threats::Danger& out) {
    out = {};
    const float first = c.first + t.after, last = c.last + t.after;
    if (!t.placed() || !v.handle || v.path.n < 2 || v.path.n > Track::kMax ||
        !(v.path.dt > 0 && radius > 0 && first > 0 && last >= first && last <= threats::kAhead &&
          last <= v.path.span()) || !std::isfinite(length(c.center) + radius + v.path.dt)) return false;
    // Require contact throughout the timing uncertainty. A straight
    // segment between samples inside the expanded capsule stays inside.
    auto inside = [&](float time) { return threats::touches(c.center, radius, v.path.at(time), v.body); };
    if (!inside(first) || !inside(last)) return false;
    for (int i = 1; i < v.path.n && i * v.path.dt < last; ++i)
        if (i * v.path.dt > first && !inside(i * v.path.dt)) return false;
    out.threat = &t;
    out.kit = game::kit::ability(t.id);
    out.victim = v.handle;
    out.stage = threats::Stage::Impact;
    out.stoppable = !t.through_invulnerable();
    out.earliest = first;
    out.latest = last;
    out.area = true;
    out.center = c.center;
    out.radius = radius;
    out.distance = length(v.path.p[0] - c.center);
    return true;
}

} // namespace gk::combat::landing
