#include "features/combat/damage.h"
#include "game/modifiers.h"
#include "game/properties.h"
#include "game/stats.h"
#include <cmath>

namespace gk::combat {

bool outgoing(uintptr_t caster_pawn, float& pct) {
    pct = 0;
    return caster_pawn && game::properties::stat(caster_pawn, game::stats::tech_damage_scale, pct) &&
           std::isfinite(pct);
}

bool resist_and_barrier(uintptr_t target_pawn, float& resist_pct, float& barrier) {
    resist_pct = barrier = 0;
    if (!target_pawn) return false;
    if (!game::properties::stat(target_pawn, game::stats::tech_resist, resist_pct) || !std::isfinite(resist_pct))
        return false;
    return game::modifiers::barrier(target_pawn, barrier);
}

} // namespace gk::combat
