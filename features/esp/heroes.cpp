// features/esp/heroes.cpp - Player ESP: a box, a health bar, names and the
// stick figure on each hero in this frame's world. What it decides lives
// here; how things look is marks.cpp; where a hero is, game/screen.
#include "core/clock.h"
#include "features/esp/edit.h"
#include "features/esp/elements.h"
#include "features/esp/marks.h"
#include "features/esp/settings.h"
#include "game/screen.h"
#include "platform/events.h"
#include "platform/probe.h"
#include "ui/theme.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace gk::esp {
namespace {

Color color_for(const game::Hero& h, game::Sight s) {
    if (!h.enemy) return box_team;
    return s == game::Sight::Seen ? box_visible : box_hidden;
}

// A hero the client stopped hearing about (Sight::Lost) isn't drawn: where
// it was is no longer where it is.
bool wanted(const game::Hero& h, game::Sight s) {
    if (!h.alive || s == game::Sight::Lost) return false;
    if (enemies_only && !h.enemy) return false;
    if (visible_only && s != game::Sight::Seen) return false;
    return true;
}

// From your feet to its, in metres, as the rest of the ESP measures range;
// -1 without a local hero.
float metres_to(const game::World& w, const game::Hero& h) {
    return w.local.valid ? game::range_to(w, h.origin) / kUnitsPerMetre : -1;
}

void draw_hero(gfx::Renderer& r, const game::Frame& f, const game::Hero& h, game::Sight s, Rect b) {
    const Color c = color_for(h, s);
    if (skeleton && h.segments) mark::figure(r, f, h, skeleton_color, 1.2f);
    if (box) mark::box(r, b, c, box_style);
    // The rest where the user put it (features/esp/layout).
    const float metres = metres_to(*f.world, h);
    Items items;
    items_for(r, h, b, metres, f.world->clock, items);
    // With the menu open they can be dragged on the hero (features/esp/edit).
    if (edit::live()) {
        edit::seen(h.handle, b, items);
        edit::adjust(items);
    }
    draw_elements(r, h, b, c, metres, f.world->clock, items);
}

// One place says what state ESP as a whole is in: heroes or units.
void report(const game::Frame& f) {
    if (!enabled && !troopers && !orbs) feature.set(Health::Off);
    else if (!f.view) feature.set(Health::Waiting, "no view matrix: not in a match");
    else feature.set(Health::Ok);
}

// Developer / Probes: how many heroes ESP drew, four times a second.
Probe p_heroes{"ESP", "Heroes"};
double g_next_probe = 0;

void draw(gfx::Renderer& r) {
    const game::Frame& f = game::frame();
    report(f);
    int wanted_n = 0, drawn = 0;
    if (enabled && f.view) {
        const game::World& w = *f.world;
        const game::Fit fit = box_fit == 0 ? game::Fit::Body : game::Fit::Bounds;
        for (int i = 0; i < w.heroes; ++i) {
            const game::Hero& h = w.hero[i];
            const game::Sight s = game::sight(h);
            if (!wanted(h, s)) continue;
            ++wanted_n;
            Rect b;
            if (!game::hero_rect(f, h, fit, b)) continue;
            if (b.r() < 0 || b.b() < 0 || b.x > f.screen.w || b.y > f.screen.h) continue;
            draw_hero(r, f, h, s, b);
            ++drawn;
        }
    }
    if (const double t = now(); t >= g_next_probe) {
        g_next_probe = t + .25;
        if (!enabled) p_heroes.set("off");
        else if (!f.view) p_heroes.set("no view matrix");
        else p_heroes.set("%d drawn of %d", drawn, wanted_n);
    }
}
GK_SUBSCRIBE(ev::draw_world, draw, ev::order::late);   // over the units

} // namespace
} // namespace gk::esp
