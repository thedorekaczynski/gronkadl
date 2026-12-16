#include "game/convars.h"
#include "core/log.h"
#include "core/mem.h"
#include "game/engine.h"
#include <windows.h>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace gk::game::convars {
namespace {

constexpr int kFindSlot = 11;      // ConVarRef FindConVar(const char* name, bool allow_development)
constexpr int kDataSlot = 41;      // ConVarData* GetConVarData(ConVarRef)
constexpr int kValue = 0x58;       // ConVarData: the current value
constexpr uint32_t kNone = 0xFFFFFFFF;

struct Entry {
    const char* name;              // the caller's literal
    uintptr_t data;                // 0 while not found
    double retry_at;               // when a failed lookup may run again (seconds, GetTickCount64)
};
SRWLOCK g_lock = SRWLOCK_INIT;
Entry g_entries[32];
int g_count = 0;

double seconds() { return GetTickCount64() / 1000.0; }

// The name the data says it has, compared with `name`.
bool names(uintptr_t data, const char* name) {
    const uintptr_t p = mem::rv<uintptr_t>(data);
    if (p < 0x10000) return false;
    char text[64]{};
    if (!mem::read(p, text, sizeof text - 1)) return false;
    return std::strcmp(text, name) == 0;
}

// FindConVar refuses development-only convars (flag 0x2) in a retail build
// (citadel_camera_hard_trace_radius is one). GetConVarData (slot 41) reads
// them from one list: the count a u16 at +0x48, the 16-byte entries at
// [+0x50], the ConVarData* first. Walked once per such name.
constexpr int kListCount = 0x48, kList = 0x50, kEntry = 16;

uintptr_t walk(uintptr_t cvar, const char* name) {
    const unsigned count = mem::rv<uint16_t>(cvar + kListCount);
    const uintptr_t list = mem::rv<uintptr_t>(cvar + kList);
    if (!count || list < 0x10000) return 0;
    for (unsigned i = 0; i < count; ++i) {
        const uintptr_t d = mem::rv<uintptr_t>(list + (uintptr_t)i * kEntry);
        if (d > 0x10000 && names(d, name)) return d;
    }
    return 0;
}

uintptr_t lookup(const char* name) {
    void* cvar = engine::interface("tier0.dll", "VEngineCvar007");
    if (!cvar) return 0;
    uint64_t ref = kNone;
    void* ret = nullptr;
    if (engine::vcall3(cvar, kFindSlot, &ref, (void*)name, nullptr, &ret)) {
        const uint32_t index = (uint32_t)ref;
        void* data = nullptr;
        if (index != kNone && index <= 0xFFFF &&
            engine::vcall(cvar, kDataSlot, (void*)(uintptr_t)index, nullptr, &data)) {
            const uintptr_t d = (uintptr_t)data;
            if (d > 0x10000 && names(d, name)) return d;
        }
    }
    return walk((uintptr_t)cvar, name);
}

uintptr_t data_of(const char* name) {
    AcquireSRWLockExclusive(&g_lock);
    Entry* e = nullptr;
    for (int i = 0; i < g_count; ++i)
        if (std::strcmp(g_entries[i].name, name) == 0) { e = &g_entries[i]; break; }
    if (!e && g_count < (int)(sizeof g_entries / sizeof g_entries[0])) {
        e = &g_entries[g_count++];
        *e = {name, 0, 0};
    }
    uintptr_t out = 0;
    if (e) {
        if (!e->data && seconds() >= e->retry_at) {
            e->data = lookup(name);
            if (!e->data) {
                e->retry_at = seconds() + 5;
                log::write(log::Level::Warn, "convars: %s not found", name);
            }
        }
        out = e->data;
    }
    ReleaseSRWLockExclusive(&g_lock);
    return out;
}

} // namespace

bool get(const char* name, float& out) {
    const uintptr_t d = data_of(name);
    if (!d) return false;
    float v = 0;
    if (!mem::read(d + kValue, &v, sizeof v) || !std::isfinite(v)) return false;
    out = v;
    return true;
}

bool raw(const char* name, uint64_t& out) {
    const uintptr_t d = data_of(name);
    return d && mem::read(d + kValue, &out, sizeof out);
}

int names(std::vector<std::string>& out) {
    void* cvar = engine::interface("tier0.dll", "VEngineCvar007");
    if (!cvar) return -1;
    const unsigned count = mem::rv<uint16_t>((uintptr_t)cvar + kListCount);
    const uintptr_t list = mem::rv<uintptr_t>((uintptr_t)cvar + kList);
    if (!count || list < 0x10000) return -1;
    out.clear();
    for (unsigned i = 0; i < count; ++i) {
        const uintptr_t d = mem::rv<uintptr_t>(list + (uintptr_t)i * kEntry);
        const uintptr_t p = d > 0x10000 ? mem::rv<uintptr_t>(d) : 0;
        if (p < 0x10000) continue;
        char text[128]{};
        if (!mem::read(p, text, sizeof text - 1) || !text[0]) continue;
        out.emplace_back(text);
    }
    return (int)out.size();
}

float get_or(const char* name, float fallback) {
    float v = 0;
    return get(name, v) ? v : fallback;
}

} // namespace gk::game::convars
