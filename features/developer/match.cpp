// Developer / Probes / Match: the game's time, how long this match has been
// watched, your souls and what you earned while watched, and where you
// stand. The game's frame rate is App / Frame cost's.
//
// Render thread, four times a second, from the newest world and players
// snapshots. Souls a minute count from the first reading of this match, so
// loading in mid-match doesn't read the whole match's souls as earned now.
#include "core/clock.h"
#include "game/players.h"
#include "game/world.h"
#include "gfx/renderer.h"
#include "platform/events.h"
#include "platform/probe.h"

namespace gk::developer {
namespace {

Probe p_time{"Match", "Time"};
Probe p_souls{"Match", "Souls"};
Probe p_where{"Match", "Position"};

struct Watch {
    double since = 0;      // gk::now() when this match was first seen
    int souls0 = -1;       // your souls at the first reading
};
Watch g_watch;
double g_next = 0;

const game::players::Player* you(const game::players::Snapshot& s) {
    for (int i = 0; i < s.count; ++i)
        if (s.player[i].local) return &s.player[i];
    return nullptr;
}

void report(gfx::Renderer&) {
    const double t = now();
    if (t < g_next) return;
    g_next = t + .25;
    const game::World& w = game::world::for_render();
    if (!w.in_match) {
        g_watch = {};
        p_time.set("no match");
        p_souls.set("no match");
        p_where.set("no match");
        return;
    }
    if (!g_watch.since) g_watch.since = t;
    const int game_s = w.clock > 0 ? (int)w.clock : 0;
    const int seen_s = (int)(t - g_watch.since);
    p_time.set("game %d:%02d (the local pawn's simulation time); watched %d:%02d:%02d", game_s / 60, game_s % 60,
               seen_s / 3600, seen_s / 60 % 60, seen_s % 60);

    const game::players::Player* me = you(game::players::acquire());
    if (!me) p_souls.set("your controller isn't read yet");
    else {
        if (g_watch.souls0 < 0 && me->souls > 0) g_watch.souls0 = me->souls;
        const double minutes = (t - g_watch.since) / 60;
        if (g_watch.souls0 < 0 || minutes < .2)
            p_souls.set("%d, level %d; a minute: measuring", me->souls, me->level);
        else
            p_souls.set("%d, level %d; %d earned while watched, %.0f a minute", me->souls, me->level, me->souls - g_watch.souls0,
                        (me->souls - g_watch.souls0) / minutes);
    }
    p_where.set("%.0f %.0f %.0f, yaw %.1f, pitch %.1f", w.local.origin.x, w.local.origin.y, w.local.origin.z, w.local.yaw,
                w.local.pitch);
}
GK_SUBSCRIBE(ev::draw_hud, report, ev::order::late);

} // namespace
} // namespace gk::developer
