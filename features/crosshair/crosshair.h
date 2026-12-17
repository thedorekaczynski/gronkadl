// features/crosshair/crosshair.h - what the crosshair knows of the gun, read
// on the game thread each command and drawn on the render thread.
#pragma once
#include <cstdint>

namespace gk::crosshair {

struct Shot {
    bool gun = false;      // a gun in hand, its spread read
    float cone = 0;        // degrees: the next shot is fired within this of the aim
    int pellets = 1;       // bullets a shot (its record's m_iBullets)
    double time = -1e9;    // when it was read (core/clock)
};

// The harness: draw from this shot instead of the game's. Null puts the
// game back. Render thread.
void fake_shot(const Shot* shot);

} // namespace gk::crosshair
