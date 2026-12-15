// Heroes / <hero>: a page for every hero with an ability that can be assisted,
// from the game's own data (game/kit, generated from the installed game by
// tools/game_art.py).
//
// Every ability gets the same card, on every hero, in the Aim page's two
// columns, with everything in view: no gears, no scrolling.
//   - The switch: the ability's icon and name, which is also the card's title
//     (as Aim's card opens with Aim).
//   - Its mode.
//   - Its own settings (Extra, below). They are greyed while the switch is off
//     or the mode doesn't use them, so a card never changes size.
//   - An indicator it draws over enemies. It needs Ability assist (Heroes /
//     Assist), not the ability's switch.
// The biggest card comes first, top left, and the rest fill in beside it. A
// form's abilities (Silver's werewolf) carry the form's name in their title.
// Abilities nothing can assist aren't listed, and neither are heroes without
// any. The hero you play is pinned first, under "Playing".
#include "features/abilities/settings.h"
#include "game/frame.h"
#include "ui/art.h"
#include "ui/ui.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <deque>
#include <span>
#include <vector>

namespace gk::abilities {
namespace {

namespace kit = game::kit;

ui::Icon glyph(const kit::Ability& a) { return ui::art::icon(a.icon.x, a.icon.y, a.icon.w, a.icon.h, ui::art::Look::Glyph); }
ui::Icon portrait(const kit::Hero& h) { return ui::art::icon(h.icon.x, h.icon.y, h.icon.w, h.icon.h, ui::art::Look::Picture); }

// ---- what each ability has beyond its switch and mode ----

constexpr uint32_t kAnyMode = ~0u;
constexpr uint32_t only(int mode) { return 1u << mode; }

struct Extra {
    cfg::Var* var;
    ui::Icon icon;
    uint32_t modes = kAnyMode;        // the modes that use it; greyed in the others
    cfg::Color* swatch = nullptr;     // a colour beside its switch
    bool indicator = false;           // drawn over enemies: needs Ability assist, not the switch; any mode
    const cfg::Bool* gate = nullptr;  // also greyed while this is off
};

const Extra kSnipe[] = {
    {&snipe_cone, ui::Icon::circle, only(SnipeSilent)},
    {&snipe_draw, ui::Icon::eye, only(SnipeSilent), &snipe_color},
    {&snipe_auto, ui::Icon::bolt, only(SnipeSilent)},
    {&snipe_wait, ui::Icon::hand},
    {&snipe_margin, ui::Icon::heart},
    {&snipe_dwell, ui::Icon::hourglass},
    {&snipe_esp, ui::Icon::skull, kAnyMode, nullptr, true},
};
const Extra kDagger[] = {
    {&dagger_esp, ui::Icon::skull, kAnyMode, nullptr, true},
    {&dagger_margin, ui::Icon::heart, kAnyMode, nullptr, true, &dagger_esp},
};
const Extra kOwl[] = {
    {&owl_esp, ui::Icon::skull, kAnyMode, nullptr, true},
    {&owl_wide, ui::Icon::map, kAnyMode, nullptr, true, &owl_esp},
    {&owl_notify, ui::Icon::bell, kAnyMode, nullptr, true},
};
const Extra kStone[] = {
    {&stone_target, ui::Icon::crosshair_dot},
    {&stone_range, ui::Icon::ruler},
    {&stone_strength, ui::Icon::gauge},
    {&stone_lead, ui::Icon::arrow_up_right},
};

struct Extras { const char* id; std::span<const Extra> rows; };
const Extras kExtras[] = {
    {"citadel_ability_hornet_snipe", kSnipe},
    {"ability_sleep_dagger", kDagger},
    {"ability_guided_arrow", kOwl},
    {"citadel_ability_tengu_stone_form", kStone},
};

std::span<const Extra> extras_of(const kit::Ability& a) {
    for (const Extras& e : kExtras) if (!strcmp(e.id, a.id)) return e.rows;
    return {};
}

bool listed(const kit::Ability& a) { return assisted(a) || !extras_of(a).empty(); }

// ---- the card ----

bool stacked(const cfg::Var& v) { return v.type() == cfg::Type::Float || v.type() == cfg::Type::Int; }

void control(const Extra& e) {
    cfg::Var& v = *e.var;
    switch (v.type()) {
    case cfg::Type::Bool:
        if (e.swatch) ui::toggle_color(static_cast<cfg::Bool&>(v), *e.swatch, e.icon);
        else ui::toggle(static_cast<cfg::Bool&>(v), e.icon);
        break;
    case cfg::Type::Float: ui::slider(static_cast<cfg::Float&>(v), e.icon); break;
    case cfg::Type::Int: ui::slider(static_cast<cfg::Int&>(v), e.icon); break;
    case cfg::Type::Choice: ui::select(static_cast<cfg::Choice&>(v), e.icon); break;
    case cfg::Type::Key: ui::keybind(static_cast<cfg::Key&>(v), e.icon); break;
    default: break;
    }
}

void ability_card(const kit::Ability& a, const char* tag) {
    const Assist* s = assist_of(a);
    const bool on = s && *s->on;
    const int mode = s && s->mode ? s->mode->get() : 0;
    ui::push_id(a.id);
    ui::card(a.name, tag);
    if (s) {
        ui::toggle(*s->on, glyph(a));
        if (s->mode) {
            ui::begin_disabled(!on);
            ui::select(*s->mode, ui::Icon::crosshair_dot);
            ui::end_disabled();
        }
    }
    for (const Extra& e : extras_of(a)) {
        const bool used = (e.indicator ? (bool)assist : !s || on) && (e.modes >> mode & 1) && (!e.gate || *e.gate);
        ui::begin_disabled(!used);
        control(e);
        ui::end_disabled();
    }
    ui::pop_id();
}

// A card's height in row units (a slider is a row and a half), for the order.
int size_of(const kit::Ability& a) {
    int n = assisted(a) ? 4 : 0;
    for (const Extra& e : extras_of(a)) n += stacked(*e.var) ? 3 : 2;
    return n;
}

// ---- the page ----

// The hero you are, even while hexed (game::LocalPlayer::hero).
bool playing(const char* page) {
    const game::World* w = game::frame().world;
    if (!w || !w->in_match || !w->local.hero[0]) return false;
    const kit::Hero* h = kit::hero_named(w->local.hero);
    return h && !strcmp(h->name, page);
}

std::span<const kit::Ability> form_abilities(const kit::Form& f) {
    const auto all = kit::abilities();
    if (f.first >= all.size()) return {};
    return all.subspan(f.first, std::min<size_t>(f.count, all.size() - f.first));
}

struct Entry { const kit::Ability* a; const char* tag; int size; };

void draw_hero() {
    const kit::Hero* h = kit::hero_named(ui::page_name());
    if (!h) return;
    // Its own four in slot order, then each form's; the biggest first.
    std::vector<Entry> cards;
    for (int slot = 0; slot < 4; ++slot)
        if (const kit::Ability* a = kit::signature(*h, slot); a && listed(*a)) cards.push_back({a, nullptr, size_of(*a)});
    char tags[2][32]{};
    int nform = 0;
    for (const kit::Form& f : kit::forms_of(*h)) {
        if (nform == 2) break;
        snprintf(tags[nform], sizeof tags[nform], "%s form", f.name);
        for (const kit::Ability& a : form_abilities(f))
            if (listed(a)) cards.push_back({&a, tags[nform], size_of(a)});
        ++nform;
    }
    std::stable_sort(cards.begin(), cards.end(), [](const Entry& x, const Entry& y) { return x.size > y.size; });
    for (const Entry& e : cards) ability_card(*e.a, e.tag);
}

bool has_settings(const kit::Hero& h) {
    for (const kit::Ability& a : kit::kit_of(h)) if (listed(a)) return true;
    return false;
}

// One page per hero with something to set, alphabetical, after Assist. A
// deque: pages never move once registered.
std::deque<ui::Page> g_pages;
const bool g_built = [] {
    int order = 100;
    for (const kit::Hero& h : kit::heroes()) {
        if (!has_settings(h)) continue;
        ui::Page& p = g_pages.emplace_back("Heroes", h.name, "General", draw_hero, portrait(h), 0, order++);
        p.section = "Heroes";
        p.pinned = playing;
    }
    return true;
}();

} // namespace
} // namespace gk::abilities
