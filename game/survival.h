// game/survival.h - whether a hit can kill a hero at all: the one answer
// every kill call uses (Assassinate, the ability marks, Killing Blow, aimed
// casts' "only when it kills", the scripts' game.spirit_hit).
//
// The server, applying one hit (its damage gate), zeroes it for INVULNERABLE,
// NO_INCOMING_DAMAGE, TECH_INVULNERABLE and TECH_DAMAGE_INVULNERABLE (spirit)
// or BULLET_INVULNERABLE (bullets), and leaves the hero at 1 health or more
// for UNKILLABLE, UNKILLABLE_HIDDEN or a hit flagged as not lethal. These
// saves set that flag on every hit while they are ready, so no single hit
// kills:
//   - Cheat Death (upgrade_cheat_death), then 4.5 s of its immunity
//     (CModifier_CheatDeathImmunity, whose UNKILLABLE the server's code sets:
//     the client's state words don't show it, so it is found by class);
//   - Christmas Miracle (upgrade_christmas_miracle), then 2 s of an immunity
//     whose VData holds UNKILLABLE;
//   - Victor's Shocking Reanimation (ability_frank_revive) while it is ready;
//   - a Mistletoe link (CCitadel_Modifier_Mistletoe_Link) while its partner is
//     near and it is unused, both the server's alone: unknown here.
// An item's readiness is the server's entity's (the client isn't sent most
// of an enemy's items): unknown with no server in this process.
//
// What a hit takes off once it can kill (deferred damage, a per-hit cap) is
// the damage model's (game/damage.h), not this.
#pragma once
#include "game/world.h"
#include <cstdint>

namespace gk::game {

enum class HitKind : uint8_t { Bullet, Spirit, Execute };

enum class Fate : uint8_t {
    Dies,      // nothing read keeps them alive: the hit's numbers decide
    CantDie,   // immune, or a state or immunity leaves them at 1 health or more
    Saved,     // an item or ability that turns a lethal hit is ready
    Unknown,   // something that decides it couldn't be read
};

struct Survival {
    Fate fate = Fate::Unknown;
    const char* why = "";   // plain words, for a mark or a reason: "Cheat Death is ready"
    bool dies() const { return fate == Fate::Dies; }
    // No hit of this kind kills them now, whatever it deals.
    bool spared() const { return fate == Fate::CantDie || fate == Fate::Saved; }
};

// What the hero's states don't say. Each is 1 yes, 0 no, -1 unknown.
struct Saves {
    int8_t cheat_death_immunity = -1;   // Cheat Death just saved them
    int8_t mistletoe = -1;              // a Mistletoe link is on them
    int8_t cheat_death = -1;            // Cheat Death held and ready
    int8_t miracle = -1;                // Christmas Miracle held and ready
    int8_t revive = -1;                 // Victor's Shocking Reanimation ready
};
// Every save known absent: for a hero with none, and for tests.
constexpr Saves kNoSaves{0, 0, 0, 0, 0};

// Reads them: `pawn` is the hero's client entity (its modifiers), `clock`
// the world's clock (its slots' cooldowns). Any thread.
Saves saves(const Hero& h, uintptr_t pawn, float clock);
// For tests: saves() returns `s` for every hero; null reads them again.
void fake_saves(const Saves* s);

// The verdict for one hit of `kind`. Pure.
Survival survival(const Hero& h, HitKind kind, const Saves& s);

// Bullets can't hurt them: INVULNERABLE, BULLET_INVULNERABLE, IGNORE_BULLETS,
// OUT_OF_GAME, NO_INCOMING_DAMAGE. False on unknown states, as are the two
// below (survival() says Unknown for those).
bool bullet_immune(const Hero& h);
// Abilities can't hurt them: INVULNERABLE, TECH_INVULNERABLE,
// TECH_DAMAGE_INVULNERABLE, TECH_UNTARGETABLE_BY_ENEMIES, OUT_OF_GAME,
// NO_INCOMING_DAMAGE.
bool spirit_immune(const Hero& h);
// What a Killing Blow execute can't get through: INVULNERABLE,
// TECH_INVULNERABLE, NO_INCOMING_DAMAGE, OUT_OF_GAME.
bool execute_immune(const Hero& h);

// For the scripts: "dies", "cant_die", "saved", "unknown".
const char* fate_name(Fate f);

} // namespace gk::game
