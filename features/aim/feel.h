// features/aim/feel.h - the profile supplies a fixed smoothing percentage.
//
//   Smoothing Off   every shot goes straight onto the target (no hand).
//   Smoothing 1..100 the hand turns the sent aim onto the target (a 10 degree
//                   turn: about 0.1 s at 1 %, 0.4 s at 50 %, 0.7 s at 100 %).
//                   Shots are never held back: each click fires at wherever
//                   the hand points then.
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

inline Feel feel_of(float smoothing_pct, bool use_hand) {
    Feel f;
    const float s = std::isfinite(smoothing_pct) ? std::fmin(std::fmax(smoothing_pct, 0.f), 100.f) * .01f : 0;
    f.smooth = s > 0;
    f.undershoot = f.tremor = f.drift = use_hand;
    f.reaction_ms = use_hand ? 130 : 0;
    f.reaction_var_ms = use_hand ? 30 : 0;
    if (!f.smooth) return f;
    f.response_ms = kFastestMs + (kSlowestMs - kFastestMs) * s;
    const float rate = 220.f / f.response_ms;   // 1 at the 220 ms these limits were tuned at
    f.speed = std::fmin(20000.f, 900 * rate);
    f.accel = std::fmin(500000.f, 20000 * rate * rate);
    f.jerk = std::fmin(1e7f, 300000 * rate * rate * rate);
    return f;
}

} // namespace gk::aim
