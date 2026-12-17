// features/abilities/cast_aim.h - where an aimed ability's cast goes at a
// target, and whether it surely lands. One answer for the cast assist
// (cast.cpp) and the ready marks (marks.cpp). The game's thread only.
#pragma once
#include "features/combat/sure.h"
#include "features/combat/targets.h"
#include "game/ballistics.h"
#include "game/kit.h"
#include "game/world.h"

namespace gk::abilities::casting {

// The ability's projectile, read for the current entity and upgrades.
struct Shot {
    uintptr_t entity = 0;
    bool known = false;               // `flight` is its projectile's
    game::ballistics::Flight flight{};
    float bias = 0;                   // degrees the game raises its launch
    bool entity_projectile = false;
    bool speed_is_base = false;       // an entity projectile's speed before the speed modifiers
    char key[32]{};
    const char* why = "";             // string literals only
};
Shot shot_of(uintptr_t ability);

struct Aim {
    Shot projectile{};
    bool ok = false;
    game::Angles angles{};
    V3 point{};          // aimed straight at
    V3 meet{};           // where it meets them (a projectile), else the point
    double flight = -1;  // seconds, a projectile's
    const char* why = "";
};

// Null for a clear trajectory. Otherwise the reason to stop the request.
const char* blocked(const game::World& w, V3 eye, const Aim& aim, uint32_t target, double delay);

// Where to aim `ability`'s cast from `eye` at `t`, `delay` seconds before it
// goes out: a projectile led with its own flight, a ground cast at their
// feet, a unit or direction cast at the point, each where they will be.
Aim aim_for(const game::World& w, V3 eye, const game::kit::Ability& a, uintptr_t ability, const combat::Target& t,
            double delay);

// Whether the aimed shot meets `t` whatever they do from now on. False with
// `why` when it can't be told (then it isn't sure either).
bool sure_of(const game::World& w, V3 eye, uintptr_t ability, const combat::Target& t, const Aim& aim, double delay,
             combat::Sure& out, const char*& why);

// The cast's delay (`full`, AbilityCastDelay; `live` when the evaluator gave
// it), and how much of it is left once it has begun.
double delay_left(uintptr_t ability, const game::World& w, float& full, bool& live);

} // namespace gk::abilities::casting
