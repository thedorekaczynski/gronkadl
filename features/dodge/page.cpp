// features/dodge/page.cpp - the Combat / Dodge page, in two columns like
// the other pages:
//   - left, your dodges: a card each (Dash for every hero, then each guard:
//     Stone Form for Ivy, Dust Devil for Mirage), the switch with its timing
//     behind the gear and what it answers. The one for the hero you play
//     comes first and in full: its line, what it's doing now, the last thing
//     it did. The other heroes' guards are short, so the page fits;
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
    return (t.delivery == T::Delivery::Projectile || t.delivery == T::Delivery::Bullet) && t.tracking <= 0 &&
           t.speed > 0;
}

// What guard I's grant stops (invulnerable, unstoppable).
template <int I>
bool guard_stops(const T::Threat& t) {
    const gd::Guard* g = gd::find(kGuardSets[I].id);
    return g && co::stops(t, g->grants);
}

constexpr uint8_t kRule = co::Against::Ultimates | co::Against::Disables;
const List kDash{"dash-grid", &dash_on, &dash_off, kRule, straight, true, "Framed: dashed out of. Click to change."};
const List kGuardLists[kGuardSetCount] = {
    {"stone-grid", &kGuardSets[0].also, &kGuardSets[0].never, kRule, guard_stops<0>, false,
     "Framed: dodged. Click to change."},
    {"devil-grid", &kGuardSets[1].also, &kGuardSets[1].never, kRule, guard_stops<1>, false,
     "Framed: dodged. Click to change."},
};

std::mutex g_now_lock;
Now g_dash_now, g_guard_now[kGuardSetCount];

// Which dodge the attacks grid sets: 0 the dash, then each guard. Follows
// the hero you play until picked.
cfg::Choice g_for{"dodge.page.for", "Set for", 0, {"Dash", "Stone Form", "Dust Devil"},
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

// What the icons are set to, in a line: "Ultimates and disables, 2 more,
// 1 never".
void picks_line(const List& l, char (&out)[96]) {
    const Picks p = picks(l);
    int n = snprintf(out, sizeof out, "Ultimates and disables");
    if (p.n_on && n > 0 && n < (int)sizeof out) n += snprintf(out + n, sizeof out - n, ", %d more", p.n_on);
    if (p.n_off && n > 0 && n < (int)sizeof out) snprintf(out + n, sizeof out - n, ", %d never", p.n_off);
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
    if (played >= 0) guard_card(played, true);
    dash_card();
    for (int i = 0; i < kGuardSetCount; ++i)
        if (i != played) guard_card(i, false);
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
                if (!n.applies) ui::stat_tone("Now", ui::Tone::Neutral, "Works while you play %s", g->hero);
                else if (n.ready) ui::stat_tone("Now", ui::Tone::Good, "Ready");
                else ui::stat_tone("Now", ui::Tone::Warn, "%s is cooling down", g->name);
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
