#pragma once
// features/combat/damage - spirit damage as it reaches a hero's health: the
// formula (game/damage.h) and the parts the game gives for it. Both stats
// come from the game's own stat calculator; the barrier from the target's
// modifier list. Whether the client's stat calculator gives an enemy's
// resist from their items is unproven, so a figure for an enemy is the
// client's, not the server's.
#include "game/damage.h"
#include <cstdint>

namespace gk::combat {

using game::kills;
using game::spirit_hit;
using game::SpiritHit;

// The parts the game gives, each false when it can't be read. Game thread.
bool outgoing(uintptr_t caster_pawn, float& pct);
bool resist_and_barrier(uintptr_t target_pawn, float& resist_pct, float& barrier);

} // namespace gk::combat
