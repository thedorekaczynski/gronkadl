// features/minimap/minimap.cpp - enemy heroes on the game's own minimap.
//
// The worker hands the enemies it read this tick (game/world) to the game's
// main thread through a Triple; the game's minimap update
// (game::minimap::on_update) edits each enemy's row from them
// (features/minimap/logic) for that update only. The icons, the death
// markers and the map are the game's own.
#include "core/clock.h"
#include "features/minimap/logic.h"
#include "features/minimap/settings.h"
#include "game/minimap.h"
#include "game/world.h"
#include "platform/events.h"
#include "platform/probe.h"
#include "platform/snapshot.h"

namespace gk::minimap {
namespace {
namespace mm = game::minimap;

struct Enemy {
    int index = 0;
    Seen seen;
};
struct View {
    double time = 0;
    int n = 0;
    Enemy enemy[game::kMaxHeroes];
};
Triple<View> g_view;   // writer: the worker; reader: the game's main thread

void tick(const ev::Tick& t) {
    if (!enabled.get()) {
        feature.set(Health::Off);
        return;
    }
    mm::want();
    mm::refresh(t.time);
    View& v = g_view.back();
    v.time = t.time;
    v.n = 0;
    mm::Bounds b;
    const bool has_bounds = mm::bounds(b);
    if (t.in_match) {
        const game::World& w = game::world::for_worker();
        for (int i = 0; i < w.heroes && v.n < game::kMaxHeroes; ++i) {
            const game::Hero& h = w.hero[i];
            if (!h.enemy || !h.handle) continue;
            Enemy& e = v.enemy[v.n++];
            e.index = (int)(h.handle & 0x7FFF);
            e.seen = {};
            e.seen.found = true;
            e.seen.living = h.living;
            e.seen.alive = h.alive;
            e.seen.dormant = h.dormant;
            e.seen.health = h.health;
            e.seen.max_health = h.max_health;
            e.seen.placed = has_bounds && !h.dormant && mm::encode(b, h.origin, e.seen.x, e.seen.y);
        }
    }
    g_view.publish();
    if (!t.in_match) feature.set(Health::Waiting, "waiting for a match");
    else if (!mm::teams()) feature.set(Health::Waiting, "no team records found yet");
    else if (!has_bounds) feature.set(Health::Degraded, "the map's box isn't known: enemies are shown where the game places them");
    else feature.set(Health::Ok);
}
GK_SUBSCRIBE(ev::tick, tick, ev::order::late);

// What the last update did, for the Developer page.
struct Counts {
    int rows = 0;      // enemy hero rows
    int on_map = 0;    // of them, visible after our edits
    int shown = 0;     // made visible
    int placed = 0;    // moved to where the hero is now
    int dead = 0;      // marked dead
    int revived = 0;   // health put back after a respawn
};
Probe p_enemies{"Minimap", "Enemies"};
double g_next_probe = 0;   // the game's main thread

void report(const Counts& l, const char* why) {
    const double t = now();
    if (t < g_next_probe) return;
    g_next_probe = t + .25;
    if (why) p_enemies.set("not edited: %s", why);
    else
        p_enemies.set("%d enemy rows (every team's), %d visible; %d shown, %d placed, %d marked dead, %d revived",
                      l.rows, l.on_map, l.shown, l.placed, l.dead, l.revived);
}

void update(mm::Pass& pass) {
    if (!enabled.get()) return;
    const View& v = g_view.acquire();
    Counts l;
    if (!mm::hero_class.usable() || !mm::ally_class.usable()) return report(l, "the hero classes aren't in the client");
    if (now() - v.time > .5) return report(l, "the world is more than half a second old");
    for (const mm::Row& r : pass.rows()) {
        if (r.cls != mm::hero_class.get() && r.cls != mm::ally_class.get()) continue;
        const Enemy* e = nullptr;
        for (int i = 0; i < v.n && !e; ++i)
            if (v.enemy[i].index == r.index) e = &v.enemy[i];
        if (!e) continue;
        ++l.rows;
        const Edit d = decide(r.visible, r.health, e->seen);
        if (d.set_health && pass.health(r, d.health)) ++(d.health ? l.revived : l.dead);
        if (d.move && pass.place(r, d.x, d.y)) ++l.placed;
        const bool shown = d.show && pass.show(r, true);
        if (shown) ++l.shown;
        if (r.visible || shown) ++l.on_map;
    }
    report(l, nullptr);
}
GK_SUBSCRIBE(mm::on_update, update, 0);

} // namespace
} // namespace gk::minimap
