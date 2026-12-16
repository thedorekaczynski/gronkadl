#pragma once
// features/combat/damage - spirit damage as it reaches a hero's health, in
// the server's order (TakeDamage, ABILITY damage):
//   1. the caster's amplification: x max(0, 1 + ETechDamageScale / 100);
//   2. the target's resist: x (1 - ETechArmorDamageReduction / 100), a
//      negative resist (a reduction) adding to it;
//   3. the barrier: what the target's barrier tracker has left absorbs
//      damage before health does.
// Both stats come from the game's own stat calculator; the barrier from
// the target's modifier list.
//
// Not in it, because the client can't read them as one number: the
// caster's resist piercing (it only lowers the resist, so leaving it out
// errs low), the target's damage taken increases (same), and the target's
// damage taken reductions (these err high). Whether the client's stat
// calculator gives an enemy's resist from their items is unproven, so a
// figure for an enemy is the client's, not the server's.
#include <cstdint>

namespace gk::combat {

struct SpiritHit {
    float raw = 0;            // the ability's damage now
    float outgoing = 0;       // the caster's ETechDamageScale, percent
    float resist = 0;         // their spirit resist, percent
    float barrier = 0;        // their barrier left
    float dealt = 0;          // raw x (1 + outgoing / 100) x (1 - resist / 100)
    float to_health = 0;      // what is left of it after the barrier
};

// Pure.
SpiritHit spirit_hit(float raw, float outgoing_pct, float resist_pct, float barrier);
// Whether it takes `health` and `margin` more.
inline bool kills(const SpiritHit& h, int health, float margin) { return h.to_health >= health + margin; }

// The parts the game gives, each false when it can't be read. Game thread.
bool outgoing(uintptr_t caster_pawn, float& pct);
bool resist_and_barrier(uintptr_t target_pawn, float& resist_pct, float& barrier);

} // namespace gk::combat
