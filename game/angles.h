// game/angles.h - view angles and the rays they make, in the game's own
// convention (the one game::look and the command use): degrees, positive
// pitch looks down, yaw 0 along +x and 90 along +y.
//
// Pure. Aim measures how far a target is from the crosshair with off_axis();
// trigger asks whether the crosshair's ray meets a target's box.
#pragma once
#include "core/base.h"

namespace gk::game {

struct Angles { float pitch = 0, yaw = 0; };

// A difference in degrees, wrapped to (-180, 180].
float wrap180(float deg);

// Express the same world-space movement in a command with a different yaw.
void rebase_move(float from_yaw, float to_yaw, float& forward, float& left);

// The unit direction the angles look along.
V3 forward(Angles a);

// The angles that look from `from` at `to`. False when the points coincide
// or aren't finite. Yaw comes out in (-180, 180].
bool angles_to(V3 from, V3 to, Angles& out);

// The smallest turn from `a` to `b`, each part wrapped.
Angles delta(Angles a, Angles b);

// Degrees between where `view` looks from `eye` and the direction to `to`:
// 0 on the crosshair, 180 straight behind. NaN when `to` is the eye.
float off_axis(V3 eye, Angles view, V3 to);

// Whether the ray from `origin` along the unit `dir` meets the box [lo, hi]
// in front of it; `distance` (optional) is where it first does (0 inside).
bool ray_box(V3 origin, V3 dir, V3 lo, V3 hi, float* distance = nullptr);

} // namespace gk::game
