#include "features/esp/elements.h"
#include "features/combat/targets.h"
#include "features/esp/marks.h"
#include "game/states.h"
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

// "27 m"; tenths under 10 m.
void metres_text(float m, char (&out)[16]) {
    if (m < 10) snprintf(out, sizeof out, "%.1f m", m);
    else snprintf(out, sizeof out, "%.0f m", m);
}

void soul_text(char (&buf)[32], int value) {
    snprintf(buf, sizeof buf, "%d soul%s", value, value == 1 ? "" : "s");
}

bool parry_text(const game::Hero& h, float clock, char (&out)[32]) {
    const float left = game::parry_remaining(h, clock);
    if (left <= 0) return false;
    snprintf(out, sizeof out, "Parry %.1fs", std::ceil(left * 10.f) / 10.f);
    return true;
}

// What can't hurt them and whether they're hidden: "Invulnerable",
// "Bullet immune, invisible"... False when nothing is (or nothing is known).
bool status_text(const game::Hero& h, char (&out)[48]) {
    namespace st = game::states;
    const bool both = combat::bullet_immune(h) && combat::spirit_immune(h);
    const char* hurt = both || (h.states.known() && h.states.has(st::invulnerable)) ? "Invulnerable"
                       : combat::bullet_immune(h)                                   ? "Bullet immune"
                       : combat::spirit_immune(h)                                   ? "Spirit immune"
                                                                                    : nullptr;
    const bool hidden = combat::invisible(h);
    if (!hurt && !hidden) return false;
    if (hurt && hidden) snprintf(out, sizeof out, "%s, invisible", hurt);
    else snprintf(out, sizeof out, "%s", hurt ? hurt : "Invisible");
    return true;
}

// Gold while they can't be hurt, pale blue while only hidden.
Color status_color(const game::Hero& h) {
    return combat::bullet_immune(h) || combat::spirit_immune(h) ? rgb(0xf2c14e) : rgb(0x9cc7ff);
}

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

void items_for(gfx::Renderer& r, const game::Hero& h, Rect b, float metres, float clock, Items& out) {
    for (auto& it : out) it = {};
    read_spots(out);
    // Small boxes keep their bar only: labels on a distant hero are noise.
    const bool text = b.h >= hide_text_below;

    L::Item& hp = out[L::Health];
    hp.on = health && h.max_health > 0;
    hp.bar = true;
    const float w = std::max(1.f, std::round(health_width));
    hp.across = {std::round(b.w), w};
    hp.along = {w, std::round(b.h)};

    // The number is its own element, so it can be dragged apart from the bar.
    L::Item& num = out[L::HealthNumber];
    num.on = hp.on && health_text && text;
    if (num.on) {
        char n[16];
        snprintf(n, sizeof n, "%d", h.health);
        num.across = num.along = {r.text_width(n, ui::F_Caption), r.font_height(ui::F_Caption)};
    }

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
    ab.on = text && abilities && clock > 0;
    const float t = tile_size(b);
    const Point row = mark::abilities_size(t, false, upgrades), column = mark::abilities_size(t, true, upgrades);
    ab.across = {row.x, row.y};
    ab.along = {column.x, column.y};

    auto& balance = out[L::Unspent];
    balance.on = text && unspent && h.unspent >= 0;
    if (balance.on) {
        char buf[32];
        soul_text(buf, h.unspent);
        balance.across = balance.along = {r.text_width(buf, ui::F_Caption), r.font_height(ui::F_Caption)};
    }
    L::Item& far = out[L::Distance];
    far.on = text && distance && metres >= 0;
    if (far.on) {
        char m[16];
        metres_text(metres, m);
        far.across = far.along = {r.text_width(m, ui::F_Caption), r.font_height(ui::F_Caption)};
    }

    L::Item& timer = out[L::Parry];
    char countdown[32];
    timer.on = parry_timer && parry_text(h, clock, countdown);
    if (timer.on) timer.across = timer.along = {r.text_width(countdown, ui::F_Small), r.font_height(ui::F_Small)};

    // Shown at any size: it changes what to shoot.
    L::Item& state = out[L::Status];
    char s[48];
    state.on = status && status_text(h, s);
    if (state.on) state.across = state.along = {r.text_width(s, ui::F_Small), r.font_height(ui::F_Small)};
}

void draw_elements(gfx::Renderer& r, const game::Hero& h, Rect b, Color frame, float metres, float clock, const Items& items,
                   L::Placed* placed) {
    const L::Placed p = L::place(b, items, kElementGap);
    if (placed) *placed = p;
    const Color name = name_color.get();

    const float frac = h.max_health > 0 ? (float)h.health / (float)h.max_health : 0;
    if (p.shown[L::Health]) mark::health_bar(r, p.rect[L::Health], frac, p.vertical[L::Health]);
    if (p.shown[L::HealthNumber]) {
        const Rect t = p.rect[L::HealthNumber];
        char n[16];
        snprintf(n, sizeof n, "%d", h.health);
        mark::label(r, t.center().x, t.y, n, mark::health_color(frac), ui::F_Caption);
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
        mark::abilities(r, {a.x, a.y}, tile_size(b), h, clock, p.vertical[L::Abilities], upgrades);
    }
    if (p.shown[L::Unspent]) {
        const Rect t = p.rect[L::Unspent];
        char buf[32];
        soul_text(buf, h.unspent);
        mark::label(r, t.center().x, t.y, buf, rgb(0x83efd4), ui::F_Caption);
    }
    if (p.shown[L::Distance]) {
        const Rect t = p.rect[L::Distance];
        char m[16];
        metres_text(metres, m);
        mark::label(r, t.center().x, t.y, m, alpha(name, .75f), ui::F_Caption);
    }
    if (p.shown[L::Parry]) {
        const Rect t = p.rect[L::Parry];
        char countdown[32];
        if (parry_text(h, clock, countdown)) mark::label(r, t.center().x, t.y, countdown, parry_color.get(), ui::F_Small);
    }
    if (p.shown[L::Status]) {
        const Rect t = p.rect[L::Status];
        char s[48];
        if (status_text(h, s)) mark::label(r, t.center().x, t.y, s, status_color(h), ui::F_Small);
    }
}

} // namespace gk::esp
