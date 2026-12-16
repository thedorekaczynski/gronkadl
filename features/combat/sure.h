#pragma once
// features/combat/sure - whether a shot can't miss: the target stepped
// forward with the game's movement (game/motion) under every input it could
// hold from now on, each path checked against the projectile's flight along
// the one aim.
//
// The inputs, all starting at once (a target already changing direction
// needs no time to react):
//   - as it moves now (the forecast's own path);
//   - no input: it slows to a stop;
//   - running at its top speed toward each of 16 directions on the floor,
//     every 22.5 degrees around the line of fire;
//   - a jump at its jump's vertical speed, with no input, as it moves now,
//     and to either side.
// The 16 directions bound everything it can do by walking: the farthest it
// can get in a direction lies within 2 % of a sampled one, and the check
// keeps that much margin.
//
// What a hit is: the projectile's sphere touching the hero's core, a
// vertical capsule inside its collision box (the middle 70 % of its height,
// 60 % of its half-width), so a graze on an arm never counts.
//
// Not covered, and said so: a dash, a movement ability, an item, a wall
// in the way, or someone else in the way.
#include "features/combat/intercept.h"
#include "game/motion.h"
#include "game/world.h"

namespace gk::combat {

// What the target can do to get out of the way.
struct Escape {
    float speed = 0;    // u/s: its top running speed (at least its speed now)
    float accel = 4;    // its movement acceleration (EMoveAcceleration)
    float jump = 0;     // u/s: its jump's vertical speed; 0 leaves the jump out
    bool valid() const { return speed > 0 && accel > 0; }
};

// The core a shot has to touch, from the hero's collision box.
struct Core {
    float bottom = 0, top = 0;   // above the feet, u
    float radius = 0;            // u
};
Core core_of(const game::Hero& h);

struct Sure {
    bool ran = false;
    int ways = 0, hits = 0;        // inputs looked at, and how many the shot meets
    float clearance = 0;           // u: the narrowest of them (negative: the worst miss)
    const char* miss = "";         // the first input it misses, "if they stop"
    bool sure() const { return ran && ways > 0 && hits == ways && clearance >= 0; }
};

// From `from` along the unit vector `dir`, a projectile with flight `f` that
// leaves `delay` seconds from now, at hero `h` (a body as `core`), who can
// do what `e` says. False (and out.ran false) when the flight, the hero's
// movement or `e` isn't known.
bool sure_hit(const game::Hero& h, const Core& core, V3 from, V3 dir, const game::ballistics::Flight& f,
              double delay, const Escape& e, const game::motion::Rules& r, Sure& out);

// What hero `h` can do, from the game: its top speed and acceleration from
// the game's stat calculator (sprint counted), its jump from the jump
// ability's VerticalSpeed. False with `why` when its stats can't be read:
// then nothing is sure. Game thread.
bool escape_of(const game::Hero& h, Escape& out, const char** why = nullptr);

} // namespace gk::combat
