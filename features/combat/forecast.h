#pragma once
// features/combat/forecast - where a target will be over the next moments,
// stepped forward a tick at a time with the game's own movement
// (game/motion): friction and acceleration on the ground; drag, air control
// and gravity in the air; landing on the floor it last stood on.
//
// The input another player holds isn't sent to the client, so the forecast
// takes it as what its velocity shows: running on the way it's moving, at
// the speed it has. That is exactly the game's step when nothing changes:
// on the ground friction and acceleration cancel at that speed. What it
// adds over a straight line is the air: a jump arcs and lands, a fall
// speeds up.
#include "features/combat/intercept.h"
#include "features/combat/targets.h"
#include "game/motion.h"

namespace gk::combat {

// The path of `point` (a point on the hero, moving with it) for `seconds`,
// sampled every tick. False when the hero's velocity isn't known.
bool forecast(const game::Hero& h, V3 point, double seconds, const game::motion::Rules& r, Track& out);

// A target of any kind: heroes by their movement, troopers by their
// velocity, orbs where they are.
bool forecast(const game::World& w, const Target& t, double seconds, const game::motion::Rules& r, Track& out);

// The movement rules with the convars read live (the defaults when one
// can't be read).
game::motion::Rules live_rules();

// A wall ahead: `track` runs level along the unit `dir` (flat), and the
// hero can go only `stop` units that way from where the track starts. Every
// sample further along is pulled back to that distance, height kept: the
// hero stops at the wall. (It would slide along a slanted one; the wall's
// angle isn't known here, so the stop is the whole of it.) Pure.
void stop_at_wall(Track& track, V3 dir, float stop);

// Where the forecast for hero `h` meets a wall, by one trace (game/los)
// from just outside its collision box, at knee height, along its flat
// velocity for as far as `track` goes; then stop_at_wall. False when it
// doesn't move, the trace can't run, or nothing is in the way. Game thread.
bool clip_to_walls(const game::Hero& h, Track& track);

} // namespace gk::combat
