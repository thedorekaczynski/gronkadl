#include "game/angles.h"
#include <cmath>
#include <cstring>
#include "features/abilities/bind_scope.h"
#include "platform/binds.h"
// features/abilities/cast_logic: one slot's cast request replayed command by
// command at the game's 64 a second. What each case pins down is what the
// game would see: whether a press reaches it, in which command, and that a
// key held back never comes back as a late press.
#include "features/abilities/cast_logic.h"
#include "features/combat/targets.h"
#include "tools/tests/test.h"
#include <vector>

using namespace gk::abilities;
using namespace gk::test;

namespace {

constexpr double kDt = 1.0 / 64;

// The key as the game receives it after each act: the command's key, unless
// taken out (Hold) or pressed in (Press).
struct Wire {
    bool last = false;
    int presses = 0;          // rising edges the game saw
    int first_press = -1;     // the command of the first one
    void see(int i, bool key, CastAct a) {
        const bool sent = a == CastAct::Press ? true : a == CastAct::Hold ? false : key;
        if (sent && !last) {
            ++presses;
            if (first_press < 0) first_press = i;
        }
        last = sent;
    }
};

struct Run {
    std::vector<CastAct> acts;
    Wire wire;
};

// `key(i)`, `target(i)` etc. describe command i.
template <class Key, class Target, class Started, class Complete>
Run replay(int n, CastIn base, Key key, Target target, Started started, Complete complete) {
    CastRequest r;
    Run out;
    for (int i = 0; i < n; ++i) {
        CastIn in = base;
        in.now = i * kDt;
        in.key = key(i);
        in.target = target(i);
        in.started = started(i);
        in.complete = complete(i);
        const CastAct a = r.step(in);
        out.acts.push_back(a);
        out.wire.see(i, in.key, a);
    }
    return out;
}

auto at(int from, int to = 1 << 30) { return [=](int i) { return i >= from && i < to; }; }
auto never() { return [](int) { return false; }; }

} // namespace

GK_SIM_TEST(86, "cast: broken time cannot revive a request or keep a completed gesture active") {
    for (bool issued : {false, true}) {
        for (double bad : {double(NAN), double(INFINITY), -1., 10. + kDt / 2}) {
            CastRequest r;
            CastIn in;
            in.now = 10;
            in.key = true;
            in.target = issued;
            in.delay = .5;
            r.step(in);
            in.now += kDt;
            r.step(in);
            in.now = bad;
            in.target = true;
            const auto act = r.step(in);
            check(act == (issued ? CastAct::Pass : CastAct::Hold) && !r.can_steer() &&
                  r.phase() == CastPhase::Spent, "bad time ends the gesture", "issued %d, clock %g", issued, bad);
            in.now = 10 + 2 * kDt;
            check(r.step(in) == (issued ? CastAct::Pass : CastAct::Hold) && !r.feedback(),
                  "a normal timestamp cannot revive it");
            in.key = false;
            r.step(in);
            check(r.phase() == CastPhase::Idle && !r.held(), "release clears it");
        }
    }
    for (double bad : {double(NAN), double(INFINITY), -kDt}) {
        for (int field = 0; field < 3; ++field) {
            CastRequest r;
            CastIn in;
            in.key = in.target = true;
            if (field == 0) in.now = bad;
            if (field == 1) in.delay = bad;
            if (field == 2) in.timeout = bad;
            check(r.step(in) == CastAct::Pass && r.phase() == CastPhase::Idle && !r.can_steer(),
                  "invalid initial timing leaves the gesture manual", "field %d, value %g", field, bad);
            in.now = in.timeout = in.delay = 1;
            check(r.step(in) == CastAct::Pass, "a held manual input stays manual");
        }
    }
}

GK_SIM_TEST(86, "cast: cancellation wins on the exact command that would otherwise qualify") {
    // Supply all combinations of qualification, readiness and alignment
    // at the interruption, including a cancel just as the wait expires.
    for (bool hold : {false, true}) {
        for (int cause = 0; cause < 5; ++cause) {
            int cases = 0, bad = 0;
            for (int at_tick : {1, 2, 15, 31, 32}) {
                for (int mask = 0; mask < 8; ++mask) {
                    ++cases;
                    CastRequest request;
                    CastIn in;
                    in.hold_mode = hold;
                    in.key = true;
                    in.timeout = .5;
                    Wire wire;
                    bool valid = true;
                    for (int tick = 0; tick <= at_tick + 4; ++tick) {
                        in.now = 100 + tick * kDt;
                        in.target = in.aligned = tick > at_tick;
                        in.ready = true;
                        in.cancel = in.lost = false;
                        if (tick == at_tick) {
                            in.target = (mask & 1) != 0;
                            in.ready = (mask & 2) != 0;
                            in.aligned = (mask & 4) != 0;
                            in.lost = cause == 0;
                            in.cancel = cause == 1;
                            if (cause == 2) in.now = NAN;
                            if (cause == 3) in.delay = INFINITY;
                            if (cause == 4) {
                                if (hold) in.key = false;
                                else in.now = 100 + in.timeout + kDt;
                            }
                        } else in.delay = 0;
                        const auto action = request.step(in);
                        wire.see(tick, in.key, action);
                        valid &= (action == (in.key ? CastAct::Hold : CastAct::Pass)) &&
                                 request.can_steer() == (tick < at_tick) &&
                                 bool(request.feedback()) == (tick == at_tick);
                    }
                    in.key = false;
                    in.now = 101;
                    const auto up = request.step(in);
                    if (!valid || wire.presses || up != CastAct::Pass || request.phase() != CastPhase::Idle) ++bad;
                }
            }
            const char* names[] = {"lost", "pull away", "bad clock", "bad delay", hold ? "release" : "expired"};
            check(!bad, "no late input after cancellation", "%s, %s, %d traces, %d failed",
                  hold ? "hold" : "press", names[cause], cases, bad);
        }
    }
}

GK_SIM_TEST(86, "cast: duplicate samples, exact deadlines and independent slots") {
    CastRequest a, b;
    CastIn in;
    in.now = 4;
    in.key = true;
    in.timeout = .5;
    check(a.step(in) == CastAct::Hold && b.step(in) == CastAct::Hold, "both requests wait independently");
    in.cancel = true;
    check(a.step(in) == CastAct::Hold && !a.can_steer(), "one slot is cancelled at the same timestamp");
    in.cancel = false;
    in.now += in.timeout;
    in.target = true;
    check(a.step(in) == CastAct::Hold && b.step(in) == CastAct::Press,
          "at the inclusive deadline only the unexpired slot can proceed");
    check(b.step(in) == CastAct::Aim, "the same sample cannot issue a second press");
    in.complete = in.lost = true;
    in.now = NAN;
    check(b.step(in) == CastAct::Pass && !b.feedback() && !b.can_steer() &&
          !std::strcmp(b.why(), "cast complete"), "completion still takes precedence over simultaneous loss");
    a.reset();
    b.reset();
    check(!a.held() && !b.held() && !a.feedback() && !b.feedback() &&
          a.opened() == 0 && b.pressed() == 0, "reset removes old input and timestamps");
}

GK_SIM_TEST(86, "cast: a press with a target goes out in the same command, aimed until it completes") {
    CastIn base;
    base.delay = .2;
    // The key from command 10 to 20; the target all along; the game starts
    // the cast the command after the press and completes it 0.2 s later.
    const Run r = replay(80, base, at(10, 20), at(0), at(11), at(11 + 13));
    check(r.wire.presses == 1 && r.wire.first_press == 10, "one press, in the command of the key",
          "%d presses, first %d", r.wire.presses, r.wire.first_press);
    check(r.acts[10] == CastAct::Press, "the press command is aimed and pressed");
    bool aimed = true;
    for (int i = 11; i < 24; ++i) aimed &= r.acts[i] == CastAct::Aim;
    check(aimed, "every command until completion carries the aim");
    check(r.acts[24] == CastAct::Pass && r.acts[40] == CastAct::Pass, "after completion, nothing is touched");
}

GK_SIM_TEST(86, "cast: a queued test request waits until a target qualifies") {
    CastIn base;
    base.timeout = 1.2;
    // A tap: down for 3 commands; a target appears at command 40.
    const Run r = replay(120, base, at(5, 8), at(40), at(41), at(42));
    check(r.acts[5] == CastAct::Hold && r.acts[6] == CastAct::Hold && r.acts[7] == CastAct::Hold,
          "the tap is held back while it waits");
    check(r.wire.presses == 1 && r.wire.first_press == 40, "it goes out when the target qualifies",
          "%d presses, first %d", r.wire.presses, r.wire.first_press);
}

GK_SIM_TEST(86, "cast: a Press request that times out never casts, even with the key still held") {
    CastIn base;
    base.timeout = .5;
    // The key held for 2 s with no target, then the target shows up while
    // it is still held: still nothing, and nothing when it is let go.
    const Run r = replay(200, base, at(10, 140), at(100), never(), never());
    check(r.wire.presses == 0, "the game never sees a press", "%d presses, first %d", r.wire.presses,
          r.wire.first_press);
}

GK_SIM_TEST(86, "cast: Hold mode lasts while the key is down") {
    CastIn base;
    base.hold_mode = true;
    base.timeout = .1;   // ignored in Hold mode
    const Run held = replay(120, base, at(10, 100), at(60), at(61), at(62));
    check(held.wire.presses == 1 && held.wire.first_press == 60, "a target found while held is cast at",
          "%d presses, first %d", held.wire.presses, held.wire.first_press);
    const Run let_go = replay(120, base, at(10, 30), at(60), never(), never());
    check(let_go.wire.presses == 0, "let go before a target: nothing", "%d presses", let_go.wire.presses);
}

GK_SIM_TEST(86, "cast: pulling away drops the request, and the held key never comes back as a press") {
    CastIn base;
    CastRequest r;
    Wire w;
    for (int i = 0; i < 100; ++i) {
        CastIn in = base;
        in.now = i * kDt;
        in.key = i >= 10 && i < 80;
        in.target = true;
        in.aligned = false;          // Wait for crosshair: never on it
        in.cancel = i >= 30;         // pulled away at 30
        w.see(i, in.key, r.step(in));
    }
    check(w.presses == 0, "no press reached the game", "%d", w.presses);
    check(r.phase() == CastPhase::Idle, "idle again once the key is up");
}

GK_SIM_TEST(86, "cast: a press the game refuses ends the request") {
    CastIn base;
    base.delay = .5;
    const Run r = replay(60, base, at(10, 12), at(0), never(), never());
    int aimed = 0;
    for (CastAct a : r.acts) aimed += a == CastAct::Aim;
    check(r.wire.presses == 1, "pressed once");
    check(aimed > 0 && aimed <= (int)(CastRequest::kNoSign * 64) + 1, "the aim is held only until it's clear",
          "%d commands", aimed);
}

GK_SIM_TEST(86, "cast: released requests stop steering and a refused tap can be retried immediately") {
    CastRequest r;
    CastIn in;
    in.key = in.target = in.hold_mode = true;
    in.aligned = false;
    check(r.step(in) == CastAct::Hold && r.can_steer(), "alignment pending");
    in.key = false;
    check(r.step(in) == CastAct::Pass && !r.can_steer() && r.feedback() &&
          !std::strcmp(r.feedback(), "Cast cancelled"), "release cancels before a camera turn");
    in.hold_mode = false;
    in.key = in.aligned = true;
    in.delay = .2;
    check(r.step(in) == CastAct::Press && !r.feedback(), "new tap clears feedback");
    in.key = false;
    in.now = .31;
    check(r.step(in) == CastAct::Pass && !r.can_steer() && r.feedback() &&
          !std::strcmp(r.feedback(), "Cast not accepted"), "unaccepted tap has a visible reason");
    in.key = true;
    in.now += kDt;
    check(r.step(in) == CastAct::Press, "first retry goes through without another release");
    in.key = false;
    in.complete = in.lost = true;
    check(r.step(in) == CastAct::Pass && !r.can_steer() && !r.feedback() &&
          !std::strcmp(r.why(), "cast complete"), "no stale turn or false failure on completion");
}

GK_SIM_TEST(86, "cast: a press while it can't cast is left to the game") {
    CastIn base;
    base.ready = false;
    const Run r = replay(40, base, at(10, 15), at(0), never(), never());
    bool untouched = true;
    for (CastAct a : r.acts) untouched &= a == CastAct::Pass;
    check(untouched && r.wire.presses == 1, "every command passes as built");
}

GK_SIM_TEST(86, "cast: ability binds belong to the active hero") {
    using namespace gk;
    check(bind_applies("abilities.citadel_ability_tengu_stone_form.on", "Ivy"), "Ivy can hold Stone Form");
    check(!bind_applies("abilities.citadel_ability_tengu_stone_form.on", "Haze"), "not on Haze");
    check(!bind_applies("ivy.dodge", "") && !bind_applies("talon.owl_distance", "Ivy"), "hero options scoped");
    check(bind_applies("reload.active", "Haze"), "global setting unaffected");
    check(!bind_applies("abilities.ability_nurse_leech_therapy.on", "Nurse Harrow"), "no hidden generic bind");
    check(bind_applies("abilities.ability_nurse_healing_needles.on", "Nurse Harrow") &&
          !bind_applies("abilities.ability_nurse_healing_needles.on", "Violet"), "Needles bind is hero specific");
    static cfg::Bool option{"test.bind.scope", "Scoped", false, nullptr, cfg::Detached};
    binds::Bind b{&option, 'E', binds::Mode::Hold};
    binds::step(b, true, true);
    check(option.get(), "held");
    binds::step(b, true, false);
    check(!option.get(), "restored on switch");
    binds::step(b, true, true);
    check(!option.get(), "no synthetic press when switching back");
    binds::step(b, false, true);
    binds::step(b, true, true);
    check(option.get(), "fresh press works");
    binds::step(b, false, true);
}

GK_SIM_TEST(86, "cast: the first press belongs to the player unless aimed at a hero") {
    using namespace gk;
    static game::World world;
    combat::Target heroes[2]{};
    heroes[0].handle = 1;
    heroes[0].lo = {400, -20, -40};
    heroes[0].hi = {440, 20, 40};
    heroes[1] = heroes[0];
    heroes[1].handle = 2;
    heroes[1].lo.x = 200;
    heroes[1].hi.x = 240;
    const V3 straight{1, 0, 0};
    check(hero_under_aim(world, {}, straight, heroes, 0) < 0, "a hidden hero cannot suppress a farm cast");
    check(hero_under_aim(world, {}, game::forward({0, 8}), heroes, 2) < 0,
          "two heroes in the cone but off the crosshair leave a normal cast alone");
    check(hero_under_aim(world, {}, straight, heroes, 2) == 1, "the hero under the crosshair owns the attempt");
    world.units = 1;
    auto& farm = world.unit[0];
    farm.origin = {120, 0, 0};
    farm.mins = {-10, -10, -10};
    farm.maxs = {10, 10, 10};
    farm.health = 100;
    check(hero_under_aim(world, {}, straight, heroes, 2) < 0, "farming takes priority over a hero behind the unit");
    farm.origin.x = 300;
    check(hero_under_aim(world, {}, straight, heroes, 2) == 1, "a unit behind the hero doesn't interfere");
    CastRequest r;
    CastIn in;
    in.key = in.lost = true;
    check(r.step(in) == CastAct::Hold && r.phase() == CastPhase::Spent, "an impossible hero shot is rejected");
    in.lost = false;
    in.target = true;
    check(r.step(in) == CastAct::Hold, "the rejected shot can't fire late if the hero moves");
    in.key = false;
    r.step(in);
    in.key = in.manual = true;
    check(r.step(in) == CastAct::Pass, "the next manual press goes straight through");
}

GK_SIM_TEST(86, "cast: manual input, cover, release and fresh requests") {
    CastRequest r;
    CastIn in;
    in.key = in.manual = true;
    check(r.step(in) == CastAct::Pass && r.phase() == CastPhase::Idle, "Tab or no hero leaves the key alone");
    in.manual = false;
    in.target = true;
    check(r.step(in) == CastAct::Pass, "no takeover of a held manual cast");
    in.key = false;
    r.step(in);
    in.key = true;
    in.aligned = false;
    check(r.step(in) == CastAct::Hold, "wait for crosshair");
    in.lost = true;
    check(r.step(in) == CastAct::Hold && r.phase() == CastPhase::Spent, "cover cancels");
    check(r.feedback() && !strcmp(r.feedback(), "Cast cancelled"), "explain a cancelled pending cast");
    in.lost = false;
    in.aligned = true;
    check(r.step(in) == CastAct::Hold, "no late cast on reappearance");
    in.key = false;
    r.step(in);
    in.key = true;
    check(r.step(in) == CastAct::Press, "fresh press works");
    in.lost = true;
    check(r.step(in) == CastAct::Pass, "no stale aim after target loss");
}

GK_SIM_TEST(86, "cast: moving troopers and movement during a command turn") {
    using namespace gk;
    auto blocked = [](float x, float y, float speed) {
        return crosses_unit({0, 0, 40}, {700, 0, 40}, 24.5f, {x, y, 0},
                            {-12, -12, 0}, {12, 12, 72}, {0, speed, 0}, .2f, .4f);
    };
    check(blocked(350, 0, 0), "trooper before the hero");
    check(!blocked(780, 0, 0), "trooper behind the hero");
    check(blocked(350, 90, -300), "crossing during flight");
    check(!blocked(350, 0, 300), "trooper leaves during windup");
    check(crosses_unit({0, 0, 40}, {100, 0, 40}, 4, {}, {-12, -12, 0}, {12, 12, 72}, {100, 0, 0}, 0, 1),
          "overlap remains when both move together");
    float f = 1, l = 0;
    game::rebase_move(0, 90, f, l);
    check(f == 0 && std::fabs(l + 1) < .001f, "W keeps world direction through a quarter turn");
    game::rebase_move(90, 360, f, l);
    check(std::fabs(f - 1) < .001f && l == 0, "returns across wrap");
}
