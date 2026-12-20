#pragma once
#include "features/combat/threats.h"

namespace gk::combat::landing {

// Seconds relative to command execution. A negative contact time is
// meaningful for a bomb already stuck to the world and still arming.
struct Contact {
    V3 center{};
    float first = 0, last = 0;
};

// A stationary sample alone cannot establish when a fuse started.
struct Bomb {
    uint32_t handle = 0, owner = 0;
    float born = 0, last = 0, moving = 0, stopped = 0;
    V3 at{};
    bool observe(const game::Unit& u, float clock, float tick, float age, Contact& out);
};

using Trace = bool (*)(V3 from, V3 to, float& fraction);
bool stake(const game::fired::Shot& shot, const game::ballistics::Flight& flight, float age,
           Trace trace, Contact& out);

// First blast or tether application only. The caller supplies the caster's
// scaled radius and contact interval, never just the launch direction.
bool predict(const game::threats::Threat& t, const Contact& contact, float radius,
             const threats::Victim& victim, threats::Danger& out);

} // namespace gk::combat::landing
