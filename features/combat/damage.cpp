#include "features/combat/damage.h"
#include "game/hits.h"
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

bool measured_resist(const game::Hero& target, uint32_t local_pawn, double now, float& resist_pct) {
    if (!target.handle || !local_pawn) return false;
    game::hits::Taken t;
    if (!game::hits::taken(game::hits::index_of(target.handle), game::hits::index_of(local_pawn), now,
                           kMeasuredWithin, t) ||
        t.agree != t.hits || !game::hits::still_applies(t, target))
        return false;
    resist_pct = (1 - t.multiplier) * 100;
    return std::isfinite(resist_pct);
}

} // namespace gk::combat
