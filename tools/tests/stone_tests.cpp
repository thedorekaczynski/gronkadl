// features/abilities/stone_motion: Ivy's Stone Form flown onto a target. The
// move is fed back the way the game applies it (full stick = her max planar
// speed, in the command's yaw basis), tick by tick at 64 Hz.
//
// How her velocity follows the stick in the air isn't in the game's data, so
// every flight runs under each of these, and the move has to work in all:
//   - at once: her velocity is the stick's;
//   - accelerating at 1600 u/s² toward it, braking as well as speeding up;
//   - Source's air acceleration: she only gains speed along the stick, so
//     stopping means pushing the other way;
//   - and delayed: we read her (and them) 50 to 150 ms late.
// A move that only steers toward the target lands under the first model, but
// under the air ones it overshoots a still target and hunts back and forth.
#include "features/abilities/stone_motion.h"
#include "tools/tests/test.h"
#include <cmath>
#include <deque>
#include <vector>

using namespace gk;
using namespace gk::abilities;
using namespace gk::test;

namespace {

enum class Kind { AtOnce, Accel, Air };
struct Model {
    const char* name;
    Kind kind;
    float rate;    // Accel: u/s²; Air: Source's airaccelerate
    float delay;   // seconds we read everything late
};
const Model kModels[] = {
    {"at once", Kind::AtOnce, 0, 0},
    {"accelerating", Kind::Accel, 1600, 0},
    {"accelerating, read 100 ms late", Kind::Accel, 800, .1f},
    {"air-accelerate 10", Kind::Air, 10, 0},
    {"air-accelerate 4, read 50 ms late", Kind::Air, 4, .05f},
    {"accelerating, read 150 ms late", Kind::Accel, 1600, .15f},
};

constexpr float kDt = 1.f / 64;

V3 respond(const Model& m, V3 v, V3 want) {
    switch (m.kind) {
    case Kind::AtOnce: return want;
    case Kind::Accel: {
        const V3 dv = want - v;
        const float n = length(dv), step = m.rate * kDt;
        return n <= step ? want : v + dv * (step / n);
    }
    case Kind::Air: {
        // Source's AirAccelerate: speed is only added along the wish direction,
        // up to the wish speed.
        const float ws = std::hypot(want.x, want.y);
        if (ws < 1e-6f) return v;
        const V3 dir{want.x / ws, want.y / ws, 0};
        const float add = ws - (v.x * dir.x + v.y * dir.y);
        if (add <= 0) return v;
        return v + dir * std::fmin(add, m.rate * ws * kDt);
    }
    }
    return v;
}

struct Flight {
    float end = 0, worst_late = 0, arrived = -1, overshoot = 0;
    bool ok = true;
};

// Ivy starts at rest at the origin, the target `start` away moving at `tv`;
// `yaw` is where her camera faces. `worst_late`: the farthest she was from
// them over the last third (did she stay on them). `overshoot`: how far she
// got from them again after her first closest pass.
Flight fly(const Model& model, V3 start, V3 tv, float yaw, float seconds, float strength = 1, float close = .25f) {
    Flight f;
    V3 me{}, mv{}, t = start;
    const float cy = std::cos(yaw * .01745329252f), sy = std::sin(yaw * .01745329252f);
    struct Seen { V3 me, mv, t; };
    std::deque<Seen> seen;
    const size_t lag = (size_t)std::lround(model.delay / kDt);
    StoneTrack track;
    std::vector<float> dist;
    for (float s = 0; s < seconds; s += kDt) {
        seen.push_back({me, mv, t});
        if (seen.size() > lag + 1) seen.pop_front();
        const Seen& o = seen.front();   // what we read: `lag` ticks old
        StoneMove m;
        if (!stone_move(o.me, o.mv, o.t, tv, yaw, kStoneSpeedBase, close, strength, track, m)) { f.ok = false; break; }
        // The stick back to world: forward along the yaw, left 90° from it.
        const V3 want{(m.forward * cy - m.left * sy) * kStoneSpeedBase, (m.forward * sy + m.left * cy) * kStoneSpeedBase,
                      0};
        mv = respond(model, mv, want);
        me = me + mv * kDt;
        t = t + tv * kDt;
        f.end = std::hypot(t.x - me.x, t.y - me.y);
        dist.push_back(f.end);
        if (f.arrived < 0 && f.end < 10) f.arrived = s + kDt;
        if (s > seconds * 2 / 3) f.worst_late = std::fmax(f.worst_late, f.end);
    }
    size_t lo = 0;
    while (lo < dist.size() && dist[lo] >= 25) ++lo;
    while (lo + 1 < dist.size() && dist[lo + 1] <= dist[lo]) ++lo;
    for (size_t i = lo; i < dist.size(); ++i) f.overshoot = std::fmax(f.overshoot, dist[i]);
    return f;
}

} // namespace

GK_SIM_TEST(88, "stone form: lands on a standing target, under every flight model") {
    for (const Model& m : kModels) {
        const Flight still = fly(m, {300, 0, 0}, {}, 0, 2.5f);
        check(still.ok && still.end < 10, "a standing target 300 u away: over them by the end", "%s: %.1f u away", m.name,
              still.end);
        // The bounce: past them and back. Read late, some is unavoidable.
        const float limit = m.delay > .12f ? 35.f : m.delay > 0 ? 15.f : 10.f;
        check(still.overshoot < limit, "and she doesn't hunt back and forth over them", "%s: %.1f u at worst after "
              "the first pass (limit %.0f)", m.name, still.overshoot, limit);
    }
}

GK_SIM_TEST(88, "stone form: stays on runners") {
    // Her speed is 315 u/s; a hero runs at about 250 u/s (6.3 m/s).
    for (const Model& m : kModels) {
        // Read late, she trails a runner by about what the delay hides.
        const float slack = 30 + m.delay * 250 * 1.6f;
        const Flight across = fly(m, {250, 100, 0}, {0, 250, 0}, 0, 3.5f);
        check(across.ok && across.worst_late < slack, "one running across at 250 u/s: on him at the end",
              "%s: %.1f u worst (limit %.0f)", m.name, across.worst_late, slack);
        const Flight under = fly(m, {20, 0, 0}, {180, 120, 0}, 0, 1.6f);
        check(under.ok && under.worst_late < slack, "one she's on already, running: she stays on them",
              "%s: %.1f u worst (limit %.0f)", m.name, under.worst_late, slack);
        // Only 25 u/s faster: a slow spin-up from rest costs her the first
        // second, so she's given four.
        const Flight away = fly(m, {100, 0, 0}, {290, 0, 0}, 0, 4);
        check(away.ok && away.end < 100, "one running straight away: she gains on them", "%s: %.0f u (was 100)", m.name,
              away.end);
        const Flight far = fly(m, {2000, 0, 0}, {}, 0, 1.6f);
        check(far.ok && far.end > 1400, "one out of reach: she closes at her speed, not faster", "%s: %.0f u left",
              m.name, far.end);
    }
    // Following at once or accelerating, the soonest anyone at her speed
    // meets a runner is the straight-line intercept: she's there within
    // 0.1 s of it, or 0.4 s accelerating (the spin-up from rest).
    const float best = intercept_time(250, 100, 0, 250, kStoneSpeedBase);
    for (int i = 0; i < 2; ++i) {
        const Flight f = fly(kModels[i], {250, 100, 0}, {0, 250, 0}, 0, 3.5f);
        check(f.arrived > 0 && f.arrived < best + (i ? .4f : .1f), "on a runner as soon as anyone could be",
              "%s: %.2f s (intercept %.2f s)", kModels[i].name, f.arrived, best);
    }
}

GK_SIM_TEST(88, "stone form: the camera's facing doesn't change where she goes") {
    for (float yaw : {0.f, 90.f, 180.f, -135.f, 300.f}) {
        const Flight f = fly(kModels[1], {250, 100, 0}, {0, 250, 0}, yaw, 3.5f);
        check(f.ok && f.end < 10, "facing anywhere, she lands", "yaw %.0f: %.1f u away", yaw, f.end);
    }
}

GK_SIM_TEST(88, "stone form: her response to the stick is measured") {
    // At once she gets all of what she's asked; accelerating at 1600 u/s²
    // from rest toward 315 u/s, 25 u/s a tick of 315: about 0.08.
    for (int i = 0; i < 2; ++i) {
        StoneTrack tr;
        V3 me{}, mv{};
        for (int k = 0; k < 6; ++k) {
            StoneMove m;
            stone_move(me, mv, {3000, 0, 0}, {}, 0, kStoneSpeedBase, .25f, 1, tr, m);
            mv = respond(kModels[i], mv, {m.forward * kStoneSpeedBase, m.left * kStoneSpeedBase, 0});
            me = me + mv * kDt;
        }
        if (i == 0) check(std::fabs(tr.response - 1) < .01f, "following at once: 1", "%.3f", tr.response);
        else check(tr.response > .05f && tr.response < .12f, "accelerating: a small share", "%.3f", tr.response);
    }
}

GK_SIM_TEST(88, "stone form: the intercept is where they meet") {
    const float t = intercept_time(300, 0, 0, 0, 300);
    check(std::fabs(t - 1) < 1e-4f, "standing 300 u away at 300 u/s: one second", "%.4f", t);
    const float u = intercept_time(250, 100, 0, 250, 315);
    const float mx = 250, my = 100 + 250 * u;
    check(u > 0 && std::fabs(std::hypot(mx, my) - 315 * u) < .05f, "a runner: where he is then is that far away",
          "%.3f s", u);
    check(intercept_time(100, 0, 400, 0, 300) < 0, "one faster and running away can't be met");
}

GK_SIM_TEST(88, "stone form: the move stays within its speed") {
    StoneMove m;
    StoneTrack tr;
    const bool ok = stone_move({}, {}, {5000, 5000, 0}, {}, 37, kStoneSpeedBase, .25f, .65f, tr, m);
    check(ok && std::fabs(std::hypot(m.forward, m.left) - .65f) < 1e-4f, "a far target at 65%: the stick at 0.65",
          "%.3f", std::hypot(m.forward, m.left));
    StoneTrack slow;
    slow.response = .05f;   // a sluggish flier gets pushed hard, still within the stick
    slow.samples = 10;
    stone_move({}, {-300, 0, 0}, {5000, 0, 0}, {}, 0, kStoneSpeedBase, .25f, 1, slow, m);
    check(std::hypot(m.forward, m.left) <= 1 + 1e-5f, "pushing against her momentum: never past full stick", "%.3f",
          std::hypot(m.forward, m.left));
    StoneTrack t2;
    const bool on = stone_move({}, {}, {}, {}, 0, kStoneSpeedBase, .25f, 1, t2, m);
    check(on && m.forward == 0 && m.left == 0, "right over a still target: no move");
    StoneTrack t3;
    stone_move({}, {}, {}, {0, 100, 0}, 0, kStoneSpeedBase, .25f, 1, t3, m);
    check(std::fabs(m.left - 100 / kStoneSpeedBase) < 1e-5f && std::fabs(m.forward) < 1e-5f,
          "over a moving one: their velocity, as a stick", "%.3f forward, %.3f left", m.forward, m.left);
    StoneTrack t4;
    check(!stone_move({}, {}, {1, 0, 0}, {}, NAN, kStoneSpeedBase, .25f, 1, t4, m) &&
              !stone_move({}, {}, {1, 0, 0}, {}, 0, kStoneSpeedBase, 3, 1, t4, m) &&
              !stone_move({}, {NAN, 0, 0}, {1, 0, 0}, {}, 0, kStoneSpeedBase, .25f, 1, t4, m),
          "a bad yaw, closing time or velocity is refused");
}
