// features/dodge/page.cpp - the Combat / Dodge page, in two columns like
// the other pages:
//   - left, Dash and the selected hero defense, with their timing and picks.
//   - right, the enemy attacks: one grid of every enemy's abilities and the
//     items that reach you, framed where the dodge picked above it answers
//     them. A click changes that one.
// A guard's hero page has a small card of its own beside the ability's
// (guard_link_card): the switch, what it dodges, and the way here.
#include "core/clock.h"
#include "features/combat/guards.h"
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
namespace gd = combat::guards;

// A straight flight: a projectile or bullet that doesn't home. Stepping
// aside takes you out of it.
bool straight(const T::Threat& t) {
    return t.sidesteppable();
}

// What guard I's grant stops (invulnerable, unstoppable).
template <int I>
bool guard_stops(const T::Threat& t) {
    const gd::Guard* g = gd::find(kGuardSets[I].id);
    return g && t.delivery != T::Delivery::Ground && co::stops(t, g->grants);
}

constexpr uint8_t kRule = co::Against::Ultimates | co::Against::Disables;
const List kDash{"dash-grid", &dash_on, &dash_off, kRule, straight, true};
const List kGuardLists[kGuardSetCount] = {
    {"stone-grid", &kGuardSets[0].also, &kGuardSets[0].never, kRule | co::Against::TrackedItems, guard_stops<0>, false},
    {"devil-grid", &kGuardSets[1].also, &kGuardSets[1].never, kRule | co::Against::TrackedItems, guard_stops<1>, false},
    {"shadow-grid", &kGuardSets[2].also, &kGuardSets[2].never, kRule | co::Against::TrackedItems, guard_stops<2>, false},
    {"calico-grid", &kGuardSets[3].also, &kGuardSets[3].never, kRule | co::Against::TrackedItems, guard_stops<3>, false},
    {"pocket-grid", &kGuardSets[4].also, &kGuardSets[4].never, kRule | co::Against::TrackedItems, guard_stops<4>, false},
    {"dynamo-grid", &kGuardSets[5].also, &kGuardSets[5].never, kRule | co::Against::TrackedItems, guard_stops<5>, false},
    {"mina-grid", &kGuardSets[6].also, &kGuardSets[6].never, kRule | co::Against::TrackedItems, guard_stops<6>, false},
};

std::mutex g_now_lock;
Now g_dash_now, g_guard_now[kGuardSetCount];

// Which dodge the attacks grid sets: 0 the dash, then each guard. Follows
// the hero you play until picked.
cfg::Choice g_for{"dodge.page.for", "Set for", 0, {"Dash", "Ivy", "Mirage", "Yamato", "Calico",
                  "Pocket", "Dynamo", "Mina"},
                  "Choose Dash or a hero's defensive ability. Green frames show its selected attacks.", cfg::NoSave | cfg::NoBind};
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

// The guard of the hero you play, or -1.
int played_guard() {
    const char* hero = playing();
    for (int i = 0; hero[0] && i < kGuardSetCount; ++i) {
        const gd::Guard* g = gd::find(kGuardSets[i].id);
        if (g && !strcmp(g->hero, hero)) return i;
    }
    return -1;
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

// Keep the summary short enough for the narrowest card.
void picks_line(const List& l, char (&out)[96]) {
    const Picks p = picks(l);
    if (p.n_on || p.n_off)
        snprintf(out, sizeof out, "Custom (+%d, -%d)", p.n_on, p.n_off);
    else
        snprintf(out, sizeof out, "%s", (l.rule & co::Against::TrackedItems) ?
                 "Ults, disables, locks" : "Ults and disables");
}

void attacks_card(int played) {
    ui::push_id("enemy-attacks");
    if (ui::card("Enemy attacks")) {
        if (!g_for_picked) g_for.set(played < 0 ? 0 : played + 1);
        const int before = g_for.get();
        ui::choice(g_for, ui::Icon::sliders);
        if (g_for.get() != before) g_for_picked = true;
        const int set = g_for.get();
        if (set >= 1 && set <= kGuardSetCount) grid(kGuardLists[set - 1], kGuardSets[set - 1].on);
        else grid(kDash, dash);
    }
    ui::pop_id();
}

void page() {
    const int played = played_guard();
    ui::column(0);
    const int selected = g_for_picked ? g_for.get() - 1 : played;
    if (selected >= 0) guard_card(selected, true);
    dash_card();
    if (selected < 0) ui::note("Choose your hero under Set for to edit their defense.");
    ui::column(1);
    attacks_card(played);
    ui::column(-1);
}

ui::Page p{"Combat", "Dodge", "General", page, ui::Icon::running, 0, 35};

int clamp_guard(int i) { return i < 0 ? 0 : i >= kGuardSetCount ? kGuardSetCount - 1 : i; }

} // namespace

const List& dash_list() { return kDash; }
const List& guard_list(int i) { return kGuardLists[clamp_guard(i)]; }

Now dash_now() {
    std::lock_guard lock(g_now_lock);
    return g_dash_now;
}
Now guard_now(int i) {
    std::lock_guard lock(g_now_lock);
    return g_guard_now[clamp_guard(i)];
}
void set_dash_now(const Now& n) {
    std::lock_guard lock(g_now_lock);
    g_dash_now = n;
}
void set_guard_now(int i, const Now& n) {
    std::lock_guard lock(g_now_lock);
    g_guard_now[clamp_guard(i)] = n;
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
        ui::note("Sidestep straight shots. A dash cannot avoid a tracked item.");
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

void guard_card(int i, bool full) {
    i = clamp_guard(i);
    const GuardSet& set = kGuardSets[i];
    const gd::Guard* g = gd::find(set.id);
    if (!g) return;
    ui::push_id(set.id);
    if (ui::card(g->name, g->hero)) {
        ui::toggle(set.on, icon_of(set.id, ui::Icon::shield));
        if (ui::gear("When it casts")) {
            ui::slider(set.early, ui::Icon::stopwatch);
            ui::end_gear();
        }
        const Now n = guard_now(i);
        if (full) {
            ui::note("%s", set.does);
            if (set.on && n.in_match) {
                if (!n.applies) ui::stat_tone("Now", ui::Tone::Neutral, "Requires %s", g->hero);
                else if (n.ready) ui::stat_tone("Now", ui::Tone::Good, "Ready");
                else ui::stat_tone("Now", ui::Tone::Warn, "On cooldown");
            }
        }
        char what[96];
        picks_line(kGuardLists[i], what);
        ui::stat("Answers", "%s", what);
        if (full) last_line(n, "Cast against");
    }
    ui::pop_id();
}

void guard_link_card(const char* id) {
    int i = -1;
    for (int k = 0; id && k < kGuardSetCount; ++k)
        if (!strcmp(kGuardSets[k].id, id)) i = k;
    const gd::Guard* g = i < 0 ? nullptr : gd::find(id);
    if (!g) return;
    char title[48];
    snprintf(title, sizeof title, "%s dodge", g->name);
    ui::push_id("guard-link");
    if (ui::card(title)) {
        ui::toggle(kGuardSets[i].on, icon_of(id, ui::Icon::shield));
        char what[96];
        picks_line(kGuardLists[i], what);
        ui::stat("Answers", "%s", what);
        if (ui::button("Choose what it dodges", ui::Style::Secondary,
                       "Opens Combat / Dodge, where each enemy ability and item is an icon to click.",
                       ui::Icon::running)) {
            g_for.set(i + 1);
            g_for_picked = true;
            ui::open_page("Combat/Dodge");
        }
    }
    ui::pop_id();
}

} // namespace gk::dodge
