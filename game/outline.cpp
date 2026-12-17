#include "game/outline.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace gk::game::outline {
namespace {

constexpr const char* kEnemiesVar = "citadel_player_outline_enemies";

int32_t i32_at(const uint8_t* p) {
    int32_t v;
    memcpy(&v, p, 4);
    return v;
}

uint8_t byte_of(float v) { return (uint8_t)std::clamp((int)(v * 255.f + .5f), 0, 255); }

} // namespace

uint32_t pack(Color c) {
    return (uint32_t)byte_of(c.r) | (uint32_t)byte_of(c.g) << 8 | (uint32_t)byte_of(c.b) << 16 |
           (uint32_t)byte_of(c.a) << 24;
}

Found locate(mem::Module m) {
    Found f;
    auto fail = [&](const char* fmt, auto... a) {
        snprintf(f.why, sizeof f.why, fmt, a...);
        f.decide = f.caller = 0;
        return f;
    };
    if (!m) return fail("client.dll isn't loaded");
    const uintptr_t name = mem::find_string(m, kEnemiesVar);
    if (!name) return fail("the name %s isn't in client.dll", kEnemiesVar);
    // Its registration: lea rdx, name; lea rcx, the variable.
    uintptr_t refs[8];
    const int nr = std::min(mem::lea_refs(m, name, refs, 8), 8);
    uintptr_t var = 0;
    for (int i = 0; i < nr; ++i) {
        uint8_t b[24];
        if (!mem::read(refs[i], b, sizeof b) || b[1] != 0x8D || b[2] != 0x15) continue;
        for (int k = 7; k + 7 <= (int)sizeof b; ++k)
            if ((b[k] == 0x48 || b[k] == 0x4C) && b[k + 1] == 0x8D && b[k + 2] == 0x0D) {
                const uintptr_t v = refs[i] + k + 7 + i32_at(b + k + 3);
                if (var && var != v) return fail("%s is registered into two variables", kEnemiesVar);
                var = v;
                break;
            }
    }
    if (!var) return fail("no code registers %s", kEnemiesVar);
    // The one function that reads its value (the pointer at +8).
    uintptr_t loads[8];
    const int nl = std::min(mem::load_refs(m, var + 8, loads, 8), 8);
    uintptr_t decide = 0;
    for (int i = 0; i < nl; ++i) {
        const uintptr_t fn = mem::function_start(m, loads[i]);
        if (!fn) continue;
        if (decide && decide != fn) return fail("more than one function reads %s", kEnemiesVar);
        decide = fn;
    }
    if (!decide) return fail("nothing reads %s", kEnemiesVar);
    // Its one caller sets the width (4.0) and the fill (-1.0) just before.
    uintptr_t calls[4];
    const int nc = mem::call_refs(m, decide, calls, 4);
    if (nc != 1) return fail("the outline decision has %d callers, not one", nc);
    uint8_t before[0x30];
    if (!mem::read(calls[0] - sizeof before, before, sizeof before))
        return fail("the outline decision's caller can't be read");
    static const uint8_t kFour[] = {0x00, 0x00, 0x80, 0x40}, kMinusOne[] = {0x00, 0x00, 0x80, 0xBF};
    const auto has = [&](const uint8_t* v) {
        return std::search(before, before + sizeof before, v, v + 4) != before + sizeof before;
    };
    if (!has(kFour) || !has(kMinusOne))
        return fail("the outline decision's caller doesn't set the width and fill defaults before it");
    f.decide = decide;
    f.caller = mem::function_start(m, calls[0]);
    snprintf(f.why, sizeof f.why, "outline decision at +0x%llX (reads %s), called from +0x%llX",
             (unsigned long long)(decide - m.base), kEnemiesVar, (unsigned long long)(calls[0] - m.base));
    return f;
}

uintptr_t fill_slot(mem::Module m, char* why, size_t n) {
    constexpr const char* kFill = "materials/dev/glow_health_color.vmat";
    if (!m) return snprintf(why, n, "client.dll isn't loaded"), 0;
    const uintptr_t name = mem::find_string(m, kFill);
    if (!name) return snprintf(why, n, "the name %s isn't in client.dll", kFill), 0;
    uintptr_t refs[4];
    const int nr = mem::lea_refs(m, name, refs, 4);
    if (nr != 1) return snprintf(why, n, "%s is loaded %d times, not once", kFill, nr), 0;
    // lea rax,name; mov [entry],rax; lea rax,slot; mov [entry+0x10],rax
    uint8_t b[28];
    if (!mem::read(refs[0], b, sizeof b)) return snprintf(why, n, "the precache code can't be read"), 0;
    const auto is = [&](int at, uint8_t op) { return b[at] == 0x48 && b[at + 1] == op && b[at + 2] == 0x05; };
    if (!is(0, 0x8D) || !is(7, 0x89) || !is(14, 0x8D) || !is(21, 0x89))
        return snprintf(why, n, "the precache entry for %s isn't name, then slot", kFill), 0;
    const uintptr_t entry = refs[0] + 14 + i32_at(b + 10), slot = refs[0] + 21 + i32_at(b + 17),
                    entry2 = refs[0] + 28 + i32_at(b + 24);
    if (entry2 != entry + 0x10) return snprintf(why, n, "the precache entry for %s has another layout", kFill), 0;
    snprintf(why, n, "the fill material's slot at +0x%llX", (unsigned long long)(slot - m.base));
    return slot;
}

void fill_text(float alpha, char* out, size_t n) {
    alpha = std::clamp(alpha, 0.f, 1.f);
    snprintf(out, n,
             "<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d} "
             "format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->\n"
             "{\n"
             "\tshader = \"outline_buffer.vfx\"\n"
             "\tg_flBottomAlpha = %.3f\n"
             "\tg_flBottomScreenBrightness = %.3f\n"
             "\tg_flTopAlpha = 0.0\n"
             "\tg_flTopScreenBrightness = 0.5\n"
             "\tg_vBottomOverrideColor = [1.0, 1.0, 1.0, 0.0]\n"
             "\tg_vTopOverrideColor = [1.0, 1.0, 1.0, 0.0]\n"
             "}\n",
             alpha, 1.f - alpha);
}

namespace {
std::atomic<uintptr_t> g_slot{0};   // the slot, once found
uintptr_t g_theirs = 0;             // the game's handle, while ours is in
uintptr_t g_ours = 0;               // the last of ours put in
bool g_swapped = false;
std::atomic<bool> g_looked{false};
} // namespace

bool use_fill(uintptr_t handle) {
    if (!g_looked.exchange(true)) {
        char why[160];
        g_slot = fill_slot(mem::module("client.dll"), why, sizeof why);
    }
    const uintptr_t slot = g_slot.load();
    if (!slot) return false;
    if (!handle) {
        if (g_swapped) mem::wv(slot, g_theirs);
        g_swapped = false;
        g_ours = 0;
        return true;
    }
    const uintptr_t now = mem::rv<uintptr_t>(slot);
    if (!g_swapped) {
        if (!now) return false;   // not loaded yet
        g_theirs = now;
        g_swapped = true;
    } else if (now && now != handle && now != g_theirs && now != g_ours) {
        g_theirs = now;   // the game loaded its own again: that is the one to put back
    }
    if (now != handle) mem::wv(slot, handle);
    g_ours = handle;
    return true;
}

} // namespace gk::game::outline
