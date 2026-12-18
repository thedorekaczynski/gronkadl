// features/abilities/hero_values.h - the numbers the hero assists read from
// your own abilities, by the names their VData gives them, each the game's
// value now (game/properties: spirit power, items and upgrades in). One
// reader per ability, shared by its runtime and its marks. Game thread.
#pragma once
#include "features/abilities/marks_logic.h"
#include "game/abilities.h"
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
struct Snipe {
    marks::Snipe s;                  // Damage, the charge, the headshot bonus
    float low_bonus = 0, low_pct = 0;   // LowHealthEnemyDamageBonus, under LowHealthEnemyThresholdPct
    float range = 0;                 // Range, units
    float shot_radius = 0;           // ShotRadius: the swept sphere, units
    float scope_start = 0;           // 0: not scoped
    float charge = 0;                // now
};
bool snipe(uintptr_t ability, float clock, Snipe& out);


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
