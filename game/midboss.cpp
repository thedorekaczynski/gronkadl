#include "game/midboss.h"
#include "core/log.h"
#include "core/mem.h"
#include "game/fields.h"
#include "game/vdata.h"
#include <windows.h>
#include <atomic>
#include <cstring>
#include <mutex>

namespace gk::game::midboss {
namespace {
void put_disp(uint8_t* at, int32_t v) { std::memcpy(at, &v, 4); }
} // namespace

// Every place that loads the base fraction into xmm1 and the Leading one
// into xmm0 from rbx (the order the threshold function uses); exactly one
// function may hold such a pair, and it must also load the Trailing one
// into xmm2.
uintptr_t find(mem::Module m, int base, int leading, int trailing, int* count) {
    // movss xmm1, [rbx+base]; movss xmm0, [rbx+leading]
    uint8_t pair[16] = {0xF3, 0x0F, 0x10, 0x8B, 0, 0, 0, 0, 0xF3, 0x0F, 0x10, 0x83, 0, 0, 0, 0};
    put_disp(pair + 4, base);
    put_disp(pair + 12, leading);
    // movss xmm2, [rbx+trailing]
    uint8_t trail[8] = {0xF3, 0x0F, 0x10, 0x93, 0, 0, 0, 0};
    put_disp(trail + 4, trailing);
    uintptr_t fn = 0;
    int found = 0;
    for (uintptr_t at = mem::find_bytes(m, pair, sizeof pair); at; at = mem::find_bytes(m, pair, sizeof pair, at + 1)) {
        const uintptr_t start = mem::function_start(m, at);
        const size_t n = start ? mem::function_size(m, start) : 0;
        if (!n || n > 0x200) continue;
        uint8_t body[0x200];
        if (!mem::read(start, body, n)) continue;
        bool has_trail = false;
        for (size_t i = 0; i + sizeof trail <= n && !has_trail; ++i) has_trail = !std::memcmp(body + i, trail, sizeof trail);
        if (!has_trail || start == fn) continue;
        if (++found == 1) fn = start;
    }
    if (count) *count = found;
    return found == 1 ? fn : 0;
}

namespace {

namespace f = fields::midboss;
using Threshold = float(__fastcall*)(uintptr_t vdata, int team);

std::once_flag g_once;
std::atomic<Threshold> g_fn{nullptr};

void locate() {
    const mem::Module m = mem::module("client.dll");
    if (!m || !f::roar_fraction.usable() || !f::roar_leading.usable() || !f::roar_trailing.usable()) {
        GK_INFO("[midboss] roar threshold: %s", !m ? "no client.dll" : "its VData fields aren't in the schema");
        return;
    }
    int count = 0;
    const uintptr_t fn = find(m, f::roar_fraction, f::roar_leading, f::roar_trailing, &count);
    if (!fn) {
        GK_INFO("[midboss] roar threshold: %d functions have its shape; not called", count);
        return;
    }
    GK_INFO("[midboss] roar threshold function at client.dll+0x%llX", (unsigned long long)(fn - m.base));
    g_fn.store(reinterpret_cast<Threshold>(fn));
}

// A fault inside the game's function (a VData that isn't what it seems)
// stays here: no answer, not a crash.
float guarded(Threshold fn, uintptr_t vd, int team) {
    __try {
        return fn(vd, team);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

} // namespace

bool located() {
    std::call_once(g_once, locate);
    return g_fn.load() != nullptr;
}

float roar_at(uintptr_t boss, int attacking_team) {
    if (!located() || attacking_team < 0 || attacking_team > 255) return -1;
    const uintptr_t vd = vdata::of(boss);
    const char* cls = vd ? mem::rtti_name(vd) : nullptr;
    if (!cls || !std::strstr(cls, "MidBoss")) return -1;
    const float v = guarded(g_fn.load(), vd, attacking_team);
    return v >= 0 && v <= 1 ? v : -1;
}

} // namespace gk::game::midboss
