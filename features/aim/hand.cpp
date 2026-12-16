#include "features/aim/hand.h"
#include <cmath>

namespace gk::aim {

using game::Angles;

namespace {
constexpr float kTau = 6.2831853f;
uint32_t next(uint32_t& s) {   // xorshift32: deterministic, no CRT rand
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s ? s : (s = 1);
}
float unit(uint32_t& s) { return (float)(next(s) >> 8) * (1.f / 16777216.f); }
float sym(uint32_t& s) { return unit(s) * 2 - 1; }
float size(Angles a) { return std::hypot(a.pitch, a.yaw); }
} // namespace

void Hand::reset() {
    const uint32_t seed = seed_;
    *this = {};
    seed_ = seed;   // the next engagement still draws a new hand
}

void Hand::draw(double now, const Feel& f) {
    seed_ ^= (uint32_t)((uint64_t)(now * 1000) * 2654435761u) | 1u;
    under_ = f.under + sym(seed_) * f.under_var;
    under_ = under_ < .5f ? .5f : under_ > 1 ? 1.f : under_;
    tremor_hz_ = 8 + unit(seed_) * 4;      // 8-12 Hz
    drift_hz_ = .3f + unit(seed_) * .7f;   // 0.3-1 Hz
    phase_a_ = unit(seed_) * kTau;
    phase_b_ = unit(seed_) * kTau;
    const int jitter = (int)(sym(seed_) * (float)f.reaction_var_ms);
    reaction_ = (f.reaction_ms + jitter < 0 ? 0 : f.reaction_ms + jitter) * .001;
    started_ = now;
}

void Hand::rebase(Angles game) {
    if (have_game_) {
        off_.pitch += game_.pitch - game.pitch;
        off_.yaw = game::wrap180(off_.yaw + game::wrap180(game_.yaw - game.yaw));
    }
    game_ = game;
    have_game_ = true;
}

Angles Hand::noise(double now, bool drift, const Feel& f) const {
    const float t = (float)(now - started_);
    Angles n;
    if (f.tremor) {
        const float w = kTau * tremor_hz_;
        n.yaw += f.tremor_deg * std::sin(w * t + phase_a_);
        n.pitch += f.tremor_deg * std::sin(w * .83f * t + phase_b_);
    }
    if (f.drift && drift) {
        const float w = kTau * drift_hz_;
        n.yaw += f.drift_deg * std::sin(w * t + phase_b_);
        n.pitch += f.drift_deg * std::sin(w * .71f * t + phase_a_);
    }
    return n;
}

Angles Hand::toward(Angles game, Angles solve, uint32_t target, double now, const Feel& f) {
    rebase(game);
    settling_ = false;
    if (!engaged_ || target != target_) {
        // Keep where the hand is; drop how fast it was going.
        motion_.reset();
        target_ = target;
        engaged_ = true;
        draw(now, f);
        hold_armed_ = true;
        hold_since_ = -1;
        solve_at_ = -1;
        goal_v_ = {};
    }
    // How fast the target's angle is moving: you strafing past it, it moving,
    // or both. Smoothed over ~50 ms; the motion matches it, so a target that
    // keeps moving is followed instead of trailed (a plain spring undershoots
    // while you strafe).
    if (solve_at_ >= 0) {
        const double gap = now - solve_at_;
        if (gap > 1e-4 && gap < .1) {
            const float k = 1.f - std::exp(-(float)gap / .05f);
            goal_v_.yaw += (game::wrap180(solve.yaw - solve_.yaw) / (float)gap - goal_v_.yaw) * k;
            goal_v_.pitch += ((solve.pitch - solve_.pitch) / (float)gap - goal_v_.pitch) * k;
        } else if (gap >= .1) {
            goal_v_ = {};   // a pause between shots: what it was doing then says nothing now
        }
    }
    solve_ = solve;
    solve_at_ = now;
    Angles want = game::delta(game, solve);
    // The first movement is open-loop and aimed short; once it has had time
    // to land, the goal opens to the full solve.
    if (f.undershoot && now - started_ < f.response_ms * .0015 + reaction_) {
        want.pitch *= under_;
        want.yaw *= under_;
    }
    const bool near = std::hypot(want.pitch - off_.pitch, want.yaw - off_.yaw) <= f.settle_deg;
    const Angles n = noise(now, near, f);
    const MotionLimits m{f.response_ms, f.speed, f.accel, f.jerk, reaction_, f.settle_deg};
    // The offset's goal moves with the target's angle; the camera's own turns
    // are rebased away above, so goal_v_ is the whole of it.
    const Point move = motion_.step(want.yaw + n.yaw - off_.yaw, want.pitch + n.pitch - off_.pitch, now, m,
                                    {goal_v_.yaw, goal_v_.pitch});
    off_.yaw += move.x;
    off_.pitch += move.y;
    phase_ = motion_.phase();
    return {game.pitch + off_.pitch, game.yaw + off_.yaw};
}

// Every shot waits while the aim is off the target, not only a burst's
// first: a target that jukes mid-burst is waited for again. One wait never
// runs past the limit, and a wait that ran out doesn't come back until the
// aim has arrived once, so an unreachable target is fired at, not stalled on.
bool Hand::hold(Angles submitted, Angles solve, float radius, double now, const Feel& f) {
    if (!f.hold_fire) { hold_since_ = -1; return false; }
    const Angles d = game::delta(submitted, solve);
    if (!(radius > 0) || size(d) <= radius) {
        hold_armed_ = true;           // there: fire, and the next miss may wait again
        hold_since_ = -1;
        return false;
    }
    if (!hold_armed_) return false;   // this wait ran out: shoot until it arrives again
    if (hold_since_ < 0) hold_since_ = now;
    if (now < hold_since_ || now - hold_since_ >= f.hold_fire_ms * .001) {
        hold_armed_ = false;          // waited long enough: shoot, without snapping
        hold_since_ = -1;
        return false;
    }
    phase_ = "holding fire";
    return true;
}

void Hand::release(double now, const Feel& f) {
    hold_armed_ = true;
    hold_since_ = -1;
    engaged_ = false;
    if (settling_) return;
    if (size(off_) < f.settle_deg) { off_ = {}; settling_ = false; return; }
    settling_ = true;
    release_at_ = now;
    motion_.reset();
}

bool Hand::settle(Angles game, double now, const Feel& f, Angles& out) {
    if (!settling_) return false;
    // Not rebased: the shooting is over, so your own turns go straight through
    // and only what is left of the correction eases home. Rebasing here held
    // the sent aim, and the hero facing it, still in the world while the
    // camera turned. The camera is still noted, so a new engagement doesn't
    // count this turn.
    game_ = game;
    have_game_ = true;
    if (now < release_at_ || now - release_at_ > f.release_ms * .001 || size(off_) < f.settle_deg) {
        reset();
        return false;
    }
    const float k = f.release_scale > .1f ? f.release_scale : 1.f;
    MotionLimits m{f.response_ms * k, f.speed / k, f.accel / k, f.jerk / k, 0, f.settle_deg};
    if (!valid(m)) { reset(); return false; }
    // The tremor continues through the return; it's the same hand.
    const Angles n = noise(now, false, f);
    const Point move = motion_.step(n.yaw - off_.yaw, n.pitch - off_.pitch, now, m);
    off_.yaw += move.x;
    off_.pitch += move.y;
    phase_ = "settling back";
    out = {game.pitch + off_.pitch, game.yaw + off_.yaw};
    return std::isfinite(out.pitch) && std::isfinite(out.yaw);
}

} // namespace gk::aim
