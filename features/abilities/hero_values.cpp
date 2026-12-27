#include "features/abilities/hero_values.h"
#include "core/mem.h"
#include "features/combat/targets.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/kit.h"
#include "game/modifier_values.h"
#include "game/modifiers.h"
#include "game/net.h"
#include "game/orders.h"
#include "game/properties.h"
#include "game/rules.h"
#include "game/states.h"
#include "game/vdata.h"
#include <algorithm>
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

// Why a damage term's read gave no value, in plain words: not found,
// unreadable, filtered. Null when it was read.
struct TermWords {
    const char* not_found;
    const char* unreadable;
    const char* filtered;
};
constexpr TermWords kMultiplierWords{"your damage multiplier's code wasn't found",
                                     "your damage multiplier is unreadable",
                                     "your damage multiplier is filtered for prediction"};
constexpr TermWords kLeftWords{"the damage taken reduction's code wasn't found",
                               "their damage taken reduction is unreadable",
                               "their damage taken reduction is filtered for prediction"};
const char* words(game::modifier_values::Read r, const TermWords& w) {
    using game::modifier_values::Read;
    switch (r) {
    case Read::Ok: return nullptr;
    case Read::NotFound: return w.not_found;
    case Read::Filtered: return w.filtered;
    case Read::Unreadable: break;
    }
    return w.unreadable;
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

bool snipe(uintptr_t ability, const game::World& w, Snipe& out) {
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
    if (!mem::read(ability + f::hornet_snipe::scope_start, &out.scope_start, sizeof out.scope_start) ||
        !std::isfinite(out.scope_start) || out.scope_start < 0) return false;
    const auto pause = game::rules::pause();
    out.world_clock = w.clock;
    out.clock = pause.ability_time(w.clock, pause.total_ticks ? game::net::interval() : 0);
    if (std::isfinite(out.clock)) {
        out.charge = marks::charge(out.s, out.scope_start, out.clock);
    } else {
        out.clock = 0;
        out.no_clock = !pause.known ? "the match clock isn't read yet"
                       : pause.paused ? "the match is paused"
                                      : "the match clock is unreadable";
    }
    out.pawn = w.local.entity;
    out.ability = ability;
    out.can_damage = w.local.states.known() && !w.local.states.has(game::states::no_outgoing_damage);
    // Your side of its hit. A next-cast bonus is a watcher whose spirit
    // power answers only a context naming the ability it is bound to (its
    // getter compares the context's ability with m_hBuffedAbility), and both
    // the live Damage and the server's hit name Assassinate. Bound to
    // another ability, it reaches neither. Bound to Assassinate, the live
    // Damage holds it while the shot may not get it.
    int bound = 0;
    const int bonuses = game::modifiers::cast_bonuses(out.pawn, game::ents::handle_of(ability), bound);
    if (bonuses < 0) out.unconfirmed = "your modifiers are unreadable";
    else if (bound) out.unconfirmed = "a next-cast bonus is on Assassinate";
    return true;
}

Estimate assess(const Snipe& v, const game::Hero& h, const Target& t, float outgoing, float resist, float barrier,
                float margin, const float* measured) {
    Estimate k;
    const auto unknown = [&](const char* why) {
        k.why = why;
        return k;
    };
    if (!v.can_damage) return unknown("your damage is stopped or unreadable");
    if (v.no_clock) return unknown(v.no_clock);
    if (v.unconfirmed) return unknown(v.unconfirmed);
    if (!h.states.known()) return unknown("their states are unreadable");
    if (!t.read) return unknown("their modifiers are unreadable");
    if (h.health <= 0 || h.max_health <= 0 || t.immune) {
        k.fate = game::Fate::CantDie;
        return unknown("they can't be killed now");
    }
    // Immune, unkillable, a save ready or not known: the one check every kill
    // call shares.
    const game::Survival sv = game::survival(h, game::HitKind::Spirit, t.saves);
    if (!sv.dies()) {
        k.fate = sv.fate;
        return unknown(sv.why);
    }
    if (t.multiplier_why) return unknown(t.multiplier_why);
    if (t.left_why) return unknown(t.left_why);
    k.terms = {t.multiplier, t.left};
    k.resist = resist;
    k.barrier = barrier;
    // A measured hit includes the reduction after the barrier. Applying
    // that reduction again would count it twice. Your multiplier and
    // amplification aren't in it: the report's pre_damage holds them
    // already (game/hits). Temporary resist changes also invalidate the
    // assumption that a recent hit still applies.
    if (measured && !t.resist_changed && t.left == 1) {
        k.resist = *measured;
        k.measured = true;
    }
    marks::Snipe s = v.s;
    k.damage = s.damage = marks::snipe_damage(s.damage, v.low_bonus, v.low_pct, h.health, h.max_health, margin);
    k.need = marks::kill_charge(s, outgoing, k.resist, barrier, h.health, margin, k.terms);
    k.known = true;
    k.fate = game::Fate::Dies;
    k.lethal = std::isfinite(k.need) && v.charge >= k.need;
    return k;
}

Estimate estimate(const Snipe& v, const game::Hero& h, uintptr_t pawn, uint32_t attacker,
                  float outgoing, float resist, float barrier, float margin, double now) {
    namespace mv = game::modifier_values;
    Target t;
    // Your side first: unconfirmed, nothing of theirs is read.
    if (v.can_damage && !v.no_clock && !v.unconfirmed && pawn) {
        game::modifiers::Spirit spirit;
        t.read = game::modifiers::spirit(pawn, spirit);
        t.immune = spirit.immune;
        t.resist_changed = spirit.resist_changed;
        t.saves = game::saves(h, pawn, v.world_clock);
        // Both sums as the server asks them for this shot: from you, with
        // Assassinate, on them. The damage each context carries is the
        // server's at that step: the body shot at the charge it fires with
        // now (the minimum at least), the low-health bonus by the game's own
        // rule; then that times the multiplier and your amplification.
        static const uint32_t id = pr::ability_id(kSnipe);
        const mv::Hit hit{v.pawn, v.ability, id, pawn};
        const float dealt = marks::snipe_damage(v.s.damage, v.low_bonus, v.low_pct, h.health, h.max_health) *
                            std::max(v.charge, v.s.min_charge);
        t.multiplier_why = words(mv::damage_multiplier(hit, dealt, t.multiplier), kMultiplierWords);
        if (!t.multiplier_why)
            t.left_why = words(mv::damage_left(hit, dealt * t.multiplier * std::max(0.f, 1 + outgoing / 100), t.left),
                               kLeftWords);
    }
    float taken = 0;
    const bool measured = t.read && combat::measured_resist(h, attacker, now, taken);
    return assess(v, h, t, outgoing, resist, barrier, margin, measured ? &taken : nullptr);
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
