// features/dodge/guard.cpp - an ability of yours that protects you for a
// while (features/combat/guards: Ivy's Stone Form, Mirage's Dust Devil)
// cast by itself just before an enemy ability or item lands on you that it
// stops. Each card selects the attacks to answer.
//
// Every command, for the guard you hold: the enemy abilities and items
// coming at you (the command's shared scan, dodge.h: the server's casts when
// it is in this process, the projectiles in flight), less what the dash or
// another guard answered already (ledger.h), and the shared counter decision
// (features/combat/counter) with the guard's cover, from its values now.
// It has to be ready and you not in it already. One press, then nothing for
// half a second: the game decides whether it casts.
//
// Developer / Probes / Abilities / <name> dodge says what it sees and what
// it did; each press is logged with "[dodge]".
#include "core/clock.h"
#include "core/log.h"
#include "core/mem.h"
#include "features/abilities/hero_values.h"
#include "features/combat/counter.h"
#include "features/combat/guards.h"
#include "features/combat/threats.h"
#include "features/dodge/dodge.h"
#include "features/dodge/settings.h"
#include "game/abilities.h"
#include "game/command.h"
#include "game/fields.h"
#include "game/properties.h"
#include "game/roster.h"
#include "game/net.h"
#include "game/states.h"
#include "game/world.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gk::dodge {
namespace {

namespace f = game::fields;
namespace values = abilities::values;
namespace th = combat::threats;
namespace gd = combat::guards;
constexpr double kRetry = .5;

// One per guard, in kGuardSets order.
Probe g_probe[kGuardSetCount] = {{"Abilities", "Stone Form dodge"}, {"Abilities", "Dust Devil dodge"},
                                  {"Abilities", "Shadow Transformation dodge"},
                                  {"Abilities", "Return to Shadows dodge"},
                                  {"Abilities", "Enchanter's Satchel dodge"},
                                  {"Abilities", "Quantum Entanglement dodge"},
                                  {"Abilities", "Sanguine Retreat dodge"}};
Now g_now[kGuardSetCount];
double g_pressed = -10;

const char* hero_name(const game::World& w, uint32_t handle) {
    for (int i = 0; i < w.heroes; ++i)
        if (w.hero[i].handle == handle && w.hero[i].name[0]) return w.hero[i].name;
    return "an enemy";
}

const char* what_name(const th::Danger& d) { return d.kit ? d.kit->name : "projectile"; }

void describe(char* out, size_t size, const game::World& w, const th::Danger& d) {
    snprintf(out, size, "%s's %s, %s, lands in %.2f s%s%s", hero_name(w, d.attacker), what_name(d),
             th::stage_name(d.stage), d.earliest, d.inferred ? " (at you by its heading)" : "",
             d.stoppable ? "" : " (goes through invulnerability)");
}

bool any_on() {
    for (const GuardSet& s : kGuardSets)
        if (s.on) return true;
    return false;
}

void interest(const ev::Tick&) {
    if (any_on()) game::roster::want(game::roster::Kind::Projectile);
    static gd::ProtectionRun run;
    static Probe observed{"Abilities", "Last invulnerability"};
    const auto& w = game::world::for_worker();
    const auto& local = w.local;
    const bool known = w.in_match && local.valid && local.health > 0 && local.states.known();
    if (run.pawn && (!known || run.pawn != local.pawn)) observed.clear();
    const float tick = known ? game::net::interval() : 0;
    const int ticks = run.observe(local.pawn, w.clock, tick, known, local.states.has(game::states::invulnerable));
    if (ticks) observed.set("%s, %d ticks (%.3f s), ended at %.3f", local.hero, ticks, ticks * tick, w.clock);
}
GK_SUBSCRIBE(ev::tick, interest, ev::order::world);

// A guard's value now (spirit power, items and upgrades in), by name.
bool read_value(void* ctx, const char* name, float& out) {
    const game::properties::Value v = game::properties::get(*static_cast<const uintptr_t*>(ctx), name);
    if (!v) return false;
    out = v.v;
    return std::isfinite(out);
}

// Already in it: Stone Form says so; the others are on cooldown once cast.
bool busy(const char* id, uintptr_t ability) {
    if (!strcmp(id, "citadel_ability_tengu_stone_form"))
        return f::stone_form::in_stone.usable() && mem::rv<uint8_t>(ability + f::stone_form::in_stone) == 1;
    return false;
}

void report(int i, bool in_match, bool applies, bool ready) {
    g_now[i].in_match = in_match;
    g_now[i].applies = applies;
    g_now[i].ready = ready;
    set_guard_now(i, g_now[i]);
}

// The guard you hold, as the last command read it, for the defense order
// (order.h). Game thread.
struct Held {
    int i = -1;
    bool ready = false;
    combat::counter::Cover cover;
    double at = -10;
};
Held g_held;

// Whether your hero's ability can take `d`: on, ready a command ago, set to
// answer it, and its cover in time and long enough.
bool hero_able(const th::Danger& d, double t) {
    const Held h = g_held;
    if (h.i < 0 || !h.ready || !(t - h.at <= .1) || !kGuardSets[h.i].on || !d.threat) return false;
    const List& list = guard_list(h.i);
    if (!list.can(*d.threat)) return false;
    return combat::counter::covers(d, h.cover, dodge::picks(list).wants());
}
const bool g_hero_provided = (provide(Defense::Hero, hero_able), true);

void run(int i, game::Command& c, const game::World& w, const game::abilities::Slot (&slots)[4], const Scan& scan) {
    const GuardSet& set = kGuardSets[i];
    Probe& p = g_probe[i];
    const gd::Guard* g = gd::find(set.id);
    if (!g) return p.set("not a guard ability");
    if (!set.on) return p.set("off");
    const int s = values::slot_of(slots, set.id);
    if (s < 0) {
        report(i, true, false, false);
        return p.set("you don't hold %s", g->name);
    }
    char reason[48] = "";
    const bool ready = values::ready(slots[s], w.ability_clock, reason, sizeof reason);
    report(i, true, true, ready);
    if (busy(set.id, slots[s].entity)) return p.set("in %s", g->name);
    uintptr_t ability = slots[s].entity;
    combat::counter::Cover cover;
    if (!g->cover(read_value, &ability, cover)) return p.set("%s's numbers can't be read", g->name);
    const double t = now();
    g_held = {i, ready, cover, t};

    // What isn't answered already (the dash, another ability of yours) or
    // left to a defense above this one in the order.
    th::Danger d[16];
    int n = 0, taken = 0;
    const int casts = scan.casts;
    for (int k = 0; k < scan.n && n < 16; ++k) {
        if (!scan.d[k].threat || !guard_list(i).can(*scan.d[k].threat)) continue;
        if (ledger().taken(scan.d[k], i, t) || above(Defense::Hero, scan.d[k], t)) { ++taken; continue; }
        d[n++] = scan.d[k];
    }
    char first[160] = "";
    if (n) describe(first, sizeof first, w, d[0]);
    if (!ready)
        return p.set("%s isn't ready (%s); %d enemy casts, %d at you%s%s", g->name, reason, casts, n, n ? ": " : "", first);

    const Picks picks = dodge::picks(guard_list(i));
    const float tick = game::net::interval();
    if (!(tick > 0 && tick < .1f)) return p.set("protection timing unknown");
    // Cover already accounts for startup. Allow one missed command and
    // one tick of scheduling slack, still requiring the whole hit window.
    const int k = combat::counter::decide(d, n, cover, 2 * tick, picks.wants());
    if (k < 0 || t - g_pressed < kRetry)
        return p.set("watching, covers %.2f s from %.2f s: %d enemy casts, %d at you%s%s%s", cover.lasts, cover.starts,
                     casts, n, taken ? " (more answered already)" : "", n ? "; the first " : "", first);
    char what[160];
    describe(what, sizeof what, w, d[k]);
    if (!c.press_ability(s)) return p.set("the press didn't write; %s", what);
    c.defended = true;
    g_pressed = t;
    ledger().answer(d[k], i, t);
    follow(d[k], g->name, cover.starts + cover.lasts);
    GK_INFO("[dodge] %s against %s", g->name, what);
    p.set("pressed against %s", what);
    snprintf(g_now[i].last, sizeof g_now[i].last, "%s's %s", hero_name(w, d[k].attacker), what_name(d[k]));
    g_now[i].last_at = t;
    set_guard_now(i, g_now[i]);
}

void on_command(game::Command& c) {
    if (c.defended) return;
    if (!any_on()) {
        for (Probe& p : g_probe) p.set("off");
        return;
    }
    const game::World& w = game::world::for_command();
    if (!w.in_match || !w.local.valid || !w.local.entity || w.local.health <= 0 || !w.local.states.known()) {
        for (int i = 0; i < kGuardSetCount; ++i) {
            report(i, false, false, false);
            g_probe[i].set(kGuardSets[i].on ? "waiting for player state" : "off");
        }
        return;
    }
    game::abilities::Slot slots[4];
    if (!game::abilities::signature(w.local.entity, slots)) {
        for (Probe& p : g_probe) p.set("your abilities are unreadable");
        return;
    }
    const Scan scan = dangers(c, w);
    for (int i = 0; i < kGuardSetCount && !c.defended; ++i) run(i, c, w, slots, scan);
}
// After the dash (ledger.h: what it took is left alone).
GK_SUBSCRIBE(game::on_command, on_command, ev::order::combat + 5);

} // namespace
} // namespace gk::dodge
