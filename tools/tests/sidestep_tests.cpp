// features/combat/sidestep: which way and when to dash out of a projectile
// flying straight at you, with Grapple Arm's numbers (2850 u/s, radius 33).
#include "features/combat/sidestep.h"
#include "features/dodge/gate.h"
#include "game/states.h"
#include "tools/tests/test.h"
#include <cmath>

using namespace gk;
using namespace gk::test;
namespace ss = gk::combat::sidestep;
namespace th = gk::combat::threats;

namespace {

ss::Me standing(V3 at = {}, float yaw = 0) {
    ss::Me me;
    me.feet = at;
    me.yaw = yaw;
    me.body.radius = 16;
    me.body.low = 0;
    me.body.high = 72;
    return me;
}

// A hook flying at -x from `x` units out, chest high, `aside` units off the
// line through the origin; `touch` is when it first meets a body there.
th::Danger hook(float x, float aside = 0) {
    th::Danger d;
    d.line = true;
    d.from = {x, aside, 40};
    d.velocity = {-2850, 0, 0};
    d.size = 33;
    d.life = 1.2f;
    d.earliest = std::fmax(0.f, (x - 33 - 16) / 2850);
    d.latest = d.earliest;
    return d;
}

bool near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }

} // namespace

GK_SIM_TEST(107, "sidestep: the eight ways, which one clears a hook, and when to press") {
    ss::Way w[8];
    ss::ways(0, w);
    check(near(w[0].dir.x, 1) && near(w[0].dir.y, 0) && w[0].forward == 1 && w[0].left == 0, "yaw 0: forward is +x");
    check(near(w[2].dir.x, 0) && near(w[2].dir.y, 1) && w[2].left == 1, "yaw 0: left is +y");
    check(near(w[4].dir.x, -1) && near(w[6].dir.y, -1), "back is -x, right is -y");
    check(near(std::hypot(w[1].dir.x, w[1].dir.y), 1), "a diagonal is a unit direction");
    ss::ways(90, w);
    check(near(w[0].dir.y, 1) && near(w[2].dir.x, -1), "yaw 90: forward is +y, left is -x");

    const ss::Dash dash;
    const ss::Me me = standing();
    const th::Danger d = hook(1000);
    check(ss::room(d, me, dash, {}) < 0, "standing still, the hook touches you", "%.1f", ss::room(d, me, dash, {}));
    const ss::Pick p = ss::best(d, me, dash, 8);
    ss::ways(0, w);
    const V3 dir = p.way >= 0 ? w[p.way].dir : V3{};
    check(p.clears && std::fabs(dir.x) < .1f, "the pick is straight sideways of its flight, and clears it", "way %d, room %.1f",
          p.way, p.room);
    check(ss::room(d, me, dash, {1, 0, 0}) < 0 && ss::room(d, me, dash, {-1, 0, 0}) < 0,
          "dashing along its flight, toward it or away, doesn't clear it");

    // When: not before it lands within `early` of the dash starting.
    ss::Pick q;
    check(!ss::due(hook(1500), me, dash, .3f, 8, q), "0.5 s out with 0.3 s early: not yet");
    check(ss::due(hook(900), me, dash, .3f, 8, q) && q.clears, "0.3 s out: now, and a way clears it");
    check(!ss::due(hook(60), me, dash, .3f, 8, q), "a hook about to touch you: no way clears it, no press",
          "room %.1f", q.room);
    check(!ss::due(hook(900, 140), me, dash, .3f, 8, q), "one passing 140 u aside misses anyway: no press",
          "standing room %.1f", q.standing);
    th::Danger homing = hook(900);
    homing.line = false;
    check(!ss::due(homing, me, dash, .3f, 8, q) && ss::room(homing, me, dash, {}) < -1e8f,
          "one with no straight line isn't stepped out of");

    // Off its line to one side already: that side is the shorter way out.
    ss::ways(0, w);
    const ss::Pick s = ss::best(hook(900, -20), me, dash, 8);
    check(s.clears && s.way >= 0 && w[s.way].dir.y > .5f, "its line 20 u to your right: dash left, away from it",
          "way %d", s.way);

    // Running across its line: the dash replaces the run once it starts.
    ss::Me running = standing();
    running.velocity = {0, -300, 0};
    const ss::Pick r = ss::best(hook(900), running, dash, 8);
    check(r.clears, "running across it, a way still clears it", "room %.1f", r.room);

    // Seen from another yaw, the same way out in the world.
    const ss::Pick turned = ss::best(d, standing({}, 37), dash, 8);
    ss::ways(37, w);
    check(turned.clears && std::fabs(w[turned.way].dir.x) < .75f, "turned 37 degrees, still a way mostly sideways");
}

GK_SIM_TEST(108, "sidestep: two hooks at once, a dash a slow may shorten") {
    ss::Way w[8];
    ss::ways(0, w);
    const ss::Me me = standing();
    const ss::Dash dash;

    // One from the front, one from the left: left is out (into the second),
    // right clears both.
    th::Danger front = hook(900);
    th::Danger side;
    side.line = true;
    side.from = {0, 900, 40};
    side.velocity = {0, -2850, 0};
    side.size = 33;
    side.life = 1.2f;
    side.earliest = (900 - 49) / 2850.f;
    const th::Danger* both[2] = {&front, &side};
    const ss::Pick p = ss::best(both, 2, me, dash, 8);
    check(p.clears && p.way >= 0 && w[p.way].dir.y < -.5f, "a hook ahead and one from the left: dash right",
          "way %d, room %.1f", p.way, p.room);
    const ss::Pick left_only = ss::best(front, me, dash, 8);
    check(left_only.clears, "the front one alone clears either side");
    check(ss::room(side, me, dash, w[2].dir) < 0, "dashing left runs into the one from the left");

    // A slow that may cut the dash by 45%: counted at both lengths, never
    // more room than the full dash, and still clears a hook from the front.
    ss::Dash slowed = dash;
    slowed.cut = .45f;
    const float full = ss::room(front, me, dash, w[2].dir), cut = ss::room(front, me, slowed, w[2].dir);
    check(cut <= full + 1e-3f, "a shortened dash never counts more room than the full one", "%.1f vs %.1f", cut, full);
    check(ss::best(front, me, slowed, 8).clears, "slowed by up to 45%, a way still clears a hook from 900 u");
    // A hook so close only the full dash would make it: the cut says no.
    ss::Dash slow_late = dash;
    slow_late.cut = .9f;
    th::Danger close = hook(400);
    check(ss::best(close, me, dash, 8).room >= ss::best(close, me, slow_late, 8).room,
          "a deeper cut leaves no more room");
}

GK_SIM_TEST(109, "sidestep: climb out of a shot, descend into it, leave a large area in two dashes") {
    auto me = standing();
    auto bola = hook(900);
    bola.velocity = {-3000,0,0};
    bola.size = 38;
    me.velocity.z = 500;
    check(ss::room(bola, me, {}, {}) > 0, "climbing clear costs no dash");
    me.feet.z = 150;
    me.velocity.z = -500;
    check(ss::room(bola, me, {}, {}) < 0, "descending through the flight path");
    me = standing();
    th::Danger area;
    area.area = true;
    area.radius = 500;
    area.earliest = area.latest = 1;
    ss::Dash dash;
    check(!ss::best(area, me, dash, 8).clears, "one dash ends inside");
    dash.twice = true;
    check(ss::best(area, me, dash, 8).clears, "time for a second dash");
    const th::Danger* incoming = &area;
    ss::Pick exit;
    area.earliest = area.latest = .985f;
    check(ss::commit(&incoming, 1, me, dash, 8, 1.f/64, exit), "first leg due while both still fit");
    auto after = me;
    after.feet.x = dash.distance;
    const float left = area.earliest - dash.start - dash.duration;
    area.earliest = area.latest = left;
    check(ss::commit(&incoming, 1, after, {}, 8, 1.f/64, exit), "second leg still needed on a fresh check");
    after.feet.x = 550;
    check(!ss::commit(&incoming, 1, after, {}, 8, 1.f/64, exit), "already out after the first leg");
    area.earliest = area.latest = .7f;
    check(!ss::best(area, me, dash, 8).clears, "second movement would be too late");
    area.earliest = area.latest = 1;
    dash.cut = .45f;
    check(!ss::best(area, me, dash, 8).clears, "two slowed dashes still fall short");
}

GK_SIM_TEST(109, "dash gate: the states that stop a dash, stamina and the one air dash") {
    namespace gate = gk::dodge::gate;
    namespace st = gk::game::states;
    gate::Status s;
    check(gate::check(s) == gate::Why::Unknown, "states not read: no dash");
    s.states.words = 12;
    s.stamina = 3;
    check(gate::check(s) == gate::Why::Ready, "nothing on you, 3 stamina: ready");
    auto with = [&](const gk::game::enums::Value& v) {
        gate::Status t = s;
        const int i = v.get();
        t.states.bits[i >> 5] |= 1u << (i & 31);
        return gate::check(t);
    };
    check(with(st::stunned) == gate::Why::Stunned, "stunned");
    check(with(st::immobilized) == gate::Why::Immobilized, "immobilized");
    check(with(st::asleep) == gate::Why::Asleep, "asleep");
    check(with(st::movement_abilities_restricted) == gate::Why::Restricted, "movement abilities restricted");
    check(with(st::dash_disabled_debuff) == gate::Why::Disabled, "a slow that disables dashing");
    check(with(st::dash_disabled) == gate::Why::Disabled, "dashing disabled");
    check(with(st::ground_dashing) == gate::Why::Dashing && with(st::air_dashing) == gate::Why::Dashing,
          "a dash under way isn't pressed again");

    s.stamina = .9f;
    check(gate::check(s) == gate::Why::NoStamina, "under one stamina: no dash");
    check(with(st::infinite_stamina) == gate::Why::Ready, "infinite stamina: no stamina needed");
    s.stamina = 2;
    s.keep = 1;
    check(gate::check(s) == gate::Why::Ready, "2 stamina keeping 1: ready");
    s.keep = 2;
    check(gate::check(s) == gate::Why::NoStamina, "2 stamina keeping 2: no dash");
    s.keep = 0;
    s.stamina = -1;
    check(gate::check(s) == gate::Why::NoStamina, "stamina unread: no dash");

    s.stamina = 3;
    s.on_ground = false;
    check(gate::check(s) == gate::Why::Ready, "in the air, no air dash yet: ready");
    s.air_dashed = true;
    check(gate::check(s) == gate::Why::AirUsed, "the air dash spent: none until you land");
    check(with(st::unlimited_air_dashes) == gate::Why::Ready, "unlimited air dashes: ready");
    s.on_ground = true;
    check(gate::check(s) == gate::Why::Ready, "landed: ready again");
    s.keep = 1;
    check(gate::can_chain(s), "two bars left above reserve");
    s.stamina = 2.9f;
    check(!gate::can_chain(s), "reserve would be spent");
    s.stamina = 3;
    s.on_ground = false;
    s.air_dashed = false;
    check(!gate::can_chain(s), "ordinary air dash cannot chain");
    const int bit = st::unlimited_air_dashes.get();
    s.states.bits[bit >> 5] |= 1u << (bit & 31);
    check(gate::can_chain(s), "flight permitting consecutive air dashes");
    s.stamina = 1.9f;
    check(!gate::can_chain(s), "unlimited air dashes still cost stamina");
}
