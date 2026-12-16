#pragma once
// game/damage.h - spirit damage as it reaches a hero's health, in the
// server's order (TakeDamage, ABILITY damage):
//   1. the caster's amplification: x max(0, 1 + ETechDamageScale / 100);
//   2. the target's resist: x (1 - ETechArmorDamageReduction / 100), a
//      negative resist (a reduction) adding to it;
//   3. the barrier: what the target's barrier tracker has left absorbs
//      damage before health does.
// Pure: features/combat/damage reads the parts from the game, and the
// scripts' game.spirit_hit takes them from the stats they see.
//
// Not in it, because the client can't read them as one number: the
// caster's resist piercing (it only lowers the resist, so leaving it out
// errs low), the target's damage taken increases (same), and the target's
// damage taken reductions (these err high).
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
