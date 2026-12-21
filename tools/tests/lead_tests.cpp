#include "features/combat/lead.h"
#include "game/threats.h"
// game/ballistics, game/motion, features/combat/intercept and forecast: a
// bullet flown the way the game steps it (gravity added to its fall speed
// each tick, then the move), a hero stepped the way the game moves one, and
// the aim that makes the two meet.
#include "features/combat/forecast.h"
#include "features/combat/intercept.h"
#include "game/ballistics.h"
#include "game/motion.h"
#include "tools/tests/fake_los.h"
#include "tools/tests/test.h"
#include <cmath>
#include <cstring>
#include <fstream>

using namespace gk;
using namespace gk::test;
namespace bal = gk::game::ballistics;

namespace {

constexpr float kTick = 1 / 64.f;

V3 unit(V3 v) { return v * (1 / length(v)); }

// The game's own step for a standard bullet, tick by tick: the fall speed
// gains g x dt, then the bullet moves by speed x dir plus the fall.
V3 stepped(const bal::Flight& f, V3 from, V3 dir, int ticks) {
    V3 p = from + dir * f.ahead;
    double vz = 0;
    for (int i = 0; i < ticks; ++i) {
        vz -= (double)f.gravity * f.tick;
        p = p + dir * (f.speed * f.tick);
        p.z += (float)(vz * f.tick);
    }
    return p;
}

combat::Track line(V3 p, V3 v, int n = 129) {
    combat::Track t;
    t.dt = kTick;
    t.n = n;
    for (int i = 0; i < n; ++i) t.p[i] = p + v * (kTick * i);
    return t;
}

} // namespace

GK_SIM_TEST(58, "forecast: malformed samples clear the path for every kind of mover") {
    static game::World w;
    w.heroes = w.units = 1;
    combat::Target t{};
    t.index = 0;
    t.point = {100, 0, 40};
    combat::Track track;
    game::motion::Rules rules;
    auto rejected = [&](double seconds) {
        track.n = 3;
        return !combat::forecast(w, t, seconds, rules, track) && !track.n;
    };
    for (auto kind : {combat::Kind::Hero, combat::Kind::Trooper, combat::Kind::Orb}) {
        t.kind = kind;
        for (float bad : {0.f, -kTick, NAN, INFINITY}) {
            check(rejected(bad), "reject malformed duration", "kind %d, value %g", int(kind), bad);
            rules.tick = bad;
            check(rejected(1), "reject malformed tick", "kind %d, value %g", int(kind), bad);
            rules.tick = kTick;
        }
        t.point.x = NAN;
        check(rejected(1), "reject a nonfinite sample");
        t.point.x = 100;
        check(combat::forecast(w, t, 1e30, rules, track) && track.n == combat::Track::kMax,
              "cap a long finite span before converting it to ticks");
    }
    t.kind = combat::Kind::Hero;
    auto& h = w.hero[0];
    h.has_floor = true;
    for (float* field : {&h.origin.x, &h.velocity.y, &h.floor, &h.gravity_scale, &rules.gravity}) {
        const float saved = *field;
        *field = NAN;
        check(rejected(1), "nonfinite air sample leaves no partial track");
        *field = saved;
    }
    h.has_floor = false;
    h.floor = NAN;
    check(combat::forecast(w, t, 1, rules, track) && track.n == 65, "ignore an absent floor and recover");
}

GK_SIM_TEST(58, "forecast: interpolation is bounded before integer conversion") {
    auto tr = line({100, 0, 0}, {0, 64, 0}, 3);
    check(tr.at(-1e100).x == 100 && tr.at(1e100).y == 2 && tr.at(kTick * .5).y == .5f,
          "the sampled span clamps the query");
    check(tr.at(NAN).x == 0 && tr.at(INFINITY).x == 0, "invalid time never indexes a sample");
    bal::Flight f;
    f.speed = 4000;
    check(!bal::alive(f, NAN) && !bal::alive(f, INFINITY) && !bal::alive(f, -INFINITY) && bal::alive(f, 0),
          "an unlimited flight still requires a finite time");
    combat::Shot s;
    for (float dt : {0.f, -kTick, NAN, INFINITY}) {
        tr.dt = dt;
        check(tr.at(.1).x == 0 && !combat::intercept({}, f, tr, s), "invalid time base rejected");
    }
    tr.dt = kTick;
    tr.n = combat::Track::kMax + 1;
    check(tr.at(10).x == 0 && !combat::intercept({}, f, tr, s), "invalid sample count rejected");
}

GK_SIM_TEST(58, "ballistics: Harrow's two magazines") {
    game::weapon::Bullet b;
    b.speed = 14000; b.radius = 10; b.range = 7000; b.lifetime = 2;
    bal::Flight f;
    check(game::weapon::flight(b, f) && f.speed == 14000 && f.radius == 10 && f.gravity == 0,
          "normal round flies straight without a gravity lookup");
    b.radius = 15;
    check(game::weapon::flight(b, f) && f.radius == 15 && f.range == 7000 &&
          std::fabs(bal::at(f, {}, {1, 0, 0}, .1).x - f.ahead - 1400) < .01,
          "syringe keeps weapon speed with its own radius");
    b.radius = NAN;
    check(!game::weapon::flight(b, f), "an unreadable radius invalidates the new magazine");
    b.radius = -1;
    check(!game::weapon::flight(b, f), "a negative radius cannot become a collision volume");
    b.radius = 10;
    check(game::weapon::flight(b, f) && f.radius == 10, "the next normal magazine recovers");
}

GK_SIM_TEST(58, "ballistics: the drop is the game's tick by tick") {
    bal::Flight f;
    f.speed = 3500;
    f.gravity = 800 * .2f;   // Sleep Dagger: sv_gravity x 0.2
    f.tick = kTick;
    bool all = true;
    for (int n = 1; n <= 64; ++n) {
        const V3 a = bal::at(f, {}, {1, 0, 0}, n * kTick);
        const V3 b = stepped(f, {}, {1, 0, 0}, n);
        if (std::fabs(a.z - b.z) > 1e-3f || std::fabs(a.x - b.x) > 1e-2f) all = false;
    }
    check(all, "at() matches the stepped bullet at every tick for a second");
    // 1000 u at 3500 u/s: 0.2857 s, about 6.9 u below the line.
    const double t = 1000.0 / 3500;
    const double d = bal::drop(f, t);
    check(std::fabs(d - 6.9) < .1, "the dagger drops about 6.9 u over 1000 u", "%.2f", d);
    bal::Flight flat = f;
    flat.tick = 0;
    check(std::fabs(bal::drop(flat, t) - .5 * 160 * t * t) < 1e-9, "continuous gravity is g t^2 / 2");
}

GK_SIM_TEST(58, "intercept: a still target is hit through the drop") {
    bal::Flight f;
    f.speed = 3500;
    f.gravity = 160;
    f.tick = kTick;
    f.range = 8192;
    const V3 from{0, 0, 100}, target{2000, 300, 40};
    combat::Shot s;
    const bool ok = combat::intercept(from, f, line(target, {}), s);
    check(ok, "a meeting found");
    if (!ok) return;
    const V3 dir = unit(s.aim - from);
    const V3 hit = bal::at(f, from, dir, s.time);
    check(distance(hit, target) < .5f, "the bullet passes through the target", "%.3f u off", distance(hit, target));
    check(s.aim.z > target.z + 5, "the aim is raised above the target for the drop", "%.1f u", s.aim.z - target.z);
}

GK_SIM_TEST(58, "intercept: moving targets, fast and slow projectiles") {
    struct Case { float speed, gravity, ahead; V3 at, v; };
    const Case cases[] = {
        {22500, 800 * .8f, 0, {1500, 0, 0}, {0, 300, 0}},       // a fast gun, a strafing hero
        {3500, 160, 8.5f, {1200, -400, 60}, {-200, 250, 0}},   // the dagger, coming closer
        {8000, 240, 0, {2500, 900, -100}, {300, 0, 0}},          // running straight away
        {1800, 1200, 0, {700, 0, 0}, {0, -346, 0}},             // slow and heavy
    };
    for (const Case& c : cases) {
        bal::Flight f;
        f.speed = c.speed;
        f.gravity = c.gravity;
        f.tick = kTick;
        f.ahead = c.ahead;
        const V3 from{0, 0, 64};
        const combat::Track tr = line(c.at, c.v, 193);
        combat::Shot s;
        const bool ok = combat::intercept(from, f, tr, s);
        check(ok, "a meeting found", "speed %.0f", c.speed);
        if (!ok) continue;
        const V3 dir = unit(s.aim - from);
        const float off = distance(bal::at(f, from, dir, s.time), tr.at(s.time));
        check(off < .5f, "the bullet and the target meet", "speed %.0f: %.3f u apart after %.0f ms", c.speed, off,
              s.time * 1000);
        // The same shot flown by the game's step lands on the target at the tick it gets there.
        const int n = (int)std::ceil(s.time / kTick);
        const V3 b = stepped(f, from, dir, n);
        const float travel = c.speed * kTick + length(c.v) * kTick;
        check(distance(b, tr.at(n * kTick)) < travel + 1, "the game's own step agrees within a tick",
              "speed %.0f", c.speed);
    }
}

GK_SIM_TEST(58, "intercept: out of range and the lifetime") {
    bal::Flight f;
    f.speed = 3000;
    f.tick = kTick;
    f.range = 1000;
    combat::Shot s;
    check(!combat::intercept({}, f, line({1500, 0, 0}, {}), s), "a target past the range is not reached");
    f.range = 0;
    f.lifetime = .2f;
    check(!combat::intercept({}, f, line({1500, 0, 0}, {}), s), "nor one past the lifetime");
    check(combat::intercept({}, f, line({500, 0, 0}, {}), s), "one within both is");
    f.lifetime = 0;
    check(!combat::intercept({}, f, line({4000, 0, 0}, {3500, 0, 0}), s),
          "a target running away faster than the bullet is never met");
}

GK_SIM_TEST(58, "motion: the game's ground and air steps") {
    game::motion::Rules r;
    game::motion::Pawn p;
    p.ground = true;
    p.vel = {300, 0, 0};
    p.wish = {1, 0, 0};
    p.max_speed = 300;
    for (int i = 0; i < 64; ++i) game::motion::step(p, r);
    check(std::fabs(p.vel.x - 300) < .5f, "running on holds its speed", "%.2f", p.vel.x);

    p = {};
    p.ground = true;
    p.vel = {300, 0, 0};
    int stopped = -1;
    for (int i = 1; i <= 64 && stopped < 0; ++i) {
        game::motion::step(p, r);
        if (p.vel.x <= 0) stopped = i;
    }
    // 300 -> 100 at 1/16 a tick (17 ticks), then 6.25 u/s a tick (16 more).
    check(stopped >= 32 && stopped <= 35, "letting go stops in the friction's time", "%d ticks", stopped);

    p = {};
    p.pos = {0, 0, 200};
    p.floor = 0;
    for (int i = 0; i < 16; ++i) game::motion::step(p, r);
    // n(n+1)/2 x g dt^2 after n ticks.
    const float fell = 200 - p.pos.z, want = 800 * kTick * kTick * 16 * 17 / 2;
    check(std::fabs(fell - want) < .01f, "a fall is the game's stepped gravity", "%.3f vs %.3f", fell, want);
    for (int i = 0; i < 64; ++i) game::motion::step(p, r);
    check(p.ground && p.pos.z == 0, "and lands on the floor");

    p = {};
    p.pos = {0, 0, -50};   // already fallen past the floor it left
    p.vel = {0, 0, -100};
    p.floor = 0;
    game::motion::step(p, r);
    check(!p.ground && p.pos.z < -50, "one below the floor keeps falling, not lifted onto it", "%.1f", p.pos.z);
}

GK_SIM_TEST(58, "forecast: a hero falling past the floor it left keeps falling") {
    game::Hero h;
    h.origin = {1000, 0, 100};   // walked off a 300 u ledge, 200 u down already
    h.velocity = {0, 0, -400};
    h.ground = false;
    h.has_floor = true;
    h.floor = 300;               // where it last stood
    const game::motion::Rules r;
    combat::Track tr;
    const V3 chest = h.origin + V3{0, 0, 60};
    check(combat::forecast(h, chest, .25, r, tr), "forecast");
    float top = -1e9f;
    for (int i = 0; i < tr.n; ++i) top = std::fmax(top, tr.p[i].z);
    check(top <= chest.z + .01f, "never lifted back up to the ledge", "highest %.1f, chest at %.1f", top, chest.z);
    check(tr.p[tr.n - 1].z < chest.z - 100, "it falls the whole quarter second", "%.1f", tr.p[tr.n - 1].z);
}

GK_SIM_TEST(58, "forecast: a jumping hero is met in the air") {
    game::Hero h;
    h.origin = {1000, 0, 0};
    h.velocity = {0, 250, 300};   // a jump while strafing
    h.ground = false;
    h.has_floor = true;
    h.floor = 0;
    const game::motion::Rules r;
    combat::Track tr;
    const V3 chest = h.origin + V3{0, 0, 60};
    check(combat::forecast(h, chest, 1.0, r, tr), "forecast");
    // The top of the jump: vz 300 at 800 u/s^2 is about 0.375 s up.
    float top = 0;
    for (int i = 0; i < tr.n; ++i) top = std::fmax(top, tr.p[i].z - 60);
    check(top > 50 && top < 60, "it rises about 56 u", "%.1f", top);
    check(std::fabs(tr.p[tr.n - 1].z - 60) < .01f, "and comes back down onto the floor");
    bal::Flight f;
    f.speed = 4000;
    f.gravity = 400;
    f.tick = kTick;
    combat::Shot s;
    check(combat::intercept({0, 0, 64}, f, tr, s), "a meeting found");
    const float off = distance(bal::at(f, {0, 0, 64}, unit(s.aim - V3{0, 0, 64}), s.time), tr.at(s.time));
    check(off < .5f, "on the arc, not where it stood", "%.3f u apart; it moved %.0f u", off, distance(tr.at(s.time), chest));
}

GK_SIM_TEST(58, "flight: Shining Wonder and Paradoxical Swap first impact") {
    for (const char* id : {"ability_unicorn_dazzlingorb", "citadel_ability_chrono_swap"}) {
        const auto* row = game::threats::by_id(id);
        check(row && row->delivery == game::threats::Delivery::Bullet && row->speed > 0, "bullet data", "%s", id);
        if (!row || row->speed <= 0) continue;
        bal::Flight f;
        f.speed = row->speed;
        f.range = row->range;
        f.tick = kTick;
        const double flight = 700. / f.speed;
        const double elapsed = row->delay + flight;
        check(std::abs(elapsed - (row->channel > 0 ? 1.10 : .35)) < .0001,
              "first crossing excludes bounce and swap time", "%s", id);
        check(bal::alive(f, flight) && std::abs(bal::at(f, {}, {1, 0, 0}, flight).x - 700) < .01,
              "crosses the test plane", "%s", id);
        if (f.range > 0) check(!bal::alive(f, (f.range + 10.) / f.speed), "base range applies");
    }
}

GK_SIM_TEST(58, "forecast: Sleep Dagger refreshes a lead for a stop or turn") {
    const auto* row = game::threats::by_id("ability_sleep_dagger");
    check(row && row->speed == 3500 && row->size == 24.5f && std::fabs(row->delay - .2f) < .001f, "installed dagger data");
    if (!row) return;
    static game::World w;
    w.heroes = 1;
    auto& h = w.hero[0];
    h.ground = true;
    h.origin = {1400, 0, 0};
    combat::Target t{};
    t.kind = combat::Kind::Hero;
    t.index = 0;
    t.point = h.origin + V3{0, 0, 40};
    bal::Flight flight;
    flight.speed = row->speed;
    flight.tick = kTick;
    flight.gravity = 800 * .2f;
    flight.radius = row->size;
    combat::Lead ld;
    auto predict = [&](float speed, double delay) {
        h.velocity = {0, speed, 0};
        return combat::lead(w, t, {0, 0, 40}, flight, ld, delay);
    };
    check(predict(300, row->delay) && ld.meet.y > 170 && ld.aim.z > ld.meet.z, "windup plus flight and drop");
    const float lead = ld.meet.y;
    check(predict(300, .02) && ld.meet.y < lead - 45, "remaining windup shrinks");
    check(predict(0, .01) && std::fabs(ld.meet.y) < .1, "stopped");
    check(predict(-300, 0) && ld.meet.y < -110, "reversed");
}

GK_SIM_TEST(58, "forecast: movement samples before, during and after a dash") {
    // Synthetic movement. A dash that starts after the observation cannot
    // be inferred from a standing sample. Replay it and check the error.
    static game::World w;
    w.heroes = 1;
    auto& h = w.hero[0];
    h.ground = true;
    h.origin = {700, 0, 0};
    combat::Target t{};
    t.kind = combat::Kind::Hero;
    t.index = 0;
    t.point = h.origin + V3{0, 0, 40};
    for (const char* id : {"ability_sleep_dagger", "citadel_ability_chrono_swap", "ability_unicorn_dazzlingorb"}) {
        const auto* row = game::threats::by_id(id);
        check(row && row->delay > 0 && row->speed > 0, "projectile sample", "%s", id);
        if (!row || row->speed <= 0) continue;
        bal::Flight f;
        f.speed = row->speed;
        f.range = row->range;
        f.tick = kTick;
        f.radius = row->size;
        const V3 eye{0, 0, 40};
        combat::Lead sample;
        h.velocity = {};
        check(combat::lead(w, t, eye, f, sample, row->delay) && std::fabs(sample.meet.y) < .01f,
              "standing snapshot", "%s", id);
        const double impact = row->delay + sample.time;
        for (int offset : {-1, 0, 1}) {
            const double begins = row->delay + offset * kTick;
            const double lateral = 960 * std::fmin(.125, std::fmax(0., impact - begins));
            check(lateral > row->size, "an unseen dash can invalidate the original prediction", "%s, offset %d", id, offset);
        }
        h.velocity = {0, 960, 0};
        check(combat::lead(w, t, eye, f, sample, 0) && sample.meet.y > 0, "observed dash", "%s", id);
        h.velocity = {0, -240, 0};
        check(combat::lead(w, t, eye, f, sample, 0) && sample.meet.y < 0, "direction change", "%s", id);
        h.velocity = {};
        check(combat::lead(w, t, eye, f, sample, 0) && std::fabs(sample.meet.y) < .01f, "stop", "%s", id);
        check(!combat::lead(w, t, eye, f, sample, -kTick) && sample.time == 0,
              "bad clock discards the previous result", "%s", id);
    }
}

GK_SIM_TEST(58, "forecast: release, a change of direction and the age of the last observation") {
    // The observation and the independent reference path share only a
    // clock. Sample at the release plane, then compare with where a mover
    // actually arrived. These are position errors, not hit probabilities.
    struct Change { const char* name; float initial, during, after; int ticks; };
    const Change changes[] = {
        {"still", 0, 0, 0, 0}, {"run", 240, 240, 240, 0}, {"stop", 240, 0, 0, 0},
        {"reverse", 240, -240, -240, 0}, {"dash", 0, 960, 0, 8}, {"brake", 240, -960, 0, 8},
    };
    std::ofstream log(folder() + "/movement.csv");
    log << "ability,motion,change_tick,observation_age_ticks,release_time_s,flight_speed,plane_time_s,"
           "forecast_y,actual_y,error_units\n";
    const game::motion::Rules rules;
    for (const char* id : {"ability_sleep_dagger", "ability_unicorn_dazzlingorb", "citadel_ability_chrono_swap",
                           "citadel_ability_shiv_dagger"}) {
        const auto* row = game::threats::by_id(id);
        if (!row || row->speed <= 0) {
            check(false, "missing timing", "%s", id);
            continue;
        }
        // The knife's entity record and weapon record disagree. Exercise
        // the weapon hypothesis separately. The report checks the speed
        // against the export. No choice is made for an actual cast.
        const bool knife = !std::strcmp(id, "citadel_ability_shiv_dagger");
        const double speed = knife ? 4500. : row->speed;
        const double plane = row->delay + 700. / speed;
        for (const auto& m : changes) {
            int total = 0, bad = 0, changed = 0;
            for (int delta : {-8, -2, -1, 0, 1, 2, 8}) {
                const double begin = row->delay + delta * double(kTick);
                const double end = begin + m.ticks * double(kTick);
                const auto position = [&](double t) {
                    return m.initial * std::fmin(t, begin) + m.during * std::fmax(0., std::fmin(t, end) - begin)
                         + m.after * std::fmax(0., t - end);
                };
                for (int age : {0, 1, 2, 4, 8}) {
                    ++total;
                    const double observed = row->delay - age * double(kTick);
                    game::Hero h;
                    h.ground = true;
                    h.origin = {700, float(position(observed)), 0};
                    h.velocity.y = observed < begin ? m.initial : (observed < end ? m.during : m.after);
                    combat::Track tr;
                    const double span = plane - observed;
                    const bool ok = combat::forecast(h, h.origin, span, rules, tr);
                    const double predicted = tr.at(span).y;
                    const double actual = position(plane);
                    const double error = std::abs(predicted - actual);
                    const double constant = position(observed) + h.velocity.y * span;
                    if (!ok || !std::isfinite(error) || std::abs(predicted - constant) > .01 ||
                        (observed >= end && error > .01)) ++bad;
                    changed += error > .01;
                    log << id << ',' << m.name << ',' << delta << ',' << age << ',' << row->delay << ','
                        << speed << ',' << plane << ','
                        << predicted << ',' << actual << ',' << error << '\n';
                }
            }
            const bool steady = m.initial == m.during && m.during == m.after;
            check(!bad && (steady ? changed == 0 : changed > 0), "prediction uses only the observed movement",
                  "%s, %s, %d samples, %d diverged after input changed, %d errors", id, m.name, total, changed, bad);
        }
    }
    log.close();
    check(bool(log), "wrote the motion trace");
}

// A hero running at a wall stops at it: the forecast doesn't go on through.
// The fake world's wall stands at x 500..520 for y < 0.
GK_SIM_TEST(58, "forecast: a hero running at a wall stops there") {
    namespace fake = gk::test::fake;
    fake::reset();
    fake::attach_ready({0, 0, 100});
    const game::motion::Rules rules;
    game::Hero h;
    h.ground = true;
    h.origin = {400, -100, 0};
    h.velocity = {300, 0, 0};
    h.mins = {-16, -16, 0};
    h.maxs = {16, 16, 80};
    const V3 chest = h.origin + V3{0, 0, 55};
    combat::Track tr;
    check(combat::forecast(h, chest, 1.0, rules, tr), "forecast a second ahead");
    const float before = tr.p[tr.n - 1].x;
    check(combat::clip_to_walls(h, tr), "the trace finds the wall");
    const float after = tr.p[tr.n - 1].x;
    check(before > 650 && std::fabs(after - 484) < 1.5f, "the hero's face stops at the wall's face",
          "x %.1f straight on, %.1f stopped (origin at most 484)", before, after);
    check(std::fabs(tr.p[tr.n - 1].z - chest.z) < .01f && std::fabs(tr.p[tr.n - 1].y - chest.y) < .01f,
          "height and the sideways place are kept");
    check(std::fabs(tr.p[1].x - (chest.x + 300 * kTick)) < .5f, "before the wall it runs as before");

    // Running alongside, nothing ahead: unchanged.
    game::Hero open = h;
    open.origin = {400, 200, 0};
    combat::Track tr2;
    combat::forecast(open, open.origin + V3{0, 0, 55}, 1.0, rules, tr2);
    check(!combat::clip_to_walls(open, tr2), "no wall ahead: the forecast stands");
    // Standing still: no trace at all.
    game::Hero still = h;
    still.velocity = {};
    combat::Track tr3;
    combat::forecast(still, chest, 1.0, rules, tr3);
    check(!combat::clip_to_walls(still, tr3), "a hero standing still isn't traced");
}
