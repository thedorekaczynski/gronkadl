// What a cast leans on besides its request: ability property text as the
// game's data writes it, the camera's steering step, and the lead through a
// cast delay (the game reads the aim when the delay ends, so the projectile
// leaves from then).
#include "features/combat/lead.h"
#include "game/camera.h"
#include "game/properties.h"
#include "tools/tests/test.h"
#include <cmath>

using namespace gk;
using namespace gk::test;

GK_SIM_TEST(86, "properties: the VData's text values") {
    float v = 0;
    // Each parsed before the check that prints v: a call's arguments may be
    // evaluated in any order.
    bool ok = game::properties::parse("0.2", v);
    check(ok && std::fabs(v - .2f) < 1e-6f, "a plain number", "%g", v);
    ok = game::properties::parse("8m", v);
    check(ok && std::fabs(v - 8 * 39.37f) < 1e-3f, "metres become units", "%g", v);
    ok = game::properties::parse("5.75m", v);
    check(ok && std::fabs(v - 226.4f) < .1f, "Stone Form's stun radius", "%g", v);
    check(game::properties::parse("-65", v) && v == -65, "negative");
    check(!game::properties::parse("1.5x", v), "an unknown suffix is refused");
    check(!game::properties::parse("", v) && !game::properties::parse("m", v), "nothing is refused");
}

GK_SIM_TEST(86, "camera: the steering step is bounded and arrives") {
    game::camera::Steer how{.24f, 240};
    game::Angles at{0, 0};
    const game::Angles to{10, 90};
    float worst = 0;
    int n = 0;
    for (; n < 64 * 3; ++n) {
        const game::Angles next = game::camera::step(at, to, how, 1 / 64.f);
        const game::Angles d = game::delta(at, next);
        worst = std::fmax(worst, std::hypot(d.pitch, d.yaw));
        at = next;
        const game::Angles left = game::delta(at, to);
        if (std::hypot(left.pitch, left.yaw) < .05f) break;
    }
    check(worst <= 240 / 64.f + 1e-3f, "never faster than the speed limit", "%.2f deg a command", worst);
    check(n < 64 * 3, "on target within three seconds", "%d commands", n);
    const game::Angles wrap = game::camera::step({0, 350}, {0, 10}, how, 1 / 64.f);
    check(wrap.yaw > 350 || wrap.yaw < 10, "turns the short way across 360", "%.2f", wrap.yaw);
}

GK_SIM_TEST(86, "lead: a cast delay meets the runner where it will be after the delay") {
    game::World w;
    w.heroes = 1;
    game::Hero& h = w.hero[0];
    h.handle = 7;
    h.enemy = h.alive = true;
    h.ground = true;
    h.has_floor = true;
    h.origin = {1500, 0, 0};
    h.velocity = {0, 300, 0};
    combat::Target t;
    t.handle = 7;
    t.kind = combat::Kind::Hero;
    t.index = 0;
    t.point = h.origin + V3{0, 0, 50};
    game::ballistics::Flight f;   // Sleep Dagger
    f.speed = 3500;
    f.gravity = 160;
    f.tick = 1 / 64.f;
    f.radius = 24.5f;
    f.range = 8192;
    combat::Lead now_, later;
    const V3 eye{0, 0, 64};
    check(combat::lead(w, t, eye, f, now_, 0), "led with no delay");
    check(combat::lead(w, t, eye, f, later, .2), "led through 0.2 s");
    const float shift = later.meet.y - now_.meet.y;
    check(std::fabs(shift - 60) < 3, "the meeting moves 0.2 s of running further on", "%.1f u", shift);
    check(std::fabs(later.time - now_.time) < .02, "the flight itself is about as long", "%.3f vs %.3f s",
          later.time, now_.time);
}
