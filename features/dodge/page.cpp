// features/dodge/page.cpp - the Combat / Dodge page, in two columns like
// the other pages:
//   - left, your dodges: a card each (Dash for every hero, Stone Form for
//     Ivy), the switch with its timing behind the gear, what it's doing now
//     in a match, and the last thing it did. The one for the hero you play
//     comes first;
//   - right, the enemy attacks: one grid of every enemy's abilities and the
//     items that reach you, framed where the dodge picked above it answers
//     them. A click changes that one.
// Ivy's hero page has a small card of its own beside Stone Form's
// (stone_link_card): the switch, what it dodges, and the way here.
#include "core/clock.h"
#include "features/dodge/dodge.h"
#include "features/dodge/settings.h"
#include "game/frame.h"
#include "game/kit.h"
#include "ui/art.h"
#include "ui/menu.h"
#include "ui/ui.h"
#include <cstring>
#include <mutex>

namespace gk::dodge {
namespace {

namespace T = game::threats;
namespace co = combat::counter;

// A straight flight: a projectile or bullet that doesn't home. Stepping
// aside takes you out of it.
bool straight(const T::Threat& t) {
    return (t.delivery == T::Delivery::Projectile || t.delivery == T::Delivery::Bullet) && t.tracking <= 0 &&
           t.speed > 0;
}

bool stoppable(const T::Threat& t) { return co::stoppable(t); }

const List kDash{"dash-grid", &dash_on, &dash_off, co::Against::Ultimates | co::Against::Disables, straight, true,
                 "Framed: dashed out of. Click to change."};
const List kStone{"stone-grid", &stone_on, &stone_off, co::Against::Ultimates | co::Against::Disables, stoppable,
                  false, "Framed: dodged. Click to change."};

std::mutex g_now_lock;
Now g_dash_now, g_stone_now;

// Which dodge the attacks grid sets. Follows the hero you play until picked.
cfg::Choice g_for{"dodge.page.for", "Set for", 0, {"Dash", "Stone Form"},
                  "Which dodge the icons below set: framed ones are what it answers.", cfg::NoSave | cfg::NoBind};
bool g_for_picked = false;

ui::Icon icon_of(const char* id, ui::Icon fallback) {
    const game::kit::Ability* a = game::kit::ability(id);
    return a ? ui::art::icon(a->icon.x, a->icon.y, a->icon.w, a->icon.h, ui::art::Look::Glyph) : fallback;
}

// The hero you play, by the kit's name ("Ivy"); "" out of a match.
const char* playing() {
    const game::World* w = game::frame().world;
    if (!w || !w->in_match || !w->local.hero[0]) return "";
    const game::kit::Hero* h = game::kit::hero_named(w->local.hero);
    return h ? h->name : "";
}

// "4 s ago", "2 min ago".
void ago(double at, char (&out)[24]) {
    const double s = now() - at;
    if (s < 60) snprintf(out, sizeof out, "%.0f s ago", s < 1 ? 1. : s);
    else snprintf(out, sizeof out, "%.0f min ago", s / 60);
}

void last_line(const Now& n, const char* verb) {
    if (n.last_at < 0 || !n.last[0]) return;
    char when[24];
    ago(n.last_at, when);
    ui::fact(ui::Icon::clock, "%s %s, %s", verb, n.last, when);
}

// What the icons are set to, in a line: "Ultimates and disables, 2 more,
// 1 never".
void picks_line(const List& l, char (&out)[96]) {
    const Picks p = picks(l);
    int n = snprintf(out, sizeof out, "Ultimates and disables");
    if (p.n_on && n > 0 && n < (int)sizeof out) n += snprintf(out + n, sizeof out - n, ", %d more", p.n_on);
    if (p.n_off && n > 0 && n < (int)sizeof out) snprintf(out + n, sizeof out - n, ", %d never", p.n_off);
}

void attacks_card(bool ivy) {
    ui::push_id("enemy-attacks");
    if (ui::card("Enemy attacks")) {
        if (!g_for_picked) g_for.set(ivy ? 1 : 0);
        const int before = g_for.get();
        ui::choice(g_for, ui::Icon::sliders);
        if (g_for.get() != before) g_for_picked = true;
        const bool stone_set = g_for.get() == 1;
        grid(stone_set ? kStone : kDash, stone_set ? (bool)stone : (bool)dash);
    }
    ui::pop_id();
}

void page() {
    const bool ivy = !strcmp(playing(), "Ivy");
    ui::column(0);
    if (ivy) stone_card();
    dash_card();
    if (!ivy) stone_card();
    ui::column(1);
    attacks_card(ivy);
    ui::column(-1);
}

ui::Page p{"Combat", "Dodge", "General", page, ui::Icon::running, 0, 35};

} // namespace

const List& dash_list() { return kDash; }
const List& stone_list() { return kStone; }

Now dash_now() {
    std::lock_guard lock(g_now_lock);
    return g_dash_now;
}
Now stone_now() {
    std::lock_guard lock(g_now_lock);
    return g_stone_now;
}
void set_dash_now(const Now& n) {
    std::lock_guard lock(g_now_lock);
    g_dash_now = n;
}
void set_stone_now(const Now& n) {
    std::lock_guard lock(g_now_lock);
    g_stone_now = n;
}

void dash_card() {
    ui::push_id("dash-dodge");
    if (ui::card("Dash", "Every hero")) {
        ui::toggle(dash, icon_of("citadel_ability_dash", ui::Icon::running));
        if (ui::gear("When it dashes")) {
            ui::slider(dash_early, ui::Icon::stopwatch);
            ui::slider(dash_keep, ui::Icon::bolt);
            ui::end_gear();
        }
        ui::note("Dashes out of an ability or item flying straight at you, the way that keeps it farthest off.");
        const Now n = dash_now();
        if (dash && n.in_match) {
            if (n.why == gate::Why::Ready) ui::stat_tone("Now", ui::Tone::Good, "Ready, %.0f stamina", n.stamina);
            else ui::stat_tone("Now", ui::Tone::Warn, "Can't dash: %s", gate::why_name(n.why));
        }
        char what[96];
        picks_line(kDash, what);
        ui::stat("Answers", "%s", what);
        last_line(n, "Dashed");
    }
    ui::pop_id();
}

void stone_card() {
    ui::push_id("stone-dodge");
    if (ui::card("Stone Form", "Ivy")) {
        ui::toggle(stone, icon_of("citadel_ability_tengu_stone_form", ui::Icon::shield));
        if (ui::gear("When it casts")) {
            ui::slider(stone_early, ui::Icon::stopwatch);
            ui::end_gear();
        }
        ui::note("Turns to stone just before something its invulnerability stops lands on you.");
        const Now n = stone_now();
        if (stone && n.in_match) {
            if (!n.applies) ui::stat_tone("Now", ui::Tone::Neutral, "Works while you play Ivy");
            else if (n.ready) ui::stat_tone("Now", ui::Tone::Good, "Ready");
            else ui::stat_tone("Now", ui::Tone::Warn, "Stone Form is cooling down");
        }
        char what[96];
        picks_line(kStone, what);
        ui::stat("Answers", "%s", what);
        last_line(n, "Cast against");
    }
    ui::pop_id();
}

void stone_link_card() {
    ui::push_id("stone-dodge-link");
    if (ui::card("Stone Form dodge")) {
        ui::toggle(stone, icon_of("citadel_ability_tengu_stone_form", ui::Icon::shield));
        char what[96];
        picks_line(kStone, what);
        ui::stat("Answers", "%s", what);
        if (ui::button("Choose what it dodges", ui::Style::Secondary,
                       "Opens Combat / Dodge, where each enemy ability and item is an icon to click.",
                       ui::Icon::running)) {
            g_for.set(1);
            g_for_picked = true;
            ui::open_page("Combat/Dodge");
        }
    }
    ui::pop_id();
}

} // namespace gk::dodge
