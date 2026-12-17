#include "game/spread.h"
#include "core/log.h"
#include "game/engine.h"
#include "game/fields.h"
#include "game/layout.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <vector>

namespace gk::game::spread {
namespace {
namespace L = layout;
namespace w = fields::weapon;
namespace wi = fields::weapon_info;

std::atomic<uintptr_t> g_fn{0};
std::atomic<bool> g_searched{false};
char g_status[192] = "not looked for yet";

void say(char (&to)[192], const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    vsnprintf(to, sizeof to, fmt, a);
    va_end(a);
}

// An SSE scalar op on memory: F3, an optional REX, 0F, the opcode, a ModRM
// with mod 10, a SIB without an index when the ModRM asks for one, disp32.
struct Op {
    uint8_t code = 0;
    int reg = 0, base = 0;
    int32_t disp = 0;
    int len = 0;
};
bool sse_mem(const uint8_t* b, size_t n, Op& o) {
    if (n < 8 || b[0] != 0xF3) return false;
    size_t p = 1;
    uint8_t rex = 0;
    if ((b[p] & 0xF0) == 0x40) rex = b[p++];
    if (p + 2 >= n || b[p] != 0x0F) return false;
    o.code = b[p + 1];
    const uint8_t m = b[p + 2];
    p += 3;
    if ((m & 0xC0) != 0x80) return false;
    int base = m & 7;
    if (base == 4) {
        if (p >= n) return false;
        const uint8_t sib = b[p++];
        if (((sib >> 3) & 7) != 4 || (rex & 2)) return false;   // an index: not [reg+disp]
        base = sib & 7;
    }
    if (p + 4 > n) return false;
    std::memcpy(&o.disp, b + p, 4);
    o.reg = ((m >> 3) & 7) | (rex & 4 ? 8 : 0);
    o.base = base | (rex & 1 ? 8 : 0);
    o.len = (int)(p + 4);
    return true;
}

constexpr uint8_t kMulss = 0x59, kAddss = 0x58;

// `mulss x,[r+current]; addss x,[r+penalty]; addss x,[r+fire]` with its
// displacement at `disp_at`: the instruction's start, or 0.
uintptr_t sum_at(uintptr_t disp_at, int current, int penalty, int fire) {
    for (int back = 4; back <= 6; ++back) {
        uint8_t b[48];
        const uintptr_t at = disp_at - back;
        if (!mem::read(at, b, sizeof b)) continue;
        Op a, p, f;
        if (!sse_mem(b, sizeof b, a) || a.len != back + 4 || a.code != kMulss || a.disp != current) continue;
        if (!sse_mem(b + a.len, sizeof b - a.len, p) || p.code != kAddss || p.disp != penalty) continue;
        if (!sse_mem(b + a.len + p.len, sizeof b - a.len - p.len, f) || f.code != kAddss || f.disp != fire) continue;
        if (p.reg != a.reg || f.reg != a.reg || p.base != a.base || f.base != a.base) continue;
        return at;
    }
    return 0;
}

// `cmp byte [r+disp32], 0` with this displacement.
bool compares_byte(const std::vector<uint8_t>& b, int32_t disp) {
    for (size_t p = 0; p + 7 <= b.size(); ++p) {
        if (b[p] != 0x80 || (b[p + 1] & 0xF8) != 0xB8 || (b[p + 1] & 7) == 4 || b[p + 6] != 0) continue;
        int32_t d;
        std::memcpy(&d, &b[p + 2], 4);
        if (d == disp) return true;
    }
    return false;
}

uintptr_t rel(mem::Module m, uintptr_t at) { return at - m.base; }
} // namespace

Found locate(mem::Module m, int current, int penalty, int fire, int perfect) {
    Found out;
    // Every place the current spread's displacement appears, kept where it
    // begins the sum.
    char ida[16];
    snprintf(ida, sizeof ida, "%02X %02X %02X %02X", current & 0xFF, (current >> 8) & 0xFF, (current >> 16) & 0xFF,
             (current >> 24) & 0xFF);
    uintptr_t hits[L::kSpreadReadsMax];
    const int n_hits = std::min(mem::scan_all(m, ida, hits, L::kSpreadReadsMax), L::kSpreadReadsMax);
    std::vector<uintptr_t> getters;
    for (int i = 0; i < n_hits; ++i) {
        const uintptr_t at = sum_at(hits[i], current, penalty, fire);
        if (!at) continue;
        const uintptr_t fn = mem::function_start(m, at);
        if (fn && std::find(getters.begin(), getters.end(), fn) == getters.end()) getters.push_back(fn);
    }
    if (getters.size() != 1) {
        say(out.why, getters.empty() ? "no function sums the current spread, the penalty and the fire spread"
                                     : "%zu functions sum the spread: ambiguous",
            getters.size());
        return out;
    }
    out.getter = getters[0];

    // The one caller that checks the record's perfect first shot and reads
    // the fire spread itself.
    uintptr_t calls[L::kSpreadCallersMax];
    const int n_calls = std::min(mem::call_refs(m, out.getter, calls, L::kSpreadCallersMax), L::kSpreadCallersMax);
    std::vector<uintptr_t> wrappers;
    std::vector<uint8_t> body;
    for (int i = 0; i < n_calls; ++i) {
        const uintptr_t fn = mem::function_start(m, calls[i]);
        const size_t size = fn ? mem::function_size(m, fn) : 0;
        if (!size || size > L::kSpreadWrapperMax || calls[i] >= fn + size) continue;
        body.resize(size);
        if (!mem::read(fn, body.data(), size)) continue;
        if (!compares_byte(body, perfect) || !mem::reads_disp(body.data(), size, fire)) continue;
        if (std::find(wrappers.begin(), wrappers.end(), fn) == wrappers.end()) wrappers.push_back(fn);
    }
    if (wrappers.size() != 1) {
        say(out.why, wrappers.empty() ? "client+0x%llX sums the spread; none of its %d callers checks the perfect first shot"
                                      : "client+0x%llX sums the spread; %zu callers check the perfect first shot: ambiguous",
            (unsigned long long)rel(m, out.getter), wrappers.empty() ? n_calls : (int)wrappers.size());
        return out;
    }
    out.wrapper = wrappers[0];
    say(out.why, "client+0x%llX, around client+0x%llX", (unsigned long long)rel(m, out.wrapper),
        (unsigned long long)rel(m, out.getter));
    return out;
}

void find(mem::Module m) {
    if (g_searched.load()) return;
    if (!w::current_spread.usable() || !w::spread_penalty.usable() || !w::fire_spread.usable() || !wi::perfect_first.usable()) {
        say(g_status, "the spread fields aren't in the schema");
        g_searched = true;
        return;
    }
    const Found f = locate(m, w::current_spread.get(), w::spread_penalty.get(), w::fire_spread.get(), wi::perfect_first.get());
    std::memcpy(g_status, f.why, sizeof g_status);
    if (f) {
        g_fn.store(f.wrapper, std::memory_order_release);
        GK_INFO("[spread] %s", f.why);
    } else GK_WARN("[spread] not used: %s. The crosshair draws no spread ring.", f.why);
    g_searched = true;
}

bool searched() { return g_searched.load(); }
bool usable() { return g_fn.load(std::memory_order_acquire) != 0; }
const char* status() { return g_status; }

bool next_shot(uintptr_t weapon, float& degrees) {
    const uintptr_t fn = g_fn.load(std::memory_order_acquire);
    if (!fn || weapon < 0x10000) return false;
    float v = -1;
    if (!engine::call_float(fn, (void*)weapon, nullptr, v) || !std::isfinite(v) || v < 0 || v > L::kSpreadMaxDeg) return false;
    degrees = v;
    return true;
}

} // namespace gk::game::spread
