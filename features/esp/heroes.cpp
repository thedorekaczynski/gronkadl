// features/esp/heroes.cpp - Player ESP: a box, a health bar, names and the
// stick figure on each hero in this frame's world. What it decides lives
// here; how things look is marks.cpp; where a hero is, game/screen.
#include "features/esp/edit.h"
#include "features/esp/elements.h"
#include "features/esp/marks.h"
#include "features/esp/settings.h"
#include "game/screen.h"
#include "platform/events.h"
#include "ui/theme.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace gk::esp {
namespace {

Color color_for(const game::Hero& h, game::Sight s) {
    if (s == game::Sight::Lost) return last_known_color;
    if (!h.enemy) return box_team;
    switch (s) {
    case game::Sight::Seen: return box_visible;
    case game::Sight::Hidden: return box_hidden;
    case game::Sight::Lost: return last_known_color;
    }
    return box_visible;
}

bool wanted(const game::Hero& h, game::Sight s) {
    if (!h.alive) return false;
    if (enemies_only && !h.enemy) return false;
    if (visible_only && s != game::Sight::Seen) return false;
    if (s == game::Sight::Lost && !last_known) return false;
    return true;
}

void draw_hero(gfx::Renderer& r, const game::Frame& f, const game::Hero& h, game::Sight s, Rect b) {
    const Color c = color_for(h, s);
    const bool lost = s == game::Sight::Lost;
    if (skeleton && !lost && h.segments) mark::figure(r, f, h, skeleton_color, 1.2f);
    if (box) mark::box(r, b, c, box_style);
    // The rest where the user put it (features/esp/layout). A hero last seen
    // a while ago has no bar or cooldowns: those numbers stopped being read.
    Items items;
    items_for(r, h, b, lost, f.world->clock, items);
    // With the menu open they can be dragged on the hero (features/esp/edit).
    if (edit::live()) {
        edit::seen(h.handle, b, items);
        edit::adjust(items);
    }
    draw_elements(r, h, b, c, lost, f.world->clock, items);
}

// One place says what state ESP as a whole is in: heroes or units.
void report(const game::Frame& f) {
    if (!enabled && !troopers && !orbs) feature.set(Health::Off);
    else if (!f.view) feature.set(Health::Waiting, "no view matrix: not in a match");
    else feature.set(Health::Ok);
}

void draw(gfx::Renderer& r) {
    live.heroes = live.drawn = 0;
    const game::Frame& f = game::frame();
    report(f);
    if (!enabled || !f.view) return;
    const game::World& w = *f.world;
    const game::Fit fit = box_fit == 0 ? game::Fit::Body : game::Fit::Bounds;
    for (int i = 0; i < w.heroes; ++i) {
        const game::Hero& h = w.hero[i];
        const game::Sight s = game::sight(h);
        if (!wanted(h, s)) continue;
        ++live.heroes;
        Rect b;
        if (!game::hero_rect(f, h, fit, b)) continue;
        if (b.r() < 0 || b.b() < 0 || b.x > f.screen.w || b.y > f.screen.h) continue;
        draw_hero(r, f, h, s, b);
        ++live.drawn;
    }
}
GK_SUBSCRIBE(ev::draw_world, draw, ev::order::late);   // over the units

} // namespace
} // namespace gk::esp
