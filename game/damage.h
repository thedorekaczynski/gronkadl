#pragma once
// game/damage.h - spirit damage as it reaches a hero's health, in the
// server's order (the target's OnTakeDamage, ABILITY damage):
//   0. the caster's MODIFIER_VALUE_ALL_DAMAGE_MULTIPLIER for the ability
//      that hit: x that sum (1 with nothing providing it), unless the hit
//      had its outgoing scale applied already (m_bOutgoingDamageScaleApplied);
//   1. the caster's amplification: x max(0, 1 + ETechDamageScale / 100);
//   2. the target's damage taken increases, then its resist:
//      x (1 - ETechArmorDamageReduction / 100), a negative resist (a
//      reduction) adding to it. The hit as the resist step starts is its
//      m_flPreResistDamage, the damage report's pre_damage (game/hits);
//   3. the barrier: what the target's barrier tracker has left absorbs
//      damage before health does;
//   4. what is past the barrier: x (2 - the target's
//      MODIFIER_VALUE_ALL_DAMAGE_TAKEN_REDUCTION sum), 1 with none.
// Then the target's states: an immunity takes the hit, and a state that
// keeps it alive leaves it 1 health.
// Pure: features/combat/damage reads the parts from the game, and the
// scripts' game.spirit_hit takes them from the stats they see.
//
// spirit_hit is steps 1 to 3. A damage penalty on the caster (step 0) or a
// reduction on the target (step 4) makes its figure higher than the
// server's. Assassinate's estimate applies both, from the game's own sums
// (game/modifier_values, abilities::marks::Terms). Left out everywhere:
// the caster's resist piercing (it only lowers the resist, so leaving it
// out errs low) and the target's damage taken increases (same).
#include <algorithm>

namespace gk::game {

struct SpiritHit {
    float raw = 0;            // the ability's damage now
    float outgoing = 0;       // the caster's ETechDamageScale, percent
    float resist = 0;         // their spirit resist, percent
    float barrier = 0;        // their barrier left
    float dealt = 0;          // raw x (1 + outgoing / 100) x (1 - resist / 100)
    float to_health = 0;      // what is left of it after the barrier
};

inline SpiritHit spirit_hit(float raw, float outgoing_pct, float resist_pct, float barrier) {
    SpiritHit h;
    h.raw = std::max(0.f, raw);
    h.outgoing = outgoing_pct;
    h.resist = std::min(resist_pct, 100.f);
    h.barrier = std::max(0.f, barrier);
    h.dealt = h.raw * std::max(0.f, 1 + outgoing_pct / 100) * (1 - h.resist / 100);
    h.to_health = std::max(0.f, h.dealt - h.barrier);
    return h;
}

// Whether it takes `health` and `margin` more.
inline bool kills(const SpiritHit& h, int health, float margin) { return h.to_health >= health + margin; }

} // namespace gk::game
