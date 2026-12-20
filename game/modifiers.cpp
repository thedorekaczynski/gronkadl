#include "game/modifiers.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/states.h"
#include "game/threats.h"
#include <algorithm>
#include "core/mem.h"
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

int timed_effects(uintptr_t entity, TimedEffect* out, int cap) {
    namespace m = f::modifier;
    using P = threats::Prediction;
    if (!out || cap <= 0 || !m::serial.usable() || !m::applied.usable() || !m::duration.usable()) return -1;
    static const struct { const threats::Threat* t; const char* name; } types[] = {
        {threats::by_id("citadel_ability_static_charge"), "CCitadel_Modifier_StaticCharge"},
        {threats::by_id("citadel_ability_sticky_bomb"), "CCitadel_Modifier_StickyBombAttached"},
        {threats::by_id("ability_warden_lock_down"), "CCitadel_Modifier_LockDown_Debuff"},
        {threats::by_id("ability_viper_venom"), "CCitadel_Modifier_Viper_Venom"},
    };
    int n = 0;
    const bool ok = active(entity, [&](uintptr_t p, uint32_t token) {
        const threats::Threat* t = nullptr;
        for (const auto& type : types)
            if (type.t && type.t->token == token && mem::rtti_is(p, type.name)) t = type.t;
        if (!t || !t->timed()) return true;
        TimedEffect s;
        s.ability = token;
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
