// features/abilities/hero_values.h - the numbers the hero assists read from
// your own abilities, by the names their VData gives them, each the game's
// value now (game/properties: spirit power, items and upgrades in). One
// reader per ability, shared by its runtime and its marks. Game thread.
#pragma once
#include "features/abilities/marks_logic.h"
#include "game/abilities.h"
#include "game/survival.h"
#include <cstdint>

namespace gk::abilities::values {

// The slot of yours that holds the ability with VData name `id`, or -1.
int slot_of(const game::abilities::Slot (&slots)[4], const char* id);
// Ready to cast now, game thread. The game's own check where it's found
// (game/orders): every requirement it has of the ability and of you, from
// its cooldown and charges to a stun, silence or another cast in progress.
// Without it: trained, off cooldown, a charge left, as read. `why` gets the
// reason it isn't, in plain words ("in cooldown", "silenced").
bool ready(const game::abilities::Slot& s, float clock, char* why = nullptr, size_t n = 0);

// Assassinate (citadel_ability_hornet_snipe).
inline constexpr const char* kSnipe = "citadel_ability_hornet_snipe";
struct Snipe {
    marks::Snipe s;                  // Damage, the charge, the headshot bonus
    float low_bonus = 0, low_pct = 0;   // LowHealthEnemyDamageBonus, under LowHealthEnemyThresholdPct
    float range = 0;                 // Range, units
    float shot_radius = 0;           // ShotRadius: the swept sphere, units
    float scope_start = 0;           // 0: not scoped
    float clock = 0;                 // same clock as scope_start, paused ticks excluded
    float world_clock = 0;           // the world's (World::clock): heroes' slot cooldowns
    float charge = 0;                // now
    // Why that clock isn't known, in plain words; null when it is. While it
    // isn't, the charge reads 0 and no estimate is known.
    const char* no_clock = nullptr;
    uintptr_t pawn = 0;              // yours
    uintptr_t ability = 0;           // Assassinate's entity
    bool can_damage = false;         // your states read, and none stops your damage
    // Why your side of its hit can't be confirmed: your modifiers
    // unreadable, or a next-cast bonus bound to Assassinate (game/modifiers'
    // cast_bonuses), whose spirit power the live Damage holds while the shot
    // may not get it. Null: confirmed. Your ALL_DAMAGE_MULTIPLIER is read per
    // target (Target): the game's sum takes the unit hit.
    const char* unconfirmed = nullptr;
};
bool snipe(uintptr_t ability, const game::World& w, Snipe& out);

// A shot at one of them, as read now: their side, and your multiplier on
// them (both sums take the target: game/modifier_values).
struct Target {
    bool read = false;            // their modifiers were read
    bool immune = false;          // an item's immunity (game/items' spirit rules)
    game::Saves saves;            // what keeps them alive past their states (game/survival); unknown until read
    bool resist_changed = false;  // a temporary resist change: a measured hit may predate it
    float multiplier = 1;         // your ALL_DAMAGE_MULTIPLIER for the shot on them
    float left = 1;               // what their ALL_DAMAGE_TAKEN_REDUCTION leaves past the barrier
    // Why each of those two can't be used, in plain words; null when read.
    const char* multiplier_why = "not read";
    const char* left_why = "not read";
};

struct Estimate {
    bool known = false, lethal = false, measured = false;
    // Whether the shot can kill them at all (game/survival): Dies once
    // known; CantDie or Saved say why it can't, Unknown that it isn't known.
    game::Fate fate = game::Fate::Unknown;
    float need = 0, resist = 0, barrier = 0, damage = 0;
    marks::Terms terms;
    const char* why = "";         // when not known, in plain words
};
// The estimate from what was read: unknown whenever a part the server
// applies isn't confirmed. `measured` is the resist your own recent hits on
// them measured, null when none agree. Pure.
Estimate assess(const Snipe& v, const game::Hero& h, const Target& t, float outgoing, float resist, float barrier,
                float margin, const float* measured);
// Reads their side and your recent hits on them, then assess. Game thread.
Estimate estimate(const Snipe& v, const game::Hero& h, uintptr_t pawn, uint32_t attacker,
                  float outgoing, float resist, float barrier, float margin, double now);


// Guided Owl (ability_guided_arrow): Damage and the T3 execute threshold.
bool owl(uintptr_t ability, float& damage, float& threshold_pct);

// Killing Blow (citadel_ability_shiv_killing_blow).
struct Blow {
    float pct = 0;       // EnemyHealthPercent
    float reach = 0;     // AbilityCastRange (the leap) + SlashRange (the slash's centre ahead), units
    bool active = false; // leaping now
};
bool blow(uintptr_t ability, Blow& out);

// Stone Form (citadel_ability_tengu_stone_form): its flight and the stun.
struct Stone {
    marks::Flight flight;
    float radius = 0;    // the stun's Radius, units
};
bool stone(uintptr_t ability, Stone& out);

} // namespace gk::abilities::values
