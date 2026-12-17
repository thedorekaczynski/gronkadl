// app/outline.cpp - each player pawn's outline decision, on the game's main
// thread.
//
// The decision (game/outline.h finds it) answers how a pawn is outlined
// this frame. The detour runs it, hands the answer to features
// (game::outline::on_decide), and returns what they leave. While nothing
// listens it only passes the call on.
#include "app/app.h"
#include "app/hooks.h"
#include "core/clock.h"
#include "core/log.h"
#include "game/engine.h"
#include "game/outline.h"
#include "platform/probe.h"
#include <atomic>

namespace gk::app {
namespace {
namespace ol = game::outline;

using DecideFn = uint32_t(__fastcall*)(void*, uint32_t*, float*, float*);

DecideFn o_decide = nullptr;
std::atomic<bool> g_installed{false};
bool g_tried = false;
Probe p_hook{"Game", "Outlines"};
long g_calls = 0, g_changed = 0;   // the game's main thread
double g_next_probe = 0;

uint32_t __fastcall decide_hook(void* pawn, uint32_t* rgba, float* width, float* fill) {
    hooks::InFlight in;
    const uint32_t mode = o_decide(pawn, rgba, width, fill);
    ++g_calls;
    const double t = now();
    if (t >= g_next_probe) {
        g_next_probe = t + .5;
        p_hook.set("%ld answers, %ld changed", g_calls, g_changed);
    }
    if (!pawn || !rgba || !width || !fill || ol::on_decide.subscribers().empty()) return mode;
    ol::Ask a;
    a.pawn = (uintptr_t)pawn;
    a.look = {mode, *rgba, *width, *fill};
    ol::on_decide.emit(a);
    if (!a.changed) return mode;
    ++g_changed;
    *rgba = a.look.rgba;
    *width = a.look.width;
    *fill = a.look.fill;
    return a.look.mode;
}

} // namespace

bool outline_install() {
    if (g_installed.load()) return true;
    if (g_tried) return false;   // a scan of client.dll: once
    const mem::Module client = game::engine::client();
    if (!client) return false;
    g_tried = true;
    const ol::Found f = ol::locate(client);
    if (!f) {
        p_hook.set("not hooked: %s", f.why);
        GK_WARN("[outline] no outline decision: %s", f.why);
        return false;
    }
    if (!hooks::create((void*)f.decide, (void*)&decide_hook, (void**)&o_decide, "outline decision")) {
        p_hook.set("not hooked: MinHook refused (the log has why)");
        return false;
    }
    g_installed = true;
    p_hook.set("%s", f.why);
    GK_INFO("[outline] hooked the %s", f.why);
    return true;
}

bool outline_installed() { return g_installed.load(); }

} // namespace gk::app
