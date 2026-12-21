// features/aim/hand.h - silent aim's turn, made to look like a hand, with
// time passed in.
//
// The camera never moves in silent aim; what is submitted is the camera's
// angles plus an offset. The hand owns that offset and moves it with the
// bounded Motion, so a shot never arrives in one command:
//   - a new engagement draws its own hand: how far the first movement
//     falls short (undershoot), tremor and drift frequencies and phases, a
//     reaction time. Deterministic in time from that draw;
//   - a new press, and the first correction after a pause in them (a
//     deliberate miss, a refused shot), start at the camera: what is left
//     of the last turn is where the aim was then, not where it is now;
//   - a new target mid-burst keeps where the offset IS and drops its speed:
//     the arm doesn't teleport back to centre, and it doesn't slingshot;
//   - when the camera turns, the offset is rebased so the absolute aim stays
//     put instead of counting the turn twice;
//   - a target whose angle keeps moving (you strafing past it, it running)
//     is followed at its own rate, not trailed by a spring's steady lag;
//   - it moves aim only: a shot is never held back, whatever the aim;
//   - after the last correction the offset is walked back to the camera,
//     slower than it went out, instead of snapping home in one command; the
//     camera's own turns go straight through meanwhile (no rebase), so the
//     hero turns with the mouse.
#pragma once
#include "features/aim/motion.h"
#include "game/angles.h"
#include <cstdint>

namespace gk::aim {

// The hand's feel (feel.h builds it from the settings).
struct Feel {
    bool smooth = true;                     // false: straight on, no hand
    float response_ms = 220, speed = 900, accel = 20000, jerk = 300000;
    int reaction_ms = 130, reaction_var_ms = 30;
    bool undershoot = true;
    float under = .9f, under_var = .07f;    // fraction of the turn the first movement covers
    bool tremor = true;
    float tremor_deg = .035f;
    bool drift = true;                      // a slow wander once on target
    float drift_deg = .07f;
    float settle_deg = .05f;                // closer than this is on target
    float release_scale = 2;                // the way back is this much slower
    int release_ms = 700;                   // and never takes longer than this
};

class Hand {
public:
    // A new command's angles: the camera's (`game`) stepped toward `solve`.
    // `aside` moves the goal off the target (a deliberate miss) without
    // counting as the target moving: the hand turns over to it like any
    // other change of goal, and back when it ends.
    game::Angles toward(game::Angles game, game::Angles solve, uint32_t target, double now, const Feel& f,
                        game::Angles aside = {});
    // Corrections stopped (key up, target lost): walk the offset home.
    void release(double now, const Feel& f);
    // One step home. False when there's nothing left to submit: stop writing.
    bool settle(game::Angles game, double now, const Feel& f, game::Angles& out);
    void reset();

    game::Angles offset() const { return off_; }
    bool settling() const { return settling_; }
    const char* phase() const { return phase_; }

private:
    void draw(double now, const Feel& f);
    void rebase(game::Angles game);
    game::Angles noise(double now, bool drift, const Feel& f) const;

    Motion motion_;
    game::Angles off_{}, game_{};
    bool have_game_ = false;
    uint32_t target_ = 0;
    bool engaged_ = false;
    double started_ = 0;
    uint32_t seed_ = 1;
    float under_ = .9f, tremor_hz_ = 10, drift_hz_ = .6f, phase_a_ = 0, phase_b_ = 0;
    double reaction_ = .13;
    game::Angles solve_{}, goal_v_{};   // the last solve, and how fast it moves (degrees/s)
    double solve_at_ = -1;
    bool settling_ = false;
    double release_at_ = 0;
    const char* phase_ = "idle";
};

} // namespace gk::aim
