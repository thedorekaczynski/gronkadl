// features/reload/reload.cpp - active reload: presses reload once inside the
// window of each reload, on the game thread as the command is built.
//
// The window is the client's own (features/reload/logic.h), read live from
// the gun in hand and its VData. It is acted on only where the client would
// show one: the gun reloading, its m_bCanActiveReload set, and its owner
// holding MODIFIER_STATE_CAN_ACTIVE_RELOAD (the Active Reload item).
//
// The server judges the press at the tick the command runs on: the
// command's client tick plus the network clock's lead (game/net). The pawn's
// m_flSimulationTime is the snapshot's time, a lead behind that (about
// 0.15 s in a match hosted elsewhere), so a press timed by it landed late in
// the window or past it; it's used only while the clock isn't known yet.
// Either way every tick the match was paused comes off: the weapon's times
// are on the abilities' clock, which stops while the game is paused
// (game/rules).
// The smallest observed step is the fallback when the interval is unknown.
// The press keeps up to a tick clear of each edge. The
// Developer probe shows the window and the command's time on every reload.
#include "core/clock.h"
#include "core/log.h"
#include "features/reload/logic.h"
#include "features/reload/settings.h"
#include "game/command.h"
#include "game/fields.h"
#include "game/modifiers.h"
#include "game/net.h"
#include "game/rules.h"
#include "game/states.h"
#include "game/vdata.h"
#include "game/weapon.h"
#include "game/world.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <cmath>

namespace gk::reload {
namespace {
namespace f = game::fields;

Timing timing;
int g_pressed = 0;

Probe p_reload{"Reload", "Active reload"};
double g_next_probe = 0;

void say(const char* fmt, auto... args) {
    const double t = now();
    if (t < g_next_probe) return;
    g_next_probe = t + .25;
    p_reload.set(fmt, args...);
}

// One reload, for the "[reload]" line written when it ends: the window, the
// command times seen during it, and what stopped a press when none went.
struct Trace {
    bool on = false;
    float start = 0;              // the raw start: the reload, whatever its window does
    float open = 0, close = 0;    // its window, as last read (a pause moves it)
    float lo = 1e9f, hi = -1e9f;
    int commands = 0, inside = 0;
    bool pressed = false;
    float pressed_at = 0;
    char why[96] = "";
};
Trace g_trace;

void trace_why(const char* why) {
    if (g_trace.on) snprintf(g_trace.why, sizeof g_trace.why, "%s", why);
}

void trace_end() {
    if (!g_trace.on) return;
    const Trace& t = g_trace;
    // Ended before its window came (cancelled, or the reload flag dropping
    // for a command as it starts): nothing to say, and the same reload may
    // carry on.
    if (!t.pressed && t.hi < t.open) return;
    if (t.pressed)
        GK_INFO("[reload] window %.3f to %.3f: pressed for %.3f, %.0f ms in (%d commands, %d inside)", t.open, t.close,
                t.pressed_at, (t.pressed_at - t.open) * 1000, t.commands, t.inside);
    else
        GK_INFO("[reload] window %.3f to %.3f: not pressed; commands at %.3f to %.3f (%d, %d inside); last: %s",
                t.open, t.close, t.lo, t.hi, t.commands, t.inside, t.why[0] ? t.why : "never reached the window");
    g_trace = {};
}

bool fields_ok() {
    for (const game::schema::Offset* o : {&f::weapon::in_reload, &f::weapon::can_active_reload, &f::weapon::delay_start,
                                          &f::weapon::delay_end, &f::weapon::delay_paused, &f::weapon::reload_timing_start,
                                          &f::weapon::reload_timing_duration, &f::entity::sim_time})
        if (!o->usable()) return false;
    return true;
}

void on_command(game::Command& c) {
    if (!active.get()) {
        timing = {};
        feature.set(Health::Off);
        return;
    }
    if (!fields_ok()) {
        feature.set(Health::Failed, "the reload fields aren't in the schema");
        return;
    }
    const game::World& w = game::world::for_command();
    const uintptr_t pawn = w.local.entity;
    if (!w.in_match || !w.local.valid || !pawn || !w.local.pawn || w.local.health <= 0) {
        timing = {};
        feature.set(Health::Waiting, "waiting for a match");
        return;
    }
    feature.set(Health::Ok);

    const float sim = mem::rv<float>(pawn + f::entity::sim_time);
    const uintptr_t gun = game::weapon::active(pawn);
    if (!timing.observe(w.local.pawn, gun, sim, game::net::interval())) {
        trace_why(gun ? "the simulation time went back" : "no gun in hand");
        return say(gun ? "waiting for simulation timing" : "no gun in hand");
    }
    if (!mem::rv<uint8_t>(gun + f::weapon::in_reload)) {
        trace_end();
        return say("not reloading; %d pressed", g_pressed);
    }
    if (!mem::rv<uint8_t>(gun + f::weapon::can_active_reload)) return say("this gun has no active reload");
    game::modifiers::States states;
    if (!game::modifiers::read(pawn, states) || !states.known()) return say("your modifier states can't be read");
    if (!states.has(game::states::can_active_reload)) {
        trace_why("no Active Reload state on you");
        return say("no Active Reload (the state isn't on you)");
    }

    const uintptr_t vd = game::vdata::of(gun);
    if (!vd) return say("the gun's VData can't be read");
    Window win;
    const float start = mem::rv<float>(gun + f::weapon::delay_start);
    if (!window(start, mem::rv<float>(gun + f::weapon::delay_paused),
                mem::rv<float>(gun + f::weapon::delay_end), mem::rv<float>(vd + f::weapon::reload_timing_start),
                mem::rv<float>(vd + f::weapon::reload_timing_duration), win))
        return say("the window doesn't read as one");
    if (!g_trace.on || g_trace.start != start) {
        trace_end();
        g_trace = {};
        g_trace.on = true;
        g_trace.start = start;
    }
    g_trace.open = win.open;
    g_trace.close = win.close;
    if (timing.already_pressed(start)) return say("pressed this reload (window %.3f to %.3f)", win.open, win.close);
    const game::rules::Pause pause = game::rules::pause();
    if (!pause.known) {
        trace_why("the match's pause time can't be read");
        return say("the match's pause time can't be read");
    }
    if (pause.paused) return say("the match is paused");
    const game::net::Clock clk = game::net::clock();
    const float runs = clk.known && c.tick > 0 ? (c.tick + clk.lead) * timing.tick : sim + timing.tick;
    const float at = runs - pause.total_ticks * timing.tick;
    ++g_trace.commands;
    g_trace.lo = std::fmin(g_trace.lo, at);
    g_trace.hi = std::fmax(g_trace.hi, at);
    if (at >= win.open && at <= win.close) ++g_trace.inside;
    if (!press(win, at, timing.tick, offset_ms.get() * .001f))
        return say("window %.3f to %.3f, command at %.3f (%.1f s paused)", win.open, win.close, at,
                   pause.total_ticks * timing.tick);
    if (!c.press_reload()) {
        trace_why("the press didn't write");
        return say("the press didn't write");
    }
    g_trace.pressed = true;
    g_trace.pressed_at = at;
    timing.pressed_start = start;
    ++g_pressed;
    g_next_probe = 0;
    say("pressed at %.3f into %.3f to %.3f (tick %.4f)", at, win.open, win.close, timing.tick);
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::late + 10);

} // namespace
} // namespace gk::reload
