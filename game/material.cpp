#include "game/material.h"
#include "game/engine.h"
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <new>

namespace gk::game::material {
namespace {

// tier0's text loader, by its exported (decorated) name.
constexpr const char* kLoadKV3 = "?LoadKV3@@YA_NPEAVKeyValues3@@PEAVCUtlString@@PEBDAEBUKV3ID_t@@2I@Z";

// The generic KeyValues3 format, as the text's header names it
// (format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7}).
struct Kv3Id {
    const char* name;
    uint64_t lo, hi;
};
const Kv3Id kGeneric{"generic", 0x469806E97412167Cull, 0xE73790B53EE6F2AFull};

// A KeyValues3 that owns its storage (bit 0) and holds nothing yet (type 1,
// null), as the engine's own constructor leaves one; the loader fills it.
struct alignas(16) Kv3 {
    uint64_t head = 3;
    uint64_t data = 0;
    uint8_t spare[0x30]{};
};

using LoadFn = bool(__fastcall*)(void*, void*, const char*, const Kv3Id*, const char*, unsigned);
using CreateFn = void(__fastcall*)(void*, void*, const char*, void*, unsigned, uint8_t);

bool guarded_load(LoadFn fn, Kv3* kv, void* err, const char* text, bool* ok) {
    __try {
        *ok = fn(kv, err, text, &kGeneric, "", 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool guarded_create(CreateFn fn, void* system, uintptr_t* out, const char* name, Kv3* kv) {
    __try {
        fn(system, out, name, kv, 0, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool has(const uint8_t* b, size_t n, const void* what, size_t k) {
    for (size_t i = 0; i + k <= n; ++i)
        if (memcmp(b + i, what, k) == 0) return true;
    return false;
}

} // namespace

int create_slot(mem::Module m, uintptr_t vtable, int slots) {
    static const uint8_t kTag[] = {'v', 'm', 'a', 't'}, kAlloc[] = {0xFF, 0x50, 0x08};
    for (int i = 0; i < slots; ++i) {
        const uintptr_t fn = mem::image_address(m, mem::rv<uintptr_t>(vtable + 8 * i));
        if (!fn || !mem::is_code(m, fn)) break;
        const size_t size = mem::function_size(m, fn);
        if (size < 0x40 || size > 0x400) continue;
        uint8_t b[0x400];
        if (!mem::read(fn, b, size)) continue;
        // The allocation comes first, in the opening; a copy (which takes a
        // material) tests its argument before it allocates anything.
        if (has(b, size, kTag, sizeof kTag) && has(b, std::min<size_t>(size, 0x40), kAlloc, sizeof kAlloc)) return i;
    }
    return -1;
}

Api locate() {
    Api a;
    const HMODULE t0 = GetModuleHandleA("tier0.dll");
    if (!t0) return snprintf(a.why, sizeof a.why, "tier0.dll isn't loaded"), a;
    a.load_kv3 = (uintptr_t)GetProcAddress(t0, kLoadKV3);
    if (!a.load_kv3) return snprintf(a.why, sizeof a.why, "tier0.dll doesn't export LoadKV3 (text)"), a;
    const mem::Module ms = mem::module("materialsystem2.dll");
    if (!ms) return snprintf(a.why, sizeof a.why, "materialsystem2.dll isn't loaded"), a;
    a.system = engine::interface("materialsystem2.dll", "VMaterialSystem2_001");
    if (!a.system) return snprintf(a.why, sizeof a.why, "no VMaterialSystem2_001 interface"), a;
    const uintptr_t vt = mem::rv<uintptr_t>((uintptr_t)a.system);
    a.slot = create_slot(ms, vt, 80);
    if (a.slot < 0) return snprintf(a.why, sizeof a.why, "no slot of the material system creates a material"), a;
    a.create = mem::rv<uintptr_t>(vt + 8 * a.slot);
    snprintf(a.why, sizeof a.why, "LoadKV3 in tier0, the material system's create at slot %d", a.slot);
    return a;
}

uintptr_t make(const Api& api, const char* name, const char* text, char* why, size_t n) {
    if (!api) return snprintf(why, n, "%s", api.why), 0;
    // The loaded text lives on the process heap and is never freed: the
    // material may keep pointers into it after this DLL is gone.
    void* mem = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(Kv3));
    if (!mem) return snprintf(why, n, "out of memory"), 0;
    Kv3* k = new (mem) Kv3;
    void* err = nullptr;
    bool ok = false;
    if (!guarded_load((LoadFn)api.load_kv3, k, &err, text, &ok)) return snprintf(why, n, "LoadKV3 faulted"), 0;
    if (!ok) return snprintf(why, n, "LoadKV3 refused the text"), 0;
    const size_t len = strlen(name) + 1;
    char* kept = (char*)HeapAlloc(GetProcessHeap(), 0, len);   // the same for the name
    if (!kept) return snprintf(why, n, "out of memory"), 0;
    memcpy(kept, name, len);
    uintptr_t out[2] = {};
    if (!guarded_create((CreateFn)api.create, api.system, out, kept, k))
        return snprintf(why, n, "the material system's create faulted"), 0;
    if (!out[0] || !mem::rv<uintptr_t>(out[0])) return snprintf(why, n, "the material system made no material"), 0;
    snprintf(why, n, "made %s", name);
    return out[0];
}

} // namespace gk::game::material
