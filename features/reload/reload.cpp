// features/reload/reload.cpp - active reload: presses reload once inside the
// window of each reload, on the game thread as the command is built.
//
// The window is the client's own (features/reload/logic.h), read live from
// the gun in hand and its VData. It is acted on only where the client would
// show one: the gun reloading, its m_bCanActiveReload set, and its owner
// holding MODIFIER_STATE_CAN_ACTIVE_RELOAD (the Active Reload item).
//
// The client compares the window against its global current time; that
// isn't read here. The command's time is taken as the local pawn's
// m_flSimulationTime (World::clock's source) plus one tick, the tick being
// the smallest step seen between simulation times, and the press keeps a
// tick clear of each edge. Until a step is seen, nothing is pressed. The
// Developer probe shows the window and the command's time on every reload.
#include "core/clock.h"
#include "features/reload/logic.h"
#include "features/reload/settings.h"
#include "game/command.h"
#include "game/fields.h"
#include "game/modifiers.h"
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

constexpr float kTickMin = 1.f / 256, kTickMax = .1f;   // a step outside these is a pause or a jump, not a tick

float g_last_sim = 0;
float g_tick = 0;               // the smallest simulation step seen
float g_pressed_start = -1;     // the reload (by its start) already pressed
int g_pressed = 0;

Probe p_reload{"Reload", "Active reload"};
double g_next_probe = 0;

void say(const char* fmt, auto... args) {
    const double t = now();
    if (t < g_next_probe) return;
    g_next_probe = t + .25;
    p_reload.set(fmt, args...);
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
        feature.set(Health::Off);
        return;
    }
    if (!fields_ok()) {
        feature.set(Health::Failed, "the reload fields aren't in the schema");
        return;
    }
    const game::World& w = game::world::for_command();
    const uintptr_t pawn = w.local.entity;
    if (!pawn) {
        feature.set(Health::Waiting, "waiting for a match");
        return;
    }
    feature.set(Health::Ok);

    const float sim = mem::rv<float>(pawn + f::entity::sim_time);
    if (std::isfinite(sim) && sim > g_last_sim) {
        const float step = sim - g_last_sim;
        if (g_last_sim > 0 && step >= kTickMin && step <= kTickMax) g_tick = g_tick > 0 ? std::min(g_tick, step) : step;
        g_last_sim = sim;
    }

    const uintptr_t gun = game::weapon::active(pawn);
    if (!gun) return say("no gun in hand");
    if (!mem::rv<uint8_t>(gun + f::weapon::in_reload)) return say("not reloading; %d pressed", g_pressed);
    if (!mem::rv<uint8_t>(gun + f::weapon::can_active_reload)) return say("this gun has no active reload");
    game::modifiers::States states;
    if (!game::modifiers::read(pawn, states) || !states.known()) return say("your modifier states can't be read");
    if (!states.has(game::states::can_active_reload)) return say("no Active Reload (the state isn't on you)");

    const uintptr_t vd = game::vdata::of(gun);
    if (!vd) return say("the gun's VData can't be read");
    Window win;
    if (!window(mem::rv<float>(gun + f::weapon::delay_start), mem::rv<float>(gun + f::weapon::delay_paused),
                mem::rv<float>(gun + f::weapon::delay_end), mem::rv<float>(vd + f::weapon::reload_timing_start),
                mem::rv<float>(vd + f::weapon::reload_timing_duration), win))
        return say("the window doesn't read as one");
    if (win.start == g_pressed_start) return say("pressed this reload (window %.3f to %.3f)", win.open, win.close);
    if (!(g_tick > 0)) return say("the tick isn't measured yet");
    const float at = sim + g_tick;
    if (!press(win, at, g_tick)) return say("window %.3f to %.3f, command at %.3f", win.open, win.close, at);
    if (!c.press_reload()) return say("the press didn't write");
    g_pressed_start = win.start;
    ++g_pressed;
    g_next_probe = 0;
    say("pressed at %.3f into %.3f to %.3f (tick %.4f)", at, win.open, win.close, g_tick);
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::late + 10);

} // namespace
} // namespace gk::reload
