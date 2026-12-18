#pragma once
// features/parry/heard.h - the heavy melees heard lately (melee_sounds.cpp):
// per attacker, when its charge sound and its lunge sound arrived. Auto
// parry reads them in a match hosted elsewhere, where the melee's own state
// never reaches this client.
#include "core/base.h"
#include <cstdint>

namespace gk::parry {

struct Heard {
    int entity = -1;      // the attacker's entity index
    double hold = 0;      // core/clock seconds its charge sound arrived; 0 for none
    double lunge = 0;     // and its lunge sound; 0 for none yet
};

// The ones heard in the last `within` seconds, newest charge first. Any
// thread.
int heard(Heard* out, int max, double within = 1.5);

// How far the pawn `handle`'s view is turned from looking from `from` at
// `at`, in degrees; -1 when its angles don't read.
float facing_off(uint32_t handle, V3 from, V3 at);
// The pawn's view yaw, degrees. False when its angles don't read.
bool view_yaw(uint32_t handle, float& out);

} // namespace gk::parry
