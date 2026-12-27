#include "features/dodge/gate.h"
#include "game/states.h"
#include <cmath>

namespace gk::dodge::gate {

namespace st = game::states;

Why check(const Status& s) {
    const auto& m = s.states;
    if (!m.known()) return Why::Unknown;
    if (m.has(st::stunned)) return Why::Stunned;
    if (m.has(st::immobilized)) return Why::Immobilized;
    if (m.has(st::asleep)) return Why::Asleep;
    if (m.has(st::movement_abilities_restricted)) return Why::Restricted;
    if (m.has(st::dash_disabled) || m.has(st::dash_disabled_debuff)) return Why::Disabled;
    if (m.has(st::ground_dashing) || m.has(st::air_dashing)) return Why::Dashing;
    if (!m.has(st::infinite_stamina) && (!std::isfinite(s.stamina) || s.stamina < 1.f + (float)s.keep)) return Why::NoStamina;
    if (!s.on_ground && s.air_dashed && !m.has(st::unlimited_air_dashes)) return Why::AirUsed;
    return Why::Ready;
}

bool can_chain(const Status& s) {
    return check(s) == Why::Ready && (s.on_ground || s.states.has(st::unlimited_air_dashes)) &&
           (s.states.has(st::infinite_stamina) || s.stamina >= 2.f + float(s.keep));
}

const char* why_name(Why w) {
    switch (w) {
    case Why::Ready: return "ready";
    case Why::Unknown: return "your states can't be read";
    case Why::Stunned: return "stunned";
    case Why::Immobilized: return "immobilized";
    case Why::Asleep: return "asleep";
    case Why::Restricted: return "movement abilities restricted";
    case Why::Disabled: return "dashing is disabled";
    case Why::Dashing: return "already dashing";
    case Why::NoStamina: return "no stamina to spare";
    case Why::AirUsed: return "the air dash is spent until you land";
    }
    return "?";
}

} // namespace gk::dodge::gate
