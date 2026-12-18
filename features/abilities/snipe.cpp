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
//     the enemy means the trace's first contact is their pawn and the
//     ShotRadius sphere passes that close to one of their bones, as they
//     are and one tick back.
//   pSilent: the shot goes to an enemy in the cone, the head when it can be
//     seen; with Fire when lethal it goes out by itself once that kills.
//     The kill check counts body damage: which hitbox the 4 u sweep reports
//     isn't known.
// The target's spirit resist is your own recent spirit hits on them
// (game/hits) when those agree and still apply, else the stat calculator's.
// Each shot's outcome is logged 0.3 s later: their health then, and whether
// they are alive.
//   Hold shots until lethal (either mode): a shot you fire at an enemy waits
//     until the charge kills them, even at full charge.
// A kill has to hold for Lethal dwell first. Game thread.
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
#include "game/net.h"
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
    uint32_t target = 0;
    double lethal_since = -1;   // gk::now() it started killing; -1: it doesn't
    double shot_at = -1;        // our press, and the scope it was for
    float scope = 0;
    float shot_scope = 0;
};
State g;

// The last shot, to log what it did.
struct Result {
    uint32_t handle = 0;
    int health = 0;
    double at = -1;
    char name[24]{};
    char resist_from[12]{};
};
Result g_result;

void report_result(const game::World& w) {
    if (g_result.at < 0 || now() - g_result.at < .3) return;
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
    if (!w.in_match || !w.local.valid || !w.local.entity || !c.has_eye) return publish_cone(false);
    report_result(w);
    ab::Slot slots[4];
    if (!ab::signature(w.local.entity, slots)) return publish_cone(false);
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
    if (!values::snipe(slots[s].entity, w.clock, v)) {
        probe("its values are unreadable");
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
    if (user && snipe_wait) c.hold_attack();
    const int mode = as->mode->get();
    publish_cone(mode == SnipeSilent && snipe_draw);
    // Our shot is out: leave the scope alone until it ends or half a second.
    if (g.shot_at > 0 && g.shot_scope == v.scope_start && now() - g.shot_at < .5) return probe("shot sent");

    float out_pct = 0;
    if (!combat::outgoing(w.local.entity, out_pct) || !values::ready(slots[s], w.clock) ||
        w.clock < v.scope_start + v.s.min_scope || now() - w.time > .1) {
        g.target = 0;
        g.lethal_since = -1;
        return probe("waiting for a ready shot and fresh damage values");
    }

    const game::Angles cam{c.pitch, c.yaw};
    const V3 dir = game::forward(cam);
    combat::Filter flt;
    flt.heroes = true;
    flt.enemies_only = true;
    flt.point = mode == SnipeSilent ? combat::Point::Head : combat::Point::Chest;
    flt.half_fov = mode == SnipeSilent ? snipe_cone.get() : 30;
    combat::Target t[32];
    int n = combat::gather(w, c.eye, cam, flt, t, 32);
    Pick pick;
    const char* off_bones = nullptr;
    if (mode == SnipeSilent) {
        n = combat::sight::filter(w, t, n, flt.point, {true, combat::sight::Without::Refuse});
        for (int k = 0; k < n; ++k) {
            if (length(t[k].point - c.eye) > v.range) continue;
            if (!pick.ok || t[k].off < pick.t.off) pick = {t[k], nullptr, true};
        }
    } else {
        // A clear path to the front of a collision box is not a hit: the
        // shot's sweep touches hitboxes, not the movement body. Trace once
        // through the crosshair and require this command's first contact
        // to be the pawn, then the swept sphere to pass within its radius
        // of one of the hero's bones, as it is and one tick back for the
        // server's rewind.
        const auto hit = game::los::probe(dir, v.range);
        if (hit.ran && hit.entity && hit.distance > 0 && hit.distance <= v.range)
            for (int k = 0; k < n; ++k) {
                if (game::ents::from_handle(t[k].handle) != hit.entity) continue;
                const int i = t[k].index;
                if (i < 0 || i >= w.heroes) break;
                const game::Hero& h = w.hero[i];
                // One tick back for the rewind: the tick length is all it
                // needs (game/net, in any match).
                const float tick = game::net::interval();
                if (!(tick > 0) || !h.segments) {
                    off_bones = "its bones or the tick length are unknown";
                    break;
                }
                if (marks::sweep_contact(c.eye, dir, v.range, h.segment, h.segments, v.shot_radius,
                                         h.velocity * -tick) < 0) {
                    off_bones = "the crosshair is on its body but off its bones";
                    break;
                }
                pick = {t[k], nullptr, true};
                break;
            }
    }
    if (pick.ok && pick.t.index >= 0 && pick.t.index < w.heroes) pick.h = &w.hero[pick.t.index];

    bool lethal = false;
    float need = 0, resist = 0, barrier = 0, damage = 0;
    bool measured = false;
    if (pick.h) {
        const game::Hero& h = *pick.h;
        const uintptr_t pawn = game::ents::from_handle(h.handle);
        const bool immune = !h.states.known() || combat::spirit_immune(h);
        if (pawn && !immune && combat::resist_and_barrier(pawn, resist, barrier)) {
            float m = 0;
            measured = combat::measured_resist(h, w.local.pawn, now(), m);
            if (measured) resist = m;
            marks::Snipe sn = v.s;
            sn.damage = marks::snipe_damage(sn.damage, v.low_bonus, v.low_pct, h.health, h.max_health, snipe_margin.get());
            need = marks::charge_needed(sn, false, out_pct, resist, barrier, h.health, snipe_margin.get());
            damage = sn.damage;
            lethal = h.health > 0 && std::isfinite(need) && v.charge >= need;
        }
    }
    const double t_now = now();
    if (!pick.h || pick.h->handle != g.target || !lethal) g.lethal_since = lethal ? t_now : -1;
    g.target = pick.h ? pick.h->handle : 0;
    const bool held = lethal && g.lethal_since >= 0 && t_now - g.lethal_since >= snipe_dwell.get() / 1000.0;

    const bool fire = held && (mode == SnipeTrigger || snipe_auto || user);
    auto aim_at = [&](V3 p) {
        game::Angles a;
        if (game::angles_to(c.eye, p, a)) c.set_angles(a.pitch, a.yaw);
    };
    if (fire) {
        if (mode == SnipeSilent) aim_at(pick.t.point);
        if (c.press_attack()) {
            GK_INFO("[assassinate] command %u %s on %s hp %d/%d damage %.1f outgoing %.1f%% resist %.1f%% (%s) barrier %.1f charge %.3f required %.3f margin %.0f scoped %.3f s",
                    c.number, mode == SnipeTrigger ? "trigger" : "aim", pick.h->name, pick.h->health, pick.h->max_health,
                    damage, out_pct, resist, measured ? "measured" : "stats", barrier, v.charge, need,
                    snipe_margin.get(), w.clock - v.scope_start);
            g_result = {};
            g_result.handle = pick.h->handle;
            g_result.health = pick.h->health;
            g_result.at = t_now;
            snprintf(g_result.name, sizeof g_result.name, "%s", pick.h->name);
            snprintf(g_result.resist_from, sizeof g_result.resist_from, "%s", measured ? "measured" : "stats");
            g.shot_at = t_now;
            g.shot_scope = v.scope_start;
        } else return probe("attack write failed");
        return probe("fired at %s: charge %.0f%%, needs %.0f%%", pick.h->name, v.charge * 100, need * 100);
    }
    if (user && snipe_wait) {
        if (!pick.h) return probe("holding for a confirmed target");
        return probe("holding your shot: %s needs %.0f%%, at %.0f%%", pick.h->name, need * 100, v.charge * 100);
    }
    if (user && pick.h && mode == SnipeSilent) aim_at(pick.t.point);
    if (pick.h)
        probe("scoped on %s: charge %.0f%%, needs %.0f%%%s", pick.h->name, v.charge * 100, need * 100,
              lethal && !held ? " (dwell)" : "");
    else if (off_bones) probe("scoped; no shot: %s", off_bones);
    else probe("scoped; no enemy %s", mode == SnipeSilent ? "in the cone" : "under the crosshair");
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
