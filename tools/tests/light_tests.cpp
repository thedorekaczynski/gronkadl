// features/parry/light: a light from its swing, or from its press.
#include "features/parry/light.h"
#include "features/parry/logic.h"
#include "features/parry/melee_data.generated.h"
#include "game/states.h"
#include "tools/tests/test.h"
#include <cmath>

using namespace gk;
using namespace gk::test;
namespace inc = gk::combat::incoming;
namespace L = gk::parry::light;
using gk::parry::Act;

namespace {

constexpr float kTick = 1.f / 64, kActive = .75f, kDelayMax = .16f;
constexpr float kHold = parry::melee_data::kLightMaxHold;

// The predicted mask for a state of the press set, as the game raises it.
game::modifiers::States mask(bool locks, bool held, bool charge = false) {
    namespace st = game::states;
    game::modifiers::States s;
    s.words = 12;
    auto on = [&](const game::enums::Value& v) { s.bits[v.get() >> 5] |= 1u << (v.get() & 31); };
    if (locks)
        for (const auto* v : {&st::air_jumps_disabled, &st::dash_disabled, &st::jump_disabled, &st::mantle_disabled,
                              &st::ladder_disabled})
            on(*v);
    if (held)
        for (const auto* v : {&st::busy, &st::shooting_disabled, &st::aim_forward_pitch, &st::zoom_disabled}) on(*v);
    if (charge) on(st::in_charge_melee);
    return s;
}

// The first command (one a tick from `t0`) whose decision is Press, as
// seconds after `t0`; -1 when none is within `ticks`.
float first_press(const L::Light& l, double t0, float rtt, int ticks) {
    const parry::Own own{true, 0, kActive, 0};
    for (int j = 0; j < ticks; ++j) {
        const double t = t0 + j * kTick;
        float e = 0, lt = 0;
        if (!L::window(l, t, rtt, kDelayMax, kHold, kTick, e, lt)) return -1;
        inc::Danger d;
        d.from = l.swing > 0 ? inc::From::LightSwing : inc::From::LightPress;
        d.parryable = true;
        d.earliest = e;
        d.latest = lt;
        const Act act = parry::decide(&d, 1, own, 100.f + j * kTick, kTick, -1, .12f).act;
        if (act == Act::Press) return (float)(t - t0);
        if (act == Act::Late) return -1;
    }
    return -1;
}

} // namespace

GK_SIM_TEST(106, "light: the press set and the swing from the attacker's predicted mask") {
    check(L::classify(game::modifiers::States{}).mask == L::Mask::Unread, "an unread mask says nothing");
    check(L::classify(mask(false, false)).mask == L::Mask::Idle, "none of it: idle");
    const L::Read pressed = L::classify(mask(true, true));
    check(pressed.mask == L::Mask::Pressed && pressed.nine, "all nine: a press");
    check(L::classify(mask(false, true)).mask == L::Mask::Swung, "the five locks off, aim held: the swing");
    const L::Read charging = L::classify(mask(true, true, true));
    check(charging.mask == L::Mask::Charging && charging.nine, "the charge state on top: a heavy's charge");
    check(L::classify(mask(true, false)).mask == L::Mask::Idle, "the locks alone are something else");
}

GK_SIM_TEST(106, "light: a press rises once, from a read without it") {
    L::Book b;
    const L::Read idle{L::Mask::Idle, false}, pressed{L::Mask::Pressed, true}, swung{L::Mask::Swung, false},
        charge{L::Mask::Charging, true}, unread{};
    check(b.read(7, pressed, 10.0, kHold, kTick) == L::Cue::None, "a first read already pressed: no press");
    check(b.read(7, idle, 10.1, kHold, kTick) == L::Cue::None, "idle");
    check(b.read(7, pressed, 10.2, kHold, kTick) == L::Cue::Press, "idle, then the nine: a press");
    check(b.read(7, pressed, 10.21, kHold, kTick) == L::Cue::None, "still held: not a second one");
    b.read(7, pressed, 10.2 + 5 * kTick, kHold, kTick);
    check(b.read(7, swung, 10.2 + 6 * kTick, kHold, kTick) == L::Cue::Swing, "the locks off 6 ticks on: the swing");
    L::Light l;
    check(b.last(7, l) && l.press == 10.2 && std::fabs(l.swing - (10.2 + 6 * kTick)) < 1e-9, "both times kept");
    check(b.read(7, idle, 10.5, kHold, kTick) == L::Cue::None && b.read(7, pressed, 11.0, kHold, kTick) == L::Cue::Press,
          "the next press is its own");
    check(b.read(7, charge, 11.0 + 13 * kTick, kHold, kTick) == L::Cue::Heavy, "the charge 13 ticks on: a heavy");
    L::Light open[4];
    check(b.open(open, 4, 11.3) == 0, "a heavy isn't a light under way");
    check(b.read(8, unread, 12.0, kHold, kTick) == L::Cue::None && b.read(8, pressed, 12.1, kHold, kTick) == L::Cue::None,
          "coming into view mid-press: no press");
    // Two attackers keep their own.
    check(b.read(9, idle, 13.0, kHold, kTick) == L::Cue::None && b.read(10, idle, 13.0, kHold, kTick) == L::Cue::None,
          "two attackers read idle");
    check(b.read(9, pressed, 13.1, kHold, kTick) == L::Cue::Press && b.read(10, pressed, 13.12, kHold, kTick) == L::Cue::Press,
          "each presses");
    check(b.read(9, swung, 13.1 + 20 * kTick, kHold, kTick) == L::Cue::None, "a swing past the longest hold isn't its");
    check(b.open(open, 4, 13.2) == 0, "neither press is a confirmed light");
    b.read(10, pressed, 13.20, kHold, kTick);
    check(b.read(10, swung, 13.21, kHold, kTick) == L::Cue::Swing && b.open(open, 4, 13.21) == 1 &&
          open[0].handle == 10, "one attacker releases while the other remains unconfirmed");
    check(b.open(open, 4, 14.5) == 0, "and gone a second after their last cue");
}

GK_SIM_TEST(106, "light: a swing particle joins its attacker's open press") {
    L::Book b;
    const L::Read idle{L::Mask::Idle, false}, pressed{L::Mask::Pressed, true};
    b.read(7, idle, 10.0, kHold, kTick);
    b.read(7, pressed, 10.1, kHold, kTick);
    check(b.particle(7, 10.1 + 8 * kTick, kHold, .06f, kTick) == L::Cue::Swing, "within the hold: its swing");
    L::Light l;
    check(b.last(7, l) && l.press == 10.1 && l.by_particle, "the same light, the particle first");
    const uint64_t key = l.key();
    check(b.particle(7, 10.1 + 9 * kTick, kHold, .06f, kTick) == L::Cue::None, "told twice: once");
    check(b.particle(7, 11.0, kHold, .06f, kTick) == L::Cue::Swing && b.last(7, l) && !(l.press > 0) && l.key() != key,
          "a swing with no press seen: its own light");
    check(b.particle(8, 11.0, kHold, .06f, kTick) == L::Cue::Swing && b.last(7, l) && l.handle == 7,
          "another hero's particle leaves it alone");
}

GK_SIM_TEST(106, "light: a shared start never spends a heavy parry") {
    for (double after : {.140, .203}) {
        L::Book b;
        b.read(7, {L::Mask::Idle}, 9.9, kHold, kTick);
        b.read(7, {L::Mask::Pressed, true}, 10, kHold, kTick);
        L::Light open[2];
        check(b.open(open, 2, 10.05) == 0, "on its swing, a press by itself never fires");
        check(b.read(7, {L::Mask::Charging, true}, 10 + after, kHold, kTick) == L::Cue::Heavy &&
              b.particle(7, 10 + after + kTick, kHold, .06f, kTick) == L::Cue::None &&
              b.open(open, 2, 10.3) == 0, "charge owns the attack even with a conflicting particle");
    }
    L::Book b;
    b.read(1, {L::Mask::Idle}, 1, kHold, kTick);
    check(b.read(1, {L::Mask::Charging, true}, 1.1, kHold, kTick) == L::Cue::Heavy,
          "a charge on the first raised sample wins over the nine");
    b.read(2, {L::Mask::Idle}, 2, kHold, kTick);
    b.read(2, {L::Mask::Pressed, true}, 2.1, kHold, kTick);
    b.read(2, {}, 2.12, kHold, kTick);
    check(b.read(2, {L::Mask::Swung}, 2.13, kHold, kTick) == L::Cue::None, "a gap breaks a mask transition");
    b.read(3, {L::Mask::Idle}, 3, kHold, kTick);
    b.read(3, {L::Mask::Pressed, true}, 3.1, kHold, kTick);
    check(b.read(3, {L::Mask::Swung}, 3.2, kHold, kTick) == L::Cue::None, "missing samples leave a release unknown");
    b.read(4, {L::Mask::Idle}, 4, kHold, kTick);
    b.read(4, {L::Mask::Pressed, true}, 4.1, kHold, kTick);
    b.particle(4, 4.2, kHold, .06f, kTick);
    L::Light ready[2];
    check(b.read(4, {L::Mask::Charging, true}, 4.2, kHold, kTick) == L::Cue::Heavy &&
          b.open(ready, 2, 4.2) == 0, "a same-command charge wins over a particle");
}

GK_SIM_TEST(106, "light: a quick release opens once and closes on contact") {
    L::Book b;
    b.read(7, {L::Mask::Idle}, 9.9, kHold, kTick);
    b.read(7, {L::Mask::Pressed, true}, 10, kHold, kTick);
    L::Light ready[2];
    b.read(7, {L::Mask::Pressed, true}, 10.078, kHold, kTick);
    check(b.read(7, {L::Mask::Swung}, 10.089, kHold, kTick) == L::Cue::Swing &&
          b.open(ready, 2, 10.089) == 1 && first_press(ready[0], 10.089, .06f, 4) == 0,
          "the first command after release can press");
    b.mark_pressed(7, ready[0].key());
    check(b.particle(7, 10.10, kHold, .06f, kTick) == L::Cue::None &&
          !b.open(ready, 2, 10.10), "particle and mask cannot double press");
    b.read(7, {L::Mask::Pressed, true}, 11, kHold, kTick);
    check(b.particle(7, 10.98, kHold, .06f, kTick) == L::Cue::None, "older particle ignored");
    b.finish(7, 11.05);
    check(b.particle(7, 11.06, kHold, .06f, kTick) == L::Cue::None &&
          !b.open(ready, 2, 11.06), "a hit retires the cue before the next command");
    check(b.particle(7, 12, kHold, .06f, kTick) == L::Cue::Swing && b.open(ready, 2, 12) == 1,
          "a later swing can stand alone");
}

GK_SIM_TEST(106, "light: from its swing, one command or none") {
    L::Light l{7, 0, 10.0};
    check(first_press(l, 10.0, .06f, 8) == 0, "the swing's first command presses");
    float lt = 0;
    float e = 0;
    check(!L::window(l, 10.0 + 3 * kTick, .06f, kDelayMax, kHold, kTick, e, lt) || lt < kTick,
          "three ticks on, it's over or lands before a press", "latest %.3f", lt);
    check(L::window(l, 10.0 + kTick - .001, .06f, kDelayMax, kHold, kTick, e, lt) &&
              !L::window(l, 10.0 + kTick + .001, .06f, kDelayMax, kHold, kTick, e, lt),
          "a full tick must remain");
    check(first_press(l, 10.0, .15f, 8) < 0, "at 150 ms the hit's delay is spent before any press");
    L::Light heavy{7, 10.0, 0, 10.2};
    check(!L::window(heavy, 10.0, .06f, kDelayMax, kHold, kTick, e, lt), "a heavy has no light window");
}

GK_SIM_TEST(106, "light: from its press, the parry goes up at the press and spans the light") {
    const L::Read idle{L::Mask::Idle, false}, pressed{L::Mask::Pressed, true};
    L::Book b;
    b.read(7, idle, 9.9, kHold, kTick);
    b.read(7, pressed, 10.0, kHold, kTick);
    L::Light open[2];
    check(b.open(open, 2, 10.0) == 0, "on its swing: the press alone opens nothing");
    check(b.open(open, 2, 10.0, 1, true) == 1 && open[0].press == 10.0 && !(open[0].swing > 0),
          "from its press: the press opens a light");
    float e = 0, lt = 0;
    const bool on = L::window(open[0], 10.0, .06f, kDelayMax, kHold, kTick, e, lt);
    check(on && e == 0 && std::fabs(lt - (kHold + 2 * kTick)) < 1e-4f,
          "the window runs to the longest hold and the hit's delay", "earliest %.3f latest %.3f", e, lt);
    for (float rtt : {.03f, .06f, .1f, .15f})
        check(first_press(open[0], 10.0, rtt, 4) == 0, "the press's first command presses", "round trip %.0f ms",
              rtt * 1000);
    b.mark_pressed(7, open[0].key());
    check(b.particle(7, 10.1, kHold, .06f, kTick) == L::Cue::Swing && b.open(open, 2, 10.1, 1, true) == 0,
          "its swing after: no second press");
    // Pressed for at the press, then charged: the heavy finds the parry spent.
    L::Book s;
    s.read(5, idle, 5.0, kHold, kTick);
    s.read(5, pressed, 5.1, kHold, kTick);
    check(s.open(open, 2, 5.1, 1, true) == 1, "its press opens");
    s.mark_pressed(5, open[0].key());
    L::Light l;
    check(s.read(5, {L::Mask::Charging, true}, 5.1 + 13 * kTick, kHold, kTick) == L::Cue::Heavy && s.last(5, l) &&
              l.pressed && l.heavy > 0 && s.open(open, 2, 5.4, 1, true) == 0,
          "a heavy from it keeps the press's mark and opens nothing");
    // A press long over has no window: its hit came or never will.
    L::Light old{7, 10.0};
    check(!L::window(old, 10.4, .06f, kDelayMax, kHold, kTick, e, lt), "past the hold and the delay: none");
    // A swing with no press seen still opens with presses on.
    L::Book c;
    check(c.particle(9, 12.0, kHold, .06f, kTick) == L::Cue::Swing && c.open(open, 2, 12.0, 1, true) == 1 &&
              open[0].swing == 12.0 && first_press(open[0], 12.0, .06f, 4) == 0,
          "a swing alone, from its press: still pressed on the swing");
    // A press that charges before any parry goes out is the heavy's.
    L::Book d;
    d.read(4, idle, 1.0, kHold, kTick);
    d.read(4, pressed, 1.1, kHold, kTick);
    check(d.read(4, {L::Mask::Charging, true}, 1.1 + 13 * kTick, kHold, kTick) == L::Cue::Heavy &&
              d.open(open, 2, 1.1 + 13 * kTick, 1, true) == 0,
          "a charged press isn't a light any more");
}

GK_SIM_TEST(106, "light: one press per confirmed swing") {
    parry::PressGate g;
    L::Light l{7, 9.9, 10.0};
    check(g.open(10.0, l.key()), "the light swing");
    g.pressed(10.0, l.key(), kActive, .12f);
    check(!g.open(10.1, l.key()), "its swing: no second press");
    check(!g.open(10.0 + 13 * kTick, (uint64_t(7) << 32) | 10203), "a heavy while the parry is up: none");
    check(g.open(10.0 + kActive + .13, 99), "after the parry and its lag: open");
}

GK_SIM_TEST(106, "light: the reach as replays parry it") {
    const float reach = parry::melee_data::kAttackLength + L::kGateExtra,
                half = parry::melee_data::kHalfAngle + L::kGateAngleExtra;
    const V3 a{0, 0, 0};
    check(L::gate(a, 0, {reach - 1, 0, 0}, reach, half, L::kGateClose), "just inside the reach, ahead");
    check(!L::gate(a, 0, {reach + 1, 0, 0}, reach, half, L::kGateClose), "just past it");
    const float r = 150, in = (half - 1) / 57.29578f, out = (half + 1) / 57.29578f;
    check(L::gate(a, 0, {r * std::cos(in), r * std::sin(in), 0}, reach, half, L::kGateClose), "inside the angle");
    check(!L::gate(a, 0, {r * std::cos(out), r * std::sin(out), 0}, reach, half, L::kGateClose), "outside it");
    check(L::gate(a, 0, {-59, 0, 0}, reach, half, L::kGateClose), "close behind it");
    check(!L::gate(a, 0, {0, 0, reach + 5}, reach, half, L::kGateClose), "height counts");
    check(!L::gate(a, NAN, {10, 0, 0}, reach, half, L::kGateClose), "no view, no gate");
}

GK_SIM_TEST(106, "light: a press is answered within the strike's own reach") {
    const auto press = L::reach_for(true), swing = L::reach_for(false);
    check(press.reach == parry::melee_data::kAttackLength, "a press: the strike's own reach");
    check(swing.reach == parry::melee_data::kAttackLength + L::kGateExtra, "a swing: with room");
    check(press.half_angle == swing.half_angle && press.close == swing.close, "the same angle and close range");
    auto in = [](const L::Reach& r, V3 me) { return L::gate({0, 0, 0}, 0, me, r.reach, r.half_angle, r.close); };
    const V3 edge{236, 0, 0};   // 6 m ahead, facing you
    check(in(swing, edge), "6 m ahead: near enough for a swing");
    check(!in(press, edge), "but its press waits");
    check(in(press, {177, 0, 0}), "4.5 m ahead: its press is answered");
    check(in(press, {-50, 0, 0}), "close behind: its press is answered");
}
