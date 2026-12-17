// features/combat/backtrack.h - a shot at where a hero was a few ticks ago,
// judged there by the server.
//
// The server rewinds the others to the tick a command says (game/lagcomp),
// and keeps judging a flying bullet by the shooter's latest command. So a
// shot `shift` ticks back is aimed at the hero as the client showed it on
// command tick (now + flight - shift) (combat/history), and every command
// says its tick less `shift` until the bullet has landed: the Hold. Its
// flight must be no longer than the shift, so the point is a record, never
// a forecast.
//
// Game thread.
#pragma once
#include "core/base.h"
#include "game/world.h"
#include <cstdint>

namespace gk::combat::backtrack {

struct Shot {
    bool ok = false;
    int shift = 0;           // ticks the command says less
    int shown = -1;          // the command tick the point was shown on
    int flight = 0;          // ticks the bullet flies
    V3 point{};              // aim here
    V3 offset{};             // where it was less where it is: any other point on it moves by this
};

// The shot at hero `h` (`point_now` on it) `shift` ticks back from command
// tick `tick`, for a bullet of `speed` u/s from `eye`, ticks of `interval`
// seconds. Not ok when the record is missing or the flight is past the
// shift.
Shot at(const game::Hero& h, V3 point_now, V3 eye, float speed, float interval, int tick, int shift);

// Keeps every command's tick moved while a moved shot's bullet flies.
struct Hold {
    uint32_t target = 0;
    int shift = 0;
    int until = -1;          // the last command tick it applies to (as the game built it)
    bool active(int tick) const { return shift > 0 && tick <= until; }
    // A shot written on command tick `tick`: hold its shift until it lands
    // (`margin` ticks past its flight).
    void fired(uint32_t handle, const Shot& s, int tick, int margin = 4) {
        target = handle;
        shift = s.shift;
        until = tick + s.flight + margin;
    }
    void clear() { *this = {}; }
};

} // namespace gk::combat::backtrack
