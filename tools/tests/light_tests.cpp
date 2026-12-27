// features/parry/light: a light melee from its press or its swing, in a
// match hosted elsewhere.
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
        d.earliest = std::fmax(0.f, e);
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
    check(b.open(open, 4, 13.2) == 2, "both under way", "%d", b.open(open, 4, 13.2));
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

GK_SIM_TEST(106, "light: from its press, the parry is up across every release and the hit's delay") {
    for (const float rtt : {.03f, .06f, .09f, .12f, .15f}) {
        int bad = 0;
        for (int k = 1; k <= 12; ++k) {
            // The server: the press at 0, the trigger k ticks on, the deadline
            // the victim's delay after it. The cue reaches us a one-way trip
            // after the press, our press the server a one-way trip after that.
            const float trigger = k * kTick, deadline = trigger + std::fmin(kDelayMax, rtt + kTick);
            L::Light l{7, 10.0};
            const float after = first_press(l, 10.0, rtt, 32);
            const float up = rtt + after;
            if (!(after >= 0 && up <= deadline && up + kActive > trigger)) ++bad;
        }
        check(!bad, "every hold from 1 to 12 ticks is covered", "rtt %.0f ms: %d missed", rtt * 1000, bad);
    }
    // Past the cap the press arrives after short holds' hits.
    L::Light l{7, 10.0};
    const float rtt = .25f, up = rtt + first_press(l, 10.0, rtt, 32);
    check(up > kTick + kDelayMax && up <= 12 * kTick + kDelayMax, "at 250 ms only the longer holds",
          "up %.3f s", up);
}

GK_SIM_TEST(106, "light: from its swing, one command or none") {
    L::Light l{7, 0, 10.0};
    check(first_press(l, 10.0, .06f, 8) == 0, "the swing's first command presses");
    float e = 0, lt = 0;
    check(!L::window(l, 10.0 + 3 * kTick, .06f, kDelayMax, kHold, kTick, e, lt) || lt < kTick,
          "three ticks on, it's over or lands before a press", "latest %.3f", lt);
    check(first_press(l, 10.0, .15f, 8) < 0, "at 150 ms the hit's delay is spent before any press");
    L::Light heavy{7, 10.0, 0, 10.2};
    check(!L::window(heavy, 10.0, .06f, kDelayMax, kHold, kTick, e, lt), "a heavy has no light window");
}

GK_SIM_TEST(106, "light: one press per light, none for its swing or the heavy after it") {
    parry::PressGate g;
    L::Light l{7, 10.0};
    check(g.open(10.0, l.key()), "the light's press");
    g.pressed(10.0, l.key(), kActive, .12f);
    l.swing = 10.1;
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
