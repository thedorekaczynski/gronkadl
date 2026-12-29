// game/view.h - the screen's view-projection matrix, through the engine's
// own CViewRender.
//
// The worker finds it: the CViewRender global by signature, its class checked
// by RTTI, then the matrix inside it. The pinned offset (game/layout.h) is
// tried first and checked against where the local pawn is looking; when it
// disagrees, one sweep of the view object picks the block that agrees. A
// pinned offset that still holds something matrix-shaped would otherwise
// project through the wrong view with nothing reporting it.
//
// Every path that answers latches its answer, so the watchdog never disagrees
// with what was resolved (a disagreement shows as an overlay that blinks).
//
// Any thread reads the matrix itself, live, through matrix().
#pragma once
#include "game/projection.h"
#include <cstdint>

namespace gk::game::view {

enum class State { None, Provisional, Verified };

// Worker: resolve and watch. `pawn` is the local pawn (0 when none): its eye
// angles are the check.
void tick(uintptr_t pawn);
void reset();
State state();

// Any thread: the matrix as the engine has it now. False when it is not
// resolved or what is there no longer looks like a view matrix.
bool matrix(Matrix& out);

// The render thread publishes the screen each frame; the plausibility check
// needs its aspect.
void set_screen(Screen s);
Screen screen();

// Where the pawn `handle` looks (any hero's, the client's handle): its
// m_angEyeAngles, pitch and yaw in degrees, as every client is sent them.
// False when the pawn or its angles don't read. Any thread (guarded reads).
bool look(uint32_t handle, float& pitch, float& yaw);

} // namespace gk::game::view
