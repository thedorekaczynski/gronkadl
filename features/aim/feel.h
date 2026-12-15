// features/aim/feel.h - pSilent's feel from the two settings that shape it:
// Smoothing (0..100 %) and Human hand. Every value of either changes what
// happens; there's no combination that quietly does nothing.
//
//   Smoothing Off   every shot goes straight onto the target (no hand).
//   Smoothing 1..100 the hand turns the sent aim onto the target (a 10 degree
//                   turn: about 0.1 s at 1 %, 0.4 s at 50 %, 0.7 s at 100 %)
//                   and holds each shot until it's there; it lets go after
//                   its own arrival time so it never stalls.
//   Human hand      with Smoothing: a reaction before the first movement, a
//                   first movement that falls short, a tremor and a drift.
//
// The motion's limits come from one scale so they stay consistent: braking
// needs omega * speed of deceleration (motion.h), and with omega, speed and
// acceleration scaled as 1/T, 1/T and 1/T^2 it always has it (checked in
// hand_tests at both ends).
#pragma once
#include "features/aim/hand.h"
#include <cmath>

namespace gk::aim {

constexpr float kFastestMs = 50, kSlowestMs = 400;   // motion.h's floor; a slow, visible ease

inline Feel feel_of(float smoothing_pct, bool humanize) {
    Feel f;
    const float s = std::isfinite(smoothing_pct) ? std::fmin(std::fmax(smoothing_pct, 0.f), 100.f) * .01f : 0;
    f.smooth = s > 0;
    f.undershoot = f.tremor = f.drift = humanize;
    f.reaction_ms = humanize ? 130 : 0;
    f.reaction_var_ms = humanize ? 30 : 0;
    if (!f.smooth) return f;
    f.response_ms = kFastestMs + (kSlowestMs - kFastestMs) * s;
    const float rate = 220.f / f.response_ms;   // 1 at the 220 ms these limits were tuned at
    f.speed = std::fmin(20000.f, 900 * rate);
    f.accel = std::fmin(500000.f, 20000 * rate * rate);
    f.jerk = std::fmin(1e7f, 300000 * rate * rate * rate);
    f.hold_fire = true;
    // A turn arrives in about 1.6 x the response plus the reaction (measured in
    // hand_tests); the wait is longer than that, so it only lets go early when
    // the target can't be reached at all.
    f.hold_fire_ms = (int)(f.reaction_ms + f.reaction_var_ms + f.response_ms * 2 + 50);
    return f;
}

} // namespace gk::aim
