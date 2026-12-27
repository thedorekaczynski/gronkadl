#include "game/entities.h"
#include "game/engine.h"
#include "game/fields.h"
#include "core/log.h"
#include "core/mem.h"
#include "platform/probe.h"
#include <atomic>
#include <cstring>

namespace gk::game::ents {
namespace {
uintptr_t g_global = 0;                 // &CGameEntitySystem* in client.dll
std::atomic<uintptr_t> g_system{0};     // read by any thread's handle lookups
bool g_sig_failed = false;
Probe p_ents{"Game", "Entity system"};

bool plausible(uintptr_t p) { return p >= 0x10000 && p < 0x7FFFFFFFFFFF; }

uintptr_t identity_at(uintptr_t sys, int chunk_index, int slot_index) {
    const uintptr_t base = mem::rv<uintptr_t>(sys + layout::kChunkTable + 8ull * chunk_index);
    return plausible(base) ? base + (uintptr_t)slot_index * (uintptr_t)fields::identity::size.get() : 0;
}
} // namespace

bool located() { return g_global != 0; }
uintptr_t system() { return g_system.load(std::memory_order_acquire); }

bool refresh() {
    if (!g_global && !g_sig_failed) {
        const mem::Module client = engine::client();
        if (!client) return false;
        g_global = mem::rip(mem::scan(client, layout::kEntitySystemSig), 3, 7);
        if (!g_global) {
            g_sig_failed = true;
            GK_ERROR("[entities] the entity system signature found nothing in this build: no entities");
            p_ents.set("signature stale for this build");
            return false;
        }
        GK_INFO("[entities] entity system global at client+0x%llX", (unsigned long long)(g_global - client.base));
    }
    if (!g_global) return false;
    uintptr_t sys = mem::rv<uintptr_t>(g_global);
    if (!plausible(sys)) sys = 0;
    const uintptr_t was = g_system.exchange(sys, std::memory_order_acq_rel);
    if (was == sys) return false;
    GK_INFO("[entities] entity system -> %p", (void*)sys);
    p_ents.set(sys ? "%p" : "none (main menu or loading)", (void*)sys);
    return true;
}

uintptr_t from_handle(uint32_t h) {
    if (h == 0 || h == 0xFFFFFFFFu) return 0;
    const uintptr_t sys = system();
    if (!sys) return 0;
    const uint32_t index = h & 0x7FFF;
    const uintptr_t id = identity_at(sys, (int)(index >> 9), (int)(index & 0x1FF));
    if (!id) return 0;
    const int handle_at = fields::identity::name_index - layout::kIdentityHandleBeforeName;
    if (mem::rv<uint32_t>(id + handle_at) != h) return 0;   // a different serial: the entity is gone
    const uintptr_t e = mem::rv<uintptr_t>(id);
    return plausible(e) ? e : 0;
}

uint32_t handle_of(uintptr_t e) {
    const uintptr_t id = mem::rv<uintptr_t>(e + fields::identity::entity);
    if (!plausible(id)) return 0;
    return mem::rv<uint32_t>(id + (fields::identity::name_index - layout::kIdentityHandleBeforeName));
}

uint32_t ref_handle(uintptr_t e) {
    const uintptr_t id = mem::rv<uintptr_t>(e + fields::identity::entity);
    uint32_t handle = 0, flags = 0;
    if (!plausible(id) || !fields::identity::flags.usable() ||
        !mem::read(id + (fields::identity::name_index - layout::kIdentityHandleBeforeName), &handle, sizeof handle) ||
        !mem::read(id + fields::identity::flags, &flags, sizeof flags) || handle == 0xFFFFFFFFu)
        return 0;
    // ((serial - (flags & 1)) << 15) | index, the serial above bit 15.
    return ((handle >> 15) - (flags & 1)) << 15 | (handle & 0x7FFF);
}

uintptr_t chunk(int index) {
    const uintptr_t sys = system();
    if (!sys || index < 0 || index >= layout::kChunks) return 0;
    const uintptr_t base = mem::rv<uintptr_t>(sys + layout::kChunkTable + 8ull * index);
    return plausible(base) ? base : 0;
}

uintptr_t slot(uintptr_t base, int index) {
    const uintptr_t e = mem::rv<uintptr_t>(base + (uintptr_t)index * (uintptr_t)fields::identity::size.get());
    // A live entity has a vtable.
    return plausible(e) && plausible(mem::rv<uintptr_t>(e)) ? e : 0;
}

const char* class_name(uintptr_t e) { return mem::rtti_name(e); }

bool is_class(uintptr_t e, const char* needle) {
    const char* n = mem::rtti_name(e);
    return n && strstr(n, needle);
}

const char* designer_name(uintptr_t e) {
    const uintptr_t id = mem::rv<uintptr_t>(e + fields::identity::entity);
    if (!plausible(id)) return nullptr;
    const uintptr_t s = mem::rv<uintptr_t>(id + fields::identity::designer);
    if (!plausible(s)) return nullptr;
    static thread_local char name[128];
    // A short name can sit at the end of a page: retry a smaller read.
    size_t n = sizeof name;
    if (!mem::read(s, name, n) && !mem::read(s, name, n = 48)) return nullptr;
    if (!memchr(name, 0, n)) return nullptr;
    // A class name is a lowercase identifier; anything else is a stale pointer.
    const char c = name[0];
    return (c >= 'a' && c <= 'z') || c == '_' ? name : nullptr;
}

} // namespace gk::game::ents
