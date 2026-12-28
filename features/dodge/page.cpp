// features/dodge/page.cpp - the Combat / Dodge page, in two columns like
// the other pages:
//   - left, your defenses in the order they answer (order.h): the dash,
//     Counterspell and your hero's ability, each with its switch, whether
//     it can go now, and arrows that move it up or down. Under them, the
//     heroes whose ability defends you, each switched on or off.
//   - right, the enemy attacks: a tab per defense, and one grid of every
//     enemy's abilities and the items that reach you, framed where that
//     defense answers them. A click changes that one.
#include "core/clock.h"
#include "features/combat/guards.h"
#include "features/dodge/dodge.h"
#include "features/dodge/settings.h"
#include "features/parry/logic.h"
#include "game/frame.h"
#include "game/kit.h"
#include "ui/art.h"
#include "ui/theme.h"
#include "ui/ui.h"
#include <algorithm>
#include <cstring>
#include <mutex>

namespace gk::dodge {
namespace {

namespace T = game::threats;
namespace co = combat::counter;
namespace gd = combat::guards;
namespace kit = game::kit;

bool spatial(const T::Threat& t) { return t.dashable(); }

// What guard I's grant stops (invulnerable, unstoppable).
template <int I>
bool guard_stops(const T::Threat& t) {
    const gd::Guard* g = gd::find(kGuardSets[I].id);
    return g && t.predictable() && co::stops(t, g->grants);
}

constexpr uint8_t kRule = co::Against::Ultimates | co::Against::Disables;
// A dash costs only stamina: by default it answers every attack it can
// predict, not just the disables a guard's cooldown is kept for.
const List kDash{"dash-grid", &dash_on, &dash_off, co::Against::Everything, spatial};
// Counterspell's window is short and its cooldown long: ultimates,
// disables, tracked items, and bombs and blasts where they land.
const List kSpell{"spell-grid", &counterspell_on, &counterspell_off,
                  kRule | co::Against::TrackedItems | co::Against::Delayed, parry::spell_can};
const List kGuardLists[kGuardSetCount] = {
    {"stone-grid", &kGuardSets[0].also, &kGuardSets[0].never, kRule | co::Against::TrackedItems, guard_stops<0>},
    {"devil-grid", &kGuardSets[1].also, &kGuardSets[1].never, kRule | co::Against::TrackedItems, guard_stops<1>},
    {"shadow-grid", &kGuardSets[2].also, &kGuardSets[2].never, kRule | co::Against::TrackedItems, guard_stops<2>},
    {"calico-grid", &kGuardSets[3].also, &kGuardSets[3].never, kRule | co::Against::TrackedItems, guard_stops<3>},
    {"pocket-grid", &kGuardSets[4].also, &kGuardSets[4].never, kRule | co::Against::TrackedItems, guard_stops<4>},
    {"dynamo-grid", &kGuardSets[5].also, &kGuardSets[5].never, kRule | co::Against::TrackedItems, guard_stops<5>},
    {"mina-grid", &kGuardSets[6].also, &kGuardSets[6].never, kRule | co::Against::TrackedItems, guard_stops<6>},
};

std::mutex g_now_lock;
Now g_dash_now, g_spell_now, g_guard_now[kGuardSetCount];

int clamp_guard(int i) { return i < 0 ? 0 : i >= kGuardSetCount ? kGuardSetCount - 1 : i; }

ui::Icon icon_of(const char* id, ui::Icon fallback) {
    const kit::Ability* a = kit::ability(id);
    return a ? ui::art::icon(a->icon.x, a->icon.y, a->icon.w, a->icon.h, ui::art::Look::Glyph) : fallback;
}

// The hero you play, by the kit's name ("Ivy"); "" out of a match.
const char* playing() {
    const game::World* w = game::frame().world;
    if (!w || !w->in_match || !w->local.hero[0]) return "";
    const kit::Hero* h = kit::hero_named(w->local.hero);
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

// The attacks card's tab, as a defense, and the hero ability it shows
// under Hero ability: the one you play until another is picked.
Defense g_tab = Defense::Dash;
int g_guard = 0;
bool g_guard_picked = false;
int g_guard_played = -2;
int g_chain_guard = -1;   // the hero ability a tooltip's chain names

// Who answers `t`, in order: "Dash, then Counterspell".
void chain_of(const T::Threat& t, char* out, size_t n) {
    const Order o = order();
    size_t at = 0;
    out[0] = 0;
    for (Defense d : o.at) {
        const char* name = nullptr;
        if (d == Defense::Dash && dash && answers(kDash, picks(kDash), t)) name = "Dash";
        else if (d == Defense::Counterspell && counterspell && answers(kSpell, picks(kSpell), t)) name = "Counterspell";
        else if (d == Defense::Hero && g_chain_guard >= 0 && kGuardSets[g_chain_guard].on &&
                 answers(kGuardLists[g_chain_guard], picks(kGuardLists[g_chain_guard]), t))
            if (const gd::Guard* g = gd::find(kGuardSets[g_chain_guard].id)) name = g->name;
        if (name && at < n) at += (size_t)snprintf(out + at, n - at, "%s%s", at ? ", then " : "", name);
    }
}

// Why the dash can't go, in the few words its row has room for.
const char* why_short(gate::Why w) {
    switch (w) {
    case gate::Why::Ready: return "Ready";
    case gate::Why::Unknown: return "State unread";
    case gate::Why::Stunned: return "Stunned";
    case gate::Why::Immobilized: return "Rooted";
    case gate::Why::Asleep: return "Asleep";
    case gate::Why::Restricted: return "Movement locked";
    case gate::Why::Disabled: return "Dash disabled";
    case gate::Why::Dashing: return "Dashing";
    case gate::Why::NoStamina: return "No stamina";
    case gate::Why::AirUsed: return "Air dash spent";
    }
    return "";
}

// One defense's row: its switch, what it does or whether it can go now,
// and the arrows that move it.
void defense_row(Defense d, int place, int played) {
    ui::Item it;
    char line[112] = "";
    it.movable = true;
    it.first = place == 0;
    it.last = place == kDefenses - 1;
    cfg::Bool* sw = nullptr;
    switch (d) {
    case Defense::Dash: {
        it.id = "def-dash";
        it.icon = icon_of("citadel_ability_dash", ui::Icon::running);
        it.title = "Dash";
        it.help = dash.help();
        sw = &dash;
        const Now n = dash_now();
        if (dash && n.in_match) {
            if (n.why == gate::Why::Ready) snprintf(line, sizeof line, "Ready, %.0f stamina", n.stamina);
            else snprintf(line, sizeof line, "%s", why_short(n.why));
            it.trouble_tone = n.why == gate::Why::Ready ? ui::Tone::Good : ui::Tone::Warn;
            it.trouble = line;
        } else {
            it.line = "Any hero";
        }
        break;
    }
    case Defense::Counterspell: {
        it.id = "def-spell";
        it.icon = ui::Icon::shield_check;
        it.title = "Counterspell";
        it.help = counterspell.help();
        sw = &counterspell;
        const Now n = spell_now();
        if (counterspell && n.in_match) {
            it.trouble = !n.applies ? "Not bought" : n.ready ? "Ready" : "Cooling down";
            it.trouble_tone = n.applies && n.ready ? ui::Tone::Good : ui::Tone::Warn;
        } else {
            it.line = "Needs the item";
        }
        break;
    }
    case Defense::Hero: {
        it.id = "def-hero";
        const gd::Guard* g = played >= 0 ? gd::find(kGuardSets[played].id) : nullptr;
        if (!g) {
            it.icon = ui::Icon::shield;
            it.title = "Hero ability";
            it.locked = true;
            const char* hero = playing();
            if (hero[0]) snprintf(line, sizeof line, "None for %s", hero);
            it.line = hero[0] ? line : "Your hero's own";
            it.help = "Your hero's own defense, when they have one. Each is switched on under Hero abilities.";
            break;
        }
        const GuardSet& set = kGuardSets[played];
        it.icon = icon_of(set.id, ui::Icon::shield);
        it.title = g->name;
        it.meta = g->hero;
        it.help = set.does;
        sw = &set.on;
        const Now n = guard_now(played);
        if (set.on && n.in_match && n.applies) {
            it.trouble = n.ready ? "Ready" : "On cooldown";
            it.trouble_tone = n.ready ? ui::Tone::Good : ui::Tone::Warn;
        } else {
            it.line = "Your hero's own";
        }
        break;
    }
    }
    // Every row keeps the gear's room, so the arrows line up.
    it.gear = true;
    it.on = sw && sw->get();
    it.var = sw;
    ui::push_id(it.id);
    const ui::ItemResult r = ui::item(it);
    if (r.flipped && sw) sw->set(!sw->get());
    if (r.moved) move(place, r.moved);
    if (d == Defense::Dash && ui::gear("When it dashes")) {
        ui::slider(dash_keep, ui::Icon::bolt);
        ui::end_gear();
    }
    ui::pop_id();
}

// The newest press of any defense, as a fact under the rows.
void last_action(int played) {
    struct Last { const char* verb; Now n; } all[3] = {{"Dashed", dash_now()}, {"Counterspell", spell_now()}, {nullptr, {}}};
    if (played >= 0) {
        const gd::Guard* g = gd::find(kGuardSets[played].id);
        all[2] = {g ? g->name : nullptr, guard_now(played)};
    }
    const Last* newest = nullptr;
    for (const Last& l : all)
        if (l.verb && l.n.last_at >= 0 && l.n.last[0] && (!newest || l.n.last_at > newest->n.last_at)) newest = &l;
    if (!newest) return;
    char when[24];
    ago(newest->n.last_at, when);
    const bool guard = newest == &all[2];
    ui::fact(ui::Icon::clock, "%s %s%s, %s", newest->verb, guard ? "against " : "", newest->n.last, when);
}

void defenses_card(int played) {
    ui::push_id("defenses");
    if (ui::card("Defenses", "First on top")) {
        const Order o = order();
        for (int place = 0; place < kDefenses; ++place) defense_row(o.at[place], place, played);
        last_action(played);
    }
    ui::pop_id();
}

// Every hero ability that defends you, a portrait each, framed when on:
// a click switches it.
void heroes_card() {
    ui::push_id("hero-abilities");
    if (ui::card("Hero abilities", "When you play them")) {
        constexpr float kCell = 30, kGap = 6, kCaption = 18;
        const ui::Area a = ui::area("hero-strip", kCaption + kCell);
        if (a.r) {
            gfx::Renderer& r = *a.r;
            const ui::Palette& c = ui::colors();
            r.text({a.rect.x, a.rect.y + 2}, "Click a hero to switch theirs on or off", c.faint, ui::F_Caption);
            const float step = std::min(kCell + kGap, (a.rect.w + kGap) / kGuardSetCount);
            for (int i = 0; i < kGuardSetCount; ++i) {
                const GuardSet& s = kGuardSets[i];
                const gd::Guard* g = gd::find(s.id);
                const kit::Hero* h = g ? kit::hero_named(g->hero) : nullptr;
                const Rect box{a.rect.x + i * step, a.rect.y + kCaption, step - kGap, kCell};
                const bool over = a.hovered && box.contains(a.mouse);
                r.rect(box, over ? c.field_hover : c.field, 6);
                const bool drawn = h && ui::art::draw(r, box,
                                                      ui::art::icon(h->icon.x, h->icon.y, h->icon.w, h->icon.h,
                                                                    ui::art::Look::Picture),
                                                      {1, 1, 1, s.on ? 1.f : over ? .7f : .4f}, 6);
                if (!drawn && g) {
                    const char letter[2] = {g->hero[0], 0};
                    r.text({box.center().x - r.text_width(letter, ui::F_Label) * .5f,
                            box.center().y - r.font_height(ui::F_Label) * .5f},
                           letter, s.on ? c.text : c.faint, ui::F_Label);
                }
                if (s.on) {
                    r.rect(box, alpha(c.good, .95f), 6, 1.5f);
                    r.rect({box.r() - 7, box.b() - 7, 6, 6}, c.good, 3);
                }
                if (over && g) ui::area_tooltip(box, "%s  /  %s  /  %s", g->name, g->hero, s.on ? "On" : "Off");
                if (over && a.pressed) s.on.set(!s.on.get());
            }
            ui::end_area();
        }
    }
    ui::pop_id();
}

void attacks_card(int played) {
    ui::push_id("enemy-attacks");
    if (ui::card("Enemy attacks", "Green: answered")) {
        // The tabs in the defenses' order.
        const Order o = order();
        const char* names[kDefenses];
        for (int i = 0; i < kDefenses; ++i) names[i] = defense_name(o.at[i]);
        int tab = o.rank(g_tab);
        ui::tabs("defense-tabs", &tab, names, kDefenses);
        g_tab = o.at[tab < 0 || tab >= kDefenses ? 0 : tab];

        // Under Hero ability, the one you play until another is picked.
        if (played != g_guard_played) {
            g_guard_played = played;
            g_guard_picked = false;
        }
        if (!g_guard_picked && played >= 0) g_guard = played;
        g_chain_guard = played >= 0 ? played : g_guard;
        switch (g_tab) {
        case Defense::Dash: grid(kDash, dash, chain_of, "Defenses"); break;
        case Defense::Counterspell: grid(kSpell, counterspell, chain_of, "Defenses"); break;
        case Defense::Hero: {
            static const char* guards[kGuardSetCount];
            for (int i = 0; i < kGuardSetCount; ++i) {
                const gd::Guard* g = gd::find(kGuardSets[i].id);
                guards[i] = g ? g->name : kGuardSets[i].id;
            }
            const int before = g_guard;
            ui::select("Ability", &g_guard, guards, kGuardSetCount, "The hero ability whose attacks you set.",
                       ui::Icon::shield);
            if (g_guard != before) g_guard_picked = true;
            g_guard = clamp_guard(g_guard);
            grid(kGuardLists[g_guard], kGuardSets[g_guard].on, chain_of, "Hero abilities");
            break;
        }
        }
    }
    ui::pop_id();
}

void page() {
    const int played = played_guard();
    ui::column(0);
    defenses_card(played);
    heroes_card();
    ui::column(1);
    attacks_card(played);
    ui::column(-1);
}

ui::Page p{"Combat", "Dodge", "General", page, ui::Icon::running, 0, 35};

} // namespace

const List& dash_list() { return kDash; }
const List& spell_list() { return kSpell; }
const List& guard_list(int i) { return kGuardLists[clamp_guard(i)]; }

Now dash_now() {
    std::lock_guard lock(g_now_lock);
    return g_dash_now;
}
Now spell_now() {
    std::lock_guard lock(g_now_lock);
    return g_spell_now;
}
Now guard_now(int i) {
    std::lock_guard lock(g_now_lock);
    return g_guard_now[clamp_guard(i)];
}
void set_dash_now(const Now& n) {
    std::lock_guard lock(g_now_lock);
    g_dash_now = n;
}
void set_spell_now(const Now& n) {
    std::lock_guard lock(g_now_lock);
    g_spell_now = n;
}
void set_guard_now(int i, const Now& n) {
    std::lock_guard lock(g_now_lock);
    g_guard_now[clamp_guard(i)] = n;
}

} // namespace gk::dodge
