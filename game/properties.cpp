#include "game/properties.h"
#include "core/clock.h"
#include "core/log.h"
#include "core/mem.h"
#include "game/engine.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/kit.h"
#include "game/layout.h"
#include "game/local.h"
#include "game/command.h"
#include "game/modifiers.h"
#include "game/stats.h"
#include "game/vdata.h"
#include "game/world.h"
#include "platform/events.h"
#include "platform/snapshot.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace gk::game::properties {

namespace L = layout;

const char* source_name(Source s) {
    switch (s) {
    case Source::Live: return "live";
    case Source::Client: return "client";
    case Source::Base: return "base";
    case Source::Formula: return "formula";
    default: return "none";
    }
}

bool parse(const char* text, float& out) {
    if (!text) return false;
    while (*text == ' ') ++text;
    if (!*text) return false;
    char* end = nullptr;
    const float v = std::strtof(text, &end);
    if (end == text || !std::isfinite(v)) return false;
    while (*end == ' ') ++end;
    if (*end == 'm' && end[1] == 0) {
        out = v * kUnitsPerMetre;
        return true;
    }
    if (*end) return false;
    out = v;
    return true;
}

bool base(uintptr_t ability, const char* name, float& out) {
    namespace p = fields::ability_property;
    const uintptr_t vd = vdata::of(ability);
    const uintptr_t prop = vd ? vdata::find(vd, p::map, p::size, name) : 0;
    if (!prop || !p::value.usable()) return false;
    const uintptr_t text = mem::rv<uintptr_t>(prop + p::value);
    if (text < 0x10000) return false;
    char buf[32]{};
    if (!mem::read(text, buf, sizeof buf - 1)) return false;
    // A value is short: one that runs to the end of the buffer isn't one.
    if (!std::memchr(buf, 0, sizeof buf - 1)) return false;
    return parse(buf, out);
}

// ---- the search ----

namespace {

void say(char (&out)[192], const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    vsnprintf(out, sizeof out, fmt, a);
    va_end(a);
}

// The formula's pieces, from the evaluator (`eval`, `eval_n` bytes) and its
// refresh; each checked by what it reads.
void locate_formula(mem::Module m, uintptr_t eval, size_t eval_n, Views& v) {
    auto rel = [&](uintptr_t a) { return (unsigned long long)(a - m.base); };
    auto inside = [&](uintptr_t a) { return a >= m.base && a < m.base + m.size; };
    auto call_at = [&](uintptr_t at) { return at ? mem::rip(at, 1, 5) : 0; };

    const uintptr_t wu_call = mem::find_in(eval, eval_n, L::kWithUpgradesCall);
    const uintptr_t wu = call_at(wu_call ? wu_call + L::kWithUpgradesCallAt : 0);
    const size_t wu_n = inside(wu) ? mem::function_size(m, wu) : 0;
    if (!wu_n) { say(v.formula_why, "the evaluator at client+0x%llX calls no GetValueWithUpgrades", rel(eval)); return; }
    const uintptr_t bits = mem::find_in(wu, wu_n, L::kWithUpgradesBits);
    const int bits_at = bits ? mem::rv<uint8_t>(bits + L::kWithUpgradesBitsDisp) : -1;
    if (!mem::find_in(wu, wu_n, L::kWithUpgradesFrozen) || !mem::find_in(wu, wu_n, L::kWithUpgradesProperty) ||
        bits_at != fields::ability_property::required_bits) {
        say(v.formula_why, "GetValueWithUpgrades at client+0x%llX no longer reads the view's property at +0x%X and its "
            "required bits at +0x%X", rel(wu), L::kViewProperty, (int)fields::ability_property::required_bits);
        return;
    }

    const uintptr_t refresh_call = mem::find_in(eval, eval_n, L::kRefreshCall);
    const uintptr_t refresh = call_at(refresh_call ? refresh_call + 2 : 0);
    const size_t refresh_n = inside(refresh) ? mem::function_size(m, refresh) : 0;
    if (!refresh_n || !mem::find_in(refresh, refresh_n, L::kRefreshSkip) ||
        !mem::find_in(refresh, refresh_n, L::kRefreshDone) || !mem::find_in(refresh, refresh_n, L::kRefreshContext)) {
        say(v.formula_why, "the view refresh no longer keeps its context at +0x%X and its done flag at +0x%X",
            L::kViewContext, L::kViewResolved);
        return;
    }

    const uintptr_t by_call = mem::find_in(refresh, refresh_n, L::kByIdCall);
    const uintptr_t by_id = call_at(by_call ? by_call + L::kByIdCallAt : 0);
    const size_t by_n = inside(by_id) ? mem::function_size(m, by_id) : 0;
    if (!by_n || !mem::find_in(by_id, by_n, L::kByIdCheck)) {
        say(v.formula_why, "the refresh at client+0x%llX looks up no VData by id", rel(refresh));
        return;
    }

    const uintptr_t ctx_call = mem::find_in(refresh, refresh_n, L::kContextCall);
    const uintptr_t build = call_at(ctx_call ? ctx_call + L::kContextCallAt : 0);
    const size_t build_n = inside(build) ? mem::function_size(m, build) : 0;
    const uintptr_t mods = build_n ? mem::find_in(build, build_n, L::kContextModifiers) : 0;
    if (!mods || mem::rv<int32_t>(mods + L::kContextModifiersDisp) != fields::entity::modifier_prop) {
        say(v.formula_why, "the stat context builder no longer reads the pawn's modifier property at +0x%X",
            (int)fields::entity::modifier_prop);
        return;
    }
    // What it writes must fit the room every caller here gives it.
    const auto ends_at_size = [&](const char* shape) {
        const uintptr_t end = mem::find_in(build, build_n, shape);
        const int wide = end ? mem::rv<uint8_t>(end + L::kContextEndWide) : 0;
        const int last = end ? mem::rv<uint8_t>(end + L::kContextEndLast) : 0;
        return end && wide + 16 == last && last + 8 == L::kContextSize;
    };
    if (!ends_at_size(L::kContextEnd) || !ends_at_size(L::kContextEndNone)) {
        say(v.formula_why, "the stat context builder at client+0x%llX no longer writes 0x%X bytes", rel(build),
            L::kContextSize);
        return;
    }

    // The stat calculator it asks for each stat, and the stat cache's
    // counters in its worker (properties.h, "the stat cache"). Without them a
    // formula value could carry another ability's cooldown reduction.
    const uintptr_t stat_call = mem::find_in(wu, wu_n, L::kStatCall);
    const uintptr_t stat = call_at(stat_call ? stat_call + L::kStatCallAt : 0);
    const size_t stat_n = inside(stat) ? mem::function_size(m, stat) : 0;
    const uintptr_t jump = stat_n ? mem::find_in(stat, stat_n, kStatWorkerJump) : 0;
    const uintptr_t worker = jump ? mem::rip(jump + kStatWorkerJumpAt, 1, 5) : 0;
    const size_t worker_n = inside(worker) ? mem::function_size(m, worker) : 0;
    const uintptr_t gate = worker_n ? mem::find_in(worker, worker_n, kNoCacheGate) : 0;
    const uintptr_t stamps = worker_n ? mem::find_in(worker, worker_n, kStatStamps) : 0;
    const uintptr_t lookup_call = worker_n ? mem::find_in(worker, worker_n, kCacheLookupCall) : 0;
    const uintptr_t lookup = call_at(lookup_call ? lookup_call + kCacheLookupCallAt : 0);
    const size_t lookup_n = inside(lookup) ? mem::function_size(m, lookup) : 0;
    const uintptr_t base = lookup_n ? mem::find_in(lookup, lookup_n, kCacheLookupBase) : 0;
    const int counters = gate ? mem::rv<int32_t>(gate + kNoCacheGateDisp) : 0;
    const int stamps_at = stamps ? mem::rv<int32_t>(stamps + kStatStampsDisp) : 0;
    const int count = (stamps_at - counters) / 2;
    if (!worker_n) {
        say(v.formula_why, "the stat calculator at client+0x%llX hands over to no worker", stat ? rel(stat) : 0ull);
        return;
    }
    if (!gate || !stamps || counters <= 0 || (stamps_at - counters) % 2 || count < kStatCountMin ||
        count > kStatCountMax) {
        say(v.formula_why, "the stat calculator's worker at client+0x%llX no longer gates its cache on per-stat "
            "counters beside its stamps", rel(worker));
        return;
    }
    if (!base || mem::rv<int32_t>(base + 3) != counters - 2 ||
        !mem::find_in(base, lookup_n - (size_t)(base - lookup), kCacheLookupRead)) {
        say(v.formula_why, "the stat cache lookup no longer reads the counters at +0x%X", counters);
        return;
    }

    v.with_upgrades = wu;
    v.build_context = build;
    v.by_id = by_id;
    v.category = mem::rv<int32_t>(by_call + L::kByIdCategory);
    v.no_cache = counters;
    v.stat_count = count;
    say(v.formula_why, "GetValueWithUpgrades client+0x%llX, context client+0x%llX, VData by id client+0x%llX "
        "(category %d), stat cache counters +0x%X x%d", rel(wu), rel(build), rel(by_id), v.category, counters, count);

    // The calculator on its own, for a hero's stats.
    const uintptr_t stat_mods = stat_n ? mem::find_in(stat, stat_n, L::kStatModifiers) : 0;
    if (!stat_mods || mem::rv<int32_t>(stat_mods + L::kStatModifiersDisp) != fields::entity::modifier_prop) {
        say(v.stat_why, "GetValueWithUpgrades at client+0x%llX asks no stat calculator that reads the modifier "
            "property at +0x%X", rel(wu), (int)fields::entity::modifier_prop);
        return;
    }
    v.stat = stat;
    say(v.stat_why, "stat calculator client+0x%llX", rel(stat));
}

} // namespace

Views locate(mem::Module m) {
    Views v;
    if (!m) { say(v.why, "no client.dll"); return v; }
    auto rel = [&](uintptr_t a) { return (unsigned long long)(a - m.base); };

    int found = 0;
    const uintptr_t site = mem::scan_unique(m, L::kViewInitSig, &found);
    if (!site) {
        say(v.why, found ? "the view initializer's shape matches more than once" : "no view initializer");
        return v;
    }
    const uintptr_t init = mem::function_start(m, site);
    const size_t init_n = init ? mem::function_size(m, init) : 0;
    if (!init_n) { say(v.why, "the view initializer at client+0x%llX has no unwind entry", rel(site)); return v; }
    if (!mem::find_in(init, init_n, L::kViewInitName) || !mem::find_in(init, init_n, L::kViewInitOwner)) {
        say(v.why, "the view initializer at client+0x%llX no longer writes the name at +0x%X and the owner at +0x%X",
            rel(init), L::kViewName, L::kViewOwner);
        return v;
    }
    const uintptr_t append = mem::find_in(init, init_n, L::kViewInitAppend);
    const uintptr_t count = mem::rip(append, 3, 7);
    const uintptr_t alloc = append ? mem::rip(append + 7, 2, 6) : 0;
    if (!append || alloc != count + L::kViewArrayAlloc || count < m.base || count >= m.base + m.size) {
        say(v.why, "the view initializer at client+0x%llX doesn't append to one array", rel(init));
        return v;
    }

    // The array is only safe to walk if dead views leave it: exactly one
    // remover names this array's count and data.
    uintptr_t hits[8];
    const int n = mem::scan_all(m, L::kViewRemoveSig, hits, 8);
    int removers = 0;
    for (int i = 0; i < std::min(n, 8); ++i) {
        if (mem::rip(hits[i], 2, 6) != count || mem::rip(hits[i] + L::kViewRemoveData, 3, 7) != count + L::kViewArrayData)
            continue;
        ++removers;
        v.remove = mem::function_start(m, hits[i]);
    }
    if (removers != 1 || !v.remove) {
        say(v.why, "%d functions take views out of the array at client+0x%llX (one expected)", removers, rel(count));
        v.remove = 0;
        return v;
    }

    const uintptr_t eval = mem::scan_unique(m, L::kViewEvaluateSig, &found);
    if (!eval) {
        say(v.why, found ? "the view evaluator's shape matches more than once" : "no view evaluator");
        return v;
    }
    const size_t eval_n = mem::function_size(m, eval);
    if (!eval_n || !mem::find_in(eval, eval_n, L::kViewEvaluateStore) || !mem::find_in(eval, eval_n, L::kViewEvaluateOwner)) {
        say(v.why, "the view evaluator at client+0x%llX no longer reads the owner at +0x%X and caches at +0x38",
            rel(eval), L::kViewOwner);
        return v;
    }
    v.init = init;
    v.evaluate = eval;
    v.array = count;
    say(v.why, "evaluator client+0x%llX, views at client+0x%llX (initializer +0x%llX, remover +0x%llX)", rel(eval),
        rel(count), rel(init), rel(v.remove));
    locate_formula(m, eval, eval_n, v);
    return v;
}

namespace {

std::atomic<uintptr_t> g_evaluate{0}, g_array{0};
std::atomic<uintptr_t> g_with_upgrades{0}, g_build_context{0}, g_by_id{0}, g_stat{0};
std::atomic<int> g_category{0}, g_no_cache{0}, g_stat_count{0};
std::atomic<bool> g_searched{false};
char g_status[192] = "not searched yet";
char g_formula_status[192] = "not searched yet";
char g_stat_status[192] = "not searched yet";

// Game thread only: every view by its owner's handle, rebuilt when the array
// moves or changes size, and at least once a second.
struct Slot {
    uint32_t handle;
    int index;
    uintptr_t view;
};
struct Index {
    uintptr_t data = 0;
    int count = -1;
    double built = -1;
    std::vector<Slot> slots;
    std::vector<uintptr_t> ptrs;
} g_index;

bool read_array(uintptr_t array, uintptr_t& data, int& count) {
    count = mem::rv<int>(array);
    data = mem::rv<uintptr_t>(array + L::kViewArrayData);
    return count >= 0 && count <= L::kViewsMax && (count == 0 || data >= 0x10000);
}

bool rebuild(uintptr_t array) {
    Index& x = g_index;
    x.slots.clear();
    x.count = -1;
    if (!read_array(array, x.data, x.count)) return false;
    x.ptrs.resize((size_t)x.count);
    if (x.count && !mem::read(x.data, x.ptrs.data(), x.ptrs.size() * sizeof(uintptr_t))) { x.count = -1; return false; }
    x.slots.reserve(x.ptrs.size());
    for (int i = 0; i < x.count; ++i) {
        uint32_t h = 0;
        if (x.ptrs[i] >= 0x10000 && mem::read(x.ptrs[i] + L::kViewOwner, &h, sizeof h) && h != 0xFFFFFFFF)
            x.slots.push_back({h, i, x.ptrs[i]});
    }
    std::sort(x.slots.begin(), x.slots.end(), [](const Slot& a, const Slot& b) { return a.handle < b.handle; });
    x.built = now();
    return true;
}

bool fresh(uintptr_t array) {
    uintptr_t data;
    int count;
    if (!read_array(array, data, count)) return false;
    if (data == g_index.data && count == g_index.count && now() - g_index.built < 1) return true;
    return rebuild(array);
}

// The property's name from the game's string pool, NUL-terminated within `n`.
bool name_of(uintptr_t view, char* out, size_t n) {
    const uintptr_t s = mem::rv<uintptr_t>(view + L::kViewName);
    if (s < 0x10000) return false;
    size_t at = 0;
    while (at + 1 < n) {
        char c;
        if (!mem::read(s + at, &c, 1)) return false;
        out[at++] = c;
        if (!c) return true;
    }
    return false;
}

// Still in the array where the index saw it, and still that ability's.
bool still(const Slot& s) {
    return mem::rv<uintptr_t>(g_index.data + (uintptr_t)s.index * sizeof(uintptr_t)) == s.view &&
           mem::rv<uint32_t>(s.view + L::kViewOwner) == s.handle;
}

std::pair<std::vector<Slot>::const_iterator, std::vector<Slot>::const_iterator> owned(uint32_t handle) {
    return std::equal_range(g_index.slots.cbegin(), g_index.slots.cend(), Slot{handle, 0, 0},
                            [](const Slot& a, const Slot& b) { return a.handle < b.handle; });
}

Source whose(uintptr_t ability) {
    const uint32_t owner = mem::rv<uint32_t>(ability + fields::entity::owner);
    const local::State& me = local::get();
    return me.pawn_handle && owner == me.pawn_handle ? Source::Live : Source::Client;
}

bool evaluate(uintptr_t view, float& out) {
    const uintptr_t fn = g_evaluate.load(std::memory_order_acquire);
    float v = 0;
    if (!fn || !engine::call_float(fn, (void*)view, nullptr, v) || !std::isfinite(v)) return false;
    out = v;
    return true;
}

} // namespace

void find(mem::Module m) {
    if (g_searched.load()) return;
    const Views v = locate(m);
    std::memcpy(g_status, v.why, sizeof g_status);
    std::memcpy(g_formula_status, v ? v.formula_why : "the views weren't found", sizeof g_formula_status);
    std::memcpy(g_stat_status, v.formula() ? v.stat_why : g_formula_status, sizeof g_stat_status);
    if (v) {
        g_array.store(v.array, std::memory_order_release);
        g_evaluate.store(v.evaluate, std::memory_order_release);
        GK_INFO("[properties] %s", v.why);
        if (v.formula()) {
            g_category.store(v.category, std::memory_order_relaxed);
            g_no_cache.store(v.no_cache, std::memory_order_relaxed);
            g_stat_count.store(v.stat_count, std::memory_order_relaxed);
            g_build_context.store(v.build_context, std::memory_order_relaxed);
            g_by_id.store(v.by_id, std::memory_order_relaxed);
            g_with_upgrades.store(v.with_upgrades, std::memory_order_release);
            GK_INFO("[properties] formula: %s", v.formula_why);
            if (v.stat) {
                g_stat.store(v.stat, std::memory_order_release);
                GK_INFO("[properties] stats: %s", v.stat_why);
            } else {
                GK_WARN("[properties] stats not used: %s", v.stat_why);
            }
        } else {
            GK_WARN("[properties] formula not used: %s. Other heroes' values are the VData's base.", v.formula_why);
        }
    } else GK_WARN("[properties] not used: %s. Ability values are the VData's base.", v.why);
    g_searched = true;
}

bool searched() { return g_searched.load(); }
const char* status() { return g_status; }
bool formula_ready() { return g_with_upgrades.load(std::memory_order_acquire) != 0; }
const char* formula_status() { return g_formula_status; }
bool stat_ready() { return g_stat.load(std::memory_order_acquire) != 0; }
const char* stat_status() { return g_stat_status; }

// ---- an ability with no entity ----

uint32_t ability_id(const char* name) {
    // MurmurHash2 over the lowercased name, the engine's string-token seed.
    constexpr uint32_t kSeed = 0x31415926, kM = 0x5BD1E995;
    if (!name) return 0;
    const size_t n = std::strlen(name);
    auto lower = [&](size_t i) { const char c = name[i]; return (uint32_t)(uint8_t)(c >= 'A' && c <= 'Z' ? c + 32 : c); };
    uint32_t h = kSeed ^ (uint32_t)n;
    size_t i = 0;
    for (; n - i >= 4; i += 4) {
        uint32_t k = lower(i) | lower(i + 1) << 8 | lower(i + 2) << 16 | lower(i + 3) << 24;
        k *= kM;
        k ^= k >> 24;
        k *= kM;
        h *= kM;
        h ^= k;
    }
    switch (n - i) {
    case 3: h ^= lower(i + 2) << 16; [[fallthrough]];
    case 2: h ^= lower(i + 1) << 8; [[fallthrough]];
    case 1: h ^= lower(i); h *= kM;
    }
    h ^= h >> 13;
    h *= kM;
    h ^= h >> 15;
    return h;
}

namespace {

// The ability's entry in the controller's m_vecAbilityUpgradeState: its info
// and whether it is listed. False when the vector couldn't be read.
bool upgrade_entry(uintptr_t controller, uint32_t id, uint32_t& info, bool& listed) {
    namespace u = fields::upgrade_state;
    namespace pd = fields::player_data;
    listed = false;
    if (!controller || !pd::ability_upgrades.usable() || !u::item_id.usable() || !u::info.usable()) return false;
    const uintptr_t vec = controller + fields::controller::player_data + pd::ability_upgrades;
    int count = 0;
    uintptr_t data = 0;
    if (!mem::read(vec, &count, sizeof count) || !mem::read(vec + 8, &data, sizeof data)) return false;
    const int stride = u::size;
    if (count == 0) return true;   // nothing upgraded yet
    if (count < 0 || count > 64 || data < 0x10000 || stride <= 0) return false;
    for (int i = 0; i < count; ++i) {
        const uintptr_t e = data + (uintptr_t)i * (uintptr_t)stride;
        uint32_t item = 0;
        if (!mem::read(e + u::item_id, &item, sizeof item)) return false;
        if (item != id) continue;
        if (!mem::read(e + u::info, &info, sizeof info)) return false;
        listed = true;
        return true;
    }
    return true;
}

} // namespace

uint32_t upgrade_info(uintptr_t controller, uint32_t id, bool* listed) {
    constexpr uint32_t kNone = 1u << 16;   // bits 1: no upgrades, as the game takes a missing entry
    uint32_t info = 0;
    bool in = false;
    const bool read = upgrade_entry(controller, id, info, in);
    if (listed) *listed = in;
    return read && in ? info : kNone;
}

int upgrade_tiers(uintptr_t controller, uint32_t id) {
    uint32_t info = 0;
    bool listed = false;
    if (!upgrade_entry(controller, id, info, listed)) return -1;
    return listed ? tiers_of(info >> 16) : 0;
}

uintptr_t vdata_by_id(uint32_t id) {
    const uintptr_t fn = g_by_id.load(std::memory_order_acquire);
    void* vd = nullptr;
    if (!fn || !id || !engine::call3(fn, (void*)(intptr_t)g_category.load(std::memory_order_relaxed),
                                     (void*)(uintptr_t)id, nullptr, &vd))
        return 0;
    return (uintptr_t)vd >= 0x10000 ? (uintptr_t)vd : 0;
}

bool stat_cache_hold(uintptr_t mods, int offset, int count, int delta) {
    if (mods < 0x10000 || offset <= 0 || count < kStatCountMin || count > kStatCountMax || (delta != 1 && delta != -1))
        return false;
    int16_t c[kStatCountMax];
    const size_t n = (size_t)count * sizeof c[0];
    if (!mem::read(mods + (uintptr_t)offset, c, n)) return false;
    for (int i = 0; i < count; ++i) c[i] = (int16_t)(c[i] + delta);
    return mem::write(mods + (uintptr_t)offset, c, n);
}

namespace {

bool base_text(uintptr_t prop, float& out) {
    namespace p = fields::ability_property;
    if (!prop || !p::value.usable()) return false;
    const uintptr_t text = mem::rv<uintptr_t>(prop + p::value);
    if (text < 0x10000) return false;
    char buf[32]{};
    if (!mem::read(text, buf, sizeof buf - 1) || !std::memchr(buf, 0, sizeof buf - 1)) return false;
    return parse(buf, out);
}

// A view of our own for another hero's ability: no entity, the refresh
// marked done, and the stat context the game builds for `pawn` and ability
// `id`. Its property goes in per value (compute).
struct OwnView {
    alignas(16) uint8_t bytes[L::kViewSize]{};
    uint64_t info = 0;   // the upgrade info as the game passes it
    uintptr_t mods = 0;  // the pawn's modifier property: the stat cache's home
    bool ready = false;
};

bool prepare(OwnView& v, uintptr_t pawn, uintptr_t controller, uint32_t id) {
    v = {};
    const uintptr_t build = g_build_context.load(std::memory_order_relaxed);
    if (!g_with_upgrades.load(std::memory_order_acquire) || !build || !pawn) return false;
    v.mods = mem::rv<uintptr_t>(pawn + fields::entity::modifier_prop);
    if (v.mods < 0x10000) return false;
    std::memset(v.bytes + L::kViewOwner, 0xFF, sizeof(uint32_t));
    v.bytes[L::kViewResolved] = 1;
    void* ctx = nullptr;
    if (!engine::call3(build, v.bytes + L::kViewContext, (void*)pawn, (void*)(uintptr_t)id, &ctx) ||
        ctx != v.bytes + L::kViewContext)
        return false;
    // The bits in the low 16, the rest of m_nUpgradeInfo in the high 32.
    const uint32_t info = upgrade_info(controller, id);
    v.info = (uint64_t)(info >> 16) | (uint64_t)(info & 0xFFFF) << 32;
    v.ready = true;
    return true;
}

bool compute(OwnView& v, uintptr_t prop, float& out) {
    const uintptr_t wu = g_with_upgrades.load(std::memory_order_acquire);
    if (!v.ready || !wu || !prop) return false;
    std::memcpy(v.bytes + L::kViewProperty, &prop, sizeof prop);
    // The stat cache held off for the call: each stat computed for this
    // ability's id, not read from another ability's (properties.h).
    const int counters = g_no_cache.load(std::memory_order_relaxed), count = g_stat_count.load(std::memory_order_relaxed);
    if (!stat_cache_hold(v.mods, counters, count, +1)) return false;
    float f = 0;
    const bool called = engine::call_float4(wu, v.bytes, (void*)v.info, (void*)1, nullptr, f);
    if (!stat_cache_hold(v.mods, counters, count, -1))
        GK_WARN("[properties] the stat cache's counters at +0x%X couldn't be put back", counters);
    if (!called || !std::isfinite(f)) return false;
    out = f;
    return true;
}

} // namespace

Value formula(uintptr_t pawn, uintptr_t controller, uint32_t id, const char* name) {
    namespace p = fields::ability_property;
    Value v;
    const uintptr_t vd = vdata_by_id(id);
    const uintptr_t prop = vd && name ? vdata::find(vd, p::map, p::size, name) : 0;
    if (!prop) return v;
    OwnView view;
    if (prepare(view, pawn, controller, id) && compute(view, prop, v.v)) {
        v.source = Source::Formula;
        return v;
    }
    v = {};
    if (base_text(prop, v.v)) v.source = Source::Base;
    return v;
}

bool base_by_id(uint32_t id, const char* name, float& out) {
    namespace p = fields::ability_property;
    const uintptr_t vd = vdata_by_id(id);
    const uintptr_t prop = vd && name ? vdata::find(vd, p::map, p::size, name) : 0;
    return prop && base_text(prop, out);
}

bool stat(uintptr_t pawn, int stat_id, float& out) {
    const uintptr_t fn = g_stat.load(std::memory_order_acquire);
    const uintptr_t build = g_build_context.load(std::memory_order_relaxed);
    if (!fn || !build || !pawn || stat_id < 0) return false;
    // As the movement code does: a context for the pawn, ability id 0.
    alignas(16) uint8_t ctx[L::kContextSize + 0x18]{};
    void* got = nullptr;
    if (!engine::call3(build, ctx, (void*)pawn, nullptr, &got) || got != ctx) return false;
    float f = 0;
    if (!engine::call_float4(fn, (void*)(intptr_t)stat_id, ctx, nullptr, nullptr, f) || !std::isfinite(f)) return false;
    out = f;
    return true;
}

static_assert(sizeof(Context::bytes) >= L::kContextSize + 0x18, "a context and the room stat() gives one");

bool context(uintptr_t pawn, uint32_t id, Context& out) {
    out = {};
    const uintptr_t build = g_build_context.load(std::memory_order_relaxed);
    if (!g_with_upgrades.load(std::memory_order_acquire) || !build || !pawn) return false;
    void* got = nullptr;
    return engine::call3(build, out.bytes, (void*)pawn, (void*)(uintptr_t)id, &got) && got == out.bytes;
}

Value get(uintptr_t ability, const char* name) {
    Value v;
    const uintptr_t array = g_array.load(std::memory_order_acquire);
    const uint32_t handle = ability ? ents::handle_of(ability) : 0;
    if (array && handle && name && fresh(array)) {
        for (int pass = 0; pass < 2; ++pass) {
            bool moved = false;
            const auto [lo, hi] = owned(handle);
            for (auto it = lo; it != hi; ++it) {
                char n[64];
                if (!name_of(it->view, n, sizeof n) || std::strcmp(n, name) != 0) continue;
                if (!still(*it)) { moved = true; break; }
                if (evaluate(it->view, v.v)) {
                    v.source = whose(ability);
                    return v;
                }
                break;   // its view, but the evaluator didn't answer: the base, said as such
            }
            if (!moved || !rebuild(array)) break;
        }
    }
    v = {};
    if (base(ability, name, v.v)) v.source = Source::Base;
    return v;
}

int list(uintptr_t ability, Entry* out, int max) {
    const uintptr_t array = g_array.load(std::memory_order_acquire);
    const uint32_t handle = ability ? ents::handle_of(ability) : 0;
    if (!array || !handle || !fresh(array)) return 0;
    int n = 0;
    const auto [lo, hi] = owned(handle);
    for (auto it = lo; it != hi && n < max; ++it) {
        if (!still(*it)) continue;
        Entry& e = out[n];
        if (!name_of(it->view, e.name, sizeof e.name)) continue;
        e.value = {};
        if (evaluate(it->view, e.value.v)) e.value.source = whose(ability);
        ++n;
    }
    return n;
}

int view_count() {
    const uintptr_t array = g_array.load(std::memory_order_acquire);
    uintptr_t data;
    int count;
    return array && read_array(array, data, count) ? count : -1;
}

// ---- the snapshot ----

const Named* AbilityValues::find(const char* name) const {
    for (int i = 0; i < n; ++i)
        if (std::strcmp(value[i].name, name) == 0) return &value[i];
    return nullptr;
}

const AbilityValues* Snapshot::find(uint32_t handle) const {
    for (int i = 0; i < n; ++i)
        if (handle && ability[i].ability == handle) return &ability[i];
    return nullptr;
}

const AbilityValues* Snapshot::find(uint32_t pawn, uint32_t id) const {
    for (int i = 0; i < n; ++i)
        if (id && ability[i].pawn == pawn && ability[i].id == id) return &ability[i];
    return nullptr;
}

const HeroStats* Snapshot::stats_of(uint32_t pawn) const {
    for (int i = 0; i < heroes; ++i)
        if (pawn && hero[i].pawn == pawn) return &hero[i];
    return nullptr;
}

namespace {

// The VData's list into `out`, each with its base; `f(prop, named)` after
// each one, for its current value.
template <class F> void list_vdata(uintptr_t vd, AbilityValues& out, F&& f) {
    namespace p = fields::ability_property;
    vdata::each(vd, p::map, p::size, [&](const char* key, uintptr_t prop) {
        if (out.n == kSnapValues) return false;
        Named& v = out.value[out.n];
        v = {};
        std::memcpy(v.name, key, std::min(std::strlen(key) + 1, sizeof v.name));
        v.name[sizeof v.name - 1] = 0;
        if (base_text(prop, v.base)) {
            v.has_base = true;
            v.value = v.base;
            v.source = Source::Base;
        }
        f(prop, v);
        ++out.n;
        return true;
    });
}

} // namespace

void collect(uintptr_t pawn, uintptr_t controller, uint32_t id, AbilityValues& out) {
    out.ability = 0;
    out.id = id;
    out.pawn = pawn ? ents::handle_of(pawn) : 0;
    out.n = 0;
    const uintptr_t vd = vdata_by_id(id);
    if (!vd) return;
    OwnView view;
    const bool ready = prepare(view, pawn, controller, id);
    list_vdata(vd, out, [&](uintptr_t prop, Named& v) {
        float f;
        if (ready && compute(view, prop, f)) {
            v.value = f;
            v.source = Source::Formula;
        }
    });
}

void collect(uintptr_t ability, AbilityValues& out) {
    out.ability = ents::handle_of(ability);
    out.n = 0;
    // The VData's list, with each base.
    list_vdata(vdata::of(ability), out, [](uintptr_t, Named&) {});
    // The evaluator's, by view.
    Entry e[kSnapValues];
    const int views = list(ability, e, kSnapValues);
    for (int i = 0; i < views; ++i) {
        if (!e[i].value) continue;
        Named* v = const_cast<Named*>(out.find(e[i].name));
        if (!v) {
            if (out.n == kSnapValues) continue;
            v = &out.value[out.n++];
            *v = {};
            std::memcpy(v->name, e[i].name, sizeof v->name - 1);
        }
        v->value = e[i].value.v;
        v->source = e[i].value.source;
    }
}

namespace {

std::atomic<double> g_wanted{-10}, g_stats_wanted{-10};
Triple<Snapshot> g_snapshot;
double g_next_publish = 0;

// Each hero's four slots, refreshed one hero per command tick (the formula
// calls the game's stat calculator per value: spread, not in one burst), and
// published together four times a second. Game thread only.
struct HeroValues {
    uint32_t pawn = 0;
    int n = 0;
    AbilityValues ability[4];
};
HeroValues g_heroes[kMaxHeroes];
HeroStats g_stats[kMaxHeroes];
int g_next_hero = 0;
static_assert(stats::kForScriptsCount <= kSnapStats && kMaxHeroes <= kSnapHeroes);

// A hero's stats, one calculator call each, and its barrier.
void refresh_stats(const Hero& h, HeroStats& out) {
    out = {};
    out.pawn = h.handle;
    const uintptr_t pawn = ents::from_handle(h.handle);
    if (!pawn) return;
    for (int i = 0; i < stats::kForScriptsCount; ++i) {
        const enums::Value& id = stats::kForScripts[i].stat;
        float v = 0;
        if (id.usable() && stat(pawn, id, v)) {
            out.value[i] = v;
            out.known |= 1u << i;
        }
    }
    out.has_barrier = modifiers::barrier(pawn, out.barrier);
}

void refresh(const Hero& h, HeroValues& out) {
    out.pawn = h.handle;
    out.n = 0;
    const uintptr_t pawn = ents::from_handle(h.handle);
    const uintptr_t controller = pawn ? ents::from_handle(mem::rv<uint32_t>(pawn + fields::pawn::controller)) : 0;
    for (const abilities::Slot& sl : h.slot) {
        AbilityValues& a = out.ability[out.n];
        const uint32_t id = sl.kit ? ability_id(sl.kit->id) : 0;
        if (const uintptr_t ability = sl.handle ? ents::from_handle(sl.handle) : 0) {
            collect(ability, a);
            a.id = id;
            a.pawn = h.handle;
        } else if (id && pawn) {
            collect(pawn, controller, id, a);
        } else continue;
        if (a.n) ++out.n;
    }
}

void build(game::Command&) {
    const double t = now();
    const bool values = t - g_wanted.load(std::memory_order_relaxed) <= 1;
    const bool hero_stats = t - g_stats_wanted.load(std::memory_order_relaxed) <= 1;
    if (!values && !hero_stats) return;
    const World& w = world::for_command();
    if (w.heroes > 0) {
        const int i = g_next_hero++ % w.heroes;
        if (values) refresh(w.hero[i], g_heroes[i]);
        if (hero_stats) refresh_stats(w.hero[i], g_stats[i]);
    }
    if (t < g_next_publish) return;
    g_next_publish = t + .25;
    Snapshot& s = g_snapshot.back();
    s.n = 0;
    s.heroes = 0;
    for (int i = 0; i < w.heroes; ++i) {
        // Not refreshed since this hero took the place: left out.
        const HeroValues& hv = g_heroes[i];
        if (values && hv.pawn == w.hero[i].handle)
            for (int k = 0; k < hv.n && s.n < kSnapAbilities; ++k) s.ability[s.n++] = hv.ability[k];
        if (hero_stats && g_stats[i].pawn == w.hero[i].handle && s.heroes < kSnapHeroes) s.hero[s.heroes++] = g_stats[i];
    }
    s.time = t;
    g_snapshot.publish();
}
GK_SUBSCRIBE(game::on_command, build, ev::order::late);

} // namespace

void want() { g_wanted.store(now(), std::memory_order_relaxed); }
void want_stats() { g_stats_wanted.store(now(), std::memory_order_relaxed); }
const Snapshot& for_scripts() { return g_snapshot.acquire(); }
void publish(const Snapshot& s) {
    g_snapshot.back() = s;
    g_snapshot.publish();
}

} // namespace gk::game::properties
