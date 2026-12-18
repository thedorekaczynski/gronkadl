#pragma once
// features/combat/lead - where to aim so a projectile meets a target: the
// projectile's flight (game/weapon, game/ballistics), the target's path
// stepped forward a tick at a time (forecast), the first meeting of the two
// (intercept).
//
// For the local gun the flight is re-read from its VData, with your bullet
// speed items and buffs put in by the game's own resolver, on the game's
// thread, twice a second and at once for a new pawn or a magazine swap.
#include "features/combat/forecast.h"
#include "game/weapon.h"

namespace gk::combat {

struct Gun {
    bool known = false;                  // `flight` is the gun's
    game::ballistics::Flight flight{};
    float vertical_bias = 0;             // degrees the game raises the shot
    bool speed_is_base = true;           // the shooter's bullet speed modifiers aren't in it
    const char* base_why = "";           // why not, when they aren't (stable text)
    const char* why = "no weapon";       // when !known; string literals only
};

// The local player's gun now. Game thread.
const Gun& local_gun(const game::World& w);

struct Lead {
    V3 aim{};          // aim straight at this point
    V3 meet{};         // where the bullet and the target meet
    double time = 0;   // seconds of flight
};

// The lead for `t`, shot from `from` with `flight`, leaving `delay` seconds
// from now (a cast's delay: the game reads the aim when the cast completes,
// so the target is met where it will be after that). False when the
// projectile can't reach it (range, lifetime) or its movement isn't known.
bool lead(const game::World& w, const Target& t, V3 from, const game::ballistics::Flight& flight, Lead& out,
          double delay = 0);

} // namespace gk::combat
