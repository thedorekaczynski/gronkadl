#include "features/parry/lunge.h"
#include "features/parry/melee_data.generated.h"
#include <cmath>
#include <iterator>

namespace gk::parry::lunge {
namespace {

namespace md = melee_data;
constexpr float kDeg = 57.29578f;
constexpr float kAttackerRadius = 16;   // a standing hero's half width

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

float wrap(float deg) {
    deg = std::fmod(deg + 180.f, 360.f);
    if (deg < 0) deg += 360.f;
    return deg - 180.f;
}

float yaw_of(V3 d) { return std::atan2(d.y, d.x) * kDeg; }
V3 dir_of(float yaw) { return {std::cos(yaw / kDeg), std::sin(yaw / kDeg), 0}; }
float flat(V3 a, V3 b) { return std::hypot(a.x - b.x, a.y - b.y); }

// One run of the lunge. `steer_to_us`: the worst case. Returns the time
// (from then) it triggers, whether we're caught then, and the closest it
// came.
struct Run { float trigger = -1; bool caught = false; float closest = 1e9f; };

Run run(const Attacker& a, const Target& me, float tick, bool steer_to_us) {
    Run out;
    const float dur = duration();
    const float reach = a.reach > 0 ? a.reach : md::kAttackLength;
    const float contact = md::kCollisionDistance + kAttackerRadius + me.radius;
    V3 pos = a.feet;
    // Before it starts the attacker keeps moving as it does (it's charging).
    float t = a.t, at = 0;
    if (t < 0) {
        pos = pos + a.velocity * (-t);
        at = -t;
        t = 0;
    }
    const V3 us0 = me.feet + me.velocity * at;
    // The lunge's heading: its movement once it's going, else where it looks
    // (the worst case: at us).
    const float moving = std::hypot(a.velocity.x, a.velocity.y);
    float heading = a.t > 0 && moving > 200 ? yaw_of(a.velocity) : a.view_yaw;
    if (steer_to_us && !(a.t > 0 && moving > 200)) heading = yaw_of(us0 - pos);
    for (int guard = 0; guard < 256; ++guard, t += tick, at += tick) {
        const V3 us = me.feet + me.velocity * at;
        const float d = flat(pos, us);
        out.closest = std::fmin(out.closest, d);
        const bool timed_out = t >= dur;
        if (d <= contact || timed_out) {
            // Caught: within the attack's length, in front of where it looks
            // (the worst case looks at us).
            const float look = steer_to_us ? yaw_of(us - pos) : a.view_yaw;
            const float off = std::fabs(wrap(yaw_of(us - pos) - look));
            const float edge = d > 1 ? std::atan2(me.radius, d) * kDeg : 90.f;
            out.trigger = at;
            out.caught = d <= reach + me.radius && off <= md::kHalfAngle + edge;
            return out;
        }
        // Turn toward the aim, then move.
        const float aim = steer_to_us ? yaw_of(us - pos) : a.view_yaw;
        const float most = md::kHeavyMaxTurnRate * turn_scale(t / dur) * tick;
        const float want = wrap(aim - heading);
        heading += std::fabs(want) <= most ? want : (want > 0 ? most : -most);
        pos = pos + dir_of(heading) * (speed(t + tick * .5f) * a.travel * tick);
    }
    return out;
}

} // namespace

float speed(float t) { return std::fmax(0.f, eval(md::kHeavySpeed, t)); }
float turn_scale(float f) {
    return std::fmin(md::kHeavyTurnMax, std::fmax(md::kHeavyTurnMin, eval(md::kHeavyTurn, f)));
}
float duration() { return md::kHeavySpeedDomain; }

Verdict predict(const Attacker& a, const Target& me, float tick) {
    Verdict v;
    if (!(tick > 0) || !(a.travel > 0) || !std::isfinite(a.t) || a.t > duration()) return v;
    v.end = duration() - a.t;
    const Run worst = run(a, me, tick, true);
    const Run likely = run(a, me, tick, false);
    v.reachable = worst.caught;
    v.likely = likely.caught;
    v.trigger = worst.caught ? worst.trigger : -1;
    v.closest = likely.closest;
    return v;
}

} // namespace gk::parry::lunge
