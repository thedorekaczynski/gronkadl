// features/abilities/dodge_card.cpp - Stone Form dodge's card on Ivy's page:
// its switch, Cast early by, and the icons of what it dodges.
//
// The icons are the setting. In a match, a line per enemy hero: their
// portrait and each of their abilities that can reach you. Then the hero
// picked in the Hero list, any of them, so their abilities can be set before
// they are met (out of a match too; the pick isn't saved, what is dodged
// is). Then, always, every active item the shop sells that can (anyone can
// buy one), with the shop's icon. Framed in green: dodged. Dim: not dodged. Crossed out: it goes
// through invulnerability, so Stone Form can't stop it. Ultimates and
// anything that disables are dodged until clicked; a click on any icon flips
// it (dodge.h). Its tooltip is its name.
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

constexpr float kCell = 26, kGap = 5, kCaptionH = 18;
constexpr int kListMax = 13;   // 13 of "%08x," fit in a setting's 128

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

// One enemy's line (their portrait, their abilities), or the items (no hero).
struct Line {
    const kit::Hero* hero = nullptr;
    const char* name = "";
    const T::Threat* cell[32]{};
    int n = 0;
};

bool has(const T::Threat* const* list, int n, const T::Threat* t) {
    for (int i = 0; i < n; ++i) if (list[i] == t) return true;
    return false;
}

// The Hero list: 0 none, else kit::heroes()[g_hero - 1].
int g_hero = 0;

void add(Line& l, const kit::Ability& a) {
    const T::Threat* t = T::by_id(a.id);
    if (t && t->delivery != T::Delivery::None && !has(l.cell, l.n, t) && l.n < 32) l.cell[l.n++] = t;
}

int lines(Line* out, int max) {
    int n = 0;
    const game::World* w = game::frame().world;
    if (w && w->in_match)
        for (int i = 0; i < w->heroes && n < max - 2; ++i) {
            const game::Hero& h = w->hero[i];
            if (!h.enemy) continue;
            Line l;
            l.hero = kit::hero_named(h.name);
            l.name = h.name;
            for (const game::abilities::Slot& s : h.slot)
                if (s.kit) add(l, *s.kit);
            if (l.n) out[n++] = l;
        }
    // The hero picked to set ahead, every ability of theirs (forms too),
    // unless they are already an enemy's line.
    const auto heroes = kit::heroes();
    if (g_hero > 0 && g_hero <= (int)heroes.size() && n < max - 1) {
        const kit::Hero& h = heroes[(size_t)g_hero - 1];
        bool shown = false;
        for (int i = 0; i < n; ++i) shown |= out[i].hero == &h;
        if (!shown) {
            Line l;
            l.hero = &h;
            l.name = h.name;
            for (const kit::Ability& a : kit::kit_of(h)) add(l, a);
            if (l.n) out[n++] = l;
        }
    }
    // Every active item that can reach you.
    Line items;
    items.name = "Items";
    int count = 0;
    const T::Threat* all = T::all(count);
    for (int i = 0; i < count && items.n < 32; ++i)
        if (all[i].has(T::Flag::Item)) items.cell[items.n++] = &all[i];
    if (items.n && n < max) out[n++] = items;
    return n;
}

// Its name as the game shows it: the kit's, else the shop's.
const char* name_of(const T::Threat& t) {
    if (const kit::Ability* k = kit::ability(t.id); k && k->name[0]) return k->name;
    if (const game::items::Item* it = game::items::by_id(t.token); it && it->display[0]) return it->display;
    return t.id;
}


// The icons of every line, placed left to right and wrapped under the
// portrait; drawn when `r` is set. The height they take.
struct Pass {
    gfx::Renderer* r = nullptr;
    const ui::Area* a = nullptr;
    float x0 = 0, y0 = 0, width = 210;
};

float place(const Line* l, int n, const Pass& p, const co::Wants& wants, bool on) {
    float y = p.y0;
    const ui::Palette& c = ui::colors();
    for (int li = 0; li < n; ++li) {
        const Line& L = l[li];
        if (!L.hero) {
            // The items: under their label, from the left edge.
            if (li) y += 4;
            if (p.r) p.r->text({p.x0, y + 2}, L.name, c.muted, ui::F_Caption);
            y += kCaptionH;
        }
        const float left = L.hero ? p.x0 + kCell + kGap : p.x0;   // a hero's: under the portrait's right
        float x = left;
        if (p.r && L.hero) {
            const Rect pic{p.x0, y, kCell, kCell};
            bool drawn = false;
            if (L.hero)
                drawn = ui::art::draw(*p.r, pic, ui::art::icon(L.hero->icon.x, L.hero->icon.y, L.hero->icon.w,
                                                               L.hero->icon.h, ui::art::Look::Picture),
                                      {1, 1, 1, on ? 1.f : .5f}, 6);
            if (!drawn) p.r->rect(pic, c.field, 6);
            if (p.a->hovered && pic.contains(p.a->mouse)) ui::area_tooltip(pic, "%s", L.name);
        }
        auto cell = [&](const T::Threat& t) {
            if (x + kCell > p.x0 + p.width + .5f) {
                x = left;
                y += kCell + kGap;
            }
            const Rect box{x, y, kCell, kCell};
            x += kCell + kGap;
            if (!p.r) return;
            gfx::Renderer& r = *p.r;
            const bool can = co::stoppable(t);
            const bool dodged = can && co::wanted(t, wants);
            const bool over = p.a->hovered && box.contains(p.a->mouse);
            r.rect(box, over && can ? c.field_hover : c.field, 6);
            const kit::Ability* kk = kit::ability(t.id);
            Color tint = dodged ? c.text : can ? c.faint : c.disabled;
            if (!on) tint = alpha(tint, tint.a * .5f);
            const Rect glyph{box.x + 4, box.y + 4, kCell - 8, kCell - 8};
            bool drawn = false;
            if (kk && (kk->flags & kit::Flag::Picture))
                // The shop's picture fills the cell in its colours; only its
                // brightness and the frame say dodged.
                drawn = ui::art::draw(r, box, ui::art::icon(kk->icon.x, kk->icon.y, kk->icon.w, kk->icon.h,
                                                            ui::art::Look::Picture),
                                      {1, 1, 1, (dodged ? 1.f : over && can ? .7f : .4f) * (on ? 1.f : .5f)}, 6);
            else if (kk)
                drawn = ui::art::draw(r, glyph, ui::art::icon(kk->icon.x, kk->icon.y, kk->icon.w, kk->icon.h,
                                                              ui::art::Look::Glyph), tint);
            if (!drawn) {
                const char letter[2] = {name_of(t)[0], 0};
                r.text({box.center().x - r.text_width(letter, ui::F_Label) * .5f,
                        box.center().y - r.font_height(ui::F_Label) * .5f},
                       letter, tint, ui::F_Label);
            }
            if (dodged) r.rect(box, alpha(c.good, on ? .9f : .4f), 6, 1.5f);
            if (!can) r.line({box.x + 5, box.b() - 5}, {box.r() - 5, box.y + 5}, alpha(c.bad, .8f), 1.5f);
            if (over) ui::area_tooltip(box, "%s", name_of(t));
            if (over && p.a->pressed && on && can && !flip(t))
                notice::post(notice::Kind::Warn, "Too many icons changed: click one back first");
        };
        for (int k = 0; k < L.n; ++k) cell(*L.cell[k]);
        y += kCell + kGap;
    }
    return y - p.y0;
}

void grid() {
    Line l[16];
    const int n = lines(l, 16);
    bool heroes = false;
    for (int i = 0; i < n; ++i) heroes |= l[i].hero != nullptr;
    const Picks picked = picks();
    const bool any = picked.n_on || picked.n_off;
    // The width is the card's, known once the area is placed: the height
    // takes last frame's.
    static float s_width = 210;
    const co::Wants wants = picked.wants();
    const bool on = stone_dodge;
    const float height = kCaptionH + place(l, n, Pass{nullptr, nullptr, 0, 0, s_width}, wants, on);
    const ui::Area a = ui::area("dodge-grid", height);
    if (!a.r) return;   // not drawn (filtered out): no clip to end
    s_width = a.rect.w;
    gfx::Renderer& r = *a.r;
    const ui::Palette& c = ui::colors();
    const char* caption = heroes ? "Framed: dodged. Click to change." : "Enemies show here in a match, or pick a hero above.";
    r.text({a.rect.x, a.rect.y + 2}, caption, c.faint, ui::F_Caption);
    if (any) {
        // Back to what's dodged with nothing clicked.
        const char* label = "Reset";
        const float w = r.text_width(label, ui::F_Caption);
        const Rect link{a.rect.r() - w, a.rect.y, w, kCaptionH - 2};
        const bool over = a.hovered && link.contains(a.mouse);
        r.text({link.x, link.y + 2}, label, over ? c.text : c.muted, ui::F_Caption);
        if (over) ui::area_tooltip(link, "Dodge ultimates and disables again, nothing else.");
        if (over && a.pressed) reset();
    }
    place(l, n, Pass{&r, &a, a.rect.x, a.rect.y + kCaptionH, a.rect.w}, wants, on);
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
    w.rule = kDefault;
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
    const bool by_default = co::by_rule(t, kDefault);
    uint32_t* list = by_default ? p.off : p.on;
    int& n = by_default ? p.n_off : p.n_on;
    if (n >= kListMax) return false;
    list[n++] = t.token;
    write(by_default ? stone_dodge_off : stone_dodge_on, list, n);
    return true;
}

void reset() {
    stone_dodge_on.set("");
    stone_dodge_off.set("");
}

void card() {
    const kit::Ability* stone = kit::ability("citadel_ability_tengu_stone_form");
    ui::push_id("stone-dodge");
    ui::card("Stone Form dodge");
    ui::toggle(stone_dodge, stone ? ui::art::icon(stone->icon.x, stone->icon.y, stone->icon.w, stone->icon.h,
                                                  ui::art::Look::Glyph)
                                  : ui::Icon::shield);
    ui::begin_disabled(!stone_dodge);
    ui::slider(stone_dodge_early, ui::Icon::stopwatch);
    ui::end_disabled();
    static const char* names[80];
    static int count = 0;
    if (!count) {
        names[count++] = "None";
        for (const kit::Hero& h : kit::heroes())
            if (count < 80) names[count++] = h.name;
    }
    ui::select("Hero", &g_hero, names, count,
               "Their abilities below, to set what is dodged before you meet them. In a match the enemies show on "
               "their own.",
               ui::Icon::users);
    grid();
    ui::pop_id();
}

} // namespace gk::abilities::dodge
