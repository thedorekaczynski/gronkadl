// features/chams/chams.cpp - heroes filled with a colour, through walls and
// in sight, by the game's own outline pass.
//
// The worker hands the heroes it read this tick (game/world) to the game's
// main thread through a Triple; each pawn's outline decision
// (game::outline::on_decide) is answered from them (features/chams/logic).
// The fill, its shaders and the edge are the game's own.
#include "core/clock.h"
#include "core/log.h"
#include "features/chams/logic.h"
#include "features/chams/model.h"
#include "features/chams/settings.h"
#include "game/entities.h"
#include "game/los.h"
#include "game/material.h"
#include "game/outline.h"
#include "game/world.h"
#include "platform/events.h"
#include "platform/probe.h"
#include "platform/snapshot.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>

namespace gk::chams {
namespace {
namespace ol = game::outline;
namespace mat = game::material;

struct Hero {
    uintptr_t pawn = 0;
    Seen seen;
};
struct View {
    double time = 0;
    Wants wants;
    int n = 0;
    Hero hero[game::kMaxHeroes];
};
Triple<View> g_view;   // writer: the worker; reader: the game's main thread

// The fill's material at each strength asked for (5% steps), made once
// each from the game's own fill material's text (game/outline, game/material).
struct Made {
    int pct = 0;
    uintptr_t handle = 0;   // 0: making it failed
};
Made g_made[20];
int g_nmade = 0;
mat::Api g_api;
double g_api_at = -1;   // when the material system was last looked for
char g_fill_why[160] = "";
Probe p_fill{"Chams", "Fill"};

uintptr_t fill_for(int pct, double time) {
    for (int i = 0; i < g_nmade; ++i)
        if (g_made[i].pct == pct) return g_made[i].handle;
    if (!g_api) {
        if (g_api_at >= 0 && time - g_api_at < 5) return 0;
        g_api_at = time;
        g_api = mat::locate();
        if (!g_api) {
            snprintf(g_fill_why, sizeof g_fill_why, "%s", g_api.why);
            return 0;
        }
        GK_INFO("[chams] %s", g_api.why);
    }
    if (g_nmade >= (int)std::size(g_made)) return 0;
    char text[640], name[40];
    ol::fill_text(pct / 100.f, text, sizeof text);
    snprintf(name, sizeof name, "gk_chams_fill_%d", pct);
    Made& m = g_made[g_nmade++];
    m.pct = pct;
    m.handle = mat::make(g_api, name, text, g_fill_why, sizeof g_fill_why);
    if (m.handle) GK_INFO("[chams] made the fill at %d%%", pct);
    else GK_WARN("[chams] no fill at %d%%: %s", pct, g_fill_why);
    return m.handle;
}

// The game's own fill while chams is off; ours, at the chosen strength, while on.
bool fill(bool on, double time) {
    if (!on) {
        ol::use_fill(0);
        p_fill.set("the game's own");
        return true;
    }
    const int pct = std::clamp((int)std::lround(opacity.get() / 5.f) * 5, 10, 100);
    const uintptr_t h = fill_for(pct, time);
    if (!h || !ol::use_fill(h)) {
        ol::use_fill(0);
        p_fill.set("the game's own (0.2 alpha): %s", *g_fill_why ? g_fill_why : "the fill's slot isn't known");
        return false;
    }
    p_fill.set("ours at %d%%", pct);
    return true;
}

void tick(const ev::Tick& t) {
    View& v = g_view.back();
    v.time = t.time;
    v.n = 0;
    const bool models = enabled && style.get() == 0 && t.in_match;
    model::update(t.time, models);
    const bool outline = enabled && style.get() == 1;
    v.wants = {outline,           outline && teammates.get(), to_health.get(), enemy_color.get(),
               team_color.get(), behind.get(),                hidden_color.get()};
    const bool solid = fill(outline && t.in_match, t.time);
    if (models) {
        g_view.publish();
        return;
    }
    if (!enabled.get()) {
        feature.set(Health::Off);
        g_view.publish();
        return;
    }
    if (t.in_match) {
        const game::World& w = game::world::for_worker();
        for (int i = 0; i < w.heroes && v.n < game::kMaxHeroes; ++i) {
            const game::Hero& h = w.hero[i];
            if (!w.local.valid || h.handle == w.local.pawn || !player_relation(w.local.team, h.team, h.enemy)) continue;
            const uintptr_t pawn = h.handle ? game::ents::from_handle(h.handle) : 0;
            if (!pawn) continue;
            Hero& e = v.hero[v.n++];
            e.pawn = pawn;
            // Behind cover by the same sight ESP uses: hidden only when every
            // point traced was blocked; not traced yet stays the visible colour.
            const bool covered = h.enemy && game::los::hero(h.handle, t.time) == game::los::Seen::Hidden;
            e.seen = {true, h.enemy, h.alive, h.dormant, covered};
        }
    }
    g_view.publish();
    if (!t.in_match) feature.set(Health::Waiting, "waiting for a match");
    else if (!solid) feature.set(Health::Degraded, "the fill is the game's own, faint: Developer, probes, Chams has why");
    else feature.set(Health::Ok);
}
GK_SUBSCRIBE(ev::tick, tick, ev::order::late);

void shutdown() { ol::use_fill(0); }
GK_SUBSCRIBE(ev::shutdown, shutdown, ev::order::first);

Probe p_chams{"Chams", "Last frame"};
int g_covered = 0, g_asked = 0;   // the game's main thread
double g_next_probe = 0;

void decide(ol::Ask& a) {
    const View& v = g_view.acquire();
    if (!v.wants.enemies || now() - v.time > .5) return;
    ++g_asked;
    Seen s;
    for (int i = 0; i < v.n; ++i)
        if (v.hero[i].pawn == a.pawn) s = v.hero[i].seen;
    if (choose(v.wants, s, a.look)) {
        a.changed = true;
        ++g_covered;
    }
    const double t = now();
    if (t >= g_next_probe) {
        g_next_probe = t + .5;
        p_chams.set("%d of %d pawn answers filled in the last half second", g_covered, g_asked);
        g_covered = g_asked = 0;
    }
}
GK_SUBSCRIBE(ol::on_decide, decide, 0);

} // namespace
} // namespace gk::chams
