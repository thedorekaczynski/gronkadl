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

// The barrier the unit has left: its CCitadel_Modifier_BarrierTracker's
// m_flCurrentHealth, found in its modifier list by class (RTTI). 0 when it
// has no tracker. False when the list isn't readable. Any thread.
bool barrier(uintptr_t entity, float& out);

struct DelayedStun {
    uint32_t serial = 0;
    uint32_t ability = 0;   // ability subclass token
    float applied = 0;      // last application, on the ability clock
    float duration = 0;     // countdown, independent of the resulting stun
};

// Active delayed stun modifiers on this exact pawn. Multiple can coexist.
// Returns -1 if the list or a timer can't be read in full.
int delayed_stuns(uintptr_t entity, DelayedStun* out, int cap);

struct TimedEffect : DelayedStun {
    uint32_t caster = 0;
    float radius = 0;
    V3 mark{};
};
// Only hostile-phase modifier classes are eligible. The caller checks teams.
int timed_effects(uintptr_t entity, TimedEffect* out, int cap);
float ground_dash_cut(uintptr_t entity, uint32_t pawn);

// Every state that's on, by the game's name, comma-separated, for people
// reading: "SCOPED, IN_FRIENDLY_BASE" ("#212" when the name isn't known).
// "?" when unknown, "-" when none.
void describe(const States& s, char* out, size_t n);

} // namespace gk::game::modifiers
