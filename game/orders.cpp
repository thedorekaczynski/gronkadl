#include "game/orders.h"
#include "core/clock.h"
#include "core/log.h"
#include "game/abilities.h"
#include "game/command.h"
#include "game/engine.h"
#include "game/enums.h"
#include "game/fields.h"
#include "game/layout.h"
#include "game/world.h"
#include "platform/events.h"
#include "platform/snapshot.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <vector>

namespace gk::game::orders {
namespace {
namespace L = layout;
namespace a = fields::ability;

constexpr const char* kPrefix = "ECitadelAbilityOrder_";
enums::Value v_not_learned{kPrefix, "Invalid_NotLearned", 4};
enums::Value v_no_charges{kPrefix, "Invalid_NoCharges", 7};
enums::Value v_max{kPrefix, "Max", 67};

std::atomic<uintptr_t> g_fn{0};
std::atomic<int> g_slot{-1};
std::atomic<bool> g_searched{false};
char g_status[192] = "not looked for yet";

void say(char (&to)[192], const char* fmt, ...) {
    va_list v;
    va_start(v, fmt);
    vsnprintf(to, sizeof to, fmt, v);
    va_end(v);
}

// `mov eax, imm32` with this value.
bool returns(const std::vector<uint8_t>& b, int code) {
    for (size_t p = 0; p + 5 <= b.size(); ++p) {
        if (b[p] != 0xB8) continue;
        int32_t v;
        std::memcpy(&v, &b[p + 1], 4);
        if (v == code) return true;
    }
    return false;
}

uintptr_t rel(mem::Module m, uintptr_t at) { return at - m.base; }

// The check's slot in C_CitadelBaseAbility's vtable: the one entry that is
// the check itself or a single `jmp rel32` to it. The vtable ends at its
// first entry that isn't code.
int virtual_slot(mem::Module m, uintptr_t fn, int& matches) {
    matches = 0;
    const uintptr_t vt = mem::rtti_vtable(m, ".?AVC_CitadelBaseAbility@@", 0);
    if (!vt) return -1;
    int slot = -1;
    for (int i = 0; i < L::kOrdersSlotsMax; ++i) {
        uintptr_t stored = 0;
        if (!mem::read(vt + 8ull * i, &stored, sizeof stored)) break;
        const uintptr_t at = mem::image_address(m, stored);
        if (!at || !mem::is_code(m, at)) break;
        uintptr_t target = at;
        uint8_t b[5];
        if (mem::read(at, b, sizeof b) && b[0] == 0xE9) {
            int32_t d;
            std::memcpy(&d, b + 1, 4);
            target = at + 5 + (intptr_t)d;
        }
        if (target == fn && matches++ == 0) slot = i;
    }
    return matches == 1 ? slot : -1;
}
} // namespace

Shape shape() {
    Shape s;
    s.upgrade_info = a::upgrade_info.get() + L::kOrdersTrainedAt;
    s.in_cast_delay = a::in_cast_delay.get();
    s.toggle = a::toggle_state.get();
    s.slot = a::slot.get();
    s.post_cast_end = a::post_cast_end.get();
    s.not_learned = v_not_learned.get();
    s.no_charges = v_no_charges.get();
    return s;
}

Found locate(mem::Module m, const Shape& s) {
    Found out;
    if (!m || s.post_cast_end <= 0) {
        say(out.why, "no image or no field offsets");
        return out;
    }
    // Every function the post-cast delay's displacement appears in.
    char ida[16];
    const int d = s.post_cast_end;
    snprintf(ida, sizeof ida, "%02X %02X %02X %02X", d & 0xFF, (d >> 8) & 0xFF, (d >> 16) & 0xFF, (d >> 24) & 0xFF);
    uintptr_t hits[L::kOrdersReadsMax];
    const int n_hits = std::min(mem::scan_all(m, ida, hits, L::kOrdersReadsMax), L::kOrdersReadsMax);
    std::vector<uintptr_t> fns;
    for (int i = 0; i < n_hits; ++i) {
        const uintptr_t fn = mem::function_start(m, hits[i]);
        if (fn && std::find(fns.begin(), fns.end(), fn) == fns.end()) fns.push_back(fn);
    }
    // The one that reads every field of the check and returns both reasons.
    std::vector<uintptr_t> matches;
    std::vector<uint8_t> body;
    for (uintptr_t fn : fns) {
        const size_t size = mem::function_size(m, fn);
        if (!size || size > L::kOrdersBodyMax) continue;
        body.resize(size);
        if (!mem::read(fn, body.data(), size)) continue;
        const uint8_t* b = body.data();
        if (!mem::reads_disp(b, size, s.post_cast_end) || !mem::reads_disp(b, size, s.in_cast_delay) ||
            !mem::reads_disp(b, size, s.toggle) || !mem::reads_disp(b, size, s.slot) ||
            !mem::reads_disp(b, size, s.upgrade_info))
            continue;
        if (!returns(body, s.not_learned) || !returns(body, s.no_charges)) continue;
        matches.push_back(fn);
    }
    if (matches.size() != 1) {
        say(out.why,
            matches.empty() ? "none of the %zu functions that read the post-cast delay checks a cast"
                            : "%zu functions check a cast the same way: ambiguous",
            matches.empty() ? fns.size() : matches.size());
        return out;
    }
    out.fn = matches[0];
    int slots = 0;
    out.slot = virtual_slot(m, out.fn, slots);
    if (out.slot >= 0)
        say(out.why, "client+0x%llX, virtual slot %d", (unsigned long long)rel(m, out.fn), out.slot);
    else
        say(out.why, "client+0x%llX; %s, so each class's own rules are left out", (unsigned long long)rel(m, out.fn),
            slots ? "several vtable slots lead to it" : "no vtable slot of C_CitadelBaseAbility leads to it");
    return out;
}

void find(mem::Module m) {
    if (g_searched.load()) return;
    if (!a::upgrade_info.usable() || !a::in_cast_delay.usable() || !a::toggle_state.usable() || !a::slot.usable() ||
        !a::post_cast_end.usable() || !v_not_learned.usable() || !v_no_charges.usable() || !v_max.usable()) {
        say(g_status, "the ability's fields or the order reasons aren't in the game");
        GK_WARN("[orders] not used: %s. Readiness comes from the cooldown and charges alone.", g_status);
        g_searched = true;
        return;
    }
    const Found f = locate(m, shape());
    std::memcpy(g_status, f.why, sizeof g_status);
    if (f) {
        g_slot.store(f.slot, std::memory_order_relaxed);
        g_fn.store(f.fn, std::memory_order_release);
        if (f.slot >= 0) GK_INFO("[orders] the cast check: %s", f.why);
        else GK_WARN("[orders] the cast check: %s", f.why);
    } else GK_WARN("[orders] not used: %s. Readiness comes from the cooldown and charges alone.", f.why);
    g_searched = true;
}

namespace {
std::atomic<double> g_wanted{-10};
Triple<Yours> g_yours;
double g_next_publish = 0;

void publish_yours(game::Command&) {
    const double t = now();
    if (t - g_wanted.load(std::memory_order_relaxed) > 1 || t < g_next_publish) return;
    g_next_publish = t + .25;
    Yours& y = g_yours.back();
    y = {};
    const World& w = world::for_command();
    abilities::Slot slots[4];
    if (w.local.entity && abilities::signature(w.local.entity, slots))
        for (int s = 0; s < 4; ++s) {
            y.handle[s] = slots[s].handle;
            y.code[s] = slots[s].entity ? check(slots[s].entity) : kUnknown;
        }
    y.time = t;
    g_yours.publish();
}
GK_SUBSCRIBE(game::on_command, publish_yours, ev::order::late);
} // namespace

void want() { g_wanted.store(now(), std::memory_order_relaxed); }
const Yours& for_scripts() { return g_yours.acquire(); }

bool searched() { return g_searched.load(); }
bool usable() { return g_fn.load(std::memory_order_acquire) != 0; }
const char* status() { return g_status; }

int check(uintptr_t ability) {
    const uintptr_t fn = g_fn.load(std::memory_order_acquire);
    if (!fn || ability < 0x10000) return kUnknown;
    void* r = nullptr;
    const int slot = g_slot.load(std::memory_order_relaxed);
    if (slot >= 0) {
        // Through its own vtable, so its class's rules come first; only on
        // an ability, as anything else's slot is some other function.
        if (!mem::rtti_is(ability, "C_CitadelBaseAbility")) return kUnknown;
        if (!engine::vcall((void*)ability, slot, nullptr, nullptr, &r)) return kUnknown;
    } else if (!engine::call3(fn, (void*)ability, nullptr, nullptr, &r)) return kUnknown;
    const int code = (int)(uint32_t)(uintptr_t)r;   // an enum: eax
    return code >= 0 && code < v_max.get() ? code : kUnknown;
}

const char* name(int code) {
    if (code < 0) return nullptr;
    const char* n = enums::name(kPrefix, code);
    if (!n) return nullptr;
    return std::strncmp(n, "Invalid_", 8) == 0 ? n + 8 : n;
}

const char* words(int code, char* out, size_t n) {
    if (!out || !n) return "";
    if (code == kSuccess) { snprintf(out, n, "ready"); return out; }
    return words_of(name(code), out, n);
}

const char* words_of(const char* game, char* out, size_t n) {
    if (!out || !n) return "";
    if (!game) { snprintf(out, n, "unknown"); return out; }
    if (!std::strcmp(game, "Success")) { snprintf(out, n, "ready"); return out; }
    if (!std::strncmp(game, "Invalid_", 8)) game += 8;
    // The game's name split at its capitals and underscores: "InCooldown"
    // is "in cooldown".
    size_t w = 0;
    for (const char* p = game; *p && w + 2 < n; ++p) {
        const char c = *p;
        if (c == '_') { if (w && out[w - 1] != ' ') out[w++] = ' '; continue; }
        if (std::isupper((unsigned char)c) && w && out[w - 1] != ' ') out[w++] = ' ';
        out[w++] = (char)std::tolower((unsigned char)c);
    }
    out[w] = 0;
    return out;
}

} // namespace gk::game::orders
