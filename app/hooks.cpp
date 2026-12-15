#include "app/hooks.h"
#include "core/log.h"
#include <MinHook.h>
#include <windows.h>
#include <atomic>

namespace gk::app::hooks {
namespace {
struct Hook { void* target; const char* name; };
Hook g_hooks[16]{};
int g_n = 0;
bool g_init = false;
std::atomic<int> g_in_flight{0};
} // namespace

InFlight::InFlight() { g_in_flight.fetch_add(1, std::memory_order_acq_rel); }
InFlight::~InFlight() { g_in_flight.fetch_sub(1, std::memory_order_acq_rel); }
int in_flight() { return g_in_flight.load(std::memory_order_acquire); }

bool init() {
    if (g_init) return true;
    const MH_STATUS s = MH_Initialize();
    if (s != MH_OK && s != MH_ERROR_ALREADY_INITIALIZED) {
        GK_ERROR("[hooks] MinHook failed to start: %s", MH_StatusToString(s));
        return false;
    }
    g_init = true;
    return true;
}

bool create(void* target, void* detour, void** original, const char* name) {
    if (!g_init || !target || g_n == (int)(sizeof g_hooks / sizeof g_hooks[0])) {
        GK_ERROR("[hooks] %s: cannot hook (%s)", name, !g_init ? "MinHook not started" : !target ? "no address" : "table full");
        return false;
    }
    MH_STATUS s = MH_CreateHook(target, detour, original);
    if (s != MH_OK) {
        GK_ERROR("[hooks] %s at %p: create failed: %s", name, target, MH_StatusToString(s));
        return false;
    }
    s = MH_EnableHook(target);
    if (s != MH_OK) {
        GK_ERROR("[hooks] %s at %p: enable failed: %s", name, target, MH_StatusToString(s));
        MH_RemoveHook(target);
        return false;
    }
    g_hooks[g_n++] = {target, name};
    GK_INFO("[hooks] %s hooked at %p", name, target);
    return true;
}

bool disable_all() {
    if (!g_init) return true;
    bool ok = true;
    // MinHook suspends the other threads while it writes, and moves any that
    // sit inside an overwritten prologue back onto the original bytes.
    for (int i = 0; i < g_n; ++i) {
        const MH_STATUS s = MH_DisableHook(g_hooks[i].target);
        if (s != MH_OK && s != MH_ERROR_DISABLED) {
            GK_ERROR("[hooks] %s: disable failed: %s", g_hooks[i].name, MH_StatusToString(s));
            ok = false;
        }
    }
    return ok;
}

bool drain(int ms) {
    // A thread can be between the jump into a detour and its InFlight: a short
    // sleep first covers that window, then the count says the rest.
    Sleep(30);
    for (int waited = 0; in_flight() > 0; waited += 5) {
        if (waited >= ms) {
            GK_ERROR("[hooks] %d calls still inside a hook after %d ms", in_flight(), ms);
            return false;
        }
        Sleep(5);
    }
    return true;
}

void release() {
    if (!g_init) return;
    for (int i = 0; i < g_n; ++i) MH_RemoveHook(g_hooks[i].target);
    g_n = 0;
    MH_Uninitialize();
    g_init = false;
}

} // namespace gk::app::hooks
