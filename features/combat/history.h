// features/combat/history.h - every other hero as the client showed it on
// each command, keyed by the command's tick.
//
// The server judges a shot against the others as the shooter saw them on
// the command carrying it: it puts them back to that command's client_tick
// (game/lagcomp). So a record taken while command tick T was built, sent
// again as T on a later command, is judged where it was drawn then, as
// exactly as a shot fired at T would be. How far back that may go is
// lagcomp::deepest.
//
// Recorded on the game's thread at each command (before aim reads it); read
// on the same thread.
#pragma once
#include "core/base.h"
#include "game/world.h"
#include <cstdint>

namespace gk::combat::history {

constexpr int kTicks = 64;   // a second at the game's 64 ticks

struct Record {
    int tick = -1;           // the command tick it was shown on
    V3 origin{};             // feet
    V3 lo{}, hi{};           // the collision box, world space
    V3 velocity{};           // units/s, as the server sent it
};

// Records every hero of `w` that is alive and being sent (not the local
// player) under command tick `tick`. The subscriber does this each command;
// tests call it directly.
void record(const game::World& w, int tick);
// Hero `handle`'s record for command tick `tick`; false when there is none.
bool at(uint32_t handle, int tick, Record& out);
// Forgets everything (a new map, tests).
void clear();

// Units in one tick (2560 u/s) past which a step between records is a
// teleport, not a move.
constexpr float kJump = 40;
// Whether hero `handle` moved from tick `from` to tick `to` without a
// teleport: no step between the records held past kJump a tick. Ticks
// without a record are stepped over.
bool continuous(uint32_t handle, int from, int to);

// A point on hero `h` now, moved to where `r` had them: the whole body
// shifted by how far its feet were.
inline V3 moved(V3 point_now, const game::Hero& h, const Record& r) { return point_now + (r.origin - h.origin); }

} // namespace gk::combat::history
