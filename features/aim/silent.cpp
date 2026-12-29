// features/aim/silent.cpp - pSilent and Observe, on the command the game
// just built (game::on_command, the game's thread).
//
// Per command:
//   1. the candidates around the command's own eye and angles (combat),
//   2. the target aim keeps (pick) and, per engagement, whether its head is
//      allowed (headshots),
//   3. Observe stops here: it shows what it would do and never writes;
//   4. pSilent decides once per shot whether to aim at or beside the
//      target (shot.h). Limit correction judges the whole turn to that
//      point before the hand eases any of it (limits.h). The profile
//      controls the turn.
//   5. On release the hand walks its offset back to the camera.
// There's no aim key: while aim is on, a shot is what engages it (Observe
// shows its pick all the time).
// The camera is never touched. What the page and overlay show is published
// through `live` (live.h).
#include "core/clock.h"
#include "core/log.h"
#include "features/abilities/settings.h"
#include "features/aim/feel.h"
#include "features/aim/hand.h"
#include "features/aim/headshots.h"
#include "features/aim/limits.h"
#include "features/aim/live.h"
#include "features/aim/pick.h"
#include "features/aim/settings.h"
#include "features/aim/shot.h"
#include "features/combat/backtrack.h"
#include "features/combat/gate.h"
#include "features/combat/lead.h"
#include "features/combat/sight.h"
#include "features/combat/targets.h"
#include "game/command.h"
#include "game/fields.h"
#include "game/lagcomp.h"
#include "game/los.h"
#include "game/server.h"
#include "game/states.h"
#include "game/weapon.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <windows.h>
#include <cmath>
#include <cstdio>

namespace gk::aim {
namespace {

// All game thread.
Picker g_pick;
Hand g_hand;
ShotChance g_chance;
HeadshotLimit g_heads;
Live g_live;
game::Angles g_view;   // this command's view as the game built it, before any write
// The target last shot at, and when: it keeps its place a little past the
// circle (kKeepPast times its radius) for kKeepFor seconds after.
struct Kept {
    uint32_t handle = 0;
    double at = 0;
} g_kept;
constexpr float kKeepPast = 1.25f;
constexpr double kKeepFor = .2;
struct Last {
    uint32_t number = 0;
    int tick = 0;
    bool wrote = false;
    game::Angles angles{};
} g_last;
combat::backtrack::Hold g_hold;
Probe p_back{"Aim", "Backtrack"};

// Candidates `shot` ticks back (combat/backtrack): heroes gathered but out
// of sight now, at a record that is in sight; and while a moved shot's
// bullet flies, every hero at that shift, so the next shot is judged as
// its command says. `shots[i]` is t[i]'s (not ok: shoot it now).
int backtrack_candidates(const game::World& w, const game::Command& c, int tick, const combat::Target* all, int n_all,
                         combat::Target* t, int n, combat::backtrack::Shot* shots, float half_fov) {
    for (int i = 0; i < 64; ++i) shots[i] = {};
    if (!backtrack || !visible_only) return n;
    const game::lagcomp::Rules rules = game::lagcomp::rules(tick);
    const int deepest = game::lagcomp::deepest(rules);
    static double next = 0;
    if (g_live.time >= next) {
        next = g_live.time + .25;
        if (!rules.known) p_back.set("off: %s", rules.why);
        else p_back.set("up to %d ticks back (%.0f ms); %s", deepest, deepest * rules.interval * 1000,
                        g_hold.active(tick) ? "holding a moved shot" : "no shot held");
    }
    if (deepest <= 0 && !g_hold.active(tick)) return n;
    const combat::Gun& gun = combat::local_gun(w);
    if (!gun.known || !(gun.flight.speed > 0)) return n;
    const int shift = g_hold.active(tick) ? g_hold.shift : deepest;
    const game::Angles cam{c.pitch, c.yaw};
    const auto off = [&](V3 p) {
        game::Angles a;
        if (!game::angles_to(c.eye, p, a)) return 1e9f;
        const game::Angles d = game::delta(cam, a);
        return std::hypot(d.pitch, d.yaw);
    };
    // While a moved shot flies, the visible ones too.
    if (g_hold.active(tick))
        for (int i = 0; i < n; ++i) {
            if (t[i].kind != combat::Kind::Hero) continue;
            const combat::backtrack::Shot s =
                combat::backtrack::at(w.hero[t[i].index], t[i].point, c.eye, gun.flight.speed, rules.interval, tick, shift);
            if (s.ok) shots[i] = s, t[i].point = s.point, t[i].off = off(s.point);
        }
    // The ones out of sight now, at a record in sight.
    for (int a = 0; a < n_all && n < 64; ++a) {
        if (all[a].kind != combat::Kind::Hero) continue;
        bool seen = false;
        for (int i = 0; i < n && !seen; ++i) seen = t[i].handle == all[a].handle;
        if (seen) continue;
        const combat::backtrack::Shot s = combat::backtrack::at(w.hero[all[a].index], all[a].point, c.eye,
                                                                gun.flight.speed, rules.interval, tick, shift);
        if (!s.ok || off(s.point) > half_fov) continue;
        if (game::los::check(all[a].handle, game::los::Part::Center, s.point) != game::los::Seen::Visible) continue;
        t[n] = all[a];
        t[n].point = s.point;
        t[n].off = off(s.point);
        shots[n++] = s;
    }
    return n;
}

bool aim_for_hit(const game::World& w, int percent) {
    uintptr_t gun = 0;
    uint32_t shots = 0;
    if (percent > 0 && percent < 100 && game::fields::weapon::shot_number.usable()) {
        gun = game::weapon::active(w.local.entity);
        if (gun && !mem::read(gun + game::fields::weapon::shot_number, &shots, sizeof shots)) gun = 0;
    }
    return g_chance.hit(percent, gun, shots, HeadshotLimit::system_random);
}

// The gun's recoil now. The game adds it to the command's angles when the
// gun fires, after the vertical bias. Zero when unreadable.
game::Angles recoil(const game::World& w) {
    if (!game::fields::weapon::recoil.usable()) return {};
    const uintptr_t gun = game::weapon::active(w.local.entity);
    float v[3]{};
    if (!gun || !mem::read(gun + game::fields::weapon::recoil, v, sizeof v)) return {};
    if (!(std::fabs(v[0]) < 45) || !(std::fabs(v[1]) < 45)) return {};   // NaN too
    return {v[0], v[1]};
}

combat::Filter filter(int aim_point) {
    combat::Filter f;
    f.heroes = heroes;
    f.troopers = troopers;
    f.orbs = orbs;
    f.deadheads = deadheads;
    f.ghouls = ghouls;
    f.enemies_only = enemies_only;
    f.skip_invisible = skip_invisible;
    f.skip_immune = skip_invulnerable ? combat::Immune::Bullets : combat::Immune::Keep;
    f.point = (combat::Point)aim_point;
    f.half_fov = fov.get() * .5f;
    return f;
}

// Visible only (combat/sight.h): a covered aim point moves onto a visible
// body part. Only a fresh path to the final impact can authorize a correction.
constexpr combat::sight::Without kWithout = combat::sight::Without::Refuse;

Probe p_aim{"Aim", "State"};
Probe p_lead{"Aim", "Lead"};
Probe p_gun{"Aim", "Bullet"};

void publish() {
    live.back() = g_live;
    live.publish();
    static double next = 0;
    if (g_live.time >= next) {
        next = g_live.time + .25;
        p_aim.set("%s; target %s; %d in view; %ld written, %ld refused", g_live.state,
                  g_live.has_point ? g_live.target : "-", g_live.in_fov, g_live.writes, g_live.refusals);
        if (g_live.lead_time >= 0)
            p_lead.set("%.0f ms of flight, meeting at %.0f %.0f %.0f", g_live.lead_time * 1000, g_live.lead_point.x,
                       g_live.lead_point.y, g_live.lead_point.z);
        else p_lead.set("%s", g_live.lead_why[0] ? g_live.lead_why : "not led");
    }
}

bool write(game::Command& c, game::Angles a) {
    // The correction: from the command's own angles, measured before the write
    // replaces them (after it, it was always zero and the trail drew nothing).
    const game::Angles d = game::delta({c.pitch, c.yaw}, a);
    if (!c.set_angles(a.pitch, a.yaw)) {
        ++g_live.refusals;
        g_live.state = c.writable ? "A write didn't read back" : "Writing stopped: writes were being undone";
        return false;
    }
    // The trail is each shot's correction: only a command that fires leaves a
    // stroke. Settling home after the key is up, and turning while a shot is
    // held, write angles too, and drew the hand following your own mouse.
    if (c.attack()) g_live.stroke(g_live.time, d.pitch, d.yaw);
    g_last.wrote = true;
    g_last.angles = a;
    return true;
}

// Key up or aim off: walk any offset home over ordinary commands.
void settle(game::Command& c, double now, const Feel& f) {
    if (!g_hand.settling() && (g_hand.offset().pitch != 0 || g_hand.offset().yaw != 0)) g_hand.release(now, f);
    game::Angles out;
    if (g_hand.settle({c.pitch, c.yaw}, now, f, out) && write(c, out)) g_live.phase = "settling back";
}

void on_command(game::Command& c) {
    const double now = gk::now();
    if (c.ability_input) {
        g_hand.reset();
        g_chance.reset();
        g_pick.reset();
        g_hold.clear();
        g_last = {c.number, c.tick};
        g_live.has_point = g_live.locked = false;
        g_live.state = "Using an ability";
        g_live.time = now;
        return publish();
    }
    // The same command again (a backup): replay what was written, don't
    // step. Observe and Off write nothing, so there's nothing to replay.
    const bool observe = mode == Observe;
    if (c.number == g_last.number && !observe && enabled) {
        if (g_last.wrote) c.set_angles(g_last.angles.pitch, g_last.angles.yaw);
        if (g_last.tick != c.tick) c.set_tick(g_last.tick);
        return;
    }
    const int selected = profile.get();
    // Each setting read once: a key bind can flip one while this runs.
    const int aim_point = point.get();
    const Caps cap = caps(unsafe_mode.get(), hit_chance(selected).get(), limit_heads.get(), head_ceiling.get(), aim_point);
    const bool bounded = bounds_enabled.get();
    const Bounds limits{bounds_x.get(), bounds_y.get(), bounds_z.get(), bounds_total.get()};
    const Feel f = feel_of(smoothing_for(selected), humanize.get());
    if (observe || !f.smooth) g_hand.reset();
    if (observe || !enabled || !c.attack()) g_chance.reset();
    if (observe) g_hold.clear();
    g_last = {c.number};
    // A moved shot's bullet is judged by each command's tick until it lands.
    const int built = c.tick;
    if (g_hold.active(built) && !c.set_tick(built - g_hold.shift)) g_hold.clear();
    g_last.tick = c.tick;
    Live& L = g_live;
    L.time = now;
    L.state = "Idle";
    L.phase = "";
    L.has_point = L.locked = false;
    L.in_fov = 0;
    L.target[0] = 0;
    L.lead_time = -1;
    L.lead_why = "no target";

    if (!enabled) {
        feature.set(Health::Off);
        g_pick.reset();
        g_heads.engage(false, 0, 0, nullptr);
        settle(c, now, f);
        L.state = "Off";
        return publish();
    }
    const game::World& w = game::world::for_command();
    if (!w.in_match || !c.has_eye) {
        feature.set(Health::Waiting, "not in a match");
        g_chance.reset();
        g_hand.reset();
        g_pick.reset();
        L.state = "Not in a match";
        return publish();
    }
    // The Head aim point needs Unsafe mode. Without it nothing is aimed at,
    // never another point in its place (limits.h moves the setting off Head
    // on the menu's next frame).
    if (cap.head_locked) {
        g_pick.reset();
        settle(c, now, f);
        L.state = "Aim point Head needs Unsafe mode";
        return publish();
    }
    // The gun's flight, for the Developer page (cached in combat::local_gun).
    {
        static double next = 0;
        if (now >= next) {
            next = now + .5;
            const combat::Gun& gun = combat::local_gun(w);
            if (gun.known)
                p_gun.set("%.0f u/s%s%s%s, drop %.0f u/s\xC2\xB2, radius %.1f u, range %.0f u, starts %.1f u ahead",
                          gun.flight.speed, gun.speed_is_base ? " (the weapon's, before items: " : " (with items)",
                          gun.speed_is_base ? gun.base_why : "", gun.speed_is_base ? ")" : "", gun.flight.gravity,
                          gun.flight.radius, gun.flight.range, gun.flight.ahead);
            else p_gun.set("%s", gun.why);
        }
    }
    if (visible_only && !combat::sight::available())
        feature.set(Health::Degraded, "Visible only: waiting for line of sight");
    else feature.set(Health::Ok);

    const char* gate = "";
    const bool can = combat::can_act(&gate);
    // Engaged while firing (the attack as the game saw it in this command),
    // and not while the gun can't fire: reloading or empty, held fire shoots
    // nothing, so a written aim would only turn the hero.
    bool loaded = true;
    if (game::fields::weapon::in_reload.usable() && game::fields::weapon::clip.usable()) {
        const uintptr_t gun = game::weapon::active(w.local.entity);
        loaded = !gun || (mem::rv<int>(gun + game::fields::weapon::clip) > 0 &&
                          !mem::rv<uint8_t>(gun + game::fields::weapon::in_reload));
    }
    // Disarmed, the gun doesn't fire either.
    const bool disarmed = w.local.states.has(game::states::disarmed);
    if (disarmed) loaded = false;
    const bool active = can && loaded && (c.attack() || observe);
    if (can && !loaded && c.attack()) gate = disarmed ? "Disarmed" : "Reloading";

    const game::Angles cam{c.pitch, c.yaw};
    g_view = cam;
    combat::Filter flt = filter(aim_point);
    combat::apply_clip(flt, w.local, abilities::needles_allies);
    combat::want(flt);
    // The target just shot at stays a candidate a little past the circle's
    // edge, so one running along the edge isn't dropped and taken back every
    // few commands, the aim leaving it and returning each time.
    const float half = flt.half_fov;
    const bool keeping = g_kept.handle && now - g_kept.at < kKeepFor;
    if (keeping) flt.half_fov = std::fmin(180.f, half * kKeepPast);
    combat::Target all[64], t[64];
    int n_all = combat::gather(w, c.eye, cam, flt, all, 64);
    flt.half_fov = half;
    {
        int kept = 0;
        for (int k = 0; k < n_all; ++k)
            if (all[k].off <= half || all[k].handle == g_kept.handle) all[kept++] = all[k];
        n_all = kept;
    }
    for (int k = 0; k < n_all; ++k) t[k] = all[k];
    int n = combat::sight::filter(w, t, n_all, flt.point, {visible_only, kWithout});
    combat::backtrack::Shot shots[64]{};
    if (!flt.allies_only)
        n = backtrack_candidates(w, c, built, all, n_all, t, n, shots, flt.half_fov);
    L.in_fov = n;
    // The gun's vertical bias and recoil, which both the player's own shot
    // and a written one carry: the player's own flies along own_shot.
    const combat::Gun& gun_now = combat::local_gun(w);
    const float gun_bias = gun_now.known ? gun_now.vertical_bias : 0;
    const game::Angles kick = recoil(w);
    const game::Angles own_shot{cam.pitch - gun_bias + kick.pitch, game::wrap180(cam.yaw + kick.yaw)};
    // Limit correction: a candidate whose turn is past the limits isn't one,
    // so the pick falls to one inside them. The led point is judged again
    // before any write.
    const char* limited = nullptr;
    if (bounded) {
        int kept = 0;
        for (int k = 0; k < n; ++k) {
            game::Angles to;
            if (game::angles_to(c.eye, t[k].point, to) && inside(own_shot, to, distance(c.eye, t[k].point), limits)) {
                t[kept] = t[k];
                shots[kept++] = shots[k];
            }
        }
        if (n && !kept) limited = "Every target is past the correction limits";
        n = kept;
    }
    if (!retain) g_pick.reset();   // choose afresh every command: the closest now
    int i = g_pick.choose(t, n, active, now, {(Priority)selection.get()});
    const combat::backtrack::Shot shot = i >= 0 ? shots[i] : combat::backtrack::Shot{};

    // The headshot decision comes before the point, once per engagement.
    g_heads.engage(cap.heads && active && i >= 0, i >= 0 ? t[i].handle : 0, cap.ceiling,
                   HeadshotLimit::system_random);
    combat::Target tg = i >= 0 ? t[i] : combat::Target{};
    const char* covered = nullptr;
    if (i >= 0 && tg.kind == combat::Kind::Hero && cap.heads && !g_heads.head_allowed() && tg.head) {
        tg.point = combat::point_on(w.hero[tg.index], flt.point, c.eye, cam, true, &tg.head) + shot.offset;
        // The body point may be the covered one: another visible one, not the
        // head. (A moved shot's record was seen as a whole: its body stands.)
        if (!shot.ok && visible_only && combat::sight::available() &&
            !combat::sight::see(w, tg, combat::Point::Chest, false)) {
            i = -1;
            covered = "Only the head is visible, and this engagement isn't a headshot";
        }
    }
    // Where the bullet meets it (combat/lead), always: the gun's own flight and
    // the target's path a tick at a time, jumps and falls included. The point
    // itself when either is unknown.
    V3 aim_at = tg.point, impact = tg.point;
    V3 shift = shot.offset;
    float bias = 0, bullet_radius = 0;
    if (i >= 0) {
        const combat::Gun& gun = combat::local_gun(w);
        if (gun.known) {
            bias = gun.vertical_bias;
            bullet_radius = gun.flight.radius;
        }
        L.lead_why = gun.known ? "" : gun.why;
        combat::Lead ld;
        if (shot.ok) {
            // Where it was: a record, no forecast (combat/backtrack).
            aim_at = tg.point;
            L.lead_time = shot.flight * game::server::interval();
            L.lead_point = tg.point;
        } else if (gun.known && combat::lead(w, tg, c.eye, gun.flight, ld)) {
            aim_at = ld.aim;
            impact = ld.meet;
            shift = ld.meet - tg.point;
            L.lead_time = (float)ld.time;
            L.lead_point = ld.meet;
        } else {
            L.lead_time = -1;
            if (gun.known) L.lead_why = "the bullet can't reach it";
        }
        if (visible_only) {
            const auto path = w.local.valid ? combat::sight::shot_path(c.eye, w.local.eye, aim_at, impact, tg.handle)
                                            : game::los::Seen::Unknown;
            if (path != game::los::Seen::Visible) {
                // A settling correction would still steer the player's own shot.
                g_hand.reset();
                g_pick.reset();
                L.state = path == game::los::Seen::Hidden ? "Cover blocks the shot" : "Shot path not confirmed";
                return publish();
            }
        }
        L.has_point = true;
        L.locked = active;
        L.point = aim_at;
        snprintf(L.target, sizeof L.target, "%s", tg.name);
    }
    L.head_rate = g_heads.achieved();
    L.engagements = g_heads.engagements();

    // The turn onto the target. The game raises the shot by the gun's
    // vertical aim bias: aim that much lower. The recoil is taken back out,
    // or a burst on a gun that kicks climbs off the target.
    game::Angles solve{};
    bool solved = false;
    if (i >= 0) {
        solved = game::angles_to(c.eye, aim_at, solve);
        solve.pitch += bias - kick.pitch;
        solve.yaw = game::wrap180(solve.yaw - kick.yaw);
    }
    // Where a shot along written angles flies: the bias and the recoil put
    // back. The player's own shot flies along flies(cam).
    const auto flies = [&](game::Angles a) {
        return game::Angles{a.pitch - bias + kick.pitch, game::wrap180(a.yaw + kick.yaw)};
    };
    const float range = distance(c.eye, aim_at);
    const auto allowed = [&](game::Angles a) { return !bounded || inside(flies(cam), flies(a), range, limits); };
    const char* none = covered ? covered : limited ? limited : g_pick.why();

    if (observe) {
        L.state = !can ? gate
                  : i < 0 ? none
                  : solved && !allowed(solve) ? "Observing: past the correction limits"
                                              : "Observing: would aim here";
        return publish();
    }
    if (!active) {
        settle(c, now, f);
        L.state = L.phase[0] ? "Settling back" : can && loaded ? "Waiting for a shot" : gate;
        return publish();
    }
    if (i < 0) {
        // Still firing with nothing to aim at (it died, or left the circle):
        // the correction eases home now, instead of being kept for when the
        // key comes up and the aim swinging back out to where it was.
        settle(c, now, f);
        L.state = none;
        return publish();
    }
    if (!solved || solve.pitch < -89 || solve.pitch > 89) {
        // Clamping after solving would be a different ray: a miss.
        ++L.refusals;
        L.state = "The point is outside the game's pitch range";
        return publish();
    }
    // Every click fires: nothing here holds a shot back. A shot outside
    // Hit chance goes to a point just past the target's box; one inside it
    // goes onto the target. The profile's hand eases both.
    const bool hit = aim_for_hit(w, cap.percent);
    const game::Angles on_target = solve;
    Miss miss;
    if (!hit) {
        if (!miss.plan(c.eye, aim_at, tg.lo + shift, tg.hi + shift, impact, bullet_radius, g_chance.side())) {
            settle(c, now, f);
            L.locked = false;
            L.state = "No clear side for a miss";
            return publish();
        }
        const game::Angles past = miss.angles();
        solve.pitch = past.pitch + bias - kick.pitch;
        solve.yaw = game::wrap180(past.yaw - kick.yaw);
        if (solve.pitch < -89 || solve.pitch > 89) {
            ++L.refusals;
            L.state = "The miss is outside the game's pitch range";
            return publish();
        }
        L.point = c.eye + miss.direction() * range;
    }
    // Limit correction, on the whole turn (onto the target, or past it for a
    // miss) before the hand eases any of it: a turn past a limit is refused
    // whole and the hand walks home, instead of stepping out to the limit
    // each command and holding every shot of the burst there.
    if (!allowed(solve)) {
        settle(c, now, f);
        L.locked = false;
        L.state = hit ? "Past the correction limits" : "Miss past the correction limits";
        return publish();
    }
    game::Angles out = solve;
    if (f.smooth) {
        // A miss is the same hand turned aside: it eases out past the box
        // and back, where a direct write jumped there and the hand then
        // started over from the crosshair.
        out = g_hand.toward(cam, on_target, tg.handle, now, f, hit ? game::Angles{} : game::delta(on_target, solve));
        L.phase = g_hand.phase();
        // Still on the box: this command's shot may be the one that goes out
        // (which command fires isn't known), so it goes straight past, and
        // Hit chance stays what it says.
        if (!hit && !miss.clears(game::forward({out.pitch - bias + kick.pitch, out.yaw + kick.yaw}))) out = solve;
    } else {
        g_hand.reset();
    }
    if (!write(c, out)) return publish();
    g_kept = {tg.handle, now};
    // A moved shot: this command and every one until its bullet lands say
    // the tick it was aimed at.
    if (shot.ok) {
        if (c.tick != built - shot.shift && !c.set_tick(built - shot.shift)) {
            ++L.refusals;
            L.state = "The command's tick didn't read back";
            return publish();
        }
        g_hold.fired(tg.handle, shot, built);
        g_last.tick = c.tick;
    }
    ++L.writes;
    if (cap.heads && hit) g_heads.observe(tg.head);
    L.state = !hit ? "Deliberate miss" : f.smooth ? "Aiming" : "Aiming (direct)";
    publish();
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::combat);

// While firing, one line per tenth of a second: the view, what was written,
// the target and the shooter's camera. Where a shot went, when it went wrong.

void log_shot(game::Command& c) {
    if (!enabled || !c.attack()) return;
    const Live& L = g_live;
    static double next = 0;
    const double t = gk::now();
    if (t < next) return;
    next = t + .1;
    GK_INFO("[aim] %s: view %.1f %.1f, wrote %s%.1f %.1f; target %s at %.0f %.0f %.0f, lead %.0f ms; camera %.0f "
            "%.0f %.0f",
            L.state, g_view.pitch, g_view.yaw, c.wrote ? "" : "nothing, ", c.wrote_pitch, c.wrote_yaw,
            L.has_point ? L.target : "-", L.point.x, L.point.y, L.point.z, L.lead_time * 1000, c.eye.x, c.eye.y,
            c.eye.z);
}
GK_SUBSCRIBE(game::on_command, log_shot, ev::order::combat + 1);

} // namespace
} // namespace gk::aim
