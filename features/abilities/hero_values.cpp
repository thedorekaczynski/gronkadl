#include "features/abilities/hero_values.h"
#include "core/mem.h"
#include "game/fields.h"
#include "game/kit.h"
#include "game/orders.h"
#include "game/properties.h"
#include "game/vdata.h"
#include <cmath>
#include <cstring>

namespace gk::abilities::values {
namespace f = game::fields;
namespace pr = game::properties;

namespace {
// A value the game answers, finite and in `lo..hi`.
bool value(uintptr_t ability, const char* name, float& out, float lo = -1e6f, float hi = 1e6f) {
    const pr::Value v = pr::get(ability, name);
    if (!v || !std::isfinite(v.v) || v.v < lo || v.v > hi) return false;
    out = v.v;
    return true;
}
} // namespace

int slot_of(const game::abilities::Slot (&slots)[4], const char* id) {
    for (int i = 0; i < 4; ++i)
        if (slots[i].kit && slots[i].entity && !std::strcmp(slots[i].kit->id, id)) return i;
    return -1;
}

bool ready(const game::abilities::Slot& s, float clock, char* why, size_t n) {
    const auto no = [&](const char* text) {
        if (why && n) snprintf(why, n, "%s", text);
        return false;
    };
    if (!s.known) return no("unreadable");
    if (s.locked) return no("not trained");
    if (s.entity) {
        const int o = game::orders::check(s.entity);
        if (o == game::orders::kSuccess) return true;
        if (o != game::orders::kUnknown) {
            if (why && n) game::orders::words(o, why, n);
            return false;
        }
    }
    if (s.remaining(clock) > 0) return no("in cooldown");
    if (s.charges != 0) return true;
    // m_iRemainingCharges is 0 for an ability without charges too (Dust
    // Devil, Stone Form read 0 off cooldown in a match): none left counts
    // only when it has charges now (AbilityCharges, upgrades in).
    const pr::Value max = s.entity ? pr::get(s.entity, "AbilityCharges") : pr::Value{};
    return max && !(max.v > 0) ? true : no("no charges");
}

bool snipe(uintptr_t ability, float clock, Snipe& out) {
    out = {};
    if (!ability || !f::hornet_snipe::scope_start.usable()) return false;
    float min_pct = 0;
    if (!value(ability, "Damage", out.s.damage, 0) || !value(ability, "MinChargeDamagePercent", min_pct, 0, 100) ||
        !value(ability, "TimeToFullCharge", out.s.full_time, 0, 60) || !value(ability, "Range", out.range, 0) ||
        !value(ability, "ShotRadius", out.shot_radius, 0, 100))
        return false;
    out.s.min_charge = min_pct / 100;
    // These three may be absent at some tiers: 0 then.
    if (!value(ability, "HeadshotBonus", out.s.headshot, 0, 1000)) out.s.headshot = 0;
    if (!value(ability, "LowHealthEnemyDamageBonus", out.low_bonus, 0)) out.low_bonus = 0;
    if (!value(ability, "LowHealthEnemyThresholdPct", out.low_pct, 0, 100)) out.low_pct = 0;
    // The wait before the charge rises, from the ability's VData.
    const uintptr_t vd = game::vdata::of(ability);
    if (!f::hornet_snipe::min_scope.usable() || !vd) return false;
    out.s.min_scope = mem::rv<float>(vd + f::hornet_snipe::min_scope);
    if (!std::isfinite(out.s.min_scope) || out.s.min_scope < 0 || out.s.min_scope > 10) return false;
    out.scope_start = mem::rv<float>(ability + f::hornet_snipe::scope_start);
    if (!std::isfinite(out.scope_start)) return false;
    out.charge = marks::charge(out.s, out.scope_start, clock);
    return true;
}


bool owl(uintptr_t ability, float& damage, float& threshold_pct) {
    if (!ability || !value(ability, "Damage", damage, 0)) return false;
    if (!value(ability, "LowHealthEnemyThresholdPct", threshold_pct, 0, 100)) threshold_pct = 0;
    return true;
}

bool blow(uintptr_t ability, Blow& out) {
    out = {};
    float range = 0, slash = 0;
    if (!ability || !value(ability, "EnemyHealthPercent", out.pct, 0, 100) ||
        !value(ability, "AbilityCastRange", range, 0, 20000))
        return false;
    if (!value(ability, "SlashRange", slash, 0, 2000)) slash = 0;
    out.reach = range + slash;
    out.active = f::killing_blow::active.usable() && mem::rv<uint8_t>(ability + f::killing_blow::active) == 1;
    return true;
}

bool stone(uintptr_t ability, Stone& out) {
    out = {};
    if (!ability || !value(ability, "MoveSpeedMax", out.flight.speed, 1, 5000) ||
        !value(ability, "LiftHeight", out.flight.lift_height, 0, 5000) ||
        !value(ability, "LiftTime", out.flight.lift_time, 0, 10) || !value(ability, "Radius", out.radius, 0, 5000))
        return false;
    // The rise's pace is in the VData, not a property.
    const uintptr_t vd = game::vdata::of(ability);
    float rising = 0;
    if (!vd || !f::stone_form::rising_time.usable() ||
        !mem::read(vd + f::stone_form::rising_time, &rising, sizeof rising) || !std::isfinite(rising) || rising < 0 ||
        rising > 10)
        return false;
    out.flight.rising_time = rising;
    return true;
}

} // namespace gk::abilities::values
