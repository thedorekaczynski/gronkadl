// features/screen/screen.cpp - enemy effects left off your screen.
//
// The worker says what is wanted and which hero is yours (game/screen_fx
// keeps both for the game's main thread, where the two updates it detours
// run). The particles' names are blanked on the game thread, where the
// game's VData lookup by id is called.
#include "core/clock.h"
#include "features/screen/settings.h"
#include "game/command.h"
#include "game/local.h"
#include "game/screen_fx.h"
#include "platform/events.h"
#include "platform/probe.h"

namespace gk::screen {
namespace {
namespace fx = game::screen_fx;

Probe p_parts{"Screen effects", "Particles"};
Probe p_counts{"Screen effects", "Counts"};
double g_next_probe = 0;

void tick(const ev::Tick& t) {
    const bool dark = darkness.get(), white = whiteout.get();
    fx::want(dark, white);
    fx::set_local(t.in_match ? game::local::get().pawn_handle : 0);
    const fx::Counts c = fx::counts();
    if (t.time >= g_next_probe) {
        g_next_probe = t.time + .25;
        p_parts.set("%d blanked, %d not in this build, %d left as they were", c.names.blanked, c.names.absent,
                    c.names.other);
        p_counts.set("whiteout panel: %ld updates, %ld hidden; post-process: %ld updates, %ld darkness entries ended",
                     c.panel_calls, c.panel_hidden, c.pp_calls, c.pp_ended);
    }
    if (!dark && !white) {
        fx::put_back();
        feature.set(Health::Off);
        return;
    }
    if (!c.looked) {
        feature.set(Health::Waiting, "waiting for the game to load");
        return;
    }
    if ((dark && !c.pp_hooked) || (white && !c.panel_hooked)) {
        feature.set(Health::Degraded, dark && !c.pp_hooked ? "the darkness's colour isn't reachable in this build"
                                                            : "the whiteout panel isn't reachable in this build");
        return;
    }
    // A seasonal item out of season is absent, not broken: only a name that
    // reads as something else says the layout moved.
    if (c.names.other) {
        feature.set(Health::Degraded, "a particle isn't where this build is expected to keep it");
        return;
    }
    feature.set(t.in_match ? Health::Ok : Health::Waiting, t.in_match ? "" : "waiting for a match");
}
GK_SUBSCRIBE(ev::tick, tick, ev::order::late);

void on_command(game::Command&) {
    if (fx::wants_darkness() || fx::wants_whiteout()) fx::particles(now());
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::late);

} // namespace
} // namespace gk::screen
