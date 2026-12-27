// features/abilities/blow.cpp - Shiv's Killing Blow.
//
// It locks no target: the leap leaves along your view when the cast
// completes and turns toward your view as it flies; the slash at the end
// hits everyone in a sphere ahead. An enemy is executed when their health
// x 100 / max health < EnemyHealthPercent and nothing keeps them alive
// (invulnerable, spirit invulnerable, no incoming damage, unkillable, a
// ready save: game/survival.h).
//
//   pSilent: your press goes to an enemy in reach it executes, the nearest
//     to the crosshair: the command's aim points at them from the press
//     until the leap lands. The camera doesn't move.
//   Auto kill: cast by itself the moment an enemy in reach can be executed,
//     then steered the same way.
// Reach = AbilityCastRange (the leap) + SlashRange (where the slash centres
// ahead), and only enemies you can see. Game thread.
#include "core/clock.h"
#include "features/abilities/hero_values.h"
#include "features/abilities/settings.h"
#include "features/combat/sight.h"
#include "features/combat/targets.h"
#include "game/command.h"
#include "game/entities.h"
#include "game/survival.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <cstdarg>
#include <cstdio>

namespace gk::abilities {
namespace {

namespace ab = game::abilities;

Probe p_blow{"Abilities", "Killing Blow"};

struct State {
    uint32_t target = 0;
    double started = -1;     // our press, or the user's we took over
    bool leaped = false;     // the leap was seen
};
State g;

void probe(const char* fmt, ...) {
    static double next = 0;
    const double t = now();
    if (t < next) return;
    next = t + .25;
    va_list a;
    va_start(a, fmt);
    char buf[160];
    vsnprintf(buf, sizeof buf, fmt, a);
    va_end(a);
    p_blow.set("%s", buf);
}

// Executed for sure: nothing read keeps them alive (game/survival.h).
// Unknown is no.
bool executes(const game::World& w, const game::Hero& h, float pct) {
    if (!marks::executable(h.health, h.max_health, pct, false)) return false;
    const game::Saves s = game::saves(h, game::ents::from_handle(h.handle), w.ability_clock);
    return game::survival(h, game::HitKind::Execute, s).dies();
}

void on_command(game::Command& c) {
    const game::World& w = game::world::for_command();
    if (!w.in_match || !w.local.valid || !w.local.entity || !c.has_eye) return;
    ab::Slot slots[4];
    if (!ab::signature(w.local.entity, slots)) return;
    const int s = values::slot_of(slots, "citadel_ability_shiv_killing_blow");
    if (s < 0) {
        g = {};
        return;
    }
    const Assist* as = assist_of(*slots[s].kit);
    if (!as || !as->on || !*as->on || !as->mode) {
        g = {};
        return probe("off");
    }
    values::Blow b;
    if (!values::blow(slots[s].entity, b)) return probe("its values are unreadable");
    const double t_now = now();
    const int mode = as->mode->get();

    // The executable enemies in reach that can be seen.
    const game::Angles cam{c.pitch, c.yaw};
    combat::Filter flt;
    flt.heroes = true;
    flt.enemies_only = true;
    flt.point = combat::Point::Chest;
    flt.half_fov = 180;
    combat::Target t[32];
    int n = combat::gather(w, c.eye, cam, flt, t, 32);
    n = combat::sight::filter(w, t, n, flt.point, {true, combat::sight::Without::Refuse});
    int pick = -1, held = -1;
    for (int k = 0; k < n; ++k) {
        if (t[k].index < 0 || t[k].index >= w.heroes) continue;
        const game::Hero& h = w.hero[t[k].index];
        if (length(h.origin - w.local.origin) > b.reach) continue;
        if (!executes(w, h, b.pct)) continue;
        if (h.handle == g.target) held = k;
        if (pick < 0 || t[k].off < t[pick].off) pick = k;
    }
    // A leap in progress keeps its target while it can still be executed.
    if (g.started >= 0) {
        if (b.active) g.leaped = true;
        const bool over = (g.leaped && !b.active) || t_now - g.started > (g.leaped ? 2.0 : .4);
        if (over) g = {};
        else if (held >= 0) pick = held;
    }

    const bool ready = values::ready(slots[s], w.ability_clock);
    const bool user = c.holds_ability(s);
    if (g.started < 0 && pick >= 0 && ready && (user || mode == BlowAuto)) {
        if (!user && !c.press_ability(s)) return probe("the press failed");
        g.started = t_now;
        g.leaped = false;
        g.target = t[pick].handle;
    }
    if (g.started < 0) {
        if (pick >= 0) return probe("%s can be executed%s", w.hero[t[pick].index].name, ready ? "" : " (not ready)");
        return probe("no executable enemy in reach (%.0f u, under %.0f%%)", b.reach, b.pct);
    }
    if (pick < 0) return probe("leaping; the target is gone");
    game::Angles a;
    if (game::angles_to(c.eye, t[pick].point, a)) c.set_angles(a.pitch, a.yaw);
    probe("%s %s", g.leaped ? "leaping at" : "casting at", w.hero[t[pick].index].name);
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::combat + 12);

} // namespace
} // namespace gk::abilities
