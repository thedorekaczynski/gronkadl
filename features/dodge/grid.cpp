// features/dodge/grid.cpp - a dodger's picks and its icons (grid.h).
#include "features/dodge/grid.h"
#include "game/frame.h"
#include "game/items.h"
#include "game/kit.h"
#include "game/world.h"
#include "platform/notice.h"
#include "ui/art.h"
#include "ui/theme.h"
#include "ui/ui.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace gk::dodge {
namespace {

namespace T = game::threats;
namespace kit = game::kit;
namespace co = combat::counter;

constexpr float kCell = 23, kGap = 4, kCaptionH = 18;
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

bool among(const uint32_t* list, int n, uint32_t token) {
    for (int i = 0; i < n; ++i) if (list[i] == token) return true;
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

// The Hero list, shared by every dodger's card: 0 none, else kit::heroes()[g_hero - 1].
int g_hero = 0;

void add(const List& d, Line& l, const T::Threat* t) {
    // A charged shot targets no unit (Delivery None) but is still dodged.
    if (!t || (t->delivery == T::Delivery::None && !t->charged()) || has(l.cell, l.n, t) || l.n >= 32) return;
    if (!d.can(*t)) return;
    l.cell[l.n++] = t;
}

int lines(const List& d, Line* out, int max) {
    int n = 0;
    const game::World* w = game::frame().world;
    if (!g_hero && w && w->in_match)
        for (int i = 0; i < w->heroes && n < max - 2; ++i) {
            const game::Hero& h = w->hero[i];
            if (!h.enemy) continue;
            Line l;
            l.hero = kit::hero_named(h.name);
            if (!l.hero) continue;
            l.name = h.name;
            for (const game::abilities::Slot& s : h.slot)
                if (s.kit) add(d, l, T::by_id(s.kit->id));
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
            for (const kit::Ability& a : kit::kit_of(h)) add(d, l, T::by_id(a.id));
            if (l.n || g_hero) out[n++] = l;
        }
    }
    Line tracked, items;
    tracked.name = "Tracked items";
    int count = 0;
    const T::Threat* all = T::all(count);
    for (int i = 0; i < count; ++i) {
        const auto& t = all[i];
        if (!t.has(T::Flag::Item)) continue;
        const auto* it = game::items::by_id(t.token);
        if (!it || !it->sold || it->street_brawl) continue;
        add(d, t.delivery == T::Delivery::Homing ? tracked : items, &t);
    }
    // "Other" only beside a tracked line: the dash has none to set them apart from.
    items.name = tracked.n ? "Other items" : "Items";
    if (tracked.n && n < max) out[n++] = tracked;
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
    Chain chain = nullptr;
};

float place(const List& d, const Line* l, int n, const Pass& p, const Picks& picked, bool on) {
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
        // Give long names the spare width. Four abilities still fit on
        // one line, and the two shop rows use the same compact spacing.
        const float left = L.hero ? p.x0 + std::min(112.f, p.width - 4 * kCell - 3 * kGap) : p.x0;
        const float cell_size = L.hero ? kCell : 22.f;
        const float step = L.hero ? kCell + kGap : 24.f;
        float x = left;
        if (p.r && L.hero) {
            p.r->rect({p.x0, y, p.width, kCell}, alpha(c.field, .45f), 6);
            const Rect pic{p.x0, y, kCell, kCell};
            p.r->text_fit({pic.r() + kGap, y + 4}, L.name, c.text, ui::F_Caption, left - pic.r() - 2 * kGap);
            if (!L.n) p.r->text({left, y + 4}, "No eligible attacks", c.muted, ui::F_Caption);
            const bool drawn = ui::art::draw(*p.r, pic,
                                             ui::art::icon(L.hero->icon.x, L.hero->icon.y, L.hero->icon.w,
                                                           L.hero->icon.h, ui::art::Look::Picture),
                                             {1, 1, 1, on ? 1.f : .5f}, 6);
            if (!drawn) p.r->rect(pic, c.field, 6);
            if (p.a->hovered && Rect{pic.x, y, left - pic.x, kCell}.contains(p.a->mouse)) ui::area_tooltip(pic, "%s", L.name);
        }
        auto cell = [&](const T::Threat& t) {
            if (x + cell_size > p.x0 + p.width + .5f) {
                x = left;
                y += kCell + kGap;
            }
            const Rect box{x, y, cell_size, cell_size};
            x += step;
            if (!p.r) return;
            gfx::Renderer& r = *p.r;
            const bool answered = answers(d, picked, t);
            const bool over = p.a->hovered && box.contains(p.a->mouse);
            r.rect(box, over ? c.field_hover : c.field, 6);
            const kit::Ability* kk = kit::ability(t.id);
            Color tint = answered ? c.text : c.faint;
            if (!on) tint = alpha(tint, tint.a * .5f);
            const Rect glyph{box.x + 3, box.y + 3, box.w - 6, box.h - 6};
            bool drawn = false;
            if (kk && (kk->flags & kit::Flag::Picture))
                // The shop's picture fills the cell in its colours; only its
                // brightness and the frame say answered.
                drawn = ui::art::draw(r, box, ui::art::icon(kk->icon.x, kk->icon.y, kk->icon.w, kk->icon.h,
                                                            ui::art::Look::Picture),
                                      {1, 1, 1, (answered ? 1.f : over ? .7f : .4f) * (on ? 1.f : .5f)}, 6);
            else if (kk)
                drawn = ui::art::draw(r, glyph, ui::art::icon(kk->icon.x, kk->icon.y, kk->icon.w, kk->icon.h,
                                                              ui::art::Look::Glyph), tint);
            if (!drawn) {
                const char letter[2] = {name_of(t)[0], 0};
                r.text({box.center().x - r.text_width(letter, ui::F_Label) * .5f,
                        box.center().y - r.font_height(ui::F_Label) * .5f},
                       letter, tint, ui::F_Label);
            }
            if (answered) {
                r.rect(box, alpha(c.good, on ? .95f : .55f), 6, 1.5f);
                r.rect({box.r() - 7, box.b() - 7, 6, 6}, c.good, 3);
            }
            if (over) {
                const char* kind = "Direct hit";
                switch (t.prediction) {
                case T::Prediction::TrackedItem: kind = "Tracked item"; break;
                case T::Prediction::SelectedLift: kind = "Confirmed target"; break;
                case T::Prediction::Pulse: kind = "Caster area"; break;
                case T::Prediction::ArmedBlast: kind = "First explosion"; break;
                case T::Prediction::Stake: kind = "Capture area"; break;
                case T::Prediction::Sticky:
                case T::Prediction::Charge: kind = "Attached blast"; break;
                case T::Prediction::Venom: kind = "Venom expiry"; break;
                case T::Prediction::Timer: kind = "Timer on you"; break;
                case T::Prediction::Combustion: kind = "Moving blast"; break;
                case T::Prediction::Daggers: kind = "Ground blast"; break;
                case T::Prediction::Spot: kind = "Ground area"; break;
                case T::Prediction::Blast: kind = "Blast"; break;
                case T::Prediction::Charged: kind = "Charged shot"; break;
                case T::Prediction::Escape: kind = "Escape mark"; break;
                default: break;
                }
                char who[96] = "";
                if (p.chain) p.chain(t, who, sizeof who);
                ui::area_tooltip(box, "%s  /  %s  /  %s", name_of(t), kind,
                                 p.chain ? (who[0] ? who : "Not answered") : answered ? "Selected" : "Off");
            }
            if (over && p.a->pressed && on && !flip(d, t))
                notice::post(notice::Kind::Warn, "Too many icons changed: click one back first");
        };
        for (int k = 0; k < L.n; ++k) cell(*L.cell[k]);
        y += kCell + kGap;
    }
    return y - p.y0;
}

} // namespace

combat::counter::Wants Picks::wants() const {
    co::Wants w;
    w.rule = rule;
    w.on = on;
    w.n_on = n_on;
    w.off = off;
    w.n_off = n_off;
    return w;
}

Picks picks(const List& l) {
    Picks p;
    p.rule = l.rule;
    uint32_t on[Picks::kMax], off[Picks::kMax];
    const int n_on = parse(l.on->get(), on, Picks::kMax), n_off = parse(l.off->get(), off, Picks::kMax);
    for (int i = 0; i < n_on; ++i) {
        const T::Threat* t = T::by_token(on[i]);
        if (t && l.can(*t) && !co::by_rule(*t, l.rule)) p.on[p.n_on++] = on[i];
    }
    for (int i = 0; i < n_off; ++i) {
        const T::Threat* t = T::by_token(off[i]);
        if (t && l.can(*t) && co::by_rule(*t, l.rule)) p.off[p.n_off++] = off[i];
    }
    return p;
}

void tidy(const List& l) {
    const Picks p = picks(l);
    uint32_t raw[Picks::kMax];
    if (parse(l.on->get(), raw, Picks::kMax) != p.n_on) write(*l.on, p.on, p.n_on);
    if (parse(l.off->get(), raw, Picks::kMax) != p.n_off) write(*l.off, p.off, p.n_off);
}

void summary(const List& l, char* brief, size_t nb, char* names, size_t nn) {
    const Picks p = picks(l);
    if (!p.n_on && !p.n_off) {
        if (l.rule & co::Against::Everything) snprintf(brief, nb, "Every attack");
        else
            snprintf(brief, nb, "Ults, disables%s%s", (l.rule & co::Against::TrackedItems) ? ", items" : "",
                     (l.rule & co::Against::Delayed) ? ", bombs" : "");
    } else
        snprintf(brief, nb, "Default, +%d -%d", p.n_on, p.n_off);
    size_t at = 0;
    names[0] = 0;
    auto list = [&](const uint32_t* tokens, int count, const char* label) {
        for (int i = 0; i < count && at < nn; ++i) {
            const T::Threat* t = T::by_token(tokens[i]);
            at += (size_t)snprintf(names + at, nn - at, "%s%s%s", i ? ", " : at ? " " : "", i ? "" : label,
                                   t ? name_of(*t) : "?");
        }
        if (count && at < nn) at += (size_t)snprintf(names + at, nn - at, ".");
    };
    list(p.on, p.n_on, "Added: ");
    list(p.off, p.n_off, "Left out: ");
}

bool answers(const List& l, const Picks& p, const T::Threat& t) {
    if (!l.can(t)) return false;
    if (among(p.off, p.n_off, t.token)) return false;
    return among(p.on, p.n_on, t.token) || co::by_rule(t, p.rule);
}

bool flip(const List& l, const T::Threat& t) {
    tidy(l);
    Picks p = picks(l);
    if (remove(p.on, p.n_on, t.token)) return write(*l.on, p.on, p.n_on), true;
    if (remove(p.off, p.n_off, t.token)) return write(*l.off, p.off, p.n_off), true;
    const bool by_default = co::by_rule(t, l.rule);
    uint32_t* list = by_default ? p.off : p.on;
    int& n = by_default ? p.n_off : p.n_on;
    if (n >= kListMax) return false;
    list[n++] = t.token;
    write(by_default ? *l.off : *l.on, list, n);
    return true;
}

void reset(const List& l) {
    l.on->set("");
    l.off->set("");
}

void grid(const List& d, bool on, Chain chain, const char* where) {
    static const char* names[80];
    static int count = 0;
    if (!count) {
        names[count++] = "Current enemies";
        for (const kit::Hero& h : kit::heroes())
            if (count < 80) names[count++] = h.name;
    }
    ui::select("Hero", &g_hero, names, count,
               "Show the current enemies or choose one hero to edit in advance.",
               ui::Icon::users);

    if (on) tidy(d);
    Line l[16];
    const int n = lines(d, l, 16);
    bool heroes = false;
    for (int i = 0; i < n; ++i) heroes |= l[i].hero != nullptr;
    const Picks picked = picks(d);
    const bool any = picked.n_on || picked.n_off;
    // The width is the card's, known once the area is placed: the height
    // takes last frame's. Each card keeps its own.
    struct Width { const char* id; float w; };
    static Width s_width[12]{};
    Width* slot = nullptr;
    for (Width& k : s_width)
        if (k.id == d.id || (!slot && !k.id)) slot = &k;
    if (!slot) slot = &s_width[0];
    if (slot->id != d.id) *slot = {d.id, 210};
    float& width = slot->w;
    const float height = kCaptionH + place(d, l, n, Pass{nullptr, nullptr, 0, 0, width}, picked, on);
    const ui::Area a = ui::area(d.id, height);
    if (!a.r) return;   // not drawn (filtered out): no clip to end
    width = a.rect.w;
    gfx::Renderer& r = *a.r;
    const ui::Palette& c = ui::colors();
    // What it answers with nothing clicked, or how many were set apart.
    char brief[48], names_set[8];
    summary(d, brief, sizeof brief, names_set, sizeof names_set);
    char off[64];
    snprintf(off, sizeof off, "Switch it on%s%s to edit", where ? " under " : "", where ? where : "");
    const char* caption = !on ? off : heroes ? brief : "Choose a hero to see abilities";
    r.text({a.rect.x, a.rect.y + 2}, caption, c.faint, ui::F_Caption);
    if (any) {
        // Back to the rule.
        const char* label = "Reset";
        const float w = r.text_width(label, ui::F_Caption);
        const Rect link{a.rect.r() - w, a.rect.y, w, kCaptionH - 2};
        const bool over = a.hovered && link.contains(a.mouse);
        r.text({link.x, link.y + 2}, label, over ? c.text : c.muted, ui::F_Caption);
        if (over) ui::area_tooltip(link, "Restore the default selection for this defense.");
        if (over && a.pressed) reset(d);
    }
    place(d, l, n, Pass{&r, &a, a.rect.x, a.rect.y + kCaptionH, a.rect.w, chain}, picked, on);
    ui::end_area();
}

} // namespace gk::dodge
