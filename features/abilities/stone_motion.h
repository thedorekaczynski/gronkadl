// features/abilities/stone_motion.h - Stone Form's movement onto a target.
// Pure: positions and velocities in, the command's move out, so the tests
// fly it.
//
// While Ivy is airborne in Stone Form she keeps planar movement, and the
// drop is straight down, so landing on someone means being over them when
// she comes down. The move first decides the velocity she should have:
//
//     wanted = their velocity + toward them at min(gap / lead, sqrt(2 brake gap))
//
// Their velocity carried forward keeps her over a runner with no lag; the
// gap closed over `lead` seconds brings her onto them, and the square root
// caps the closing speed at what she can shed before she gets there, so she
// arrives slowing instead of sailing past. When `wanted` asks for more than
// her max planar speed times `strength`, she goes at that speed straight to
// where they'll be when she gets there (the intercept), the quickest way
// onto a runner.
//
// How fast her velocity follows the stick in the air isn't in the game's
// data, and it decides everything: ask a sluggish flier for the velocity you
// want and she overshoots and hunts back and forth; push a quick one against
// her own velocity and she shudders. So it is measured, every command: the
// share of the change asked for last command that she actually got
// (`StoneTrack::response`). The stick is then
//
//     stick = wanted + damping (wanted - her velocity)
//     damping = kStoneDamping (1 / response - 1), at most kStoneDampingMax
//
// which is nothing for a flier who follows at once, and pushes a slow one
// against her own momentum: braking before the target, holding against
// drift. Within kStoneHold of a target she isn't drifting off, she is left
// alone (their velocity only), so she sits still over a still one.
//
// The velocity is turned into the command's stick (forward/left in [-1, 1],
// full = her max) in the yaw the command carries (Source axes: x forward at
// yaw 0, y left). gk_tests flies this against an instant, an accelerating,
// a Source air-accelerate and two delayed flight models.
#pragma once
#include "core/base.h"
#include <algorithm>
#include <cmath>

namespace gk::abilities {

// MoveSpeedMax from the installed game's VData (docs/abilities/tengu.md:
// 8m), in the game's units (core/base.h). The ability's live property would
// track items and buffs; the base is what the flight is tuned on.
constexpr float kStoneSpeedBase = 8 * kUnitsPerMetre;
// Tuned against the flight models in gk_tests (tools/tests/stone_tests.cpp).
// The gap's time constant (`lead`) only decides the last metre or so of the
// approach (past it the brake and her top speed do), well inside Stone
// Form's 5.75 m stun, so it is fixed, not a setting.
constexpr float kStoneClose = .25f;         // s
constexpr float kStoneBrake = 450;          // u/s²: the closing speed is what this sheds over the gap
constexpr float kStoneHold = 6;             // u: closer than this and not drifting, she's left alone
constexpr float kStoneHoldDrift = 40;       // u/s: "not drifting", relative to them
constexpr float kStoneDamping = .2f;        // of the deadbeat gain (1 / response - 1)
constexpr float kStoneDampingMax = 4;
constexpr float kStoneMeasureFrom = 40;     // u/s: a change asked for smaller than this measures nothing

struct StoneMove { float forward = 0, left = 0; float distance = 0; float damping = 0; };

// One flight's memory: what was asked last command, and the measured
// response. Start each flight with a fresh one.
struct StoneTrack {
    bool has_last = false;
    float ask_x = 0, ask_y = 0;      // the velocity the last stick asked for, world
    float had_x = 0, had_y = 0;      // her velocity then
    float response = 1;              // 0..1 per command: 1 follows at once
    int samples = 0;
};

// The soonest time a mover at `v_max` from the origin can meet a point at
// (gx, gy) moving at (vx, vy): the smallest t > 0 with |g + v t| = v_max t,
// or -1 when there is none (it's faster and moving away).
inline float intercept_time(float gx, float gy, float vx, float vy, float v_max) {
    const float a = vx * vx + vy * vy - v_max * v_max, b = 2 * (gx * vx + gy * vy), c = gx * gx + gy * gy;
    if (std::fabs(a) < 1e-3f) return b < 0 ? -c / b : -1;   // equal speeds: linear
    const float disc = b * b - 4 * a * c;
    if (disc < 0) return -1;
    const float r = std::sqrt(disc), t1 = (-b - r) / (2 * a), t2 = (-b + r) / (2 * a);
    const float lo = std::fmin(t1, t2), hi = std::fmax(t1, t2);
    return lo > 0 ? lo : hi > 0 ? hi : -1;
}

// Folds her velocity now into the measured response to the last stick.
inline void stone_measure(StoneTrack& tr, V3 her_v) {
    if (!tr.has_last) return;
    const float ex = tr.ask_x - tr.had_x, ey = tr.ask_y - tr.had_y, e2 = ex * ex + ey * ey;
    if (e2 < kStoneMeasureFrom * kStoneMeasureFrom) return;
    float got = ((her_v.x - tr.had_x) * ex + (her_v.y - tr.had_y) * ey) / e2;
    got = std::clamp(got, .02f, 1.f);
    tr.response = tr.samples ? tr.response * .8f + got * .2f : got;
    ++tr.samples;
}

// False (and no move) when an input isn't usable.
inline bool stone_move(V3 local, V3 local_v, V3 target, V3 target_v, float yaw_deg, float max_speed, float lead,
                       float strength, StoneTrack& tr, StoneMove& out) {
    out = {};
    const auto ok = [](V3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
    if (!ok(local) || !ok(local_v) || !ok(target) || !ok(target_v) || !std::isfinite(yaw_deg) || !(max_speed >= 1) ||
        !(lead >= 0 && lead <= 2) || !(strength >= 0 && strength <= 1))
        return false;
    stone_measure(tr, local_v);
    const float dx = target.x - local.x, dy = target.y - local.y;
    const float d = std::hypot(dx, dy);
    out.distance = d;
    const float cap = max_speed * strength;

    float vx = target_v.x, vy = target_v.y;
    const bool hold = d < kStoneHold && std::hypot(target_v.x - local_v.x, target_v.y - local_v.y) < kStoneHoldDrift;
    if (!hold) {
        const float tau = std::fmax(.05f, lead);
        const float close = d > 0 ? std::fmin(d / tau, std::sqrt(2 * kStoneBrake * d)) : 0;
        if (d > 0) {
            vx += dx / d * close;
            vy += dy / d * close;
        }
        const float n = std::hypot(vx, vy);
        if (n > cap && n > 0) {
            // More than she has: the quickest way onto them is a straight line
            // at full speed to where they'll be when she gets there.
            const float t = intercept_time(dx, dy, target_v.x, target_v.y, cap);
            if (t > 0) {
                vx = (dx + target_v.x * t) / t;
                vy = (dy + target_v.y * t) / t;
            } else {   // they outrun her: keep the capped direction, chasing
                vx *= cap / n;
                vy *= cap / n;
            }
        }
        // Against her own momentum, as hard as her measured response needs.
        out.damping = std::fmin(kStoneDampingMax, kStoneDamping * (1 / tr.response - 1));
        vx += out.damping * (vx - local_v.x);
        vy += out.damping * (vy - local_v.y);
        const float m = std::hypot(vx, vy);
        if (m > cap && m > 0) {
            vx *= cap / m;
            vy *= cap / m;
        }
    }
    tr.has_last = true;
    tr.ask_x = vx;
    tr.ask_y = vy;
    tr.had_x = local_v.x;
    tr.had_y = local_v.y;

    const float cy = std::cos(yaw_deg * .01745329252f), sy = std::sin(yaw_deg * .01745329252f);
    out.forward = (vx * cy + vy * sy) / max_speed;
    out.left = (-vx * sy + vy * cy) / max_speed;
    return true;
}

} // namespace gk::abilities
