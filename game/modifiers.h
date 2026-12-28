// game/modifiers.h - a unit's modifier states: silenced, stunned,
// invulnerable, scoped, a werewolf...
//
// CModifierProperty keeps two bit masks over the MODIFIER_STATE_ enum: what
// the server has enabled and what the client predicts. A state is on when
// either has it. The mask is as long as the enum: COUNT bits, resolved in
// the game. A fixed 11 words reads 352 of 360 bits and never sees states 352
// and up, LOW_HEALTH_TARGET among them.
#pragma once
#include "game/enums.h"
#include "game/items.h"
#include "core/base.h"
#include <cstdint>

namespace gk::game::modifiers {

constexpr int kMaxWords = 16;   // room for 512 states

struct States {
    uint32_t bits[kMaxWords]{};
    uint8_t words = 0;           // 0: not read, so nothing is known
    bool known() const { return words != 0; }
    // False when unknown too: check known() first wherever "not stunned"
    // would lead to acting.
    bool has(int state) const {
        return state >= 0 && state < words * 32 && (bits[state >> 5] >> (state & 31) & 1u);
    }
    bool has(const enums::Value& v) const { return v.usable() && has(v.get()); }
};

// How many 32-bit words a mask holds in this build: from COUNT, capped by
// the room between the two masks. 0 when that can't be trusted.
int words();

// The entity's states. False, with `out` unknown, when its modifier
// property isn't readable or belongs to another entity. Any thread.
bool read(uintptr_t entity, States& out);
// The predicted mask alone (m_bvEnabledPredictedStateMask). For another
// player's pawn it is the server's value as sent: the client recomputes it
// only for the pawn it predicts, its own. The melee press shows here
// (features/parry/light); read() ORs in the enabled mask, where other
// modifiers set some of the same states. Any thread.
bool predicted(uintptr_t entity, States& out);

// Whether the unit holds a modifier of exactly this client class (RTTI,
// "CModifier_Drifter_Darkness_Target") that isn't disabled: 1 yes, 0 no, -1
// when its list can't be read in full. Any thread.
int has(uintptr_t entity, const char* cls);

// The barrier the unit has left: its CCitadel_Modifier_BarrierTracker's
// m_flCurrentHealth, found in its modifier list by class (RTTI). 0 when it
// has no tracker. False when the list isn't readable. Any thread.
bool barrier(uintptr_t entity, float& out);

// Only enabled item modifiers on this pawn (game/items' spirit rules).
// Resist changes are already reflected in the stat calculator, so never add
// their percentages again. Damage multipliers and reductions are not here:
// game/modifier_values reads them as the game sums them.
struct Spirit {
    bool immune = false, resist_changed = false;
    void apply(const items::SpiritRule& rule);
};
bool spirit(uintptr_t entity, Spirit& out);

// The next-cast bonus of Arcane Surge and Wind-Up Toy: both items' VData
// make it a modifier_arcane_surge_ability_watcher, the client's
// CModifier_Upgrade_ArcaneSurge_AbilityWatcher. Its constructor makes views
// of SpiritPower, range, radius and duration values, and it names one
// ability in m_hBuffedAbility (networked). The server refreshes it by
// m_flRefreshBuffer while a count on that ability is above zero, and
// removes it once the handle no longer resolves. It provides TECH_POWER,
// TECH_RANGE_PERCENT, TECH_RADIUS_PERCENT and
// BONUS_ABILITY_DURATION_PERCENTAGE, each getter reading the stat context's
// ability entity and m_hBuffedAbility. The TECH_POWER one, on the client and
// the server alike, answers 0 unless both resolve to the same entity: its
// spirit power reaches only that ability's values. How many the unit holds,
// whatever their subclass,
// disabled ones too: the game's value sums pass over a modifier being
// destroyed, not a disabled one. In `bound`, how many name `ability` (an
// entity handle). -1 when the list can't be read in full. Any thread.
int cast_bonuses(uintptr_t entity, uint32_t ability, int& bound);

struct DelayedStun {
    uint32_t serial = 0;
    uint32_t ability = 0;   // ability subclass token
    float applied = 0;      // last application, on the ability clock
    float duration = 0;     // countdown, independent of the resulting stun
};

// Active delayed stun modifiers on this exact pawn. Multiple can coexist.
// Returns -1 if the list or a timer can't be read in full.
int delayed_stuns(uintptr_t entity, DelayedStun* out, int cap);

// Hotel Guest's checkout timer (docs/dodge.md, Hotel Guest): the plain
// modifier (CCitadel_Modifier_Base, the data's "damage_timer") the ability
// applies to its victim in the same tick as
// CCitadel_Modifier_Doorman_Hotel_Victim, for the ability's duration. The
// server deals the checkout hit the tick the victim loses it: when it runs
// out, or when the victim reaches the exit and the server removes it.
struct Checkout {
    uint32_t serial = 0;
    uint32_t ability = 0;   // the ability's handle
    float applied = 0;      // on the ability clock
    float duration = 0;
};
// `token`: the ability's subclass token. 1 found, 0 not in the hotel, -1
// when the list can't be read in full or the timer isn't the only one of its
// kind. Any thread.
int checkout(uintptr_t entity, uint32_t token, Checkout& out);

struct TimedEffect : DelayedStun {
    uint32_t caster = 0;
    float radius = 0;
    V3 mark{};
};
// Only hostile-phase modifier classes are eligible. The caller checks teams.
int timed_effects(uintptr_t entity, TimedEffect* out, int cap);
// The client classes timed_effects reads, each with the ability or item it
// names by its VData name. `own`: only that one makes the class, so the
// class alone names it, whichever ability id its maker gave the modifier.
struct TimerClass {
    const char* id;
    const char* cls;
    bool own;
};
const TimerClass* timer_classes(int& n);
float ground_dash_cut(uintptr_t entity, uint32_t pawn);

// Every state that's on, by the game's name, comma-separated, for people
// reading: "SCOPED, IN_FRIENDLY_BASE" ("#212" when the name isn't known).
// "?" when unknown, "-" when none.
void describe(const States& s, char* out, size_t n);

} // namespace gk::game::modifiers
