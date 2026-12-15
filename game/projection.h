// game/projection.h - world to screen through the game's view-projection
// matrix. Pure maths, no game memory: gk_tests covers it.
//
// The matrix is row-major as the engine stores it: row 3 (m[12..14]) is the
// unit forward axis and gives clip w, the view depth.
#pragma once
#include "core/base.h"

namespace gk::game {

struct Matrix { float m[16]{}; };
struct Screen { float w = 0, h = 0; };

inline constexpr float kNearW = 1.0f;     // closer than this is behind the lens
inline constexpr float kMaxNdc = 10.0f;   // further off screen than this is noise

// False behind the camera or absurdly far off screen.
bool project(const Matrix& m, V3 p, Screen s, Point& out);

// The screen rectangle of a world box (lo..hi), from all eight corners plus
// where its edges cross the near plane, so a box half behind the camera
// still has a rectangle. False when no part of it is in front.
bool project_box(const Matrix& m, V3 lo, V3 hi, Screen s, Rect& out);

// Whether the block looks like the screen's view-projection matrix: finite,
// a unit forward row, and (when the screen is known) the screen's aspect.
bool plausible(const Matrix& m, Screen s);

// Degrees between the matrix's forward axis and a pitch/yaw (|dp| + |dy|).
float forward_error(const Matrix& m, float pitch, float yaw);

// The focal length in pixels: a direction d degrees off the camera's axis
// lands tan(d) * focal from the crosshair. From the matrix's own axes (a
// direction, not a point), so where the camera stands doesn't matter: a
// third-person camera behind the shoulder gives the same circle as one in
// the eyes, and nothing from another thread's snapshot (the pawn's eye or
// angles) goes into it. -1 when the matrix can't say.
float focal_px(const Matrix& m, Screen s);
// The radius of a cone `deg` degrees around the crosshair, in pixels: aim's
// FOV circle, Vindicta's target cone. -1 when it can't be drawn (no matrix,
// or the cone reaches 90 degrees and has no edge on screen).
float cone_radius(const Matrix& m, Screen s, float deg);

// A view-projection matrix the engine's way, for a camera at `eye` looking
// along pitch/yaw (degrees; positive pitch looks down) with `fov` degrees
// across: what the harness draws through, and what tests check against.
Matrix look(V3 eye, float pitch, float yaw, float fov, Screen s);

} // namespace gk::game
