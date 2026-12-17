#pragma once
// features/combat/intercept - where to aim so that a projectile shot now
// meets a moving target: the target's path ahead (a Track, from
// forecast.h), the projectile's flight (game/ballistics), and the first time
// the two can be at the same place.
//
// The path and the projectile's drop are both straight between short
// pieces of time, so on each piece "the shot reaches the path" is a
// quadratic with an exact root; the first root is the meeting. No grid to
// step over: a grazing or narrow window is found as surely as a wide one.
#include "game/ballistics.h"

namespace gk::combat {

// A path sampled every `dt` seconds from now, straight between samples.
struct Track {
    static constexpr int kMax = 193;   // three seconds at the game's tick
    V3 p[kMax]{};
    int n = 0;
    float dt = 1 / 64.f;
    double span() const { return n > 1 ? (n - 1) * (double)dt : 0; }
    V3 at(double t) const;             // clamped to the sampled span
};

struct Shot {
    V3 aim{};          // aim straight at this point: the shot's direction
    V3 meet{};         // where the projectile and the target meet
    double time = 0;   // seconds of flight
};

// The first meeting of a projectile shot now from `from` with `target`.
// False when there is none within the track, the range or the lifetime.
bool intercept(V3 from, const game::ballistics::Flight& f, const Track& target, Shot& out);

} // namespace gk::combat
