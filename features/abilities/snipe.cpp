// features/abilities/snipe.cpp - Vindicta's Assassinate, while you are
// scoped (m_flScopeStartTime set; the shot is the attack button then).
//
// The shot is a hitscan from your eye along the command's aim, a 4 u sphere
// over Range. Damage = (Damage + LowHealthEnemyDamageBonus while their
// health is under LowHealthEnemyThresholdPct) x the charge (MinCharge-
// DamagePercent at the scope, rising to 100 % over TimeToFullCharge) x
// (1 + HeadshotBonus/100 on the head), as spirit damage (combat/damage).
//
//   Trigger: moves nothing. While the crosshair is on an enemy the charge
//     kills (body damage: no headshot is assumed), the shot goes out. On
//     the enemy means an unobstructed path to where the
//     ShotRadius sphere passes that close to one of their bones, as they
//     are and one tick back.
//   pSilent: the shot goes to an enemy in the cone (Priority: the one
//     nearest the crosshair, or the one with the least health), the head
//     when it can be seen; with Fire when lethal it goes out by itself once
//     that one dies to it.
//   Dynamic: your shot goes where pSilent's would; besides, it goes out by
//     itself at the enemy nearest the crosshair in the cone that the charge
//     kills, whoever your click would take.
//   The kill check counts body damage: which hitbox the 4 u sweep reports
//   isn't known.
// The target's spirit resist is your own recent spirit hits on them
// (game/hits) when those agree and still apply, else the stat calculator's.
// Your ALL_DAMAGE_MULTIPLIER for its hit on them and what their
// ALL_DAMAGE_TAKEN_REDUCTION leaves past the barrier are the game's own sums
// (game/modifier_values), asked the way the server asks them for that hit.
// While either can't be read, or a next-cast bonus is bound to Assassinate
// (game/modifiers), nothing is called lethal.
// Each shot's outcome is logged 0.3 s later: their health then, and whether
// they are alive.
// Fire when lethal never owns a manual click. Game thread.
#include "core/clock.h"
#include "core/log.h"
#include "features/abilities/hero_values.h"
#include "features/abilities/settings.h"
#include "features/combat/circle.h"
#include "features/combat/damage.h"
#include "features/combat/sight.h"
#include "features/combat/targets.h"
#include "game/command.h"
#include "game/entities.h"
#include "game/frame.h"
#include "game/hits.h"
#include "game/net.h"
#include "game/properties.h"
#include "game/states.h"
#include "gfx/renderer.h"
#include "platform/events.h"
#include "platform/probe.h"
#include "platform/snapshot.h"
#include <cmath>
#include <cstdarg>
#include <cstdio>

namespace gk::abilities {
namespace {

namespace ab = game::abilities;

Probe p_snipe{"Abilities", "Assassinate"};

struct State {
    marks::LethalWindow window;
    double shot_at = -1;        // our press, and the scope it was for
    float scope = 0;
    float shot_scope = 0;
};
State g;

// The last shot, to log what it did.
struct Result {
    uint32_t handle = 0;
    uint32_t attacker = 0, ability = 0, command = 0;
    int health = 0;
    double at = -1;
    char name[24]{};
    char resist_from[12]{};
};
Result g_result;

void report_result(const game::World& w) {
    constexpr double window = .3;
    if (g_result.at < 0 || now() < g_result.at + window) return;
    game::hits::Hit hit;
    if (game::hits::unique_hit(game::hits::index_of(g_result.handle), game::hits::index_of(g_result.attacker),
                               g_result.ability, g_result.at, g_result.at + window, hit))
        GK_INFO("[assassinate] report for %u on %s: pre %.1f absorbed %.1f damage %d health lost %d hp after %d",
                g_result.command, g_result.name, hit.pre, hit.absorbed, hit.damage, hit.health_lost, hit.health_new);
    else
        GK_INFO("[assassinate] report for %u on %s: no unique damage report", g_result.command, g_result.name);
    const game::Hero* h = nullptr;
    for (int i = 0; i < w.heroes && !h; ++i)
        if (w.hero[i].handle == g_result.handle) h = &w.hero[i];
    if (!h) GK_INFO("[assassinate] result on %s: no longer in the hero list", g_result.name);
    else if (h->dormant) GK_INFO("[assassinate] result on %s: out of view (dormant)", g_result.name);
    else
        GK_INFO("[assassinate] result on %s: hp %d -> %d, %s (resist from %s)", g_result.name, g_result.health,
                h->health, h->alive && h->health > 0 ? "alive" : "dead", g_result.resist_from);
    g_result = {};
}

// The scoped cone, for the overlay.
struct Cone {
    double time = 0;
    bool on = false;
    float degrees = 0;
    Color color{};
};
Triple<Cone> g_cone;

struct Pick {
    combat::Target t{};
    const game::Hero* h = nullptr;
    bool ok = false;
};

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
    p_snipe.set("%s", buf);
}

void publish_cone(bool on) {
    Cone& c = g_cone.back();
    c = {};
    c.time = now();
    c.on = on;
    c.degrees = snipe_cone.get();
    c.color = snipe_color.get();
    g_cone.publish();
    if (on) combat::circle_claimed_until.store(c.time + .25, std::memory_order_relaxed);
}

void on_command(game::Command& c) {
    const game::World& w = game::world::for_command();
    if (!w.in_match || !w.local.valid || !w.local.entity || !c.has_eye) {
        g.window = {};
        return publish_cone(false);
    }
    report_result(w);
    ab::Slot slots[4];
    if (!ab::signature(w.local.entity, slots)) {
        g.window = {};
        return publish_cone(false);
    }
    const int s = values::slot_of(slots, "citadel_ability_hornet_snipe");
    if (s < 0) {
        g = {};
        return publish_cone(false);
    }
    const Assist* as = assist_of(*slots[s].kit);
    if (!as || !as->on || !*as->on || !as->mode) {
        g = {};
        probe("off");
        return publish_cone(false);
    }
    values::Snipe v;
    if (!values::snipe(slots[s].entity, w, v)) {
        g.window = {};
        probe("waiting for ability values");
        return publish_cone(false);
    }
    if (v.no_clock) {
        g.window = {};
        probe("waiting: %s", v.no_clock);
        return publish_cone(false);
    }
    if (v.scope_start == 0) {
        g = {};
        probe("not scoped");
        return publish_cone(false);
    }
    if (v.scope_start != g.scope) {
        g = {};
        g.scope = v.scope_start;
    }
    c.ability_input = true;
    const bool user = c.attack();
    const int mode = as->mode->get();
    const bool cone = mode == SnipeSilent || mode == SnipeDynamic;
    publish_cone(cone && snipe_draw);
    // Our shot is out: leave the scope alone until it ends or half a second.
    if (g.shot_at > 0 && g.shot_scope == v.scope_start && now() - g.shot_at < .5) return probe("shot sent");

    float out_pct = 0;
    if (!combat::outgoing(w.local.entity, out_pct) || !values::ready(slots[s], v.clock) ||
        !marks::scope_ready(v.s, v.scope_start, v.clock, now() - w.time)) {
        g.window = {};
        return probe("waiting for a ready shot and fresh damage values");
    }

    const game::Angles cam{c.pitch, c.yaw};
    const V3 dir = game::forward(cam);
    combat::Filter flt;
    flt.heroes = true;
    flt.enemies_only = true;
    flt.point = cone ? combat::Point::Head : combat::Point::Chest;
    flt.half_fov = cone ? snipe_cone.get() : 30;
    combat::Target t[32];
    int n = combat::gather(w, c.eye, cam, flt, t, 32);

    // Whether the charge kills a hero now, and the terms that say so.
    using Kill = values::Estimate;
    auto assess = [&](const game::Hero& h) {
        const uintptr_t pawn = game::ents::from_handle(h.handle);
        float resist = 0, barrier = 0;
        if (!pawn || !combat::resist_and_barrier(pawn, resist, barrier)) {
            Kill k;
            k.why = "their resist or barrier is unreadable";
            return k;
        }
        return values::estimate(v, h, pawn, w.local.pawn, out_pct, resist, barrier, snipe_margin.get(), now());
    };

    // `pick`: where your click goes (Trigger: the hero under the crosshair).
    // `kill_pick`: what fires by itself. pSilent and Trigger fire only at the
    // pick; Dynamic at the hero nearest the crosshair that the charge kills.
    Pick pick, kill_pick;
    Kill kill, kill_kill;
    const char* off_bones = nullptr;
    if (cone) {
        n = combat::sight::filter(w, t, n, flt.point, {true, combat::sight::Without::Refuse});
        const bool lowest = snipe_priority.get() == SnipeLowest;
        for (int k = 0; k < n; ++k) {
            if (length(t[k].point - c.eye) > v.range) continue;
            if (t[k].index < 0 || t[k].index >= w.heroes) continue;
            const game::Hero* h = &w.hero[t[k].index];
            const Kill kk = assess(*h);
            // Lowest health first, but never a hero this can't kill
            // (game/survival: immune, unkillable, a save ready) before
            // one it can.
            const auto spared = [](const Kill& x) {
                return x.fate == game::Fate::CantDie || x.fate == game::Fate::Saved;
            };
            const bool better = !pick.ok ||
                                (lowest ? spared(kill) != spared(kk)
                                              ? spared(kill)
                                              : h->health < pick.h->health ||
                                                    (h->health == pick.h->health && t[k].off < pick.t.off)
                                        : t[k].off < pick.t.off);
            if (better) { pick = {t[k], h, true}; kill = kk; }
            if (kk.lethal && (!kill_pick.ok || t[k].off < kill_pick.t.off)) { kill_pick = {t[k], h, true}; kill_kill = kk; }
        }
        if (mode == SnipeSilent) { kill_pick = kill.lethal ? pick : Pick{}; kill_kill = kill; }
    } else {
        // The world trace can pass through a player and end on a wall
        // behind them. Find the nearest swept contact first, then check
        // only the path up to that point for cover.
        const float tick = game::net::interval();
        float nearest = v.range;
        for (int k = 0; k < n; ++k) {
            const int i = t[k].index;
            if (i < 0 || i >= w.heroes) continue;
            const auto& h = w.hero[i];
            if (!(tick > 0) || !h.segments) {
                off_bones = "missing bones or tick length";
                continue;
            }
            const float at = marks::sweep_contact(c.eye, dir, v.range, h.segment, h.segments, v.shot_radius,
                                                  h.velocity * -tick);
            if (!(at > 0 && at <= nearest)) continue;
            nearest = at;
            pick = {t[k], nullptr, true};
        }
        if (pick.ok) {
            const auto hit = game::los::probe(dir, nearest);
            const auto pawn = game::ents::from_handle(pick.t.handle);
            if (!marks::clear_contact(hit.ran, hit.distance, nearest, hit.entity, pawn)) {
                off_bones = hit.ran ? "cover before target" : "trace unavailable";
                pick = {};
            }
        } else if (n && !off_bones) off_bones = "sweep missed the bones";
        if (pick.ok && pick.t.index >= 0 && pick.t.index < w.heroes) pick.h = &w.hero[pick.t.index];
        if (pick.h) kill = assess(*pick.h);
        if (kill.lethal) { kill_pick = pick; kill_kill = kill; }
    }

    const double t_now = now();
    auto aim_at = [&](V3 p) {
        game::Angles a;
        if (game::angles_to(c.eye, p, a)) c.set_angles(a.pitch, a.yaw);
    };
    const bool by_itself = mode == SnipeDynamic || snipe_auto;
    const bool fire = g.window.ready(by_itself && kill_pick.h && kill_kill.lethal ? kill_pick.h->handle : 0, t_now);
    // What this command's shot goes to: the kill when it fires by itself,
    // else your click's pick.
    const Pick& shot = fire ? kill_pick : pick;
    const Kill& sk = fire ? kill_kill : kill;
    if ((user || fire) && shot.h && cone) aim_at(shot.t.point);
    // Add the pressed edge even if a prior manual press is still held.
    if (fire) {
        if (c.press_attack()) {
            const auto body = combat::spirit_hit(sk.damage * v.charge * sk.terms.before, out_pct, sk.resist, sk.barrier);
            GK_INFO("[assassinate] command %u %s on %s hp %d/%d damage %.1f outgoing %.1f%% resist %.1f%% (%s) barrier %.1f "
                    "charge %.3f required %.3f margin %.0f scoped %.3f s paused %.3f s before %.3f after %.3f body estimate %.1f",
                    c.number, mode == SnipeTrigger ? "trigger" : mode == SnipeDynamic ? "dynamic" : "aim", shot.h->name,
                    shot.h->health, shot.h->max_health, sk.damage, out_pct, sk.resist, sk.measured ? "measured" : "stats",
                    sk.barrier, v.charge, sk.need, snipe_margin.get(), v.clock - v.scope_start, w.clock - v.clock,
                    sk.terms.before, sk.terms.after, body.to_health * sk.terms.after);
            g_result = {};
            g_result.handle = shot.h->handle;
            g_result.attacker = w.local.pawn;
            g_result.ability = game::properties::ability_id(slots[s].kit->id);
            g_result.command = c.number;
            g_result.health = shot.h->health;
            g_result.at = t_now;
            snprintf(g_result.name, sizeof g_result.name, "%s", shot.h->name);
            snprintf(g_result.resist_from, sizeof g_result.resist_from, "%s", sk.measured ? "measured" : "stats");
            g.shot_at = t_now;
            g.shot_scope = v.scope_start;
        } else return probe("attack write failed");
        return probe("fired at %s: charge %.0f%%, needs %.0f%%", shot.h->name, v.charge * 100, sk.need * 100);
    }
    if (pick.h && !kill.known) probe("scoped on %s: no confirmed damage estimate: %s", pick.h->name, kill.why);
    else if (pick.h)
        probe("scoped on %s: charge %.0f%%, needs %.0f%% (damage x %.2f, past the barrier x %.2f)", pick.h->name,
              v.charge * 100, kill.need * 100, kill.terms.before, kill.terms.after);
    else if (off_bones) probe("scoped; no shot: %s", off_bones);
    else probe("scoped; no enemy %s", cone ? "in the cone" : "under the crosshair");
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::combat - 12);

void draw(gfx::Renderer& r) {
    const game::Frame& f = game::frame();
    if (!f.view || !f.world->in_match) return;
    const Cone& c = g_cone.acquire();
    if (!c.on || now() - c.time > .5) return;
    const float radius = game::cone_radius(f.matrix, f.screen, c.degrees);
    if (radius > 1 && radius < f.screen.w * 2) r.circle({f.screen.w * .5f, f.screen.h * .5f}, radius, c.color, 1.5f);
}
GK_SUBSCRIBE(ev::draw_world, draw, ev::order::last);

} // namespace
} // namespace gk::abilities
