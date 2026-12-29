// features/parry/light: a light from its swing; its press only noted.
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

// The first command, one a client tick from `tick0`, whose decision is
// Press, as commands after it; -1 when none is within `commands`.
int first_press(const L::Light& l, int tick0, int lead, int commands, float lerp = 0) {
    const parry::Own own{true, 0, kActive, 0};
    for (int j = 0; j < commands; ++j) {
        float e = 0, lt = 0;
        if (!L::window(l, tick0 + j, lead, lerp, kDelayMax, kTick, e, lt)) return -1;
        inc::Danger d;
        d.from = inc::From::LightSwing;
        d.parryable = true;
        d.earliest = e;
        d.latest = lt;
        const Act act = parry::decide(&d, 1, own, 100.f + j * kTick, kTick, -1, .12f).act;
        if (act == Act::Press) return j;
        if (act == Act::Late) return -1;
    }
    return -1;
}

// A light whose swing came on client tick `tick`, at `t` seconds.
L::Light swung(int tick, double t = 10.0) {
    L::Light l{7, 0, t};
    l.swing_tick = tick;
    return l;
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
    check(b.read(7, swung, 10.2 + 6 * kTick, kHold, kTick, 506) == L::Cue::Swing, "the locks off 6 ticks on: the swing");
    L::Light l;
    check(b.last(7, l) && l.press == 10.2 && std::fabs(l.swing - (10.2 + 6 * kTick)) < 1e-9 && l.swing_tick == 506,
          "both times and the swing's tick kept");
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
    check(b.open(open, 4, 13.2) == 0, "neither press is a light under way");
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
    check(b.particle(7, 10.1 + 8 * kTick, kHold, .06f, kTick, 708) == L::Cue::Swing, "within the hold: its swing");
    L::Light l;
    check(b.last(7, l) && l.press == 10.1 && l.by_particle && l.swing_tick == 708,
          "the same light, the particle first, its tick kept");
    const uint64_t key = l.key();
    check(b.particle(7, 10.1 + 9 * kTick, kHold, .06f, kTick) == L::Cue::None, "told twice: once");
    check(b.particle(7, 11.0, kHold, .06f, kTick, 760) == L::Cue::Swing && b.last(7, l) && !(l.press > 0) &&
              l.key() != key && l.swing_tick == 760,
          "a swing with no press seen: its own light");
    check(b.particle(8, 11.0, kHold, .06f, kTick) == L::Cue::Swing && b.last(7, l) && l.handle == 7,
          "another hero's particle leaves it alone");
}

GK_SIM_TEST(106, "light: a press by itself never opens a parry") {
    for (double after : {.140, .203}) {
        L::Book b;
        b.read(7, {L::Mask::Idle}, 9.9, kHold, kTick);
        b.read(7, {L::Mask::Pressed, true}, 10, kHold, kTick);
        L::Light open[2];
        check(b.open(open, 2, 10.0) == 0 && b.open(open, 2, 10.05) == 0, "a press alone opens nothing");
        check(b.read(7, {L::Mask::Charging, true}, 10 + after, kHold, kTick) == L::Cue::Heavy &&
              b.particle(7, 10 + after + kTick, kHold, .06f, kTick) == L::Cue::None &&
              b.open(open, 2, 10.3) == 0, "charge owns the attack even with a conflicting particle");
        L::Light l;
        check(b.last(7, l) && !l.pressed, "and no parry was spent on its press");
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
    b.read(7, {L::Mask::Idle}, 9.9, kHold, kTick, 634);
    b.read(7, {L::Mask::Pressed, true}, 10, kHold, kTick, 640);
    L::Light ready[2];
    b.read(7, {L::Mask::Pressed, true}, 10.078, kHold, kTick, 645);
    check(b.read(7, {L::Mask::Swung}, 10.089, kHold, kTick, 646) == L::Cue::Swing &&
          b.open(ready, 2, 10.089) == 1 && first_press(ready[0], 646, 6, 4) == 0,
          "the first command after release can press");
    b.mark_pressed(7, ready[0].key());
    check(b.particle(7, 10.10, kHold, .06f, kTick, 647) == L::Cue::None &&
          !b.open(ready, 2, 10.10), "particle and mask cannot double press");
    b.read(7, {L::Mask::Pressed, true}, 11, kHold, kTick, 704);
    check(b.particle(7, 10.98, kHold, .06f, kTick, 703) == L::Cue::None, "older particle ignored");
    b.finish(7, 11.05);
    check(b.particle(7, 11.06, kHold, .06f, kTick, 708) == L::Cue::None &&
          !b.open(ready, 2, 11.06), "a hit retires the cue before the next command");
    check(b.particle(7, 12, kHold, .06f, kTick, 768) == L::Cue::Swing && b.open(ready, 2, 12) == 1,
          "a later swing can stand alone");
}

GK_SIM_TEST(106, "light: from its swing, the hit is due a lead and a tick on") {
    // Commands run 6 ticks after their client tick: the hit is due 7 ticks
    // after the swing, as remote matches measured.
    const L::Light l = swung(1000);
    check(L::due_tick(l, 6, 0, kDelayMax, kTick) == 1007, "due a lead and a tick after the swing");
    float e = 0, lt = 0;
    check(L::window(l, 1000, 6, 0, kDelayMax, kTick, e, lt) && e == 0 && std::fabs(lt - 2 * kTick) < 1e-6f,
          "the swing's own command runs a tick before it is due", "latest %.4f", lt);
    check(L::window(l, 1001, 6, 0, kDelayMax, kTick, e, lt) && std::fabs(lt - kTick) < 1e-6f,
          "the next runs on the due tick itself");
    check(!L::window(l, 1002, 6, 0, kDelayMax, kTick, e, lt), "two commands on, it is past");
    check(first_press(l, 1000, 6, 4) == 0, "pressed on the swing's own command");
    check(first_press(l, 1001, 6, 4) == 0, "and still on the next");
    check(first_press(l, 1002, 6, 4) < 0, "never later");
    // The lerp the server adds is more time.
    check(L::due_tick(l, 6, 2 * kTick, kDelayMax, kTick) == 1009, "two ticks of lerp: two more");
    // The server's cap: past it the delay stops growing with the lead.
    check(L::due_tick(l, 12, 0, kDelayMax, kTick) == 1010, "capped at citadel_melee_hit_delay_max_time");
    check(!L::window(l, 1000, 12, 0, kDelayMax, kTick, e, lt), "a 12-tick lead outruns the capped delay");
    // Nothing to judge without the swing's tick, before it, or for a heavy.
    L::Light no_tick{7, 0, 10.0};
    check(!L::window(no_tick, 1000, 6, 0, kDelayMax, kTick, e, lt), "no swing tick: no window");
    check(!L::window(l, 999, 6, 0, kDelayMax, kTick, e, lt), "a command before the swing: none");
    L::Light heavy = swung(1000);
    heavy.heavy = 10.2;
    check(!L::window(heavy, 1000, 6, 0, kDelayMax, kTick, e, lt), "a heavy has no light window");
    L::Light press_only{7, 10.0};
    check(!L::window(press_only, 1000, 6, 0, kDelayMax, kTick, e, lt), "a press alone has none");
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
    const auto r0 = L::reach_for_swing();
    const float reach = parry::melee_data::kAttackLength + L::kGateExtra,
                half = parry::melee_data::kHalfAngle + L::kGateAngleExtra;
    check(r0.reach == reach && r0.half_angle == half && r0.close == L::kGateClose, "a swing: the strike with room");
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
