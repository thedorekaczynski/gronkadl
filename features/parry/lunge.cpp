#include "features/parry/lunge.h"
#include "features/parry/logic.h"
#include "features/parry/melee_data.generated.h"
#include "game/angles.h"
#include "game/items.h"
#include <cmath>
#include <iterator>

namespace gk::parry::lunge {
namespace {

namespace md = melee_data;
constexpr float kDeg = 57.29578f;

// A CPiecewiseCurve with spline tangents: cubic Hermite between points,
// flat past either end.
template <size_t N>
float eval(const md::CurvePoint (&p)[N], float x) {
    if (!(x > p[0].x)) return p[0].y;
    for (size_t i = 0; i + 1 < N; ++i) {
        const md::CurvePoint &a = p[i], &b = p[i + 1];
        if (x > b.x) continue;
        const float h = b.x - a.x;
        if (!(h > 0)) return b.y;
        const float u = (x - a.x) / h, u2 = u * u, u3 = u2 * u;
        return (2 * u3 - 3 * u2 + 1) * a.y + (u3 - 2 * u2 + u) * h * a.out + (-2 * u3 + 3 * u2) * b.y +
               (u3 - u2) * h * b.in;
    }
    return p[N - 1].y;
}

bool finite(V3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

// Air movement keeps the launch direction. Only its vertical component
// is remapped, so normalizing the result would overstate climb and travel.
// The game's remap has its own branch for equal pitches, not mirrored here:
// a data change to that fails the build instead of dividing by zero.
static_assert(md::kAirUpScale[0] != md::kAirUpScale[1], "m_AirMeleeUpScale's two pitches are equal");
V3 air_step(V3 dir) {
    const auto& up = md::kAirUpScale;
    const float pitch = -std::atan2(dir.z, std::hypot(dir.x, dir.y)) * kDeg;
    dir.z *= lerp(up[2], up[3], clamp01((pitch - up[0]) / (up[1] - up[0])));
    return dir;
}

} // namespace

// The attacker's melee travel scale from the items it holds: 1 plus each
// one's MeleeDistanceScale percentage (Melee Charge, Crushing Fists, Runed
// Gauntlets), from the items table.
float travel_of(const game::Hero& h) {
    float pct = 0;
    for (int k = 0; k < h.items && k < game::Hero::kMaxItems; ++k) {
        const game::items::Item* it = game::items::by_id(h.item[k]);
        float v = 0;
        if (it && game::items::property(*it, "MeleeDistanceScale", v) && std::isfinite(v)) pct += v;
    }
    return 1 + pct / 100;
}

float speed(float t, bool air) {
    return std::fmax(0.f, air ? eval(md::kAirSpeed, t) : eval(md::kHeavySpeed, t));
}
float turn_scale(float f) {
    return std::clamp(eval(md::kHeavyTurn, f), md::kHeavyTurnMin, md::kHeavyTurnMax);
}
float duration() { return md::kHeavySpeedDomain; }

bool path(const Attacker& a, float tick, combat::Track& out) {
    out = {};
    // The server tests the timeout only once the elapsed time is past the
    // curve's end: a dash is still on its last position for one tick more.
    float end = duration() - a.t;
    if (end < 0 && end > -tick) end = 0;
    if (!(tick > 0 && tick < 1 && end >= 0 && end <= (combat::Track::kMax - 1) * tick &&
          a.travel > 0 && std::isfinite(a.travel + a.view_yaw + a.pitch)) ||
        !finite(a.feet) || !finite(a.velocity) || !finite(a.dash_dir)) return false;
    const bool stored = length(a.dash_dir) > .5f;
    const V3 movement = stored ? a.dash_dir : a.velocity;
    float yaw = stored || (a.t > 0 && std::hypot(movement.x, movement.y) > 0)
        ? std::atan2(movement.y, movement.x) * kDeg : a.view_yaw;
    const V3 launch = air_step(stored ? a.dash_dir : game::forward({a.pitch, a.view_yaw}));
    out.dt = tick;
    out.p[0] = a.feet;
    out.n = 1;
    while (out.span() < end && out.n < combat::Track::kMax) {
        const float t = a.t + (out.n - 1) * tick;
        const float charge = std::clamp(-t, 0.f, tick);
        const float step = tick - charge;
        V3 pos = out.p[out.n - 1] + a.velocity * charge;
        if (step > 0) {
            const float elapsed = std::max(0.f, t);
            const float turn = md::kHeavyMaxTurnRate * turn_scale(elapsed / duration()) * step;
            yaw += std::clamp(game::wrap180(a.view_yaw - yaw), -turn, turn);
            const V3 dir = a.air ? launch : game::forward({0, yaw});
            pos = pos + dir * (speed(elapsed + step * .5f, a.air) * a.travel * step);
        }
        if (!finite(pos)) return false;
        out.p[out.n++] = pos;
    }
    return true;
}

Verdict predict(const Attacker& a, const Target& me, float tick) {
    namespace inc = combat::incoming;
    Verdict v;
    inc::Swing c;
    if (!path(a, tick, c.attacker) || !finite(me.velocity) || !finite(me.feet)) return v;
    c.center = a.center;
    c.target.dt = tick;
    c.target.n = c.attacker.n;
    for (int i = 0; i < c.target.n; ++i) c.target.p[i] = me.feet + me.velocity * (i * tick);
    c.others = me.others;
    c.others_n = me.others ? me.others_n : 0;
    auto& s = c.swing;
    s.known = s.attack.known = s.attack.parryable = true;
    s.phase = game::melee::Phase::Dashing;
    s.state_start = s.dash_start = -a.t;
    s.attack.timeout = duration();
    s.attack.cone = a.air ? md::kAirWidth : md::kHeavyWidth;
    s.collision = md::kCollisionDistance;
    s.reach = a.reach == 0 ? md::kAttackLength : a.reach;
    s.half_angle = md::kHalfAngle;
    s.facing = {a.pitch, a.view_yaw, 0};
    const auto hit = inc::assess(c, me.body);
    v.reachable = hit.coming();
    v.end = duration() - a.t;
    v.trigger = v.reachable ? hit.earliest : -1;
    v.impact = hit.impact;
    v.stopped_by = hit.stopped_by;
    v.stopped_at = hit.stopped_at;
    return v;
}

combat::incoming::Danger from_sound(const Heard& cue, Attacker at, Target me, double now, float rtt,
                                    float delay_max, float tick) {
    namespace inc = combat::incoming;
    float earliest = 0, latest = 0;
    if (!cue.handle || !me.body.measured ||
        !heard_window(cue.hold, cue.lunge, now, rtt, delay_max, earliest, latest)) return {};
    // Integrate from the enemy snapshot through command arrival. A
    // straight velocity extrapolation across launch skips acceleration.
    at.t = -earliest - rtt;
    if (cue.lunge > 0) {
        at.air = cue.air;
        if (at.air && !(length(cue.launch) > .5f)) return {};
        at.dash_dir = cue.launch;
    }
    me.feet = me.feet - me.velocity * (.5f * rtt);
    const auto v = predict(at, me, tick);
    const float until = v.trigger - rtt;
    if (!v.reachable) {
        inc::Danger none;
        none.attacker = cue.handle;
        none.stopped_by = v.stopped_by;
        none.stopped_at = v.stopped_at - rtt;
        return none;
    }
    if (!(until <= latest)) return {};
    // Contact can be queued before our command arrives. Only a confirmed
    // launch can use the remaining delay, and only while a tick still fits.
    if (until < 0) {
        if (!(cue.lunge > 0 && until + delay_max >= tick)) return {};
        latest = std::fmin(latest, until + delay_max);
    }
    inc::Danger hit;
    hit.from = inc::From::Heard;
    hit.attacker = cue.handle;
    hit.parryable = true;
    hit.kind = at.air ? game::melee::Kind::HeavyAir : game::melee::Kind::Heavy;
    hit.earliest = std::fmax(0.f, until);
    hit.latest = latest;
    hit.impact = v.impact;
    // At launch the two snapshots can be at different stages of the
    // lunge. If the full strike already reaches us and the predicted path
    // also hits, cover it now while the parry can span the remaining dash.
    // A charge by itself still waits for predicted contact.
    if (cue.lunge > 0 && hit.earliest > 0 &&
        inc::overlaps(at.feet + at.center, {at.pitch, at.view_yaw, 0}, at.reach > 0 ? at.reach : md::kAttackLength,
                      md::kHalfAngle, at.air ? md::kAirWidth : md::kHeavyWidth, me.feet, me.body)) {
        hit.earliest = 0;
    }
    return hit;
}

} // namespace gk::parry::lunge
