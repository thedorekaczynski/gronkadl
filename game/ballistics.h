#pragma once
// game/ballistics - how the game flies a projectile: speed along the
// direction it was shot, gravity added each tick before it moves.
//
// The standard bullet rebuilds its velocity from direction x speed every
// tick and accumulates gravity before each tick's displacement, so after n
// ticks of `tick` seconds it has fallen g*tick^2*n(n+1)/2 below the straight
// line, and between ticks it moves in a straight line. `tick` 0 is the
// continuous case (g*t^2/2).
#include "core/base.h"

namespace gk::game::ballistics {

struct Flight {
    float speed = 0;      // u/s along the shot's direction
    float spread = 0;     // u/s: the real speed is within speed +- spread (a random draw)
    float gravity = 0;    // u/s^2 downward: the world's gravity x the projectile's scale
    float tick = 0;       // seconds between steps; 0 = continuous
    float radius = 0;     // its collision radius against heroes, u
    float range = 0;      // farthest it travels, u; 0 = no limit
    float lifetime = 0;   // seconds; 0 = no limit
    float ahead = 0;      // u: it starts this far along the shot's direction
    bool valid() const;
};

// How far below the straight line it is after t seconds.
double drop(const Flight& f, double t);

// Where it is after t seconds, shot from `from` along the unit vector `dir`
// (`ahead` included).
V3 at(const Flight& f, V3 from, V3 dir, double t);

// Whether it still exists t seconds after the shot (range and lifetime).
bool alive(const Flight& f, double t);

} // namespace gk::game::ballistics
