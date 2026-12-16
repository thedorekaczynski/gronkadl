#include "features/combat/damage.h"
#include "game/modifiers.h"
#include "game/properties.h"
#include "game/stats.h"
#include <algorithm>
#include <cmath>

namespace gk::combat {

SpiritHit spirit_hit(float raw, float outgoing_pct, float resist_pct, float barrier) {
    SpiritHit h;
    h.raw = std::max(0.f, raw);
    h.outgoing = outgoing_pct;
    h.resist = std::min(resist_pct, 100.f);
    h.barrier = std::max(0.f, barrier);
    h.dealt = h.raw * std::max(0.f, 1 + outgoing_pct / 100) * (1 - h.resist / 100);
    h.to_health = std::max(0.f, h.dealt - h.barrier);
    return h;
}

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
