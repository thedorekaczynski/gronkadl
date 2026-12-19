// features/combat/sure: a shot is sure only when every input the target
// could hold from now on still meets it, stepped with the game's movement.
#include "features/combat/forecast.h"
#include "features/combat/intercept.h"
#include "features/combat/sure.h"
#include "game/ballistics.h"
#include "game/motion.h"
#include "tools/tests/test.h"
#include <cmath>
#include <cstring>

using namespace gk;
using namespace gk::test;
namespace bal = gk::game::ballistics;
namespace cb = gk::combat;

namespace {

constexpr float kTick = 1 / 64.f;

// A dagger like Sleep Dagger's: 3500 u/s, 160 u/s^2 of drop, 8.5 u ahead.
bal::Flight dagger() {
    bal::Flight f;
    f.speed = 3500;
    f.gravity = 160;
    f.tick = kTick;
    f.ahead = 8.5f;
    f.radius = 10;
    f.range = 3000;
    return f;
}

// A hero 32 x 32 x 80 standing on the floor at `at`.
game::Hero hero(V3 at, V3 vel = {}) {
    game::Hero h;
    h.origin = at;
    h.velocity = vel;
    h.ground = true;
    h.mins = {-16, -16, 0};
    h.maxs = {16, 16, 80};
    return h;
}

// The 8.8 m/s of a hero with sprint, its acceleration, the jump's 300 u/s.
cb::Escape free_to_run() {
    cb::Escape e;
    e.speed = 8.8f * 39.37f;
    e.accel = 4;
    e.jump = 300;
    return e;
}

V3 unit(V3 v) { return v * (1 / length(v)); }

// The aim the cast assist uses: the lead on the forecast, `delay` ahead.
V3 lead_dir(const game::Hero& h, V3 from, const bal::Flight& f, double delay, V3 point) {
    const game::motion::Rules r;
    cb::Track tr;
    cb::forecast(h, point, delay + 1.5, r, tr);
    cb::Track shifted;
    shifted.dt = tr.dt;
    shifted.n = 120;
    for (int i = 0; i < shifted.n; ++i) shifted.p[i] = tr.at(delay + i * (double)tr.dt);
    cb::Shot s;
    if (!cb::intercept(from, f, shifted, s)) return {};
    return unit(s.aim - from);
}

} // namespace

GK_SIM_TEST(59, "sure hit: the core a shot must touch") {
    const cb::Core c = cb::core_of(hero({0, 0, 0}));
    check(std::fabs(c.bottom - 12) < .01f && std::fabs(c.top - 68) < .01f, "the middle 70 % of its height", "%.1f to %.1f",
          c.bottom, c.top);
    check(std::fabs(c.radius - 9.6f) < .01f, "60 % of its half-width", "%.2f", c.radius);
    game::Hero none;
    check(cb::core_of(none).radius == 0, "no box: nothing to touch");
}

GK_SIM_TEST(59, "sure hit: close and instant is sure, far is not") {
    const game::motion::Rules r;
    const V3 eye{0, 0, 64};
    const bal::Flight f = dagger();
    const cb::Escape e = free_to_run();

    // 300 u away, no cast delay: 0.09 s of flight, under 6 u of running.
    game::Hero near = hero({300, 0, 0});
    const cb::Core core = cb::core_of(near);
    V3 dir = lead_dir(near, eye, f, 0, near.origin + V3{0, 0, 40});
    cb::Sure s;
    check(cb::sure_hit(near, core, eye, dir, f, 0, e, r, s), "the check runs");
    check(s.ways == 22, "every input: as they move, stop, 16 directions, 4 jumps", "%d", s.ways);
    check(s.sure(), "300 u, no delay: sure", "%d of %d, %.1f u to spare, %s", s.hits, s.ways, s.clearance, s.miss);

    // The same with the dagger's 0.2 s cast delay: they have 0.29 s to run,
    // about 60 u from a standstill.
    check(cb::sure_hit(near, core, eye, dir, f, .2, e, r, s), "the check runs");
    check(!s.sure() && s.hits >= 1, "300 u, 0.2 s delay: not sure", "%d of %d", s.hits, s.ways);
    check(std::strncmp(s.miss, "if they", 7) == 0, "the miss names a way out", "%s", s.miss);

    // 1500 u, no delay: 0.43 s of flight.
    game::Hero far = hero({1500, 0, 0});
    dir = lead_dir(far, eye, f, 0, far.origin + V3{0, 0, 40});
    const bool far_hit = cb::sure_hit(far, core, eye, dir, f, 0, e, r, s);   // before the check, which prints s
    check(far_hit && !s.sure(), "1500 u: not sure", "%d of %d", s.hits, s.ways);
    check(s.clearance < 0, "a miss shows as a negative clearance", "%.1f", s.clearance);
}

GK_SIM_TEST(59, "sure hit: the aim on how they move now meets that way") {
    const game::motion::Rules r;
    const V3 eye{0, 0, 64};
    const bal::Flight f = dagger();
    const cb::Escape e = free_to_run();
    // Strafing across the line of fire at full speed, 900 u out.
    game::Hero h = hero({900, 0, 0}, {0, 340, 0});
    const cb::Core core = cb::core_of(h);
    const V3 dir = lead_dir(h, eye, f, .2, h.origin + V3{0, 0, 40});
    check(length(dir) > .5f, "a lead");
    cb::Sure s;
    check(cb::sure_hit(h, core, eye, dir, f, .2, e, r, s), "the check runs");
    check(s.hits >= 1 && std::strcmp(s.miss, "as they move") != 0, "the led shot meets them as they move", "%s",
          s.miss);
    check(!s.sure(), "but turning back gets out of it", "%d of %d", s.hits, s.ways);

    // Aimed where they stand instead: as they move, it misses.
    cb::Sure where;
    cb::sure_hit(h, core, eye, unit(h.origin + V3{0, 0, 40} - eye), f, .2, e, r, where);
    check(std::strcmp(where.miss, "as they move") == 0, "aimed where they stand, the first miss is as they move", "%s",
          where.miss);
}

GK_SIM_TEST(59, "sure hit: a target that can't get far enough") {
    const game::motion::Rules r;
    const V3 eye{0, 0, 64};
    bal::Flight f = dagger();
    // A slow hero (4 m/s, no sprint, slow to start): 200 u, no delay.
    cb::Escape slow;
    slow.speed = 4 * 39.37f;
    slow.accel = 1;
    slow.jump = 300;
    game::Hero h = hero({200, 0, 0});
    cb::Sure s;
    check(cb::sure_hit(h, cb::core_of(h), eye, unit(h.origin + V3{0, 0, 40} - eye), f, 0, slow, r, s), "runs");
    check(s.sure(), "sure: no input takes them out in time", "%d of %d, %.1f u to spare, %s", s.hits, s.ways,
          s.clearance, s.miss);
    check(s.clearance > 0 && s.clearance < 19.6f, "the clearance is inside the touch distance", "%.2f", s.clearance);

    // Unknown: no speed, no core, no flight.
    cb::Escape none;
    check(!cb::sure_hit(h, cb::core_of(h), eye, {1, 0, 0}, f, 0, none, r, s) && !s.sure(), "no escape known: not sure");
    check(!cb::sure_hit(h, cb::Core{}, eye, {1, 0, 0}, f, 0, slow, r, s) && !s.sure(), "no core: not sure");
    f.speed = 0;
    check(!cb::sure_hit(h, cb::core_of(h), eye, {1, 0, 0}, f, 0, slow, r, s) && !s.sure(), "no flight: not sure");
}

GK_SIM_TEST(59, "sure hit: a jump is a way out of a low shot") {
    const game::motion::Rules r;
    const V3 eye{0, 0, 30};
    bal::Flight f = dagger();
    f.radius = 4;
    cb::Escape e;
    e.speed = 1;     // can barely walk: only the jump matters
    e.accel = .01f;
    e.jump = 300;
    // Aimed low at their shins, 700 u out: the jump lifts the core over it.
    game::Hero h = hero({700, 0, 0});
    cb::Sure s;
    check(cb::sure_hit(h, cb::core_of(h), eye, unit(h.origin + V3{0, 0, 14} - eye), f, 0, e, r, s), "runs");
    check(!s.sure() && std::strncmp(s.miss, "if they jump", 12) == 0, "the jump gets out", "%s", s.miss);
    e.jump = 0;
    const bool level = cb::sure_hit(h, cb::core_of(h), eye, unit(h.origin + V3{0, 0, 14} - eye), f, 0, e, r, s);
    check(level && s.sure(), "without the jump it is sure", "%d of %d (%s)", s.hits, s.ways, s.miss);
    check(s.ways == 18, "and the jumps aren't counted", "%d", s.ways);
}
