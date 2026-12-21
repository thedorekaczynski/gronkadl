// features/aim's motion and hand, replayed at the game's command rate. The
// turn doesn't
// arrive in one command, the attack is held while turning and let go when
// aligned or timed out, the offset is walked home rather than dropped, and
// a camera turn isn't counted twice.
#include "features/aim/feel.h"
#include "features/aim/hand.h"
#include "features/aim/motion.h"
#include "tools/tests/test.h"
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace gk;
using namespace gk::aim;
using namespace gk::test;
using game::Angles;

namespace {
constexpr double kTick = 1.0 / 64;   // one command

// Deterministic: the noise layers off, so where the hand goes is the motion's.
Feel quiet() {
    Feel f;
    f.tremor = f.drift = false;
    f.reaction_var_ms = 0;
    return f;
}
} // namespace

GK_TEST(63, "aim: the motion turns, bounded") {
    Motion m;
    MotionLimits lim;
    lim.response_ms = 200;
    lim.speed = 150;   // below what the response asks for (~220 deg/s here), so the limit binds
    lim.accel = 20000;
    lim.jerk = 400000;
    lim.reaction = .1;
    float x = 0, top = 0;
    int still = 0;
    double t = 0;
    for (int i = 0; i < 200; ++i, t += kTick) {
        const Point p = m.step(30 - x, 0, t, lim);
        if (p.x == 0 && t < .1) ++still;
        x += p.x;
        top = std::fmax(top, std::fabs(p.x) / (float)kTick);
    }
    check(still >= 6, "still through the reaction time", "%d commands", still);
    check(std::fabs(x - 30) < .1f, "arrives at the goal", "%.3f of 30", x);
    check(top <= 150 * 1.01f && top > 140, "held at the speed limit, not above it", "%.0f deg/s", top);

    Motion s;
    s.step(10, 0, 0, lim);
    s.step(10, 0, .5, lim);
    check(!strcmp(s.phase(), "stalled") && !s.started(), "a gap over 100 ms starts over: no catch-up jump");
    MotionLimits bad = lim;
    bad.accel = 0;
    const Point none = s.step(10, 0, 1, bad);
    check(none.x == 0 && !strcmp(s.phase(), "invalid settings"), "invalid limits don't move");
}

GK_TEST(63, "aim: the hand's turn") {
    Hand h;
    const Feel f = quiet();
    const Angles cam{0, 0}, solve{2, 10};
    float first = -1, biggest = 0, last_yaw = 0;
    double t = 0, arrived = -1;
    for (int i = 0; i < 128; ++i, t += kTick) {
        const Angles a = h.toward(cam, solve, 7, t, f);
        if (first < 0) first = std::fabs(a.yaw);
        biggest = std::fmax(biggest, std::fabs(a.yaw - last_yaw));
        last_yaw = a.yaw;
        if (arrived < 0 && std::hypot(a.pitch - solve.pitch, a.yaw - solve.yaw) < .1f) arrived = t;
    }
    check(first == 0, "the first command doesn't move: the hand reacts first");
    check(biggest < 10 * .5f, "no command carries more than half the turn", "largest step %.2f degrees", biggest);
    check(arrived > 0 && arrived < 1.5, "and it gets there", "%.2f s", arrived);

    // Undershoot: the first movement aims short of the solve.
    Hand u;
    Feel fu = quiet();
    fu.under = .8f;
    fu.under_var = 0;
    float early = 0;
    t = 0;
    for (int i = 0; i < 20; ++i, t += kTick) early = u.toward(cam, solve, 7, t, fu).yaw;   // within 1.5 x response
    check(early < 10 * .85f, "the first movement falls short of the target", "%.2f of 10 degrees", early);
}

GK_TEST(63, "aim: the camera turning isn't counted twice") {
    Hand h;
    const Feel f = quiet();
    double t = 0;
    Angles cam{0, 0}, a{};
    for (int i = 0; i < 40; ++i, t += kTick) a = h.toward(cam, {0, 10}, 7, t, f);
    // The player turns 5 degrees toward the target between two commands.
    cam = {0, 5};
    const Angles b = h.toward(cam, {0, 10}, 7, t, f);
    check(std::fabs(b.yaw - a.yaw) < .6f, "the submitted angle stays where it was", "%.2f then %.2f", a.yaw, b.yaw);
    check(std::fabs(h.offset().yaw - (b.yaw - 5)) < 1e-3f, "and the offset shrinks by the turn");
}

GK_TEST(63, "aim: a new target keeps where the hand is") {
    Hand h;
    const Feel f = quiet();
    double t = 0;
    Angles a{};
    for (int i = 0; i < 40; ++i, t += kTick) a = h.toward({0, 0}, {0, 10}, 7, t, f);
    const Angles b = h.toward({0, 0}, {0, -10}, 8, t + kTick, f);
    check(std::fabs(b.yaw - a.yaw) < 1e-3f, "switching targets doesn't jump: the next command starts from here",
          "%.2f then %.2f", a.yaw, b.yaw);
}

// feel.h: every smoothing value has to be a turn
// you can tell from its neighbours, arrive, and never overshoot.
GK_TEST(63, "aim: each Smoothing value is its own turn") {
    check(!feel_of(0, false).smooth && !feel_of(0, true).smooth, "Off sends the shot straight on, with or without the hand");
    check(!feel_of(-5, false).smooth && !feel_of(NAN, false).smooth, "and so does a value that makes no sense");

    // A 10 degree turn, at 64 commands a second, for each setting.
    const Angles solve{1, 10};
    float prev = 0, worst_over = 0;
    bool rising = true;
    char trace[160] = {};
    size_t at = 0;
    for (float s : {1.f, 10.f, 25.f, 50.f, 75.f, 100.f}) {
        const Feel f = feel_of(s, false);
        Hand h;
        double t = 0, arrived = -1;
        float over = 0;
        for (int i = 0; i < 128 && arrived < 0; ++i, t += kTick) {
            const Angles a = h.toward({0, 0}, solve, 7, t, f);
            over = std::fmax(over, a.yaw - solve.yaw);
            if (std::hypot(a.pitch - solve.pitch, a.yaw - solve.yaw) < .1f) arrived = t;
        }
        const float ms = arrived < 0 ? 9999 : (float)(arrived * 1000);
        if (!(ms > prev)) rising = false;
        prev = ms;
        worst_over = std::fmax(worst_over, over);
        at += snprintf(trace + at, sizeof trace - at, "%s%.0f%%: %.0f ms", at ? ", " : "", s, ms);
    }
    check(rising, "a higher setting arrives later, every step", "%s", trace);
    check(prev < 700, "the slowest still arrives", "%s", trace);
    check(worst_over < .1f, "none of them overshoots", "worst %.3f degrees", worst_over);

    // The hand: a reaction first, and only with Smoothing.
    const Feel hand = feel_of(50, true), plain = feel_of(50, false);
    check(hand.reaction_ms > 0 && hand.undershoot && hand.tremor && plain.reaction_ms == 0 && !plain.undershoot &&
              !plain.tremor, "Human hand adds a reaction, a short first move and a tremor");
}

// Strafing past a standing target with Smoothing on. That sweeps its angle at
// a steady rate; a plain spring trails a ramp by rate * response / 2 forever.
GK_TEST(63, "aim: a target sweeping past is followed, not trailed") {
    char trace[200] = {};
    size_t at = 0;
    float worst = 0;
    for (float s : {1.f, 50.f, 100.f}) {
        const Feel f = feel_of(s, false);
        Hand h;
        const float rate = 25;   // degrees/s: strafing past a target ~10 m away
        double t = 0;
        float late = 0;
        for (int i = 0; i < 160; ++i, t += kTick) {   // 2.5 s
            const Angles solve{2, 5 + rate * (float)t};
            const Angles a = h.toward({0, 0}, solve, 7, t, f);
            if (t > 1.5) late = std::fmax(late, std::fabs(solve.yaw - a.yaw));   // after it has caught up
        }
        worst = std::fmax(worst, late);
        at += snprintf(trace + at, sizeof trace - at, "%s%.0f%%: %.3f", at ? ", " : "", s, late);
    }
    check(worst < .05f, "a steady sweep is matched: the error left after catching up", "%s degrees", trace);

    // The plain spring, for the record: what it was before.
    Motion m;
    MotionLimits lim{feel_of(50, false).response_ms, 20000, 500000, 1e7f, 0, .05f};
    float x = 0, goal = 0, lag = 0;
    double t = 0;
    for (int i = 0; i < 160; ++i, t += kTick) {
        goal = 25 * (float)t;
        x += m.step(goal - x, 0, t, lim).x;
        if (t > 1.5) lag = std::fmax(lag, goal - x);
    }
    check(lag > .5f, "without following, the same sweep is trailed", "%.2f degrees behind", lag);
}

GK_TEST(63, "aim: settling back") {
    Hand h;
    const Feel f = quiet();
    double t = 0;
    for (int i = 0; i < 64; ++i, t += kTick) h.toward({0, 0}, {0, 10}, 7, t, f);
    const float out = h.offset().yaw;
    h.release(t, f);
    float biggest = 0, prev = out;
    int steps = 0;
    Angles a;
    while (h.settle({0, 0}, t, f, a) && steps < 200) {
        biggest = std::fmax(biggest, std::fabs(prev - a.yaw));
        prev = a.yaw;
        t += kTick;
        ++steps;
    }
    check(out > 9, "it was out on the target", "%.2f degrees", out);
    check(biggest < out * .5f, "no step home carries half the offset", "largest %.2f", biggest);
    check(steps > 4 && steps * kTick <= f.release_ms * .001 + kTick, "home within the release time",
          "%d commands", steps);
    check(!h.settling() && h.offset().yaw == 0, "and then nothing is left to write");

    // Turning while it settles: the sent aim follows the camera at once, plus
    // what is left of the offset; it doesn't stay put in the world.
    Hand turn;
    t = 0;
    for (int i = 0; i < 64; ++i, t += kTick) turn.toward({0, 0}, {0, 10}, 7, t, f);
    turn.release(t, f);
    float worst = 0, cam = 0;
    int turned = 0;
    while (turned < 20) {
        cam += 3;   // 3 degrees a command: a quick flick
        t += kTick;
        if (!turn.settle({0, cam}, t, f, a)) break;
        worst = std::fmax(worst, std::fabs(game::wrap180(a.yaw - cam) - turn.offset().yaw));
        ++turned;
    }
    check(turned > 4, "it was still settling while the camera turned", "%d commands", turned);
    check(worst < .01f, "the sent aim is the camera plus the offset, every command", "worst %.3f degrees", worst);
    check(std::fabs(turn.offset().yaw) < 10, "the turn isn't absorbed into the offset", "offset %.2f", turn.offset().yaw);
}

// Letting go and firing again, and a pause in corrections mid-press: the
// next turn starts at the crosshair, not where the last one was.
GK_TEST(63, "aim: a new press starts at the crosshair") {
    const Feel f = quiet();
    Hand h;
    double t = 0;
    for (int i = 0; i < 64; ++i, t += kTick) h.toward({0, 0}, {0, 10}, 7, t, f);
    check(h.offset().yaw > 9, "the first press turned onto the target", "%.2f degrees", h.offset().yaw);
    h.release(t, f);
    Angles a;
    for (int i = 0; i < 4; ++i) h.settle({0, 0}, t += kTick, f, a);
    h.settle({0, -20}, t += kTick, f, a);   // the crosshair flicked onto another hero
    check(h.settling() && h.offset().yaw > 5, "still settling when fire is pressed again", "offset %.2f", h.offset().yaw);
    const Angles b = h.toward({0, -20}, {0, -20}, 8, t += kTick, f);
    check(std::fabs(b.yaw + 20) < .01f, "the new press starts at the crosshair, not the last turn's offset", "%.2f", b.yaw);

    // Mid-press, 0.3 s with no correction (shots sent past on purpose) while
    // you rose and kept the crosshair on the target, now 4 degrees lower.
    Hand p;
    t = 0;
    for (int i = 0; i < 64; ++i, t += kTick) p.toward({0, 0}, {0, 10}, 7, t, f);
    const Angles c = p.toward({4, 10}, {4, 10}, 7, t + .3, f);
    check(std::fabs(c.pitch - 4) < .01f && std::fabs(c.yaw - 10) < .01f,
          "after a pause it starts at the crosshair, not the angle held from before", "%.2f, %.2f", c.pitch, c.yaw);

    // The same target slips out of the circle and back while the offset is
    // easing home: the aim goes on from where it is, no jump to the crosshair.
    Hand e;
    t = 0;
    for (int i = 0; i < 64; ++i, t += kTick) e.toward({0, 0}, {0, 10}, 7, t, f);
    e.release(t, f);
    for (int i = 0; i < 8; ++i) e.settle({0, 0}, t += kTick, f, a);
    const float left = e.offset().yaw;
    const Angles back = e.toward({0, 0}, {0, 10}, 7, t += kTick, f);
    check(left > 1 && back.yaw >= left - .5f, "the same target back mid-settle goes on from the eased offset",
          "eased to %.2f, then %.2f", left, back.yaw);
}

// A deliberate miss is the hand turned aside: it eases out to the miss and
// back onto the target, each command a step, with no jump either way and no
// overshoot from the goal's sudden move counted as target speed.
GK_TEST(63, "aim: a miss eases aside and back") {
    const Feel f = quiet();
    Hand h;
    double t = 0;
    Angles a;
    for (int i = 0; i < 64; ++i, t += kTick) a = h.toward({0, 0}, {0, 10}, 7, t, f);
    float step = 0, out = 0, far = 0;
    float last = a.yaw;
    for (int i = 0; i < 16; ++i, t += kTick) {
        a = h.toward({0, 0}, {0, 10}, 7, t, f, {0, 3});
        step = std::fmax(step, std::fabs(a.yaw - last));
        last = a.yaw;
        out = a.yaw;
    }
    for (int i = 0; i < 48; ++i, t += kTick) {
        a = h.toward({0, 0}, {0, 10}, 7, t, f);
        step = std::fmax(step, std::fabs(a.yaw - last));
        far = std::fmin(far, a.yaw - 10);
        last = a.yaw;
    }
    check(out > 12, "the hand went out past the target", "%.2f degrees", out);
    check(std::fabs(a.yaw - 10) < .1f, "and came back onto it", "%.2f", a.yaw);
    check(step < 1.5f, "no command jumped", "largest step %.2f degrees", step);
    check(far > -.5f, "it didn't swing past the target on the way back", "%.2f", far);
}
