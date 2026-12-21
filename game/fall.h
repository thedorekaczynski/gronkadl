// game/fall.h - the gravity a pawn in the air falls by, from its networked
// vertical speed. m_flActualGravityScale isn't networked (C_BaseEntity sends
// m_flGravityScale and m_bGravityDisabled, not the scale the movement uses),
// so another player's reads its default 1 while an ability holds them up:
// Vindicta's Flight sets GravityScale 0 and MinVelocityZ -20. Under gravity
// the vertical speed drops by sv_gravity x scale each second; a pawn in the
// air whose vertical speed held over two updates isn't falling.
//
// Fed once per world build with the pawn's simulation time, so a build with
// no new update from the server changes nothing. Pure.
#pragma once
#include <cmath>

namespace gk::game::fall {

struct Watch {
    float vz = 0;       // the vertical speed at the last update
    double at = -1;     // its simulation time
    int still = 0;      // updates in a row with no fall
};

// One sample: on the ground or not, the networked vertical speed, the
// simulation time. Returns the gravity scale to step it by: `read` unless
// its last updates show no fall, then 0.
inline float observe(Watch& w, bool ground, float vz, double time, float gravity, float read) {
    if (ground || !std::isfinite(vz) || !std::isfinite(time) || !(gravity > 0)) {
        w = {};
        return read;
    }
    const double dt = time - w.at;
    if (w.at < 0 || dt < 0 || dt > .25) {
        w = {vz, time, 0};
        return read;
    }
    if (dt < 1 / 128.) return w.still >= 2 ? 0.f : read;   // no new update since the last
    const float full = gravity * (float)dt;               // what full gravity takes off in that time
    w.still = std::fabs(w.vz - vz) < .25f * full ? w.still + 1 : 0;
    w.vz = vz;
    w.at = time;
    return w.still >= 2 ? 0.f : read;
}

} // namespace gk::game::fall
