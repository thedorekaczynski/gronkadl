// app/netmsg.cpp - CNetChan::ProcessMessages, on the game's main thread.
//
// The detour installs game/netmsg's filter on the channel, lets the game
// work through its queued messages (each is offered to the filter before
// its handlers), then takes the filter out again, also when the game's code
// throws. So no channel holds the filter between calls, and unloading
// leaves nothing of ours behind in one. A call nested inside one already
// working through the same channel leaves the filter as it is.
#include "app/app.h"
#include "app/hooks.h"
#include "core/clock.h"
#include "core/log.h"
#include "game/engine.h"
#include "game/netmsg.h"
#include "platform/probe.h"
#include <atomic>

namespace gk::app {
namespace {
namespace nm = game::netmsg;

using ProcessFn = bool(__fastcall*)(void*);

ProcessFn o_process = nullptr;
std::atomic<bool> g_installed{false};
bool g_tried = false;
Probe p_hook{"Game", "Net messages"};

// The channels this thread is working through with the filter in.
thread_local void* g_open[4];
thread_local int g_open_n = 0;
long g_calls = 0, g_refused = 0;
double g_next_probe = 0;

bool filter_call(void* chan, int slot) {
    void* r = nullptr;
    return game::engine::vcall(chan, slot, nm::filter(), nullptr, &r);
}

// The game's processing, with the filter out again however it leaves. No
// objects here: __try can't share a function with one.
bool run(void* chan) {
    __try { return o_process(chan); }
    __finally { filter_call(chan, nm::shapes().uninstall); }
}

void probe() {
    const double t = now();
    if (t < g_next_probe) return;
    g_next_probe = t + .25;
    const nm::Counts c = nm::counts();
    p_hook.set("%ld channel passes, %ld messages, %ld read, %ld refused%s%s%s", g_calls, c.offered, c.read,
               c.refused + g_refused, *c.last_refusal ? " (last: " : "", c.last_refusal, *c.last_refusal ? ")" : "");
}

bool __fastcall process_hook(void* chan) {
    hooks::InFlight in;
    ++g_calls;
    probe();
    for (int i = 0; i < g_open_n; ++i)
        if (g_open[i] == chan) return o_process(chan);
    if (g_open_n >= 4 || !filter_call(chan, nm::shapes().install)) {
        ++g_refused;
        return o_process(chan);
    }
    g_open[g_open_n++] = chan;
    const bool result = run(chan);
    --g_open_n;
    return result;
}

} // namespace

bool netmsg_install() {
    if (g_installed.load()) return true;
    if (g_tried || !nm::searched()) return false;
    g_tried = true;
    if (!nm::usable()) {
        p_hook.set("not read: %s", nm::status());
        return false;
    }
    if (!hooks::create((void*)nm::shapes().process, (void*)&process_hook, (void**)&o_process, "ProcessMessages")) {
        p_hook.set("not read: MinHook refused (the log has why)");
        return false;
    }
    g_installed = true;
    p_hook.set("hooked; %s", nm::status());
    GK_INFO("[net] hooked CNetChan::ProcessMessages: %s", nm::status());
    return true;
}

bool netmsg_installed() { return g_installed.load(); }

} // namespace gk::app
