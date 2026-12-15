#include "features/esp/elements.h"
#include "features/esp/marks.h"
#include "features/esp/settings.h"
#include "ui/theme.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace gk::esp {

namespace L = layout;

namespace {

float portrait_side(Rect b) { return std::clamp(std::round(b.h * .2f), 18.f, 34.f); }
float tile_size(Rect b) { return std::clamp(std::round(b.w * .2f), 14.f, 24.f); }

} // namespace

void read_spots(Items& items) {
    for (int e = 0; e < L::kElements; ++e) {
        items[e].side = std::clamp(spot[e].side.get(), (int)L::Left, (int)L::Bottom);
        items[e].order = spot[e].order.get();
    }
}

void save_spots(const Items& items) {
    for (int e = 0; e < L::kElements; ++e) {
        spot[e].side.set(items[e].side);
        spot[e].order.set(std::clamp(items[e].order, 0, 9));
    }
}

void items_for(gfx::Renderer& r, const game::Hero& h, Rect b, bool lost, float clock, Items& out) {
    for (auto& it : out) it = {};
    read_spots(out);
    // Small boxes keep their bar only: labels on a distant hero are noise.
    const bool text = b.h >= hide_text_below;

    L::Item& hp = out[L::Health];
    hp.on = health && h.max_health > 0 && !lost;
    hp.bar = true;
    const float w = std::max(1.f, std::round(health_width));
    hp.across = {std::round(b.w), w};
    hp.along = {w, std::round(b.h)};

    L::Item& hero = out[L::HeroName];
    hero.on = text && hero_name && h.name[0];
    if (hero.on) hero.across = hero.along = {r.text_width(h.name, ui::F_Small), r.font_height(ui::F_Small)};

    L::Item& player = out[L::PlayerName];
    player.on = text && player_name && h.player[0];
    if (player.on) player.across = player.along = {r.text_width(h.player, ui::F_Caption), r.font_height(ui::F_Caption)};

    L::Item& pic = out[L::Portrait];
    pic.on = text && portrait;
    const float side = portrait_side(b);
    pic.across = pic.along = {side, side};

    L::Item& ab = out[L::Abilities];
    ab.on = text && abilities && !lost && clock > 0;
    const float t = tile_size(b);
    const Point row = mark::abilities_size(t, false), column = mark::abilities_size(t, true);
    ab.across = {row.x, row.y};
    ab.along = {column.x, column.y};
}

void draw_elements(gfx::Renderer& r, const game::Hero& h, Rect b, Color frame, bool lost, float clock, const Items& items,
                   L::Placed* placed) {
    const L::Placed p = L::place(b, items, kElementGap);
    if (placed) *placed = p;
    const Color name = lost ? last_known_color.get() : name_color.get();

    if (p.shown[L::Health]) {
        const Rect bar = p.rect[L::Health];
        const float frac = h.max_health > 0 ? (float)h.health / (float)h.max_health : 0;
        mark::health_bar(r, bar, frac, p.vertical[L::Health]);
        if (health_text && b.h >= hide_text_below) {
            char n[16];
            snprintf(n, sizeof n, "%d", h.health);
            const float fh = r.font_height(ui::F_Caption), tw = r.text_width(n, ui::F_Caption);
            // Standing: over its top. Lying: at its outer end, clear of the box.
            if (p.vertical[L::Health]) mark::label(r, bar.center().x, bar.y - fh - 2, n, mark::health_color(frac), ui::F_Caption);
            else mark::label(r, bar.x - tw * .5f - 4, bar.center().y - fh * .5f, n, mark::health_color(frac), ui::F_Caption);
        }
    }
    if (p.shown[L::HeroName]) {
        const Rect t = p.rect[L::HeroName];
        mark::label(r, t.center().x, t.y, h.name, name, ui::F_Small);
    }
    if (p.shown[L::PlayerName]) {
        const Rect t = p.rect[L::PlayerName];
        mark::label(r, t.center().x, t.y, h.player, alpha(name, .75f), ui::F_Caption);
    }
    if (p.shown[L::Portrait]) mark::portrait(r, p.rect[L::Portrait], h, frame);
    if (p.shown[L::Abilities]) {
        const Rect a = p.rect[L::Abilities];
        mark::abilities(r, {a.x, a.y}, tile_size(b), h, clock, p.vertical[L::Abilities]);
    }
}

} // namespace gk::esp
