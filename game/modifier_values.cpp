#include "game/modifier_values.h"
#include "core/log.h"
#include "game/engine.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/layout.h"
#include "game/properties.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <utility>

namespace gk::game::modifier_values {
namespace {
namespace L = layout;

std::atomic<uintptr_t> g_multiplier{0}, g_sum{0};
// Written before g_multiplier and g_sum are published.
int g_params = 0, g_ability = 0, g_target = 0, g_damage = 0;
int g_multiplier_value = 0, g_reduction = 0, g_table = 0, g_owner = 0;
uintptr_t g_holder = 0;
float g_divisor = 0;
std::atomic<bool> g_searched{false};
char g_status[320] = "not looked for yet";

// Anything past this is not a damage multiplier.
constexpr float kMaxMultiplier = 100;

template <size_t N> void say(char (&to)[N], const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    vsnprintf(to, N, fmt, a);
    va_end(a);
}

uint8_t u8(uintptr_t at) { return mem::rv<uint8_t>(at); }
int8_t i8(uintptr_t at) { return mem::rv<int8_t>(at); }
int32_t i32(uintptr_t at) { return mem::rv<int32_t>(at); }
float f32(uintptr_t at) { return mem::rv<float>(at); }
// What a rip-relative disp32 at match + `disp` names, the instruction ending
// at match + `end`.
uintptr_t named(uintptr_t match, int disp, int end) { return match + end + (intptr_t)i32(match + disp); }
// Where a rel8 jump at match + `disp` lands, the instruction ending at match + `end`.
uintptr_t lands(uintptr_t match, int disp, int end) { return match + end + (int8_t)u8(match + disp); }

// The size of the function starting at `fn`, 0 when none starts there.
size_t size_of(mem::Module m, uintptr_t fn) {
    return fn >= m.base && fn < m.base + m.size ? mem::function_size(m, fn) : 0;
}

// The one match of `shape` in [at, at + n), 0 when none or more.
uintptr_t once(uintptr_t at, size_t n, const char* shape) {
    const uintptr_t hit = mem::find_in(at, n, shape);
    return hit && !mem::find_in(hit + 1, at + n - hit - 1, shape) ? hit : 0;
}

// Whether the function at `fn` (`n` bytes) sets `slot` to 1.0 when it first
// runs: mov dword [rip+slot],3F800000h.
bool starts_at_one(uintptr_t fn, size_t n, uintptr_t slot) {
    for (uintptr_t at = fn; at < fn + n;) {
        const uintptr_t hit = mem::find_in(at, fn + n - at, L::kLazyOne);
        if (!hit) return false;
        if (mem::rip(hit, 2, 10) == slot) return true;
        at = hit + 1;
    }
    return false;
}

// A function of the image that checks the modifier values' cache key.
bool is_sum(mem::Module m, uintptr_t fn) {
    const size_t n = size_of(m, fn);
    return n && mem::find_in(fn, n, L::kSumCacheKey);
}

// The predicted owner's filter in the sum at `fn`: once in its body, after a
// cmp of m_bPredictedOwner at `owner`, both its skips going to the same
// place. The holder's address and the table's displacement.
bool filter_in(mem::Module m, uintptr_t fn, int owner, uintptr_t& holder, int& table) {
    const size_t n = mem::function_size(m, fn);
    const uintptr_t hit = n ? once(fn, n, L::kPredictedFilter) : 0;
    if (!hit || hit - fn < 6) return false;
    // cmp r/m8,r8 with a disp32 that ends where the match starts.
    if (u8(hit - 6) != 0x38 || (u8(hit - 5) & 0xC0) != 0x80 || i32(hit + L::kFilterOwnerDisp) != owner) return false;
    if (lands(hit, L::kFilterSkip, L::kFilterSkipEnd) != lands(hit, L::kFilterBitSkip, L::kFilterBitSkipEnd))
        return false;
    holder = named(hit, L::kFilterGlobal, L::kFilterGlobalEnd);
    table = i32(hit + L::kFilterTable);
    return holder >= m.base && holder < m.base + m.size && table > 0 && table < 0x10000;
}

// The filler at `fn`: each of its reads and stores once and in the game's
// order, the reads where the schema puts them. Its slots for the ability,
// the unit hit and the damage.
bool filler_slots(mem::Module m, uintptr_t fn, const Offsets& o, int& ability, int& target, int& damage) {
    const size_t n = size_of(m, fn);
    if (!n) return false;
    const uintptr_t start = once(fn, n, L::kFillStart), attacker = once(fn, n, L::kFillAttacker);
    const uintptr_t ability_read = once(fn, n, L::kFillAbilityRead), ability_store = once(fn, n, L::kFillAbility);
    const uintptr_t unit_read = once(fn, n, L::kFillUnitRead), unit_store = once(fn, n, L::kFillUnit);
    const uintptr_t dmg = once(fn, n, L::kFillDamage);
    if (!start || !attacker || !ability_read || !ability_store || !unit_read || !unit_store || !dmg) return false;
    if (!(start < attacker && attacker < ability_read && ability_read < ability_store &&
          ability_store < unit_read && unit_read < unit_store && unit_store < dmg))
        return false;
    if (u8(start + L::kFillStartAttacker) != o.attacker || u8(ability_read + L::kFillAbilityReadDisp) != o.ability ||
        u8(unit_read + L::kFillUnitReadDisp) != o.identity || u8(dmg + L::kFillDamageRead) != o.damage)
        return false;
    ability = u8(ability_store + L::kFillAbilitySlot);
    target = u8(unit_store + L::kFillUnitSlot);
    damage = u8(dmg + L::kFillDamageSlot);
    return true;
}

// The filter's answer for the found table.
Read filtered(uintptr_t mods, int value) { return filter_of(mods, value, g_owner, g_holder, g_table); }

// Of `shapes` matches of a shape, the one that names modifier value `value`
// (the imm32 at match + `number`); `naming_it`: how many name it.
constexpr int kMaxShapes = 16;
uintptr_t naming(const uintptr_t (&hits)[kMaxShapes], int shapes, int number, int value, int& naming_it) {
    naming_it = 0;
    uintptr_t pick = 0;
    for (int i = 0; i < shapes && i < kMaxShapes; ++i)
        if (i32(hits[i] + number) == value) {
            pick = hits[i];
            ++naming_it;
        }
    return shapes <= kMaxShapes && naming_it == 1 ? pick : 0;
}

// The stat context for `hit` as the server's damage code fills its own: the
// stat code's for the attacker and `id`, then the ability's handle, the
// target's handle and `damage` in the filler's slots. With no ability or
// no target their slots keep -1, as the filler writes for none.
Read context_for(const Hit& hit, uint32_t id, float damage, properties::Context& ctx) {
    if (!properties::context(hit.attacker, id, ctx)) return Read::Unreadable;
    uint8_t* part = ctx.bytes + g_params;
    for (const auto& [entity, slot] : {std::pair{hit.ability, g_ability}, std::pair{hit.target, g_target}}) {
        if (!entity) continue;
        const uint32_t handle = ents::ref_handle(entity);
        if (!handle) return Read::Unreadable;
        std::memcpy(part + slot, &handle, sizeof handle);
    }
    std::memcpy(part + g_damage, &damage, sizeof damage);
    return Read::Ok;
}

} // namespace

Found locate(mem::Module m, int multiplier_value, int reduction_value, const Offsets& o) {
    Found out;
    if (!m) { say(out.why, "no client.dll"); return out; }
    const auto rel = [&](uintptr_t a) { return (unsigned long long)(a - m.base); };

    // GetAllDamageMultiplier, as it takes a stat context: the one of its
    // shape that sums ALL_DAMAGE_MULTIPLIER.
    uintptr_t hits[kMaxShapes];
    int shapes = mem::scan_all(m, L::kDamageMultiplierSig, hits, kMaxShapes), naming_it = 0;
    const uintptr_t at = naming(hits, shapes, L::kMultiplierBucket, multiplier_value, naming_it);
    if (!at) {
        if (naming_it > 1 || shapes > kMaxShapes)
            say(out.why, "GetAllDamageMultiplier's shape matches more than once");
        else
            say(out.why, "no GetAllDamageMultiplier (%d of its shape, none sums modifier value %d)", shapes,
                multiplier_value);
        return out;
    }
    const uintptr_t fn = mem::function_start(m, at);
    const size_t fn_n = fn ? mem::function_size(m, fn) : 0;
    if (!fn_n || fn + L::kMultiplierAt != at) {
        say(out.why, "GetAllDamageMultiplier's match at client+0x%llX isn't where its function starts", rel(at));
        return out;
    }
    const float none = f32(named(at, L::kMultiplierNone, L::kMultiplierNoneEnd));
    const float divisor = f32(named(at, L::kMultiplierDivisor, L::kMultiplierDivisorEnd));
    if (none != 1 || divisor != 100) {
        say(out.why, "client+0x%llX answers %g with no modifiers and divides by %g (1 and 100 expected)", rel(fn),
            none, divisor);
        return out;
    }
    const int params = u8(at + L::kMultiplierParams), answer = u8(at + L::kMultiplierOut);
    if (params <= 0 || params >= L::kContextSize || u8(at + L::kMultiplierType) != answer + L::kSumType ||
        u8(at + L::kMultiplierValue) != answer + L::kSumValue) {
        say(out.why, "client+0x%llX takes the context at +0x%X and reads its answer at +0x%X and +0x%X", rel(fn), params,
            u8(at + L::kMultiplierType) - answer, u8(at + L::kMultiplierValue) - answer);
        return out;
    }
    // No answer: its default, which starts at 1.0.
    const uintptr_t fallback = lands(at, L::kMultiplierSkip, L::kMultiplierSkipEnd);
    const uintptr_t slot =
        mem::find_in(fallback, 8, L::kMultiplierDefault) == fallback ? named(fallback, 4, 8) : 0;
    if (!slot || !starts_at_one(fn, fn_n, slot)) {
        say(out.why, "client+0x%llX has no default of 1.0 for a sum with no answer", rel(fn));
        return out;
    }
    const uintptr_t sum25 = named(at, L::kMultiplierCall + 1, L::kMultiplierCall + 5);
    if (!is_sum(m, sum25)) {
        say(out.why, "client+0x%llX calls client+0x%llX, which isn't a modifier value sum", rel(fn), rel(sum25));
        return out;
    }
    uintptr_t holder = 0;
    int table = 0;
    if (!filter_in(m, sum25, o.predicted_owner, holder, table)) {
        say(out.why, "client+0x%llX's filter for a predicted owner isn't the one known (m_bPredictedOwner +0x%X)",
            rel(sum25), o.predicted_owner);
        return out;
    }

    // The client's one read of ALL_DAMAGE_TAKEN_REDUCTION.
    shapes = mem::scan_all(m, L::kTakenReductionSig, hits, kMaxShapes);
    const uintptr_t t = naming(hits, shapes, L::kTakenBucket, reduction_value, naming_it);
    if (!t) {
        if (naming_it > 1 || shapes > kMaxShapes)
            say(out.why, "the damage taken reduction's read matches more than once");
        else
            say(out.why, "no read of the damage taken reduction (%d of its shape, none sums modifier value %d)",
                shapes, reduction_value);
        return out;
    }
    const int t_answer = u8(t + L::kTakenOut);
    const float t_divisor = f32(named(t, L::kTakenDivisor, L::kTakenDivisorEnd));
    const float two = f32(named(t, L::kTakenTwoDisp, L::kTakenTwoEnd));
    if (t_divisor != divisor || two != 2 || u8(t + L::kTakenType) != t_answer + L::kSumType ||
        u8(t + L::kTakenValue) != t_answer + L::kSumValue) {
        say(out.why, "client+0x%llX divides by %g and takes the answer from %g (100 and 2 expected)", rel(t), t_divisor,
            two);
        return out;
    }
    // No answer: the default; an answer skips it; both reach the 2 - x.
    const uintptr_t t_fn = mem::function_start(m, t);
    const size_t t_n = t_fn ? mem::function_size(m, t_fn) : 0;
    if (lands(t, L::kTakenSkip, L::kTakenSkipEnd) != t + L::kTakenDefault ||
        lands(t, L::kTakenJoin, L::kTakenJoinEnd) != t + L::kTakenTwo || !t_n ||
        !starts_at_one(t_fn, t_n, named(t, L::kTakenDefaultDisp, L::kTakenDefaultEnd))) {
        say(out.why, "client+0x%llX doesn't take 1.0 for a sum with no answer", rel(t));
        return out;
    }
    const uintptr_t sum44 = named(t, L::kTakenCall + 1, L::kTakenCall + 5);
    if (!is_sum(m, sum44)) {
        say(out.why, "client+0x%llX calls client+0x%llX, which isn't a modifier value sum", rel(t), rel(sum44));
        return out;
    }
    uintptr_t holder44 = 0;
    int table44 = 0;
    if (!filter_in(m, sum44, o.predicted_owner, holder44, table44) || holder44 != holder || table44 != table) {
        say(out.why, "client+0x%llX's filter for a predicted owner isn't the one client+0x%llX has", rel(sum44),
            rel(sum25));
        return out;
    }
    // The answer we pass it: the room the game's own read gives it, and the
    // stores the sum makes into it.
    const int t_params = i8(t + L::kTakenParams);
    const size_t sum44_n = size_of(m, sum44);
    if (t_params - (int8_t)t_answer != L::kSumSize) {
        say(out.why, "client+0x%llX gives the sum's answer 0x%X bytes (0x%X expected)", rel(t),
            t_params - (int8_t)t_answer, L::kSumSize);
        return out;
    }
    if (!once(sum44, sum44_n, L::kSumAnswerKept) || !mem::find_in(sum44, sum44_n, L::kSumAnswerStores)) {
        say(out.why, "client+0x%llX no longer writes its answer as 0x%X aligned bytes", rel(sum44), L::kSumSize);
        return out;
    }
    // Where the game puts a hit's parts in the modifier part: its filler,
    // called last before the read, on the part the sum then gets.
    uintptr_t call = 0;
    const uintptr_t from = t - m.base > (uintptr_t)L::kFillWindow ? t - L::kFillWindow : m.base;
    for (uintptr_t a = from; a < t;) {
        const uintptr_t hit = mem::find_in(a, t - a, L::kFillCall);
        if (!hit) break;
        call = hit;
        a = hit + 1;
    }
    const uintptr_t filler = call ? mem::rip(call + L::kFillCallAt, 1, 5) : 0;
    int ability = 0, target = 0, damage = 0;
    if (!call || mem::function_start(m, call) != t_fn || i8(call + L::kFillCallParams) != t_params ||
        !filler_slots(m, filler, o, ability, target, damage)) {
        say(out.why, "client+0x%llX doesn't fill the reduction's context from a damage info as known (m_hAttacker "
            "+0x%X, m_hAbility +0x%X, m_flDamage +0x%X)", rel(t), o.attacker, o.ability, o.damage);
        return out;
    }
    const auto fits = [&](int s) { return s > 0 && s % 4 == 0 && params + s + 4 <= L::kContextSize; };
    if (!fits(ability) || !fits(target) || !fits(damage) || ability == target || ability == damage ||
        target == damage) {
        say(out.why, "client+0x%llX puts the ability at +0x%X, the unit at +0x%X and the damage at +0x%X: not inside "
            "a stat context's modifier part", rel(filler), ability, target, damage);
        return out;
    }
    out.multiplier = fn;
    out.sum = sum44;
    out.filler = filler;
    out.params = params;
    out.ability = ability;
    out.target = target;
    out.damage = damage;
    out.divisor = divisor;
    out.holder = holder;
    out.table = table;
    say(out.why, "GetAllDamageMultiplier client+0x%llX; the reduction's sum client+0x%llX, as read at client+0x%llX; "
        "context +0x%X, the ability +0x%X, the unit +0x%X, the damage +0x%X in it (filler client+0x%llX); a "
        "predicted owner's filter bits at [client+0x%llX]+0x%X", rel(fn), rel(sum44), rel(t), params, ability, target,
        damage, rel(filler), rel(holder), table);
    return out;
}

void find(mem::Module m) {
    if (g_searched.load()) return;
    namespace mp = fields::modifier_prop;
    namespace di = fields::damage_info;
    if (!all_damage_multiplier.usable() || !all_damage_taken_reduction.usable() || !mp::predicted_owner.usable() ||
        !di::attacker.usable() || !di::ability.usable() || !di::damage.usable() || !fields::identity::entity.usable()) {
        say(g_status, "the client no longer names ALL_DAMAGE_MULTIPLIER, ALL_DAMAGE_TAKEN_REDUCTION, "
                      "m_bPredictedOwner and CTakeDamageInfo's attacker, ability and damage");
        GK_WARN("[modifier values] not used: %s", g_status);
        g_searched = true;
        return;
    }
    Offsets o;
    o.predicted_owner = mp::predicted_owner;
    o.attacker = di::attacker;
    o.ability = di::ability;
    o.damage = di::damage;
    o.identity = fields::identity::entity;
    const Found f = locate(m, all_damage_multiplier.get(), all_damage_taken_reduction.get(), o);
    std::memcpy(g_status, f.why, sizeof g_status);
    if (f) {
        g_params = f.params;
        g_ability = f.ability;
        g_target = f.target;
        g_damage = f.damage;
        g_multiplier_value = all_damage_multiplier.get();
        g_reduction = all_damage_taken_reduction.get();
        g_owner = o.predicted_owner;
        g_holder = f.holder;
        g_table = f.table;
        g_divisor = f.divisor;
        g_multiplier.store(f.multiplier, std::memory_order_release);
        g_sum.store(f.sum, std::memory_order_release);
        GK_INFO("[modifier values] %s", f.why);
    } else {
        GK_WARN("[modifier values] not used: %s. Kill estimates that need them stay unknown.", f.why);
    }
    g_searched = true;
}

bool searched() { return g_searched.load(); }
bool ready() { return g_multiplier.load(std::memory_order_acquire) && g_sum.load(std::memory_order_acquire); }
const char* status() { return g_status; }

float left_after(int type, float sum) {
    if (type == 0) return 1;
    if (type != L::kSumFloat || !std::isfinite(sum)) return -1;
    return std::max(0.f, 2 - sum);
}

Read filter_of(uintptr_t mods, int value, int owner, uintptr_t holder, int table) {
    uint8_t predicted = 0;
    if (!mods || !mem::read(mods + owner, &predicted, sizeof predicted)) return Read::Unreadable;
    if (!predicted) return Read::Ok;
    uintptr_t bits_at = 0;
    uint32_t bits = 0;
    if (value < 0 || !mem::read(holder, &bits_at, sizeof bits_at) || bits_at < 0x10000 ||
        !mem::read(bits_at + table + (uintptr_t)(value >> 5) * 4, &bits, sizeof bits))
        return Read::Unreadable;
    return (bits >> (value & 31)) & 1u ? Read::Filtered : Read::Ok;
}

Read damage_multiplier(const Hit& hit, float damage, float& out) {
    const uintptr_t fn = g_multiplier.load(std::memory_order_acquire);
    if (!fn) return Read::NotFound;
    if (!hit.attacker || !std::isfinite(damage)) return Read::Unreadable;
    const uintptr_t mods = mem::rv<uintptr_t>(hit.attacker + fields::entity::modifier_prop);
    if (mods < 0x10000) return Read::Unreadable;
    // The client's sum might pass over a modifier the server's counts.
    if (const Read f = filtered(mods, g_multiplier_value); f != Read::Ok) return f;
    properties::Context ctx;
    if (const Read c = context_for(hit, hit.id, damage, ctx); c != Read::Ok) return c;
    float f = 0;
    if (!engine::call_float(fn, (void*)mods, ctx.bytes, f) || !std::isfinite(f) || f < 0 || f > kMaxMultiplier)
        return Read::Unreadable;
    out = f;
    return Read::Ok;
}

Read damage_left(const Hit& hit, float damage, float& out) {
    const uintptr_t fn = g_sum.load(std::memory_order_acquire);
    if (!fn) return Read::NotFound;
    if (!hit.attacker || !hit.target || !std::isfinite(damage)) return Read::Unreadable;
    const uintptr_t mods = mem::rv<uintptr_t>(hit.target + fields::entity::modifier_prop);
    if (mods < 0x10000) return Read::Unreadable;
    if (const Read f = filtered(mods, g_reduction); f != Read::Ok) return f;
    // As the server asks it: the id left 0.
    properties::Context ctx;
    if (const Read c = context_for(hit, 0, damage, ctx); c != Read::Ok) return c;
    alignas(16) uint8_t answer[L::kSumSize]{};
    void* got = nullptr;
    if (!engine::call_sum(fn, (void*)mods, answer, g_reduction, ctx.bytes + g_params, g_divisor, &got) ||
        got != answer)
        return Read::Unreadable;
    int type = 0;
    float sum = 0;
    std::memcpy(&type, answer + L::kSumType, sizeof type);
    std::memcpy(&sum, answer + L::kSumValue, sizeof sum);
    const float left = left_after(type, sum);
    if (left < 0) return Read::Unreadable;
    out = left;
    return Read::Ok;
}

} // namespace gk::game::modifier_values
