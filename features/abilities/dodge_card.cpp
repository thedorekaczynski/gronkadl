// features/abilities/dodge_card.cpp - Stone Form dodge's card on Ivy's page:
// its switch, Against, Cast early by, and the icons of what it dodges.
//
// The icons: in a match, a line per enemy hero (their portrait, then each of
// their abilities that reaches you), and the active items that do, from any
// enemy. Bright with a green frame: dodged. Dim: not dodged. Crossed out:
// it goes through invulnerability, so Stone Form can't stop it. A click sets
// one apart from Against, or back (dodge.h); its tooltip says what it does.
#include "features/abilities/dodge.h"
#include "features/abilities/settings.h"
#include "game/frame.h"
#include "game/items.h"
#include "game/kit.h"
#include "game/threats.h"
#include "game/world.h"
#include "platform/notice.h"
#include "ui/art.h"
#include "ui/theme.h"
#include "ui/ui.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace gk::abilities::dodge {
namespace {

namespace T = game::threats;
namespace kit = game::kit;
namespace co = combat::counter;

constexpr float kCell = 26, kGap = 5, kLabelH = 18;

// "b1b905a9,0c0ffee0" -> tokens.
int parse(const char* s, uint32_t* out, int max) {
    int n = 0;
    while (s && *s && n < max) {
        char* end = nullptr;
        const unsigned long v = strtoul(s, &end, 16);
        if (end == s) break;
        if (v) out[n++] = (uint32_t)v;
        s = *end == ',' ? end + 1 : end;
    }
    return n;
}

void write(cfg::Text& v, const uint32_t* list, int n) {
    char s[cfg::Text::kCap]{};
    size_t at = 0;
    for (int i = 0; i < n && at + 10 < sizeof s; ++i) at += snprintf(s + at, sizeof s - at, "%s%08x", i ? "," : "", list[i]);
    v.set(s);
}

bool remove(uint32_t* list, int& n, uint32_t token) {
    for (int i = 0; i < n; ++i)
        if (list[i] == token) {
            list[i] = list[--n];
            return true;
        }
    return false;
}

// What the card shows: the abilities and items, grouped.
struct Group {
    const kit::Hero* hero = nullptr;      // null: the items
    const char* name = "";
    const T::Threat* rows[24]{};
    int n = 0;
};

void add(Group& g, const char* id) {
    const T::Threat* t = T::by_id(id);
    if (!t || t->delivery == T::Delivery::None || g.n >= (int)(sizeof g.rows / sizeof g.rows[0])) return;
    for (int i = 0; i < g.n; ++i) if (g.rows[i] == t) return;
    g.rows[g.n++] = t;
}

int groups(Group* out, int max) {
    int n = 0;
    const game::World* w = game::frame().world;
    if (w && w->in_match)
        for (int i = 0; i < w->heroes && n < max - 1; ++i) {
            const game::Hero& h = w->hero[i];
            if (!h.enemy) continue;
            Group g;
            g.hero = kit::hero_named(h.name);
            g.name = h.name;
            for (const game::abilities::Slot& s : h.slot) if (s.kit) add(g, s.kit->id);
            if (g.n) out[n++] = g;
        }
    Group items;
    items.name = "Items";
    int count = 0;
    const T::Threat* all = T::all(count);
    for (int i = 0; i < count; ++i)
        if (all[i].has(T::Flag::Item)) add(items, all[i].id);
    if (items.n && n < max) out[n++] = items;
    return n;
}

// Its name as the game shows it: the kit's, else the shop's.
const char* name_of(const T::Threat& t) {
    if (const kit::Ability* k = kit::ability(t.id); k && k->name[0]) return k->name;
    if (const game::items::Item* it = game::items::by_id(t.token); it && it->display[0]) return it->display;
    return t.id;
}

int per_line(float width) { return std::max(2, (int)((width + kGap) / (kCell + kGap))); }

// Lines a group takes: a hero's portrait is its first cell; the items sit
// under their label.
int lines_of(const Group& g, int per) {
    const int cells = g.n + (g.hero ? 1 : 0);
    return (cells + per - 1) / per;
}

// The tooltip of one icon.
void describe(Rect at, const T::Threat& t, bool dodged) {
    const char* name = name_of(t);
    if (!co::stoppable(t)) {
        ui::area_tooltip(at, "%s goes through invulnerability: Stone Form can't stop it.", name);
        return;
    }
    char does[96] = "";
    T::effect_names(t.effects, does, sizeof does);
    char when[48] = "";
    if (t.after > 0) snprintf(when, sizeof when, ", %.1f s after the cast", t.after);
    ui::area_tooltip(at, "%s%s%s%s. %s", name, does[0] ? ": " : "", does, when,
                     dodged ? "Dodged. Click to leave it." : "Not dodged. Click to dodge it too.");
}

void grid() {
    Group g[8];
    const int ng = groups(g, 8);
    const game::World* w = game::frame().world;
    const bool in_match = w && w->in_match;
    // The width is the card's, known once the area is placed: the height
    // takes last frame's.
    static float s_width = 210;
    const int per = per_line(s_width);
    float height = in_match ? 0 : kLabelH;
    for (int i = 0; i < ng; ++i) height += (g[i].hero ? 0 : kLabelH) + lines_of(g[i], per) * (kCell + kGap);
    const ui::Area a = ui::area("dodge-grid", height);
    if (!a.r) return;   // not drawn (filtered out): no clip to end
    s_width = a.rect.w;
    gfx::Renderer& r = *a.r;
    const ui::Palette& c = ui::colors();
    const bool on = stone_dodge;
    const Picks p = picks();
    const co::Wants wants = p.wants();
    float y = a.rect.y;
    if (!in_match) {
        r.text({a.rect.x, y + 2}, "Each enemy's abilities show here in a match.", c.faint, ui::F_Caption);
        y += kLabelH;
    }
    for (int gi = 0; gi < ng; ++gi) {
        const Group& G = g[gi];
        float x = a.rect.x;
        int col = 0;
        if (G.hero) {
            const Rect pic{x, y, kCell, kCell};
            const ui::Icon i = ui::art::icon(G.hero->icon.x, G.hero->icon.y, G.hero->icon.w, G.hero->icon.h,
                                             ui::art::Look::Picture);
            if (!ui::art::draw(r, pic, i, {1, 1, 1, on ? 1.f : .5f}, 6)) r.rect(pic, c.field, 6);
            if (a.hovered && pic.contains(a.mouse)) ui::area_tooltip(pic, "%s", G.name);
            col = 1;
        } else {
            r.text({x, y + 2}, G.name, c.muted, ui::F_Caption);
            y += kLabelH;
        }
        for (int k = 0; k < G.n; ++k) {
            if (col >= per) {
                col = 0;
                y += kCell + kGap;
            }
            const T::Threat& t = *G.rows[k];
            const Rect cell{a.rect.x + col * (kCell + kGap), y, kCell, kCell};
            ++col;
            const bool can = co::stoppable(t);
            const bool dodged = can && co::wanted(t, wants);
            const bool over = a.hovered && cell.contains(a.mouse);
            r.rect(cell, over && can ? c.field_hover : c.field, 6);
            if (dodged) r.rect(cell, alpha(c.good, on ? .9f : .4f), 6, 1.5f);
            const kit::Ability* kk = kit::ability(t.id);
            Color tint = dodged ? c.text : can ? c.faint : c.disabled;
            if (!on) tint = alpha(tint, tint.a * .5f);
            const Rect glyph{cell.x + 4, cell.y + 4, kCell - 8, kCell - 8};
            bool drawn = false;
            if (kk && (kk->flags & kit::Flag::Picture))
                // A picture keeps its colours; only its brightness says dodged.
                drawn = ui::art::draw(r, glyph, ui::art::icon(kk->icon.x, kk->icon.y, kk->icon.w, kk->icon.h,
                                                              ui::art::Look::Picture),
                                      {1, 1, 1, dodged ? (on ? 1.f : .5f) : .35f}, 4);
            else if (kk)
                drawn = ui::art::draw(r, glyph, ui::art::icon(kk->icon.x, kk->icon.y, kk->icon.w, kk->icon.h,
                                                              ui::art::Look::Glyph), tint);
            if (!drawn) {
                const char letter[2] = {name_of(t)[0], 0};
                r.text({cell.center().x - r.text_width(letter, ui::F_Label) * .5f,
                        cell.center().y - r.font_height(ui::F_Label) * .5f},
                       letter, tint, ui::F_Label);
            }
            if (!can) r.line({cell.x + 5, cell.b() - 5}, {cell.r() - 5, cell.y + 5}, alpha(c.bad, .8f), 1.5f);
            if (over) describe(cell, t, dodged);
            if (over && a.pressed && on && can && !flip(t))
                notice::post(notice::Kind::Warn, "Too many set apart from Against: click one back first");
        }
        y += kCell + kGap;
    }
    ui::end_area();
}

} // namespace

Picks picks() {
    Picks p;
    p.n_on = parse(stone_dodge_on.get(), p.on, Picks::kMax);
    p.n_off = parse(stone_dodge_off.get(), p.off, Picks::kMax);
    return p;
}

co::Wants Picks::wants() const {
    co::Wants w;
    w.rule = (co::Against)stone_dodge_against.get();
    w.on = on;
    w.n_on = n_on;
    w.off = off;
    w.n_off = n_off;
    return w;
}

bool flip(const T::Threat& t) {
    Picks p = picks();
    if (remove(p.on, p.n_on, t.token)) return write(stone_dodge_on, p.on, p.n_on), true;
    if (remove(p.off, p.n_off, t.token)) return write(stone_dodge_off, p.off, p.n_off), true;
    const bool rule = co::by_rule(t, (co::Against)stone_dodge_against.get());
    uint32_t* list = rule ? p.off : p.on;
    int& n = rule ? p.n_off : p.n_on;
    if (n >= 13) return false;   // 13 of "%08x," fit in the setting's 128
    list[n++] = t.token;
    write(rule ? stone_dodge_off : stone_dodge_on, list, n);
    return true;
}

void card() {
    const kit::Ability* stone = kit::ability("citadel_ability_tengu_stone_form");
    ui::push_id("stone-dodge");
    ui::card("Stone Form dodge");
    ui::toggle(stone_dodge, stone ? ui::art::icon(stone->icon.x, stone->icon.y, stone->icon.w, stone->icon.h,
                                                  ui::art::Look::Glyph)
                                  : ui::Icon::shield);
    ui::begin_disabled(!stone_dodge);
    ui::select(stone_dodge_against, ui::Icon::filter);
    ui::slider(stone_dodge_early, ui::Icon::stopwatch);
    ui::end_disabled();
    grid();
    ui::pop_id();
}

} // namespace gk::abilities::dodge
