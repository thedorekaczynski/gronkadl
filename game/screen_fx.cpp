#include "game/screen_fx.h"
#include "core/log.h"
#include "game/entities.h"
#include "game/enums.h"
#include "game/fields.h"
#include "game/modifiers.h"
#include "game/particles.h"
#include "game/properties.h"
#include "game/schema.h"
#include "game/states.h"
#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

namespace gk::game::screen_fx {
namespace {
namespace f = fields;
using schema::Offset;

// ---- the VData path to each name ----
Offset drifter_target{"CAbility_Drifter_Darkness_VData", "m_TargetModifier", 0x10A8};
Offset victim_particle{"CModifier_Drifter_Darkness_Target_VData", "m_VictimParticleEffect", 0x7F0};
Offset snowblind_whiteout{"CCitadel_Item_SnowblindVData", "m_WhiteoutModifier", 0x11B8};
Offset whiteout_centre{"CCitadel_Modifier_Snowblind_WhiteoutVData", "m_CenterScreenParticle", 0x798};
Offset truce_modifier{"CCitadel_Item_ChristmasTruceVData", "m_TruceModifier", 0x11B8};
Offset truce_snowball{"CCitadel_Modifier_ChristmasTruceVData", "m_SnowballHitModifier", 0x7A0};
Offset cosmetic_snowball{"CCitadel_CosmeticAbility_Snowball_VData", "m_SnowballModifier", 0x11C0};
Offset screen_particle{"CModifierVData", "m_strScreenParticleEffect", 0x210};

// PostProcState_, the post-process controller's states.
enums::Value blinded{"PostProcState_", "Blinded", 3};

// A CEmbeddedSubclass field: a pointer to its own vtable, then the VData it
// holds (the default constructor writes the first and zeroes the second).
constexpr int kEmbeddedVData = 8;
// A CResourceName's text, the game's CBufferString read (client.dll, every
// reader of a particle's name): flags at +4, the text at +8, inside the
// field when kInline is set, else behind a pointer there; no text when the
// capacity bits are 0.
constexpr int kTextFlags = 4, kText = 8;
constexpr uint32_t kInline = 0x40000000u, kCapacity = 0x3FFFFFFFu;
constexpr size_t kPathMax = 256;

enum Effect : uint8_t { Darkness, Whiteout };

struct Hop {
    const Offset* field;
    const char* cls;   // the VData class it leads to; null: any VData
};
struct Target {
    Effect effect;
    const char* ability;   // its VData block, by name
    const char* cls;       // that VData's class
    Hop hops[2];
    int nhops;
    const Offset* name;
    // The generated table's row whose path the name must read as.
    const char* row_ability;
    const char* row_field;
};

const Target kTargets[] = {
    {Darkness, "drifter_darkness", "CAbility_Drifter_Darkness_VData",
     {{&drifter_target, "CModifier_Drifter_Darkness_Target_VData"}}, 1, &victim_particle,
     "drifter_darkness", "m_TargetModifier.m_VictimParticleEffect"},
    {Whiteout, "upgrade_snowblind", "CCitadel_Item_SnowblindVData",
     {{&snowblind_whiteout, "CCitadel_Modifier_Snowblind_WhiteoutVData"}}, 1, &screen_particle,
     "upgrade_snowblind", "m_WhiteoutModifier.m_strScreenParticleEffect"},
    {Whiteout, "upgrade_snowblind", "CCitadel_Item_SnowblindVData",
     {{&snowblind_whiteout, "CCitadel_Modifier_Snowblind_WhiteoutVData"}}, 1, &whiteout_centre,
     "upgrade_snowblind", "m_WhiteoutModifier.m_CenterScreenParticle"},
    {Whiteout, "upgrade_christmas_truce", "CCitadel_Item_ChristmasTruceVData",
     {{&truce_modifier, "CCitadel_Modifier_ChristmasTruceVData"}, {&truce_snowball, nullptr}}, 2, &screen_particle,
     "upgrade_christmas_truce", "m_TruceModifier.m_SnowballHitModifier.m_strScreenParticleEffect"},
    // The seasonal snowball every hero may throw: the same particle as the
    // Truce's hit (abilities.vdata, its m_SnowballModifier). The generated
    // table lists heroes' kits and shop items, so its path comes from the
    // Truce's row.
    {Whiteout, "cosmetic_ability_snowball", "CCitadel_CosmeticAbility_Snowball_VData",
     {{&cosmetic_snowball, nullptr}}, 1, &screen_particle,
     "upgrade_christmas_truce", "m_TruceModifier.m_SnowballHitModifier.m_strScreenParticleEffect"},
};

std::atomic<bool> g_darkness{false}, g_whiteout{false};
std::atomic<uint32_t> g_local{0};
std::atomic<long> g_panel_calls{0}, g_panel_hidden{0}, g_pp_calls{0}, g_pp_ended{0};
std::atomic<bool> g_panel_hooked{false}, g_pp_hooked{false}, g_looked{false};
std::atomic<int> g_blanked{0}, g_absent{0}, g_other{0};

struct Patch {
    uintptr_t at = 0;   // the name's first character
    char was = 0;
    Effect effect = Darkness;
};
std::mutex g_mu;
std::vector<Patch> g_patches;   // under g_mu
double g_next = 0;              // the game thread's

void say(char (&to)[192], const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    vsnprintf(to, sizeof to, fmt, a);
    va_end(a);
}

constexpr size_t kBodyMax = 0x4000;
constexpr int kRegisterCall = 32;   // a registered function's lea to its call
constexpr int kSlots = 96;

bool body(mem::Module m, uintptr_t fn, std::vector<uint8_t>& out) {
    const size_t n = mem::function_size(m, fn);
    if (!n || n > kBodyMax) return false;
    out.resize(n);
    return mem::read(fn, out.data(), n);
}

int32_t i32(const std::vector<uint8_t>& b, size_t at) {
    int32_t v;
    std::memcpy(&v, &b[at], 4);
    return v;
}

// Whether the code at `fn` loads the address `target` (lea r64,[rip+disp32]).
bool loads(uintptr_t fn, const std::vector<uint8_t>& b, uintptr_t target) {
    for (size_t p = 0; p + 7 <= b.size(); ++p) {
        if ((b[p] & 0xFB) != 0x48 || b[p + 1] != 0x8D || (b[p + 2] & 0xC7) != 0x05) continue;
        if (fn + p + 7 + (intptr_t)i32(b, p + 3) == target) return true;
    }
    return false;
}

// A byte pattern in a body; -1 is any byte. The offset of its only match, or
// -1 when it matches no times or more than once.
int find_one(const std::vector<uint8_t>& b, std::initializer_list<int> pat) {
    const size_t n = pat.size();
    int at = -1;
    for (size_t p = 0; p + n <= b.size(); ++p) {
        size_t i = 0;
        for (const int v : pat) {
            if (v >= 0 && b[p + i] != (uint8_t)v) break;
            ++i;
        }
        if (i != n) continue;
        if (at >= 0) return -1;
        at = (int)p;
    }
    return at;
}

bool vdata_class(uintptr_t vd, const char* cls) {
    if (vd < 0x10000) return false;
    const char* name = mem::rtti_name(vd);
    if (!name) return false;
    return cls ? std::strcmp(name, cls) == 0 : std::strstr(name, "VData") != nullptr;
}

const char* expected_path(const Target& t) {
    int n = 0;
    const particles::Named* rows = particles::table(n);
    for (int i = 0; i < n; ++i)
        if (!std::strcmp(rows[i].ability, t.row_ability) && !std::strcmp(rows[i].field, t.row_field)) return rows[i].path;
    return nullptr;
}

// The name field of `t`, or 0 with `absent` set when this build lacks a step.
uintptr_t name_field(const Target& t, bool& absent) {
    absent = true;
    if (!t.name->usable()) return 0;
    const uint32_t id = properties::ability_id(t.ability);
    uintptr_t vd = properties::vdata_by_id(id);
    if (!vdata_class(vd, t.cls)) return 0;
    for (int i = 0; i < t.nhops; ++i) {
        if (!t.hops[i].field->usable()) return 0;
        vd = mem::rv<uintptr_t>(vd + t.hops[i].field->get() + kEmbeddedVData);
        if (!vdata_class(vd, t.hops[i].cls)) return 0;
    }
    absent = false;
    return vd + t.name->get();
}

bool wanted(Effect e) { return e == Darkness ? g_darkness.load() : g_whiteout.load(); }

bool patched(uintptr_t at) {
    for (const Patch& p : g_patches)
        if (p.at == at) return true;
    return false;
}

// Puts back the patches `keep` says no to. Under g_mu.
int put_back_where(bool (*drop)(const Patch&)) {
    int n = 0;
    for (size_t i = 0; i < g_patches.size();) {
        const Patch p = g_patches[i];
        if (!drop(p)) {
            ++i;
            continue;
        }
        char now = 1;
        // Only a byte still as we left it goes back: anything else is the
        // game's own since.
        if (mem::read(p.at, &now, 1) && now == 0 && mem::write(p.at, &p.was, 1)) ++n;
        g_patches.erase(g_patches.begin() + (ptrdiff_t)i);
    }
    return n;
}

} // namespace

// ---- the whiteout panel ----

Panel locate_whiteout(mem::Module m) {
    Panel out;
    if (!m) { say(out.why, "no client.dll"); return out; }
    const uintptr_t vt = mem::rtti_vtable(m, ".?AVCCitadel_Hud_ScreenEffect_Whiteout@@", 0);
    if (!vt) { say(out.why, "no CCitadel_Hud_ScreenEffect_Whiteout in client.dll"); return out; }
    const uintptr_t name = mem::find_string(m, "whiteout_strength");
    if (!name) { say(out.why, "no \"whiteout_strength\" in client.dll"); return out; }
    uintptr_t refs[16];
    const int nrefs = std::min(mem::lea_refs(m, vt, refs, 16), 16);
    if (!nrefs) { say(out.why, "no code loads CCitadel_Hud_ScreenEffect_Whiteout's vtable"); return out; }
    uintptr_t seen[16]{}, hit = 0;
    int nseen = 0, hits = 0, looked = 0;
    std::vector<uint8_t> b, tb;
    for (int r = 0; r < nrefs; ++r) {
        const uintptr_t fn = mem::function_start(m, refs[r]);
        if (!fn || !body(m, fn, b)) continue;
        // Each function it registers: lea rdx,[rip+fn] with a call close behind.
        for (size_t p = 0; p + 7 <= b.size(); ++p) {
            if (b[p] != 0x48 || b[p + 1] != 0x8D || b[p + 2] != 0x15) continue;
            bool call = false;
            for (size_t q = p + 7; q < b.size() && q < p + 7 + kRegisterCall; ++q) call |= b[q] == 0xE8;
            if (!call) continue;
            const uintptr_t target = fn + p + 7 + (intptr_t)i32(b, p + 3);
            bool dup = false;
            for (int i = 0; i < nseen; ++i) dup |= seen[i] == target;
            if (dup || nseen == 16) continue;
            seen[nseen++] = target;
            if (mem::function_start(m, target) != target || !body(m, target, tb)) continue;
            ++looked;
            if (!loads(target, tb, name)) continue;
            if (++hits == 1) hit = target;
        }
    }
    if (!hits) {
        say(out.why, "none of the %d functions the whiteout panel registers names whiteout_strength", looked);
        return out;
    }
    if (hits > 1) {
        say(out.why, "%d functions the whiteout panel registers name whiteout_strength: ambiguous code isn't hooked",
            hits);
        return out;
    }
    out.update = hit;
    say(out.why, "client+0x%llX, of %d it registers", (unsigned long long)(hit - m.base), looked);
    return out;
}

// ---- the post-process controller ----

Controller locate_post_process(mem::Module m) {
    Controller out;
    if (!m) { say(out.why, "no client.dll"); return out; }
    const uintptr_t vt = mem::rtti_vtable(m, ".?AVCCitadelPostProcessingController@@", 0);
    if (!vt) { say(out.why, "no CCitadelPostProcessingController in client.dll"); return out; }
    std::vector<uint8_t> b;
    int hits = 0, looked = 0;
    for (int s = 0; s < kSlots; ++s) {
        const uintptr_t fn = mem::image_address(m, mem::rv<uintptr_t>(vt + (uintptr_t)s * 8));
        if (!fn || !mem::is_code(m, fn)) break;
        if (mem::function_start(m, fn) != fn || !body(m, fn, b)) continue;
        ++looked;
        // add rbx,table / mov r13d,states: the walk over every state's record.
        const int walk = find_one(b, {0x48, 0x83, 0xC3, -1, 0x41, 0xBD, -1, -1, -1, -1});
        // movsxd rcx,[rbx]: a record starts with its entries' count.
        const int count = find_one(b, {0x48, 0x63, 0x0B});
        const int data = find_one(b, {0x4C, 0x8B, 0x7B, -1});                  // mov r15,[rbx+data]
        const int end = find_one(b, {0xF3, 0x41, 0x0F, 0x10, 0x47, -1});        // movss xmm0,[r15+end]
        const int owner = find_one(b, {0x45, 0x39, 0x67, -1});                  // cmp [r15+owner],r12d
        // The three cursors stepping back one entry each.
        const int step = find_one(b, {0x48, 0x83, 0xEE, -1, 0x48, 0x83, 0xED, -1, 0x49, 0x83, 0xEE, -1});
        const int next = find_one(b, {0x48, 0x83, 0xC3, -1, 0x49, 0x83, 0xED, 0x01});   // add rbx,record; sub r13,1
        if (walk < 0 || count < 0 || data < 0 || end < 0 || owner < 0 || step < 0 || next < 0) continue;
        if (b[step + 3] != b[step + 7] || b[step + 3] != b[step + 11]) continue;
        Controller c;
        c.update = fn;
        c.slot = s;
        c.table = b[walk + 3];
        c.states = i32(b, walk + 6);
        c.record = b[next + 3];
        c.data = b[data + 3];
        c.entry = b[step + 3];
        c.end = b[end + 5];
        c.owner = b[owner + 3];
        if (c.states < 1 || c.states > 16 || c.record < 16 || c.data <= 0 || c.data + 8 > c.record ||
            c.entry < 12 || c.end + 4 > c.entry || c.owner + 4 > c.entry || c.end == c.owner)
            continue;
        if (++hits == 1) out = c;
    }
    if (!hits) {
        say(out.why, "no slot of the %d in CCitadelPostProcessingController's vtable walks its states", looked);
        return out;
    }
    if (hits > 1) {
        out = Controller{};
        say(out.why, "%d slots of the %d walk its states: ambiguous code isn't hooked", hits, looked);
        return out;
    }
    say(out.why, "client+0x%llX, slot %d; %d states from +0x%X, 0x%X each; entries 0x%X, end +%d, pawn +%d",
        (unsigned long long)(out.update - m.base), out.slot, out.states, out.table, out.record, out.entry, out.end,
        out.owner);
    return out;
}

// ---- what is asked for ----

void want(bool darkness, bool whiteout) {
    g_darkness.store(darkness);
    g_whiteout.store(whiteout);
}
bool wants_darkness() { return g_darkness.load(); }
bool wants_whiteout() { return g_whiteout.load(); }
void set_local(uint32_t pawn_handle) { g_local.store(pawn_handle); }

// ---- the game's main thread ----

int before_post_process(uintptr_t controller, const Controller& c) {
    if (!g_darkness.load(std::memory_order_relaxed) || controller < 0x10000 || !c) return 0;
    const uint32_t me = g_local.load(std::memory_order_relaxed);
    const int state = blinded.get();
    if (!me || !blinded.usable() || state < 0 || state >= c.states) return 0;
    const uintptr_t rec = controller + (uintptr_t)c.table + (uintptr_t)state * (uintptr_t)c.record;
    int count = 0;
    uintptr_t data = 0;
    if (!mem::read(rec, &count, sizeof count) || count <= 0 || count > 64) return 0;
    if (!mem::read(rec + c.data, &data, sizeof data) || data < 0x10000) return 0;
    // Only while Eternal Night holds you: another source of Blinded stays.
    const uintptr_t pawn = ents::from_handle(me);
    if (!pawn || modifiers::has(pawn, "CModifier_Drifter_Darkness_Target") != 1) return 0;
    int ended = 0;
    for (int i = 0; i < count; ++i) {
        const uintptr_t e = data + (uintptr_t)i * (uintptr_t)c.entry;
        uint32_t owner = 0;
        float end = 0;
        if (!mem::read(e + c.owner, &owner, sizeof owner) || owner != me) continue;
        if (!mem::read(e + c.end, &end, sizeof end) || !(end > 0)) continue;
        // Now is later than 0: the update drops the entry and the colour
        // table's weight falls to 0 with it.
        const float zero = 0;
        if (mem::write(e + c.end, &zero, sizeof zero)) ++ended;
    }
    return ended;
}

Masked hide_whiteout() {
    Masked m;
    if (!g_whiteout.load(std::memory_order_relaxed)) return m;
    const int state = states::screen_whiteout.get();
    const int words = modifiers::words();
    if (!states::screen_whiteout.usable() || state < 0 || state >= words * 32) return m;
    const uintptr_t pawn = ents::from_handle(g_local.load(std::memory_order_relaxed));
    if (!pawn) return m;
    const uintptr_t prop = mem::rv<uintptr_t>(pawn + f::entity::modifier_prop);
    if (prop < 0x10000 || ents::from_handle(mem::rv<uint32_t>(prop + f::modifier_prop::owner)) != pawn) return m;
    const int w = state >> 5;
    const uint32_t bit = 1u << (state & 31);
    const uintptr_t en = prop + f::modifier_prop::enabled + (uintptr_t)w * 4;
    const uintptr_t pr = prop + f::modifier_prop::predicted + (uintptr_t)w * 4;
    uint32_t e = 0, p = 0;
    if (!mem::read(en, &e, 4) || !mem::read(pr, &p, 4) || !((e | p) & bit)) return m;
    m.prop = prop;
    m.word = w;
    m.bit = bit;
    if (e & bit) {
        const uint32_t v = e & ~bit;
        m.enabled = mem::write(en, &v, 4);
    }
    if (p & bit) {
        const uint32_t v = p & ~bit;
        m.predicted = mem::write(pr, &v, 4);
    }
    return m;
}

void restore(const Masked& m) {
    if (!m.active()) return;
    const auto put = [&](uintptr_t at, bool was) {
        uint32_t v = 0;
        if (!was || !mem::read(at, &v, 4)) return;
        v |= m.bit;
        mem::write(at, &v, 4);
    };
    put(m.prop + f::modifier_prop::enabled + (uintptr_t)m.word * 4, m.enabled);
    put(m.prop + f::modifier_prop::predicted + (uintptr_t)m.word * 4, m.predicted);
}

// ---- the particles' names ----

Names particles(double now, bool force) {
    Names out;
    if (!force && now < g_next) return out;
    g_next = now + 1;
    std::lock_guard lock(g_mu);
    put_back_where([](const Patch& p) { return !wanted(p.effect); });
    for (const Target& t : kTargets) {
        if (!wanted(t.effect)) continue;
        bool absent = false;
        const uintptr_t field = name_field(t, absent);
        if (!field) {
            ++out.absent;
            continue;
        }
        const uintptr_t at = name_text(field);
        if (at && patched(at)) {
            ++out.blanked;
            continue;
        }
        const char* path = expected_path(t);
        char text[kPathMax]{};
        if (!path || !at || !mem::read(at, text, sizeof text - 1) || std::strcmp(text, path) != 0) {
            ++out.other;
            continue;
        }
        const char zero = 0;
        if (!mem::write(at, &zero, 1)) {
            ++out.other;
            continue;
        }
        g_patches.push_back({at, text[0], t.effect});
        ++out.blanked;
        GK_INFO("[screen] blanked %s's %s (%s)", t.ability, t.row_field, path);
    }
    g_blanked = out.blanked;
    g_absent = out.absent;
    g_other = out.other;
    return out;
}

int put_back() {
    std::lock_guard lock(g_mu);
    const int n = put_back_where([](const Patch&) { return true; });
    if (n) GK_INFO("[screen] put back %d particle names", n);
    return n;
}

uintptr_t name_text(uintptr_t field) {
    uint32_t flags = 0;
    if (!field || !mem::read(field + kTextFlags, &flags, sizeof flags)) return 0;
    if (flags & kInline) return field + kText;
    if (!(flags & kCapacity)) return 0;
    const uintptr_t p = mem::rv<uintptr_t>(field + kText);
    return p >= 0x10000 ? p : 0;
}

int unlisted(char (&why)[192]) {
    int n = 0;
    why[0] = 0;
    for (const Target& t : kTargets) {
        if (expected_path(t)) continue;
        if (!n++) say(why, "no row for %s's %s", t.row_ability, t.row_field);
    }
    return n;
}

Counts counts() {
    Counts c;
    c.panel_calls = g_panel_calls.load();
    c.panel_hidden = g_panel_hidden.load();
    c.pp_calls = g_pp_calls.load();
    c.pp_ended = g_pp_ended.load();
    c.looked = g_looked.load();
    c.panel_hooked = g_panel_hooked.load();
    c.pp_hooked = g_pp_hooked.load();
    c.names = {g_blanked.load(), g_absent.load(), g_other.load()};
    return c;
}
void set_hooked(bool panel, bool post_process) {
    g_panel_hooked = panel;
    g_pp_hooked = post_process;
    g_looked = true;
}
void count_panel(bool hidden) {
    ++g_panel_calls;
    if (hidden) ++g_panel_hidden;
}
void count_post_process(int ended) {
    ++g_pp_calls;
    g_pp_ended += ended;
}

} // namespace gk::game::screen_fx
