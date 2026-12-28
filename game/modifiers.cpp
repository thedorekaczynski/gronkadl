#include "game/modifiers.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/states.h"
#include "game/threats.h"
#include <algorithm>
#include "core/mem.h"
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gk::game::modifiers {
namespace f = fields;

int words() {
    if (!states::count.usable() || !f::modifier_prop::enabled.usable() || !f::modifier_prop::predicted.usable())
        return 0;
    const int count = states::count.get();
    if (count <= 0 || count > kMaxWords * 32) return 0;
    const int n = (count + 31) / 32;
    // The enabled mask ends before the predicted one starts.
    const int room = (f::modifier_prop::predicted - f::modifier_prop::enabled) / 4;
    return room >= n ? n : 0;
}

bool read(uintptr_t entity, States& out) {
    out = {};
    const int n = words();
    if (!entity || !n) return false;
    const uintptr_t prop = mem::rv<uintptr_t>(entity + f::entity::modifier_prop);
    if (prop < 0x10000) return false;
    if (ents::from_handle(mem::rv<uint32_t>(prop + f::modifier_prop::owner)) != entity) return false;
    uint32_t enabled[kMaxWords]{}, predicted[kMaxWords]{};
    if (!mem::read(prop + f::modifier_prop::enabled, enabled, n * 4u) ||
        !mem::read(prop + f::modifier_prop::predicted, predicted, n * 4u))
        return false;
    for (int i = 0; i < n; ++i) out.bits[i] = enabled[i] | predicted[i];
    out.words = (uint8_t)n;
    return true;
}

bool predicted(uintptr_t entity, States& out) {
    out = {};
    const int n = words();
    if (!entity || !n) return false;
    const uintptr_t prop = mem::rv<uintptr_t>(entity + f::entity::modifier_prop);
    if (prop < 0x10000) return false;
    if (ents::from_handle(mem::rv<uint32_t>(prop + f::modifier_prop::owner)) != entity) return false;
    if (!mem::read(prop + f::modifier_prop::predicted, out.bits, n * 4u)) return false;
    out.words = (uint8_t)n;
    return true;
}

static bool list(uintptr_t entity, int& count, uintptr_t& data) {
    if (!entity || !f::entity::modifier_prop.usable() || !f::modifier_prop::owner.usable() ||
        !f::modifier_prop::modifiers.usable()) return false;
    const uintptr_t prop = mem::rv<uintptr_t>(entity + f::entity::modifier_prop);
    if (prop < 0x10000) return false;
    if (ents::from_handle(mem::rv<uint32_t>(prop + f::modifier_prop::owner)) != entity) return false;
    // CUtlVector: the count, then the pointer to the elements.
    const uintptr_t vec = prop + f::modifier_prop::modifiers;
    if (!mem::read(vec, &count, sizeof count) || !mem::read(vec + 8, &data, sizeof data)) return false;
    return count >= 0 && count <= 512 && (!count || data >= 0x10000);
}

int delayed_stuns(uintptr_t entity, DelayedStun* out, int cap) {
    namespace m = f::modifier;
    int count = 0, n = 0;
    uintptr_t data = 0;
    if (!out || cap <= 0 || !m::serial.usable() || !m::applied.usable() || !m::duration.usable() ||
        !m::subclass.usable() || !m::disabled.usable() || !list(entity, count, data)) return -1;
    for (int i = 0; i < count; ++i) {
        uintptr_t p = 0;
        if (!mem::read(data + i * sizeof p, &p, sizeof p)) return -1;
        if (p < 0x10000) continue;
        const char* name = mem::rtti_name(p);
        if (!name || std::strcmp(name, "CCitadel_Modifier_Delayed_Stun") != 0) continue;
        uint8_t disabled = 0;
        if (!mem::read(p + m::disabled, &disabled, sizeof disabled)) return -1;
        if (disabled) continue;
        DelayedStun s;
        if (n == cap || !mem::read(p + m::serial, &s.serial, sizeof s.serial) ||
            !mem::read(p + m::subclass, &s.ability, sizeof s.ability) ||
            !mem::read(p + m::applied, &s.applied, sizeof s.applied) ||
            !mem::read(p + m::duration, &s.duration, sizeof s.duration)) return -1;
        out[n++] = s;
    }
    return n;
}

// Copy the pointer list once. Filter by source before looking up any class.
template<class Visit>
static bool active(uintptr_t entity, Visit visit) {
    namespace m = f::modifier;
    int count = 0;
    uintptr_t data = 0, mods[512];
    if (!m::subclass.usable() || !m::disabled.usable() || !m::caster.usable() ||
        !list(entity, count, data) || (count && !mem::read(data, mods, count * sizeof(uintptr_t)))) return false;
    for (int i = 0; i < count; ++i) {
        const auto p = mods[i];
        if (!p) continue;
        uint32_t token = 0;
        if (p < 0x10000 || !mem::read(p + m::subclass, &token, sizeof token)) return false;
        if (!token) continue;
        uint8_t disabled = 0;
        if (!mem::read(p + m::disabled, &disabled, sizeof disabled)) return false;
        if (!disabled && !visit(p, token)) return false;
    }
    return true;
}

void Spirit::apply(const items::SpiritRule& rule) {
    using E = items::SpiritEffect;
    switch (rule.effect) {
        case E::Immune: immune = true; break;
        case E::Resist: resist_changed = true; break;
    }
}

bool spirit(uintptr_t entity, Spirit& out) {
    namespace m = f::modifier;
    Spirit s;
    const auto rules = items::spirit_rules();
    // Not the owner's own passive: it runs out, or someone else applied it.
    // An unreadable one counts: it might be.
    auto passing = [&](uintptr_t p) {
        float duration = 0;
        uint32_t caster = 0;
        if (!m::duration.usable() || !mem::read(p + m::duration, &duration, sizeof duration) ||
            !mem::read(p + m::caster, &caster, sizeof caster)) return true;
        return duration > 0 || ents::from_handle(caster) != entity;
    };
    if (!active(entity, [&](uintptr_t p, uint32_t token) {
        for (const auto& rule : rules)
            if (rule.item == token && (rule.modifier ? mem::rtti_is(p, rule.modifier) : passing(p))) s.apply(rule);
        return true;
    })) return false;
    out = s;
    return true;
}

int cast_bonuses(uintptr_t entity, uint32_t ability, int& bound) {
    namespace m = f::modifier;
    bound = 0;
    int count = 0, n = 0;
    uintptr_t data = 0, mods[512];
    if (!m::cast_bonus_ability.usable() || !list(entity, count, data) ||
        (count && !mem::read(data, mods, count * sizeof(uintptr_t))))
        return -1;
    // Every modifier, whatever its subclass or flags: none is passed over
    // unread.
    for (int i = 0; i < count; ++i) {
        const uintptr_t p = mods[i];
        if (!p) continue;
        if (p < 0x10000) return -1;
        if (!mem::rtti_is(p, "CModifier_Upgrade_ArcaneSurge_AbilityWatcher")) continue;
        uint32_t buffed = 0;
        if (!mem::read(p + m::cast_bonus_ability, &buffed, sizeof buffed)) return -1;
        ++n;
        if (buffed == ability) ++bound;
    }
    return n;
}

float ground_dash_cut(uintptr_t entity, uint32_t pawn) {
    float cut = 0;
    int sources = 0;
    const bool ok = active(entity, [&](uintptr_t p, uint32_t token) {
        if (!threats::dash_cut(token, false) && !threats::dash_cut(token, true)) return true;
        uint32_t caster = 0;
        if (!mem::read(p + f::modifier::caster, &caster, sizeof caster) || !caster || caster == UINT32_MAX)
            return false;
        const float bound = threats::dash_cut(token, caster == pawn);
        if (bound > 0 && (caster != pawn || mem::rtti_is(p, "CCitadel_Modifier_MetalSkin"))) {
            cut = bound;
            ++sources;
        }
        return true;
    });
    // Don't assume a stacking rule when several reductions overlap.
    return ok && sources <= 1 ? cut : threats::most_dash_cut();
}

constexpr TimerClass kTimerClasses[] = {
    {"citadel_ability_static_charge", "CCitadel_Modifier_StaticCharge", false},
    {"citadel_ability_sticky_bomb", "CCitadel_Modifier_StickyBombAttached", false},
    {"ability_warden_lock_down", "CCitadel_Modifier_LockDown_Debuff", false},
    {"ability_viper_venom", "CCitadel_Modifier_Viper_Venom", false},
    // Lightning Scroll's timer (modifier_ultimate_burst_delayed_effect),
    // made by the item's proc on whoever its owner's ultimate hits.
    {"upgrade_ultimate_burst", "CCitadel_Modifier_UltimateBurst_DelayedEffect", true},
    // Still Life's buildup (modifier_citadel_artist_buildup), given to the
    // hero the channel picked for the caster's channel time; the data makes
    // it nowhere else (tools/threats.py, CHANNEL_TIMERS).
    {"ability_artist_tether", "CCitadel_Modifier_Artist_BuildUp", true},
};

const TimerClass* timer_classes(int& n) {
    n = int(std::size(kTimerClasses));
    return kTimerClasses;
}

int timed_effects(uintptr_t entity, TimedEffect* out, int cap) {
    namespace m = f::modifier;
    using P = threats::Prediction;
    if (!out || cap <= 0 || !m::serial.usable() || !m::applied.usable() || !m::duration.usable()) return -1;
    static const auto types = [] {
        std::array<const threats::Threat*, std::size(kTimerClasses)> t{};
        for (size_t i = 0; i < t.size(); ++i) t[i] = threats::by_id(kTimerClasses[i].id);
        return t;
    }();
    int n = 0;
    const bool ok = active(entity, [&](uintptr_t p, uint32_t token) {
        const threats::Threat* t = nullptr;
        for (size_t i = 0; i < types.size(); ++i)
            if (types[i] && (kTimerClasses[i].own || types[i]->token == token) && mem::rtti_is(p, kTimerClasses[i].cls))
                t = types[i];
        if (!t || !t->timed()) return true;
        TimedEffect s;
        s.ability = t->token;
        if (n == cap || !mem::read(p + m::serial, &s.serial, sizeof s.serial) ||
            !mem::read(p + m::caster, &s.caster, sizeof s.caster) ||
            !mem::read(p + m::applied, &s.applied, sizeof s.applied) ||
            !mem::read(p + m::duration, &s.duration, sizeof s.duration)) return false;
        if (t->prediction == P::Charge && (!m::charge_radius.usable() ||
            !mem::read(p + m::charge_radius, &s.radius, sizeof s.radius))) return true;
        if (t->prediction == P::Escape && (!m::escape_target.usable() ||
            !mem::read(p + m::escape_target, &s.mark, sizeof s.mark))) return true;
        out[n++] = s;
        return true;
    });
    return ok ? n : -1;
}

int checkout(uintptr_t entity, uint32_t token, Checkout& out) {
    namespace m = f::modifier;
    out = {};
    if (!token || !m::serial.usable() || !m::applied.usable() || !m::duration.usable() || !m::ability.usable())
        return -1;
    struct Seen {
        uintptr_t p;
        uint32_t ability;
        float applied;
        bool victim;
    } seen[16];
    int n = 0;
    bool full = true;
    const bool ok = active(entity, [&](uintptr_t p, uint32_t t) {
        if (t != token) return true;
        // Exact classes: the victim's own class may derive from the plain one.
        const char* name = mem::rtti_name(p);
        if (!name) return false;
        const bool victim = !std::strcmp(name, "CCitadel_Modifier_Doorman_Hotel_Victim");
        if (!victim && std::strcmp(name, "CCitadel_Modifier_Base") != 0) return true;
        Seen s{p, 0, 0, victim};
        if (!mem::read(p + m::ability, &s.ability, sizeof s.ability) ||
            !mem::read(p + m::applied, &s.applied, sizeof s.applied) || !std::isfinite(s.applied)) return false;
        if (n == 16) full = false;
        else seen[n++] = s;
        return true;
    });
    if (!ok || !full) return -1;
    int found = 0;
    for (int i = 0; i < n; ++i) {
        if (!seen[i].victim) continue;
        for (int k = 0; k < n; ++k) {
            const Seen& s = seen[k];
            // Applied in the same server tick, by the same ability.
            if (s.victim || s.ability != seen[i].ability || std::fabs(s.applied - seen[i].applied) > 1e-3f) continue;
            Checkout c{0, s.ability, s.applied, 0};
            if (found++ || !mem::read(s.p + m::serial, &c.serial, sizeof c.serial) ||
                !mem::read(s.p + m::duration, &c.duration, sizeof c.duration) || !std::isfinite(c.duration)) {
                out = {};
                return -1;
            }
            out = c;
        }
    }
    return found;
}

int has(uintptr_t entity, const char* cls) {
    int count = 0;
    uintptr_t data = 0, mods[512];
    if (!cls || !f::modifier::disabled.usable() || !list(entity, count, data) ||
        (count && !mem::read(data, mods, count * sizeof(uintptr_t))))
        return -1;
    for (int i = 0; i < count; ++i) {
        const uintptr_t p = mods[i];
        if (!p) continue;
        if (p < 0x10000) return -1;
        const char* name = mem::rtti_name(p);
        if (!name || std::strcmp(name, cls) != 0) continue;
        uint8_t disabled = 0;
        if (!mem::read(p + f::modifier::disabled, &disabled, sizeof disabled)) return -1;
        if (!disabled) return 1;
    }
    return 0;
}

bool barrier(uintptr_t entity, float& out) {
    out = 0;
    int count = 0;
    uintptr_t data = 0;
    if (!f::barrier::current.usable() || !list(entity, count, data)) return false;
    for (int i = 0; i < count; ++i) {
        const uintptr_t m = mem::rv<uintptr_t>(data + (uintptr_t)i * 8);
        if (m < 0x10000) continue;
        const char* name = mem::rtti_name(m);
        if (!name || std::strcmp(name, "CCitadel_Modifier_BarrierTracker") != 0) continue;
        float hp = 0;
        if (!mem::read(m + f::barrier::current, &hp, sizeof hp) || !std::isfinite(hp) || hp < 0) return false;
        out = hp;
        return true;
    }
    return true;
}

void describe(const States& s, char* out, size_t n) {
    if (!n) return;
    snprintf(out, n, "%s", s.known() ? "-" : "?");
    if (!s.known()) return;
    size_t used = 0;
    for (int bit = 0; bit < s.words * 32; ++bit) {
        if (!s.has(bit)) continue;
        const char* name = enums::name(states::kPrefix, bit);
        const int w = name ? snprintf(out + used, n - used, "%s%s", used ? ", " : "", name)
                           : snprintf(out + used, n - used, "%s#%d", used ? ", " : "", bit);
        if (w < 0 || (size_t)w >= n - used) break;
        used += (size_t)w;
    }
}

} // namespace gk::game::modifiers
