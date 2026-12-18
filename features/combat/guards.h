#pragma once
// features/combat/guards - your own abilities that protect you for a while,
// one entry each: what it makes you (counter::Grant: invulnerable,
// unstoppable), when that starts after the press and how long it holds,
// from the ability's values now, and what else it does to you. The dodges
// (features/dodge) press one against what is coming (counter::decide).
//
// The state an ability grants is often set in code, not in its VData, so
// each entry says where it was seen:
//   - Stone Form (citadel_ability_tengu_stone_form): INVULNERABLE from the
//     press through landing; counted from the server's next tick for 1.8 s
//     (about 2.1 s on flat ground: a short drop leaves less).
//   - Dust Devil (mirage_tornado): INVULNERABLE and UNSTOPPABLE while
//     Mirage travels in it, measured in a match at 0.83 s, which is its
//     AbilityCastRange over TornadoSpeed (787.4 u at 944.9 u/s); it starts
//     after AbilityCastDelay. It carries you its range along your view.
//   - Quantum Entanglement (citadel_ability_void_sphere): its modifier
//     (CCitadel_Modifier_VoidSphere) sets INVULNERABLE, UNSTOPPABLE,
//     OUT_OF_GAME, COMMAND_RESTRICTED and KNOCKDOWN_IMMUNE in code, for
//     AbilityDuration (items included) from the press: nothing lands, and
//     you can't act until it ends.
#include "features/combat/counter.h"

namespace gk::combat::guards {

// Consecutive samples bounded by two observed transitions. A gap, a
// missing state or a new pawn invalidates the interval.
struct ProtectionRun {
    uint32_t pawn = 0;
    float last = 0, start = 0;
    bool active = false;
    float interval = 0;
    int observe(uint32_t owner, float clock, float tick, bool known, bool protected_now);
};

// One of the ability's values now, by its VData name ("TornadoSpeed").
// False when it has none.
using Read = bool (*)(void* ctx, const char* name, float& out);

struct Guard {
    const char* id;          // the ability's VData name
    const char* name;        // "Dust Devil"
    const char* hero;        // "Mirage"
    uint8_t grants;          // counter::Grant bits
    const char* moves;       // what it does to you besides, or nullptr: "carries you 20 m the way you face"
    // The cover from the press. False when a number it needs can't be read.
    bool (*cover)(Read read, void* ctx, counter::Cover& out);
};

int count();
const Guard& at(int i);
const Guard* find(const char* id);
int index_of(const char* id);   // -1 when it isn't one

// A cover that holds while you travel `range` units at `speed` units a
// second, `delay` seconds after the press: from the server's next tick,
// a tick short at the end. Empty (lasts 0) when the numbers make no trip.
counter::Cover travel(float delay, float range, float speed, uint8_t grants);

} // namespace gk::combat::guards
