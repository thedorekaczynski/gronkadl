// aim sim: silent aim's per-command solve (features/aim/silent.cpp) driven
// over scripted moves, command by command, for the vertical edge cases: you
// or the target jumping, double jumping, mantling, sliding, falling, flying
// (Vindicta's Flight), dashing. Each command goes through the real pieces in
// silent.cpp's order: combat::gather around the command's eye and angles,
// the Picker afresh (Keep target off), point_on (Nearest bone, the headshot
// limit's denial), combat::lead (forecast + intercept), game::angles_to plus
// the gun's vertical bias. The shot is then flown with game::ballistics from
// the command's camera along the angles the game fires (the written ones
// minus a positive bias), and measured against where the chosen bone really
// is while the bullet flies.
//
// What the sim assumes (not from the game's data, so marked here):
//  - bone heights over the feet: head 66, chest 52, pelvis 38 (no rig);
//    the hull is the default 32 x 32 x 72 box world.cpp falls back to;
//  - a hit is the bullet passing within kHitRadius + its own radius of the
//    chosen bone;
//  - the owner's crosshair tracks the target's chest exactly (the command's
//    view angles), so the Nearest bone is the chest unless stated;
//  - Line of sight is clear and Backtrack is off (the owner's settings);
//  - the game shoots from the command's camera_pos along the command's
//    angles (sight.h shot_start: the start lies on that ray). The world
//    snapshot holds the client's view of the target at the command's time.
// From the game's data (abilities.vdata, client schema):
//  - Vindicta's gun (citadel_weapon_hornet_set): 25984.3 u/s, gravity scale
//    0.8, radius 3, range 7000, lifetime 2, no vertical bias, no recoil
//    (m_VerticallRecoil / m_HorizontalRecoil ranges 0);
//  - Kelvin's gun: 6300 u/s, gravity scale 0.3 (a slow gun, for contrast);
//    Viscous's alternate (citadel_weapon_viscous_set_2) 2.2 degrees of bias;
//  - Flight (citadel_ability_hornet_leap): GravityScale 0, JumpVelocity
//    1000, MinVelocityZ -20, MaxFlyHeight 1720;
//  - Mantle (citadel_ability_mantle): 32 to 160 u in 0.3 to 0.5 s of
//    vertical time, then 0.2 s horizontal;
//  - jump VerticalSpeed 300, air jump 75 % of it; sv_gravity 800;
//  - m_flActualGravityScale has no MNetworkEnable (C_BaseEntity): a remote
//    pawn's reads its default 1, whatever holds it up. m_vecVelocity is
//    networked (CNetworkVelocityVector).
#include "features/aim/pick.h"
#include "features/combat/forecast.h"
#include "features/combat/intercept.h"
#include "features/combat/lead.h"
#include "features/combat/targets.h"
#include "game/angles.h"
#include "game/ballistics.h"
#include "game/states.h"
#include "tools/tests/test.h"
#include <cmath>
#include <cstdio>
#include <functional>
#include "game/fall.h"

using namespace gk;
using namespace gk::test;
namespace bal = gk::game::ballistics;
using game::Angles;

namespace {

constexpr double kDt = 1 / 64.;
constexpr float kHead = 66, kChest = 52, kPelvis = 38;   // assumed, see above
constexpr float kHitRadius = 12;                          // assumed, see above
constexpr float kHalfFov = 3.6f;                          // the owner's FOV 7.2
constexpr float kDeg = 57.2957795f;

struct Gun {
    const char* name;
    bal::Flight f;
    float bias;
};

Gun vindicta() {
    Gun g{"Vindicta", {}, 0};
    g.f.speed = 25984.3f;
    g.f.gravity = 800 * .8f;
    g.f.tick = 1 / 64.f;
    g.f.radius = 3;
    g.f.range = 7000;
    g.f.lifetime = 2;
    return g;
}

Gun kelvin() {
    Gun g{"Kelvin", {}, 0};
    g.f.speed = 6300;
    g.f.gravity = 800 * .3f;
    g.f.tick = 1 / 64.f;
    g.f.radius = 3;   // assumed
    g.f.range = 7000;
    g.f.lifetime = 2;
    return g;
}

// What the client has of the target at a moment, and what the world reads.
struct Body {
    V3 origin{};              // feet, as the client shows them
    V3 vel{};                 // m_vecVelocity as networked
    bool ground = true;       // m_fFlags FL_ONGROUND
    bool has_floor = true;    // what world.cpp's floor_of holds
    float floor = 0;
    float gravity_read = 1;   // m_flActualGravityScale as read (not networked)
};

struct Scenario {
    const char* name;
    std::function<Body(double)> target;   // the target over time
    std::function<V3(double)> camera;     // the command's camera_pos over time
    double seconds = .75;
    bool deny_head = false;
    combat::Point point = combat::Nearest;
    std::function<float(double)> aim_height;   // the bone the owner's crosshair tracks (default chest)
    double judge_from = 0;   // commands before this are flown and reported, not judged (nothing to read yet)
    bool foreseeable = true; // false: the move changes in a way no input shows ahead (a dash ending)
};

struct Result {
    int commands = 0, writes = 0, no_target = 0, no_lead = 0, out_of_range = 0, nonfinite = 0;
    int flips = 0;                 // the chosen bone changed between commands
    float worst_miss = 0;          // u: closest the bullet came to the chosen bone, worst command
    double worst_at = 0;
    float worst_dpitch = 0, worst_dyaw = 0;   // the worst command's turn from the ideal shot (+pitch = lower)
    float max_off_crosshair = 0;   // degrees between the crosshair and the shot
    float max_lead_deg = 0;        // degrees between the chosen point and the shot
};

V3 unit(V3 v) { return v * (1 / length(v)); }

float angle_between(V3 a, V3 b) {
    const float c = dot(unit(a), unit(b));
    return std::acos(c < -1 ? -1.f : c > 1 ? 1.f : c) * kDeg;
}

void fill(game::World& w, const Body& b, V3 camera) {
    w = {};
    w.in_match = true;
    w.local.valid = true;
    w.local.pawn = 1;
    w.local.team = 2;
    w.local.eye = camera;
    w.heroes = 1;
    game::Hero& h = w.hero[0];
    h.handle = 7;
    h.team = 3;
    h.enemy = true;
    h.alive = true;
    h.health = h.max_health = 600;
    snprintf(h.name, sizeof h.name, "Target");
    h.origin = b.origin;
    h.velocity = b.vel;
    h.ground = b.ground;
    h.has_floor = !b.ground && b.has_floor;
    h.floor = b.floor;
    h.gravity_scale = b.gravity_read;
    h.mins = {-16, -16, 0};
    h.maxs = {16, 16, 72};
    h.head = b.origin + V3{0, 0, kHead};
    h.chest = b.origin + V3{0, 0, kChest};
    h.pelvis = b.origin + V3{0, 0, kPelvis};
    h.has_head = h.has_body = true;
}

// The closest the bullet comes to the bone moving with the target.
float miss_of(const Gun& g, V3 from, V3 dir, float bone, const std::function<Body(double)>& target, double t0) {
    float best = 1e9f;
    const double end = std::fmin(g.f.lifetime, g.f.range / g.f.speed);
    const double step = 1. / g.f.speed;   // a unit of the bullet's travel
    for (double s = 0; s <= end; s += step) {
        const V3 b = bal::at(g.f, from, dir, s);
        const V3 p = target(t0 + s).origin + V3{0, 0, bone};
        best = std::fmin(best, length(b - p));
        if (s > .05 && length(b - from) > length(p - from) + 200) break;   // well past it
    }
    return best;
}

// One scenario, command by command, through silent.cpp's solve.
Result run(const Scenario& sc, const Gun& g) {
    static game::World w;
    Result r;
    aim::Picker pick;
    float last_bone = -1;
    game::fall::Watch watch;
    for (double t = 0; t <= sc.seconds + 1e-9; t += kDt) {
        ++r.commands;
        Body b = sc.target(t);
        const V3 eye = sc.camera(t);
        b.gravity_read = game::fall::observe(watch, b.ground, b.vel.z, t, 800, b.gravity_read);
        fill(w, b, eye);
        const float tracked = sc.aim_height ? sc.aim_height(t) : kChest;
        Angles cam;
        game::angles_to(eye, b.origin + V3{0, 0, tracked}, cam);
        combat::Filter flt;
        flt.heroes = true;
        flt.enemies_only = true;
        flt.point = sc.point;
        flt.half_fov = kHalfFov;
        combat::Target all[8];
        const int n = combat::gather(w, eye, cam, flt, all, 8);
        pick.reset();   // Keep target while firing off
        const int i = pick.choose(all, n, true, t, {aim::ByCrosshair});
        if (i < 0) { ++r.no_target; continue; }
        combat::Target tg = all[i];
        if (sc.deny_head && tg.head) tg.point = combat::point_on(w.hero[tg.index], flt.point, eye, cam, true, &tg.head);
        V3 aim_at = tg.point;
        combat::Lead ld;
        if (combat::lead(w, tg, eye, g.f, ld)) aim_at = ld.aim;
        else ++r.no_lead;
        Angles solve;
        const bool solved = game::angles_to(eye, aim_at, solve);
        solve.pitch += g.bias;
        if (!solved || !std::isfinite(solve.pitch) || !std::isfinite(solve.yaw)) { ++r.nonfinite; continue; }
        if (solve.pitch < -89 || solve.pitch > 89) { ++r.out_of_range; continue; }
        ++r.writes;
        // The game raises a positive bias back out (client 0x261050).
        const Angles fired{solve.pitch - (g.bias > 0 ? g.bias : 0), solve.yaw};
        const V3 dir = game::forward(fired);
        const float bone = tg.point.z - b.origin.z;
        if (last_bone >= 0 && std::fabs(bone - last_bone) > 1) ++r.flips;
        last_bone = bone;
        r.max_off_crosshair = std::fmax(r.max_off_crosshair, angle_between(game::forward(cam), dir));
        r.max_lead_deg = std::fmax(r.max_lead_deg, angle_between(tg.point - eye, dir));
        const float miss = miss_of(g, eye, dir, bone, sc.target, t);
        if (t >= sc.judge_from && miss > r.worst_miss) {
            r.worst_miss = miss;
            r.worst_at = t;
            // The ideal: the same bone's true path, intercepted.
            combat::Track truth;
            truth.dt = (float)kDt;
            truth.n = combat::Track::kMax;
            for (int k = 0; k < truth.n; ++k) truth.p[k] = sc.target(t + k * kDt).origin + V3{0, 0, bone};
            combat::Shot ideal;
            Angles want{};
            if (combat::intercept(eye, g.f, truth, ideal) && game::angles_to(eye, ideal.aim, want)) {
                const Angles d = game::delta(want, fired);
                r.worst_dpitch = d.pitch;
                r.worst_dyaw = d.yaw;
            }
        }
    }
    return r;
}

void report(const Scenario& sc, const Gun& g, const Result& r) {
    printf("  %-44s %-8s miss %6.1f u at %.3f s (pitch %+6.2f, yaw %+6.2f deg off the ideal), "
           "%d/%d written, lead up to %.2f deg, off crosshair up to %.2f deg, %d bone flips, %d unled\n",
           sc.name, g.name, r.worst_miss, r.worst_at, r.worst_dpitch, r.worst_dyaw, r.writes, r.commands,
           r.max_lead_deg, r.max_off_crosshair, r.flips, r.no_lead);
}

// ---- moves ------------------------------------------------------------------------------------

// A target standing on flat ground.
Body standing(V3 at) { return {at, {}, true, true, at.z, 1}; }

// A ballistic arc from `at` with `v`, landing back on `floor`.
Body arc(V3 at, V3 v, double t, float floor, float gscale = 1) {
    const float g = 800 * gscale;
    Body b;
    b.origin = at + v * (float)t;
    b.origin.z = at.z + v.z * (float)t - .5f * g * (float)(t * t);
    b.vel = {v.x, v.y, v.z - g * (float)t};
    b.ground = false;
    b.has_floor = true;
    b.floor = floor;
    if (b.origin.z <= floor && t > 0) {
        b.origin.z = floor;
        b.vel.z = 0;
        b.ground = true;
    }
    return b;
}

// The camera behind and above a pawn whose eye is at `eye` (assumed boom).
V3 boom(V3 eye) { return eye + V3{-120, 30, 12}; }

} // namespace

// ---- your own vertical moves: the target stands still ----------------------------------------

GK_SIM_TEST(63, "aim sim: your own jumps, flight, mantle and slides leave the shot on the bone") {
    const V3 target{900, 0, 0};
    const auto still = [=](double) { return standing(target); };
    const Scenario cases[] = {
        {"you jump", still, [](double t) {
             const float z = std::fmax(0.f, 300 * (float)t - 400 * (float)(t * t));
             return boom({0, 0, 64 + z});
         }},
        {"you double jump at the apex", still, [](double t) {
             float z = 300 * (float)t - 400 * (float)(t * t);
             if (t > .375) {
                 const float s = (float)(t - .375);
                 z = 56.25f + 225 * s - 400 * s * s;
             }
             return boom({0, 0, 64 + std::fmax(0.f, z)});
         }},
        {"you launch in Flight (1000 u/s up, no gravity)", still,
         [](double t) { return boom({0, 0, 64 + 1000 * (float)t}); }},
        {"you hover in Flight, strafing", still,
         [](double t) { return boom({0, 400 * (float)t - 150, 900}); }, 1.0},
        {"you mantle 96 u (0.4 s up, 0.2 s over)", still, [](double t) {
             const float up = (float)std::fmin(t / .4, 1.) * 96;
             const float over = (float)std::fmax(0., std::fmin((t - .4) / .2, 1.)) * 40;
             return boom({over, 0, 64 + up});
         }},
        {"you slide (eye 64 to 36 u, 700 u/s on)", still, [](double t) {
             const float eye = 64 - 28 * (float)std::fmin(t / .15, 1.);
             return boom({700 * (float)t - 300, 0, eye});
         }},
        {"you fall off a 300 u ledge", still,
         [](double t) { return boom({0, 0, 364 - 400 * (float)(t * t)}); }},
    };
    for (const Gun& g : {vindicta(), kelvin()})
        for (const Scenario& sc : cases) {
            const Result r = run(sc, g);
            report(sc, g, r);
            check(r.writes == r.commands, "every command writes", "%s, %s: %d of %d", sc.name, g.name, r.writes,
                  r.commands);
            check(r.worst_miss <= kHitRadius + g.f.radius, "the shot stays on the bone", "%s, %s: %.1f u",
                  sc.name, g.name, r.worst_miss);
            check(r.max_off_crosshair <= kHalfFov + 1, "the shot stays by the crosshair",
                  "%s, %s: %.2f deg", sc.name, g.name, r.max_off_crosshair);
        }
}

// ---- the target's vertical moves, seen from above (you in Flight) ---------------------------------

GK_SIM_TEST(63, "aim sim: a target's jumps, falls, mantles and dashes seen from above") {
    const auto above = [](double) { return boom({0, 0, 600}); };
    const Scenario cases[] = {
        {"target jumps", [](double t) { return arc({900, 0, 0}, {0, 250, 300}, t, 0); }, above},
        {"target double jumps at the apex", [](double t) {
             if (t < .375) return arc({900, 0, 0}, {0, 250, 300}, t, 0);
             Body b = arc({900, 93.75f, 56.25f}, {0, 250, 225}, t - .375, 0);
             return b;
         }, above},
        {"target jumps, no floor known", [](double t) {
             Body b = arc({900, 0, 0}, {0, 250, 300}, t, 0);
             b.has_floor = false;
             return b;
         }, above},
        {"target runs off a 200 u ledge", [](double t) {
             if (t < .1) return Body{{900, 300 * (float)t, 200}, {0, 300, 0}, true, true, 200, 1};
             Body b = arc({900, 30, 200}, {0, 300, 0}, t - .1, 0);   // lands on the ground below
             b.floor = 200;   // floor_of: the last height it stood at
             return b;
         }, above},
        {"target mantles 96 u (vel 240 up, airborne)", [](double t) {
             Body b;
             const double up = std::fmin(t / .4, 1.);
             b.origin = {900, (float)std::fmax(0., t - .4) * 200, 96 * (float)up};
             b.vel = t < .4 ? V3{0, 0, 240} : V3{0, 200, 0};
             b.ground = t >= .6;
             b.has_floor = true;
             b.floor = 0;
             return b;
         }, above},
        {"target dashes (1100 u/s for 0.25 s)", [](double t) {
             const float v = t < .25 ? 1100.f : 300.f;
             const float y = t < .25 ? 1100 * (float)t : 275 + 300 * (float)(t - .25);
             return Body{{900, y, 0}, {0, v, 0}, true, true, 0, 1};
         }, above, .75, false, combat::Nearest, nullptr, 0, false},
    };
    for (const Gun& g : {vindicta(), kelvin()})
        for (const Scenario& sc : cases) {
            const Result r = run(sc, g);
            report(sc, g, r);
            check(r.nonfinite == 0 && r.out_of_range == 0, "every solve is finite and in range", "%s, %s", sc.name,
                  g.name);
            // Fast guns: a few hundredths of a second of flight, nothing to
            // foresee. The bound on any lead: the target's speed over the
            // bullet's. A dash's end shows in no input: reported only.
            // Slow guns are reported: a double jump, a landing on a floor
            // never seen and a dash's end can't be known ahead.
            if (g.f.speed > 20000 && sc.foreseeable)
                check(r.worst_miss <= kHitRadius + g.f.radius, "the shot stays on the bone", "%s, %s: %.1f u",
                      sc.name, g.name, r.worst_miss);
        }
}

// ---- Vindicta flying: gravity off, which the client can't read -----------------------------------

GK_SIM_TEST(63, "aim sim: a hero hovering in Flight is led at its height") {
    // Flight sets GravityScale 0 and MinVelocityZ -20; the remote pawn's
    // m_flActualGravityScale isn't networked and reads 1. The forecast
    // then drops a hovering hero at full gravity toward the floor it left.
    const auto hover = [](double t) {
        Body b;
        b.origin = {1800, 300 * (float)t - 100, 700 - 20 * (float)t};
        b.vel = {0, 300, -20};
        b.ground = false;
        b.has_floor = true;
        b.floor = 0;
        b.gravity_read = 1;
        return b;
    };
    const auto launch = [](double t) {   // just cast: 1000 u/s up, no gravity
        Body b;
        b.origin = {1800, 0, 1000 * (float)t};
        b.vel = {0, 0, 1000};
        b.ground = false;
        b.has_floor = true;
        b.floor = 0;
        b.gravity_read = 1;
        return b;
    };
    const auto level = [](double) { return boom({0, 0, 700}); };
    // Judged from the third update on: two updates show it isn't falling.
    const double seen = 3 * kDt;
    const Scenario cases[] = {
        {"Vindicta hovers at 700 u, 1800 u away", hover, level, 1.0, false, combat::Nearest, nullptr, seen},
        {"Vindicta launches, 1800 u away", launch, level, .5, false, combat::Nearest, nullptr, seen}};
    for (const Gun& g : {vindicta(), kelvin()})
        for (const Scenario& sc : cases) {
            const Result r = run(sc, g);
            report(sc, g, r);
            check(r.worst_miss <= kHitRadius + g.f.radius, "a flying hero is met at its height", "%s, %s: %.1f u "
                  "(%+.2f deg pitch)", sc.name, g.name, r.worst_miss, r.worst_dpitch);
        }
    // The estimate itself: an ordinary jump keeps the read scale.
    game::fall::Watch w;
    float s = 1;
    for (int k = 0; k < 20; ++k) s = game::fall::observe(w, false, 300 - 800 * float(k * kDt), k * kDt, 800, 1);
    check(std::fabs(s - 1) < 1e-3f, "a jump falls at full gravity", "%.3f", s);
    w = {};
    for (int k = 0; k < 20; ++k) s = game::fall::observe(w, false, -20, k * kDt, 800, 1);
    check(s == 0, "a hover at -20 u/s shows no gravity", "%.3f", s);
    w = {};
    for (int k = 0; k < 3; ++k) s = game::fall::observe(w, true, 0, k * kDt, 800, 1);
    check(s == 1, "standing keeps the read scale");
}

// ---- the pieces' own edges --------------------------------------------------------------------

GK_SIM_TEST(63, "aim sim: steep looks, yaw across 180, bone flips and missing data") {
    // Straight down from high above, as Flight allows (MaxFlyHeight 1720).
    {
        const Scenario sc{"you 1500 u above, target 300 u out", [](double) { return standing({300, 0, 0}); },
                          [](double) { return boom({0, 0, 1564}); }};
        for (const Gun& g : {vindicta(), kelvin()}) {
            const Result r = run(sc, g);
            report(sc, g, r);
            check(r.writes == r.commands && r.worst_miss <= kHitRadius + g.f.radius, "steep down still lands",
                  "%s: %.1f u, %d of %d", g.name, r.worst_miss, r.writes, r.commands);
        }
    }
    // Behind you across yaw 180.
    {
        const Scenario sc{"target across yaw 180", [](double t) {
                              return Body{{-900, 2 - 200 * (float)t, 0}, {0, -200, 0}, true, true, 0, 1};
                          },
                          [](double) { return V3{0, 0, 64}; }};
        const Result r = run(sc, vindicta());
        report(sc, vindicta(), r);
        check(r.writes == r.commands && r.worst_miss <= kHitRadius + 3, "the yaw wraps cleanly", "%.1f u",
              r.worst_miss);
    }
    // Nearest bone with the crosshair halfway between head and chest while
    // you rise: the chosen bone flips between them (14 u, under a degree at
    // 900 u), every shot still on a bone. Reported, not judged: Nearest
    // means the closer one, and a tie has no closer one.
    {
        const Scenario sc{"crosshair between head and chest, you rising",
                          [](double) { return standing({900, 0, 0}); },
                          [](double t) { return boom({0, 0, 64 + 300 * (float)t}); }, .75, false, combat::Nearest,
                          [](double) { return 59.f; }};
        const Result r = run(sc, vindicta());
        report(sc, vindicta(), r);
        check(r.worst_miss <= kHitRadius + 3, "a flipping bone is still hit", "%.1f u, %d flips", r.worst_miss,
              r.flips);
    }
    // A velocity that can't be read: world.cpp zeroes it (velocity_of), and
    // NaN never reaches the forecast.
    {
        static game::World w;
        fill(w, standing({900, 0, 0}), {0, 0, 64});
        w.hero[0].velocity = {NAN, 0, 0};
        combat::Target t;
        t.kind = combat::Kind::Hero;
        t.index = 0;
        t.point = w.hero[0].chest;
        combat::Lead ld;
        check(!combat::lead(w, t, {0, 0, 64}, vindicta().f, ld), "a NaN velocity leads nowhere");
    }
}

// ---- what can't come from the solve ----------------------------------------------------------------

GK_SIM_TEST(63, "aim sim: how far from the crosshair the solve can write, by gun") {
    // The written angle is the chosen point's (inside the FOV circle) plus
    // the lead. The lead's angle is bounded by the target's speed across the
    // line over the bullet's speed, plus its drop. A shot about 20 degrees
    // off the crosshair needs a target crossing at this many u/s:
    for (const Gun& g : {vindicta(), kelvin()}) {
        const float need = g.f.speed * std::sin((20 - kHalfFov) / kDeg);
        printf("  %-8s a 20 degree shot needs a crossing speed of %.0f u/s (Flight's launch is 1000)\n", g.name,
               need);
        check(need > 1500 || g.f.speed < 10000, "the fast gun can't be led 20 degrees by a hero's speed",
              "%s: %.0f u/s", g.name, need);
    }
    // And the worst a real move gives, Vindicta's gun, target 600 u below:
    const Scenario sc{"target launches in Flight right under you",
                      [](double t) {
                          Body b;
                          b.origin = {400, 0, 1000 * (float)t};
                          b.vel = {0, 0, 1000};
                          b.ground = false;
                          b.floor = 0;
                          return b;
                      },
                      [](double) { return boom({0, 0, 664}); }, .3};
    const Result r = run(sc, vindicta());
    report(sc, vindicta(), r);
    check(r.max_off_crosshair < 8, "Vindicta's gun stays within a few degrees of the crosshair", "%.2f deg",
          r.max_off_crosshair);
}
