// Heroes / <hero>: a page for every hero with an ability that can be assisted,
// from the game's own data (game/kit, generated from the installed game by
// tools/game_art.py).
//
// Everything an ability does is set on its own card: nothing is shared
// between abilities or heroes. Every card is built the same way, in the Aim
// page's two columns, with everything in view (no scrolling):
//   - The switch: the ability's icon and name, which is also the card's title
//     (as Aim's card opens with Aim). An aimed ability's secondary aiming
//     (line of sight, where on the body, the request, the circle, steering)
//     is behind the gear on it.
//   - Its mode, and an aimed ability's target cone.
//   - Its own settings (Extra, below). They are greyed while the switch is off
//     or the mode doesn't use them, so a card never changes size.
//   - A mark it draws over enemies: it has its own switch, and runs whether
//     or not the ability's assist is on.
//   - A card of its own beside it, in the right column (Stone Form's dodge).
// The biggest card comes first, top left, and the rest fill in beside it. A
// form's abilities (Silver's werewolf) carry the form's name in their title.
// Abilities nothing can assist aren't listed, and neither are heroes without
// any. The hero you play is pinned first, under "Playing".
#include "features/combat/guards.h"
#include "features/dodge/dodge.h"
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

// A cone setting's icon: the drawn cone (game_art.py's marks). Rows in the
// tables below name it by kCone, resolved as they're drawn.
constexpr ui::Icon kCone = ui::Icon(0x3FFFFF01u);
// The card's own ability's icon (Assassinate's on its kill charge).
constexpr ui::Icon kOwn = ui::Icon(0x3FFFFF02u);
ui::Icon resolve(ui::Icon i, const kit::Ability* a = nullptr) {
    if (i == kOwn) return a ? glyph(*a) : ui::Icon::skull;
    if (i != kCone) return i;
    const kit::Mark* m = kit::mark("cone");
    return m ? ui::art::icon(m->icon.x, m->icon.y, m->icon.w, m->icon.h, ui::art::Look::Glyph) : ui::Icon::circle;
}

// ---- what each ability has beyond its switch and mode ----

constexpr uint32_t kAnyMode = ~0u;
constexpr uint32_t only(int mode) { return 1u << mode; }

struct Extra {
    cfg::Var* var;
    ui::Icon icon;
    uint32_t modes = kAnyMode;        // the modes that use it; greyed in the others
    cfg::Color* swatch = nullptr;     // a colour beside its switch
    bool own = false;                 // drawn over enemies: its own switch, not the ability's; any mode
    const cfg::Bool* gate = nullptr;  // also greyed while this is off
};

constexpr uint32_t kSnipeCone = only(SnipeSilent) | only(SnipeDynamic);
const Extra kSnipe[] = {
    {&snipe_cone, kCone, kSnipeCone},
    {&snipe_draw, ui::Icon::eye, kSnipeCone, &snipe_color},
    {&snipe_priority, ui::Icon::list, kSnipeCone},
    {&snipe_auto, ui::Icon::skull, only(SnipeTrigger) | only(SnipeSilent)},
    {&snipe_margin, ui::Icon::heart},
    {&snipe_esp, kOwn, kAnyMode, nullptr, true},
    {&snipe_range, ui::Icon::ruler, kAnyMode, nullptr, true, &snipe_esp},
};
const Extra kOwl[] = {
    {&owl_esp, ui::Icon::skull, kAnyMode, nullptr, true},
    {&owl_wide, ui::Icon::map, kAnyMode, nullptr, true, &owl_esp},
    {&owl_range, ui::Icon::radar, kAnyMode, nullptr, true, &owl_esp},
    {&owl_distance, ui::Icon::ruler, kAnyMode, nullptr, true},
    {&owl_buffer, ui::Icon::heart, kAnyMode, nullptr, true},
    {&owl_notify, ui::Icon::bell, kAnyMode, nullptr, true},
};
const Extra kBlow[] = {
    {&blow_esp, ui::Icon::skull, kAnyMode, nullptr, true},
};
const Extra kStone[] = {
    {&stone_target, ui::Icon::crosshair_dot},
    {&stone_range, ui::Icon::ruler},
    {&stone_strength, ui::Icon::gauge},
};

struct Extras { const char* id; std::span<const Extra> rows; };
const Extras kExtras[] = {
    {"citadel_ability_hornet_snipe", kSnipe},
    {"ability_guided_arrow", kOwl},
    {"citadel_ability_shiv_killing_blow", kBlow},
    {"citadel_ability_tengu_stone_form", kStone},
};

std::span<const Extra> extras_of(const kit::Ability& a) {
    for (const Extras& e : kExtras) if (!strcmp(e.id, a.id)) return e.rows;
    return {};
}

bool needles(const kit::Ability& a) { return !strcmp(a.id, "ability_nurse_healing_needles"); }
bool listed(const kit::Ability& a) {
    return assisted(a) || !extras_of(a).empty() || needles(a) || combat::guards::find(a.id);
}

// ---- the card ----

bool stacked(const cfg::Var& v) { return v.type() == cfg::Type::Float || v.type() == cfg::Type::Int; }

void control(const Extra& e, const kit::Ability& a) {
    cfg::Var& v = *e.var;
    const ui::Icon icon = resolve(e.icon, &a);
    switch (v.type()) {
    case cfg::Type::Bool:
        if (e.swatch) ui::toggle_color(static_cast<cfg::Bool&>(v), *e.swatch, icon);
        else ui::toggle(static_cast<cfg::Bool&>(v), icon);
        break;
    case cfg::Type::Float: ui::slider(static_cast<cfg::Float&>(v), icon); break;
    case cfg::Type::Int: ui::slider(static_cast<cfg::Int&>(v), icon); break;
    case cfg::Type::Choice: ui::select(static_cast<cfg::Choice&>(v), icon); break;
    case cfg::Type::Key: ui::keybind(static_cast<cfg::Key&>(v), icon); break;
    default: break;
    }
}

// An aimed ability's secondary aiming, behind the gear on its switch.
void aimed_gear(const kit::Ability& a, Aimed& m, int mode) {
    if (!ui::gear("Targeting, prediction and cast timing"))
        return;
    ui::toggle(m.visible_only, ui::Icon::eye);
    if (a.aim != kit::Aim::Ground) ui::select(m.point, ui::Icon::crosshair_dot);
    if (a.aim == kit::Aim::Projectile) ui::toggle(m.sure, ui::Icon::target);
    if (mode != Wait) ui::toggle(m.yaw_only, ui::Icon::arrow_up_right);
    ui::heading("Display");
    ui::toggle_color(m.circle, m.color, ui::Icon::circle);
    ui::end_gear();
}

void ability_card(const kit::Ability& a, const char* tag) {
    const Assist* s = assist_of(a);
    const bool on = s && *s->on;
    const int mode = s && s->mode ? s->mode->get() : 0;
    ui::push_id(a.id);
    ui::card(a.name, tag ? tag : needles(a) ? "Ability 3" : nullptr);
    if (needles(a)) {
        ui::toggle(needles_allies, glyph(a));
        ui::toggle(needles_status, ui::Icon::keyboard);
        const auto* w = game::frame().world;
        if (w && w->in_match && w->local.is_nurse() && w->local.valid && w->local.health > 0 && !w->local.form) {
            const auto clip = w->local.clip;
            const bool loaded = clip == game::weapon::Clip::Needles;
            ui::stat_tone("Magazine", loaded ? ui::Tone::Good : ui::Tone::Neutral, "%s",
                          loaded ? "Healing Needles" : clip == game::weapon::Clip::Normal ? "Normal rounds" : "Unknown");
        }
        ui::note("Recast Healing Needles to switch back to normal rounds.");
    }
    if (s) {
        ui::toggle(*s->on, glyph(a));
        if (s->aimed) aimed_gear(a, *s->aimed, mode);
        ui::begin_disabled(!on);
        if (s->mode) ui::select(*s->mode, ui::Icon::crosshair_dot);
        if (s->aimed) ui::slider(s->aimed->cone, resolve(kCone));
        ui::end_disabled();
        if (s->aimed && !(s->aimed->ready.flags() & cfg::Detached)) {
            ui::toggle(s->aimed->ready, ui::Icon::circle_dot);
            if (ui::gear("When the mark shows.")) {
                ui::toggle(s->aimed->ready_kills, ui::Icon::skull);
                ui::end_gear();
            }
        }
    }
    // Rows for some modes only fold away in the others, each run of rows for
    // the same modes as one block; a row that waits on a switch stays,
    // greyed, while that switch is off.
    uint32_t run = 0;          // the modes of the open run, 0 for none
    bool run_open = false;     // its block is drawn (not folded all the way)
    for (const Extra& e : extras_of(a)) {
        const uint32_t modes = !e.own && e.modes != kAnyMode ? e.modes : 0;
        if (modes != run || e.var == &snipe_esp) {
            if (run_open) ui::end_reveal();
            run = 0; run_open = false;
        }
        if (e.var == &snipe_esp) ui::card("Enemy indicators");
        if (modes && !run) {
            run = modes;
            run_open = ui::begin_reveal(e.var->path(), modes >> mode & 1);
        }
        if (modes && !run_open) continue;
        const bool owl_filter = e.var == &owl_wide || e.var == &owl_range;
        const bool used = (e.own || !s || on) &&
                          (owl_filter ? (owl_esp || owl_notify) : (!e.gate || *e.gate)) &&
                          (e.var != &owl_range || !owl_wide);
        ui::begin_disabled(!used);
        control(e, a);
        ui::end_disabled();
    }
    if (run_open) ui::end_reveal();
    ui::pop_id();
}

// A card's height in row units (a slider is a row and a half), for the order.
int size_of(const kit::Ability& a) {
    const Assist* s = assist_of(a);
    int n = s ? 2 + (s->mode ? 2 : 0) + (s->aimed ? 5 : 0) : 0;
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
    for (const Entry& e : cards)
        if (assisted(*e.a) || !extras_of(*e.a).empty() || needles(*e.a)) ability_card(*e.a, e.tag);
    // A guard's dodge (features/combat/guards) gets a card of its own beside
    // the ability's, in the right column.
    for (const Entry& e : cards)
        if (combat::guards::find(e.a->id)) {
            ui::column(assisted(*e.a) ? 1 : 0);
            dodge::guard_link_card(e.a->id);
            ui::column(-1);
            break;
        }
}

bool has_settings(const kit::Hero& h) {
    for (const kit::Ability& a : kit::kit_of(h)) if (listed(a)) return true;
    return false;
}

// One page per hero with something to set, alphabetical. A deque: pages
// never move once registered.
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
