// features/dodge/stone.cpp - Ivy's Stone Form cast by itself just before an
// enemy ability or item lands on you that its invulnerability stops (its
// card, page.cpp: Dodge, Cast early by, and the icons of what it dodges).
//
// Every command: the enemy abilities and items coming at you
// (features/combat/threats: the server's casts and the projectiles in
// flight), and the shared counter decision (features/combat/counter) with
// Stone Form's cover: invulnerable from the press, through its flight, until
// a little after landing. Stone Form has to be ready and you not in it
// already. One press, then nothing for half a second: the game decides
// whether it casts.
//
// Developer / Probes / Abilities / Stone Form dodge says what it sees and
// what it did; each press is logged with "[dodge]".
#include "core/clock.h"
#include "core/log.h"
#include "core/mem.h"
#include "features/abilities/hero_values.h"
#include "features/combat/counter.h"
#include "features/dodge/dodge.h"
#include "features/dodge/settings.h"
#include "features/combat/threats.h"
#include "game/abilities.h"
#include "game/command.h"
#include "game/fields.h"
#include "game/roster.h"
#include "game/world.h"
#include "platform/events.h"
#include "platform/notice.h"
#include "platform/probe.h"
#include <cstdio>

namespace gk::dodge {
namespace {

namespace f = game::fields;
namespace values = abilities::values;
namespace th = combat::threats;
constexpr const char* kId = "citadel_ability_tengu_stone_form";
// The cover counted on: on from the server's next tick (the bot match's
// server runs in this process), for 1.8 s. From the press through landing
// plus 0.6 s is about 2.1 s on flat ground; less is counted, so a short drop
// doesn't leave a hit uncovered.
constexpr combat::counter::Cover kCover{2 / 64.f, 1.8f};
constexpr double kRetry = .5;

Probe p_dodge{"Abilities", "Stone Form dodge"};
double g_pressed = -10;

const char* hero_name(const game::World& w, uint32_t handle) {
    for (int i = 0; i < w.heroes; ++i)
        if (w.hero[i].handle == handle && w.hero[i].name[0]) return w.hero[i].name;
    return "an enemy";
}

void describe(char* out, size_t size, const game::World& w, const th::Danger& d) {
    snprintf(out, size, "%s's %s, %s, lands in %.2f s%s", hero_name(w, d.attacker), d.kit ? d.kit->name : "projectile",
             th::stage_name(d.stage), d.earliest, d.stoppable ? "" : " (goes through invulnerability)");
}

void interest(const ev::Tick&) {
    if (stone) game::roster::want(game::roster::Kind::Projectile);
}
GK_SUBSCRIBE(ev::tick, interest, ev::order::world);

// What the card shows, the last cast with it.
Now g_now;

void report(bool in_match, bool applies, bool ready) {
    g_now.in_match = in_match;
    g_now.applies = applies;
    g_now.ready = ready;
    set_stone_now(g_now);
}

void on_command(game::Command& c) {
    if (!stone) return p_dodge.set("off");
    const game::World& w = game::world::for_command();
    if (!w.in_match || !w.local.valid || !w.local.entity) {
        report(false, false, false);
        return p_dodge.set("not in a match");
    }
    game::abilities::Slot slots[4];
    if (!game::abilities::signature(w.local.entity, slots)) return p_dodge.set("your abilities are unreadable");
    const int s = values::slot_of(slots, kId);
    if (s < 0) {
        report(true, false, false);
        return p_dodge.set("you don't hold Stone Form");
    }
    report(true, true, values::ready(slots[s], w.clock));
    if (f::stone_form::in_stone.usable() && mem::rv<uint8_t>(slots[s].entity + f::stone_form::in_stone) == 1)
        return p_dodge.set("in Stone Form");

    th::Danger d[16];
    int casts = 0;
    const int n = th::scan(w, d, 16, &casts);
    char first[160] = "";
    if (n) describe(first, sizeof first, w, d[0]);
    if (!values::ready(slots[s], w.clock))
        return p_dodge.set("Stone Form isn't ready; %d enemy casts, %d at you%s%s", casts, n, n ? ": " : "", first);

    const Picks picks = dodge::picks(stone_list());
    const int i = combat::counter::decide(d, n, kCover, stone_early.get() / 1000.f, picks.wants());
    const double t = now();
    if (i < 0 || t - g_pressed < kRetry)
        return p_dodge.set("watching: %d enemy casts, %d at you%s%s", casts, n, n ? "; the first " : "", first);
    char what[160];
    describe(what, sizeof what, w, d[i]);
    if (!c.press_ability(s)) return p_dodge.set("the press didn't write; %s", what);
    g_pressed = t;
    GK_INFO("[dodge] Stone Form against %s", what);
    p_dodge.set("pressed against %s", what);
    notice::post(notice::Kind::Good, "Stone Form against %s's %s", hero_name(w, d[i].attacker),
                 d[i].kit ? d[i].kit->name : "projectile");
    snprintf(g_now.last, sizeof g_now.last, "%s's %s", hero_name(w, d[i].attacker),
             d[i].kit ? d[i].kit->name : "projectile");
    g_now.last_at = t;
    set_stone_now(g_now);
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::combat + 4);

} // namespace
} // namespace gk::dodge
