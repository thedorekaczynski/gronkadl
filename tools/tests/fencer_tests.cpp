// features/combat/fencer: Apollo's kit timed from its cues, against the
// server's code (docs/dodge.md, Apollo), and Counterspell's press for each.
#include "features/combat/counter.h"
#include "features/combat/fencer.h"
#include "features/parry/logic.h"
#include "game/threats.h"
#include "tools/tests/test.h"
#include <cmath>
#include <cstring>

using namespace gk;
using namespace gk::test;
namespace th = gk::combat::threats;
namespace fe = gk::combat::fencer;
namespace T = gk::game::threats;
namespace co = gk::combat::counter;

namespace {
constexpr float kTick = 1.f / 64;
bool about(float a, float b, float tol = 1e-4f) { return std::fabs(a - b) <= tol; }

th::Victim victim(V3 at, V3 vel = {}) {
    th::Victim v;
    v.handle = 7;
    v.body.radius = 16;
    v.body.low = 0;
    v.body.high = 72;
    v.path.n = combat::Track::kMax;
    for (int i = 0; i < v.path.n; ++i) v.path.p[i] = at + vel * (i * v.path.dt);
    return v;
}

// Apollo at the origin looking along `aim`.
fe::Apollo apollo(V3 aim = {1, 0, 0}) {
    fe::Apollo a;
    a.handle = 3;
    a.feet = {0, 0, 0};
    a.eye = {0, 0, 64};
    a.centre = {0, 0, 36};
    a.aim = aim;
    return a;
}

bool blocked(V3, V3, float& f) {
    f = .5f;
    return true;
}
} // namespace

GK_SIM_TEST(104, "fencer: Apollo's four abilities are cued, Counterspell answers them by default") {
    const uint8_t rule = co::Against::Ultimates | co::Against::Disables | co::Against::TrackedItems |
                         co::Against::Delayed;
    for (const char* id : {"ability_fencer_throwblade", "ability_fencer_riposte", "ability_fencer_lunge",
                           "ability_fencer_ultimate"}) {
        const T::Threat* t = T::by_id(id);
        check(t && t->cued() && t->predictable() && !t->dashable() && t->spell_blockable() &&
                  !t->through_invulnerable() && parry::spell_can(*t) && co::by_rule(*t, rule),
              "cued, blockable, on by default, not for the dash", "%s", id);
    }
    const T::Threat* sigil = T::by_id("ability_fencer_throwblade");
    check(sigil && sigil->does(T::Effect::Slow) && !sigil->does(T::Effect::Disarm) &&
              sigil->delivery == T::Delivery::Aimed && about(sigil->radius, 255.9f, .1f),
          "the sigil slows (no disarm at a DisarmDuration of 0), a sphere along his aim");
    const T::Threat* riposte = T::by_id("ability_fencer_riposte");
    check(riposte && riposte->delivery == T::Delivery::Unit, "Riposte's dash goes at one target");
}

GK_SIM_TEST(104, "fencer: the hit times follow the server's ticks and the data") {
    check(fe::ticks_past(.5f, kTick, true) == 33 && fe::ticks_past(1.5f, kTick, true) == 97,
          "a cast delay ends the first tick past it");
    check(fe::ticks_past(1.1f, kTick, false) == 71 && fe::ticks_past(.25f, kTick, false) == 16,
          "a hold's limits are reached on the tick at or past them");
    check(about(fe::sigil_hit(kTick), 33 * kTick), "the sigil explodes 33 ticks after its mark",
          "%.4f", fe::sigil_hit(kTick));
    check(about(fe::lunge_release_hit(kTick, false), 5 * kTick) && about(fe::lunge_release_hit(kTick, true), 9 * kTick),
          "a stab lands 5 to 9 ticks after the release (the upgraded attack dash last)", "%.4f %.4f",
          fe::lunge_release_hit(kTick, false), fe::lunge_release_hit(kTick, true));
    check(about(fe::lunge_hold_hit(kTick, false), 21 * kTick) && about(fe::lunge_hold_hit(kTick, true), 80 * kTick),
          "from the hold: the shortest hold's stab and the forced release's", "%.4f %.4f",
          fe::lunge_hold_hit(kTick, false), fe::lunge_hold_hit(kTick, true));
    check(about(fe::lunge_dash(kTick), 20 * kTick), "the dash before the hold takes 20 ticks from rest", "%.4f",
          fe::lunge_dash(kTick));
    check(about(fe::ult_release(kTick), 97 * kTick), "the ult's release can come 97 ticks after the windup");
}

GK_SIM_TEST(104, "fencer: the sigil lands where his view puts it, or where it was marked") {
    th::Danger d;
    check(fe::sigil(apollo(), nullptr, .4f, kTick, victim({250, 0, 0}), d) && about(d.earliest, .4f) &&
              d.place == th::Place::Centre && d.sure,
          "in front of him: the hit at the explosion");
    check(fe::sigil(apollo(), nullptr, .4f, kTick, victim({500, 0, 0}), d), "500 units down his aim");
    check(!fe::sigil(apollo(), nullptr, .4f, kTick, victim({600, 0, 0}), d), "600 units down his aim: past it");
    check(fe::sigil(apollo(), nullptr, .4f, kTick, victim({400, 0, 0}), d), "400 units down his aim");
    check(!fe::sigil(apollo({0, 1, 0}), nullptr, .4f, kTick, victim({400, 0, 0}), d), "he looks away");
    const V3 mark{0, 450, 80};
    check(fe::sigil(apollo(), &mark, .4f, kTick, victim({0, 600, 0}), d), "beside him but by the mark");
    check(!fe::sigil(apollo(), nullptr, -.01f, kTick, victim({250, 0, 0}), d), "already gone off");
    d.source = 9;
    fe::sigil(apollo(), nullptr, .45f, kTick, victim({250, 0, 0}), d);
    d.source = 9;
    check(parry::spell_pick(&d, 1, kTick, .8f) < 0, "0.45 s out: not yet, the window centred on it");
    fe::sigil(apollo(), nullptr, .35f, kTick, victim({250, 0, 0}), d);
    d.source = 9;
    check(parry::spell_pick(&d, 1, kTick, .8f) == 0, "0.35 s out: Counterspell now");
}

GK_SIM_TEST(104, "fencer: Riposte's dash is on you when it points at your centre") {
    th::Danger d;
    const V3 at_you{1, 0, 0};
    const bool on = fe::riposte(apollo(), &at_you, 0, kTick, false, nullptr, 0, victim({900, 0, 0}), d);
    check(on && about(d.earliest, (900 - 86.61f) / 3000, .001f), "the hit when it closes to DashRadius at DashSpeed",
          "%.4f", d.earliest);
    const V3 mate{900, 60, 36};
    check(!fe::riposte(apollo(), &at_you, 0, kTick, false, &mate, 1, victim({900, 90, 0}), d),
          "a teammate nearer its line: theirs");
    check(!fe::riposte(apollo(), nullptr, 0, kTick, false, nullptr, 0, victim({900, 0, 0}), d),
          "no direction and no target: nothing");
    const V3 away{0, 1, 0};
    check(!fe::riposte(apollo(), &away, 0, kTick, false, nullptr, 0, victim({900, 0, 0}), d), "aimed elsewhere");
    check(fe::riposte(apollo(), nullptr, .2f, kTick, true, nullptr, 0, victim({900, 0, 0}), d) && d.selected &&
              about(d.earliest, .2f + (900 - 86.61f) / 3000, .001f),
          "the server's target: the dash's start plus its flight");
    check(!fe::riposte(apollo(), nullptr, 0, kTick, true, nullptr, 0, victim({1600, 0, 0}), d), "past its range");
}

GK_SIM_TEST(104, "fencer: the stab reaches along his aim, the window ending on the forced release") {
    th::Danger d;
    check(fe::lunge(apollo(), .2f, .9f, th::Place::Latest, victim({600, 0, 0}), d) && d.place == th::Place::Latest,
          "600 units down his aim");
    check(!fe::lunge(apollo(), .2f, .9f, th::Place::Latest, victim({900, 0, 0}), d), "past the attack dash and the slash");
    check(!fe::lunge(apollo({0, 1, 0}), .2f, .9f, th::Place::Latest, victim({600, 0, 0}), d), "he aims elsewhere");
    fe::lunge(apollo(), .2f, .9f, th::Place::Latest, victim({600, 0, 0}), d);
    d.source = 9;
    check(parry::spell_pick(&d, 1, kTick, .8f) < 0 && parry::spell_takes(d, kTick, .8f),
          "the latest past the window: wait, then take it");
    fe::lunge(apollo(), -.1f, .78f, th::Place::Latest, victim({600, 0, 0}), d);
    d.source = 9;
    check(parry::spell_pick(&d, 1, kTick, .8f) == 0, "the window now ends on the latest, the earliest past");
}

GK_SIM_TEST(104, "fencer: the ult's path, and the window opening as its earliest release can hit") {
    th::Danger d;
    // The dash runs from the feet toward 1378 units along the aim from the eye.
    const bool ahead = fe::ultimate(apollo(), 1, kTick, nullptr, victim({800, 0, 0}), d);
    check(ahead && about(d.earliest, 1 + 5 * kTick) && d.place == th::Place::Earliest,
          "800 units ahead: the release plus the ticks to reach you", "%.4f", d.earliest);
    check(fe::ultimate(apollo(), 1, kTick, nullptr, victim({200, 0, 0}), d) && about(d.earliest, 1 + kTick),
          "within its radius: the first think after the release");
    check(!fe::ultimate(apollo(), 1, kTick, nullptr, victim({-300, 0, 0}), d), "behind him");
    check(!fe::ultimate(apollo(), 1, kTick, nullptr, victim({500, 400, 0}), d), "off the path");
    check(!fe::ultimate(apollo(), 1, kTick, nullptr, victim({1500, 0, 0}), d), "past the reach");
    check(!fe::ultimate(apollo(), 1, kTick, blocked, victim({800, 0, 0}), d), "a wall between");
    fe::ultimate(apollo(), .1f, kTick, nullptr, victim({200, 0, 0}), d);
    d.source = 9;
    check(parry::spell_pick(&d, 1, kTick, .8f) < 0 && parry::spell_takes(d, kTick, .8f), "the earliest well off: wait");
    fe::ultimate(apollo(), 0, kTick, nullptr, victim({200, 0, 0}), d);
    d.source = 9;
    check(parry::spell_pick(&d, 1, kTick, .8f) == 0, "two ticks before the earliest: Counterspell");
    fe::ultimate(apollo(), -1, kTick, nullptr, victim({200, 0, 0}), d);
    d.source = 9;
    check(parry::spell_pick(&d, 1, kTick, .8f) == 0, "still holding past it: at once");
    check(about(parry::spell_latest(d, kTick, .8f), kTick), "the window covers the moment it opens");
}
