#pragma once
// game/motion - how the game moves a hero, one tick at a time, so a pawn's
// next second can be stepped forward.
//
// The client's walk move (CCitadelPlayer_MovementServices, FullWalkMove) in
// its own order: on the ground friction then acceleration toward the input;
// in the air drag, air control, then gravity; the position moves by the
// velocity after them. It runs only for the local player in the game, and
// another pawn's input isn't sent to the client, so the input here is an
// estimate the caller makes (`wish`). Collision is left out: only the floor
// below, as the caller knows it.
#include "core/base.h"

namespace gk::game::motion {

// The movement convars, at the values the installed client starts with.
struct Rules {
    float tick = 1 / 64.f;          // seconds a step (the server's tick)
    float gravity = 800;            // sv_gravity, u/s^2
    float friction = 4;             // sv_friction
    float stop_speed = 100;         // sv_stopspeed: friction and drag act as if at least this fast
    float min_accel_speed = 400;    // citadel_min_accel_speed
    float air_drag = .2f;           // citadel_air_drag_min
    float air_accelerate = 10;      // sv_airaccelerate
    float air_control_slow = 80;    // citadel_aircontrol_speed_slow: the cap along the input below 600 u/s
    float air_control_fast = 50;    // citadel_aircontrol_speed_fast: above 800 u/s
};

// One pawn as the step sees it.
struct Pawn {
    V3 pos{}, vel{};                // u, u/s
    bool ground = false;
    V3 wish{};                      // unit input direction on the floor, or zero (no input)
    float max_speed = 0;            // u/s it runs at (the hero's EMaxMoveSpeed, plus sprint)
    float accel = 4;                // the hero's EMoveAcceleration
    float gravity_scale = 1;        // m_flActualGravityScale
    float floor = -1e9f;            // the floor's height under it: it lands there from above
};

// Advances `p` by one tick.
void step(Pawn& p, const Rules& r);

// The most its velocity can change in one tick, whatever it does with its
// input (friction plus acceleration on the ground; air control in the air).
// Bounds how far it can stray from a stepped path.
float max_turn(const Pawn& p, const Rules& r);

} // namespace gk::game::motion
