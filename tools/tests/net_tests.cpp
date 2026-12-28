// game/net, game/lagcomp's rules rebuilt from the client, and the dodge's
// shared parts: what unstoppable refuses, a homing projectile's heading,
// the age of what the client sees, the ledger and the result of a press.
#include "features/combat/counter.h"
#include "features/combat/guards.h"
#include "features/combat/threats.h"
#include "features/dodge/ledger.h"
#include "features/dodge/outcome.h"
#include "game/command.h"
#include "game/lagcomp.h"
#include "game/net.h"
#include "tools/tests/test.h"
#include "tools/tests/simulation_inputs.h"
#include <cmath>
#include <cstring>
#include <limits>

using namespace gk;
using namespace gk::test;
namespace net = gk::game::net;
namespace lc = gk::game::lagcomp;
namespace th = gk::combat::threats;
namespace co = gk::combat::counter;
namespace gd = gk::combat::guards;
namespace T = gk::game::threats;
namespace oc = gk::dodge::outcome;

namespace {

GK_SIM_TEST(104, "net: clock estimates stay inside one continuous sampling window") {
    net::Sample s[8];
    commands(s, 8);
    for (int i = 1; i < 8; ++i) s[i].sim = 0;
    check(net::from(s, 8, 7 / 64.).known, "the oldest in-window tick is included");
    check(!net::from(s, 8, 6 / 64.).known, "a stale rate alone cannot establish a clock");
    for (double bad : {double(NAN), double(INFINITY), -1.}) {
        commands(s, 8);
        check(!net::from(s, 8, bad).known, "invalid clock window");
        s[7].at = bad;
        check(!net::from(s, 8).known, "unusable latest timestamp");
    }
    commands(s, 8);
    s[7].tick = 0;
    check(!net::from(s, 8).known, "no latest tick");
    commands(s, 8);
    s[7].at = 0;
    s[7].acked = 0;
    check(!net::from(s, 8).known, "a clock reset cuts off old acknowledgements");
    commands(s, 8);
    s[7].number = 1;
    s[7].acked = 0;
    check(!net::from(s, 8).known, "a new sequence cannot borrow the previous round trip");
    commands(s, 8);
    s[7].acked = 0;
    s[6].at = NAN;
    check(!net::from(s, 8).known, "a corrupt timestamp breaks continuity");
    commands(s, 8);
    s[7].number = 0xffffffffu;
    s[7].acked = 1;
    check(!net::from(s + 7, 1).known, "a very large command gap cannot look like a short trip");
    commands(s, 8);
    s[7].tick = std::numeric_limits<int>::max();
    check(!net::from(s, 8).known, "command lead must fit in the game tick type");
    commands(s, 8);
    check(net::from(s, 8).known, "a clean window recovers");
}

GK_SIM_TEST(104, "net: the clock from the client's own readings") {
    net::Sample s[64];
    const int n = commands(s, 64);
    const net::Clock c = net::from(s, n);
    check(c.known, "known", "%s", c.why);
    check(std::fabs(c.interval - 1 / 64.f) < 1e-7f, "64 ticks a second", "%f", c.interval);
    check(c.lead == 7, "the prediction's lead, not the snapshot's", "%d", c.lead);
    check(c.in_flight == 7, "the server's commands in flight, not prediction's", "%d", c.in_flight);
    check(c.runs_at() == s[n - 1].tick + 7, "the newest command runs 7 ticks after its client tick");
    check(std::fabs(c.round_trip() - 7 / 64.f) < 1e-6f, "round trip", "%f", c.round_trip());

    // A spike older than the window is forgotten.
    net::Sample t[64];
    commands(t, 64);
    t[0].tick_base = t[0].tick + 20;
    check(net::from(t, 64, .5).lead == 7, "a spike a second old: gone");
    check(net::from(t, 64, 2).lead == 20, "inside the window: the most");

    net::Sample u[8];
    commands(u, 8);
    for (net::Sample& x : u) x.acked = 0;
    check(!net::from(u, 8).known, "no acks: unknown");
    for (net::Sample& x : u) { x.acked = x.number - 1; x.sim = 0; }
    check(!net::from(u, 8).known, "no simulation time: no tick length");
    check(!net::from(nullptr, 0).known, "nothing: unknown");
}

GK_SIM_TEST(104, "lagcomp: the lerp the server works out, and the rules from the client") {
    check(lc::lerp_from(false, 2, 1, 2, 64, 10, 64) == 0, "no interpolation: no lerp");
    check(std::fabs(lc::lerp_from(true, 0, 1, 2, 0, 10, 64) - 1 / 10.f) < 1e-6f,
          "settings not sent: the least ratio over the least rate");
    check(std::fabs(lc::lerp_from(true, 2, 1, 2, 64, 10, 64) - 2 / 64.f) < 1e-6f, "ratio 2 at 64: two ticks");
    check(std::fabs(lc::lerp_from(true, 5, 1, 2, 128, 10, 64) - 2 / 64.f) < 1e-6f, "both clamped");
    check(lc::lerp_from(true, 1, 1, 2, 0, 0, 0) < 0, "no rate: unknown");

    const lc::Rules r = lc::from_client(5000, 5000, 7, 1 / 64.f, .2f, 1, 1 / 64.f);
    check(r.known && !r.from_server, "known, rebuilt from the client", "%s", r.why);
    check(r.behind == 7, "the newest command is its lead behind", "%d", r.behind);
    check(lc::deepest(r) == 3, "200 ms less 7 ticks less a 2-tick margin", "%d", lc::deepest(r));
    check(lc::from_client(4998, 5000, 7, 1 / 64.f, .2f, 1, 0).behind == 9, "an older command: further behind");
    check(!lc::from_client(5000, 5000, 7, 1 / 64.f, -1, 1, 0).known, "no window: unknown");
    check(!lc::from_client(5000, 5000, 7, 0, .2f, 1, 0).known, "no clock: unknown");
    check(!lc::from_client(5000, 5000, 7, 1 / 64.f, .2f, 1, -1).known, "no lerp: unknown");
    check(!lc::from_client(5000, 5000, 20, 1 / 64.f, .2f, 1, 0).known, "lead past the window: unknown");
}

GK_SIM_TEST(111, "counter: what unstoppable refuses, by the server's prevent check") {
    const T::Threat* relic = T::by_id("upgrade_glitch");
    const T::Threat* lift = T::by_id("citadel_ability_psychic_lift");
    const T::Threat* hex = T::by_id("ability_magician_animalhexarea");
    if (!relic || !lift || !hex) return skip("the table lacks Cursed Relic, Telekinesis or Rabbit Hex");
    check(!co::unstoppable_stops(*relic), "Cursed Relic's silence and disarm land through unstoppable");
    check(!co::stops(*relic, co::Grant::Unstoppable), "so unstoppable alone doesn't answer it");
    check(co::stops(*relic, co::Grant::Invulnerable), "invulnerability does");
    check(co::unstoppable_stops(*lift), "a lift: refused");
    check(!co::unstoppable_stops(*hex), "the rabbit hex lands through unstoppable");

    const gd::Guard* qe = gd::find("citadel_ability_void_sphere");
    if (!qe) return skip("no Quantum Entanglement guard");
    check(qe->grants == (co::Grant::Invulnerable | co::Grant::Unstoppable | co::Grant::OutOfGame),
          "Quantum Entanglement: invulnerable, unstoppable, out of game");
    check(co::stops(*relic, qe->grants) && co::stops(*hex, qe->grants), "and stops both");
}

GK_SIM_TEST(111, "threats: a homing projectile's heading names its victim") {
    const float on_you[] = {2, 3, 1.5f, 40, 2.5f};      // one glitched sample
    const float mate_far[] = {30, 31, 29, 60, 30};
    const float mate_near[] = {5, 6, 4, 50, 5};
    const float none[] = {-1, -1, -1, -1, -1};
    check(th::heading_on(on_you, mate_far, 5), "on you, a teammate well off: you");
    check(!th::heading_on(on_you, mate_near, 5), "a teammate in the same line: not sure");
    check(th::heading_on(on_you, none, 5), "no teammates: you");
    check(th::heading_on(on_you, mate_far, 1), "the first step alone: you");
    const float glitch[] = {40}, glitch_mate[] = {60};
    check(!th::heading_on(glitch, glitch_mate, 1), "one sample far off you: not you");
    check(!th::heading_on(on_you, mate_near, 1), "one sample, a teammate in the same line: not sure");
    const float off_you[] = {25, 24, 26};
    check(!th::heading_on(off_you, none, 3), "heading 25 degrees off: not you");
    const float unread[] = {-1, -1, -1};
    check(!th::heading_on(unread, none, 3), "nothing read: not you");
    // A hex that hit you, with a teammate 11 degrees off, as a match logged
    // it: the first move names you; close in, your sidestep turns its line
    // further off you than the teammate's (the scan keeps the first verdict).
    const float hex_you[] = {2.5f, 2.9f, 3.7f, 4.4f, 5.4f, 6.2f, 7.8f, 8.7f};
    const float hex_mate[] = {11.5f, 11, 11, 10.8f, 10.5f, 10.7f, 11, 11.1f};
    check(th::heading_on(hex_you, hex_mate, 1), "its first move names you");
    check(!th::heading_on(hex_you, hex_mate, 8), "eight samples in, the same rule lets go");
}

GK_SIM_TEST(111, "threats: a projectile seen late is flown forward by its age") {
    th::Victim v;
    v.handle = 7;
    v.body.radius = 16;
    v.body.high = 72;
    v.path.n = combat::Track::kMax;
    for (int i = 0; i < v.path.n; ++i) v.path.p[i] = {1000, 0, 0};
    th::Flying f;
    f.at = {0, 0, 40};
    f.velocity = {2000, 0, 0};
    f.radius = 10;
    f.life = 2;
    th::Danger now_d, late_d;
    check(th::from_projectile(nullptr, f, v, now_d), "seen now: lands");
    f.age = .1f;
    check(th::from_projectile(nullptr, f, v, late_d), "seen 0.1 s ago: lands");
    check(std::fabs((now_d.earliest - late_d.earliest) - .1f) < .01f, "0.1 s sooner", "%.3f vs %.3f", now_d.earliest,
          late_d.earliest);
    f.age = .6f;
    th::Danger gone;
    check(!th::from_projectile(nullptr, f, v, gone) || gone.earliest <= .01f, "older than its flight: landing now or past");
}

GK_SIM_TEST(111, "dodge: the ledger keeps one answer per danger") {
    dodge::Ledger l;
    th::Danger d{};
    d.attacker = 0x55;
    d.threat = T::by_id("upgrade_glitch");
    d.latest = .4f;
    if (!d.threat) return skip("no Cursed Relic in the table");
    check(!l.taken(d, dodge::kByDash, 10), "nobody yet");
    l.answer(d, 2, 10);
    int who = 0;
    check(l.taken(d, dodge::kByDash, 10.1, &who) && who == 2, "the dash leaves it to guard 2");
    check(!l.taken(d, 2, 10.1), "guard 2 itself isn't blocked");
    check(!l.taken(d, dodge::kByDash, 10.8), "after it can no longer land: free");
    th::Danger other = d;
    other.attacker = 0x66;
    check(!l.taken(other, dodge::kByDash, 10.1), "another attacker's: free");
    l.answer(d, dodge::kByDash, 20);
    l.take_back(dodge::kByDash, 20);
    check(!l.taken(d, 1, 20.1), "a press that didn't happen: taken back");
    d.source = 12;
    l.answer(d, dodge::kBySpell, 21);
    check(l.taken(d, 1, 21.1), "another defense leaves the parried shot alone");
    ++d.source;
    check(!l.taken(d, 1, 21.1), "a second shot from the same ability remains eligible");
}

GK_SIM_TEST(111, "dodge: a result names measured travel, not the requested direction") {
    th::Danger d{};
    d.threat = T::by_id("ability_sleep_dagger");
    d.earliest = d.latest = .2f;
    auto w = oc::start(d, 7, 100, .1f, .7f, "Dash right", "a shot", true, 90);
    oc::states(w, 0, nullptr, false, true, 100.02f);
    oc::motion(w, {100, 0, 0}, 100.02f);
    oc::motion(w, {99, 2, 50}, 100.04f);
    char line[320];
    oc::verdict(w, line, sizeof line);
    check(!strcmp(w.by, "Dash") && strstr(line, "direction unknown"), "jitter cannot confirm the requested side");
    auto stopped = w;
    oc::motion(stopped, {0, 0, 0}, 100.4f);
    check(stopped.way < 0, "late movement cannot name a blocked dash");
    auto hit = w;
    oc::damage(hit, 7, d.threat->token, 86, 100.05f);
    oc::motion(hit, {0, 0, 0}, 100.1f);
    check(hit.way < 0 && oc::result(hit) == oc::Result::Failed, "knockback after a hit stays out");
    oc::motion(w, {40, 60, 0}, 100.1f);
    oc::motion(w, {200, 0, 0}, 100.15f);
    check(!strcmp(w.by, "Dash forward left"), "forward left relative to the original view, even after a turn");
    oc::damage(w, 7, d.threat->token, 86, 100.2f);
    oc::verdict(w, line, sizeof line);
    check(strstr(line, "Dash forward left") && strstr(line, "failed, hit, 86 damage") && !strstr(line, "right"),
          "a hit overrides a started dash and the notice keeps the measured direction", "%s", line);
}

GK_SIM_TEST(111, "dodge: a press's result from reports and states") {
    th::Danger d{};
    d.threat = T::by_id("ability_punkgoat_tether");
    if (!d.threat) return skip("no Chain Gang in the table");
    d.earliest = d.latest = .2f;
    oc::Watch w = oc::start(d, 81, 100, .12f, .7f, "Dash right", "Billy's Chain Gang", true);
    char line[256];
    oc::verdict(w, line, sizeof line);
    check(strstr(line, "unconfirmed") != nullptr, "an unseen press is not a success");
    check(w.lands == 100.2f, "lands 0.2 s after the press");
    check(!oc::damage(w, 80, d.threat->token, 50, 100.25f), "another attacker's report: not it");
    check(!oc::damage(w, 81, 0x1234, 50, 100.25f), "another ability's: not it");
    oc::states(w, 0, nullptr, false, true, 100.05f);
    check(w.went && std::fabs(w.went_at - 100.05f) < 1e-4f, "the dash seen going");
    oc::verdict(w, line, sizeof line);
    check(strstr(line, "clear") && strstr(line, "dashed 50 ms"), "clear", "%s", line);
    check(oc::damage(w, 81, d.threat->token, 120, 100.3f), "its own report: a hit");
    oc::verdict(w, line, sizeof line);
    check(oc::result(w) == oc::Result::Failed && strstr(line, "failed, hit, 120 damage") != nullptr,
          "landing after a dash still fails", "%s", line);
    d.threat = T::by_id("ability_sleep_dagger");
    d.earliest = d.latest = .09f;
    auto air = oc::start(d, 90, 0, .1f, .5f, "Dash right", "Haze's Sleep Dagger", true);
    oc::states(air, 0, nullptr, false, true, .015f);
    check(!oc::damage(air, 90, d.threat->token, 0, .18f), "a zero damage report alone does not establish a hit");
    auto shield = air;
    check(oc::damage(shield, 90, d.threat->token, 0, .18f, 75.5f) && oc::result(shield) == oc::Result::Failed,
          "a barrier took the hit");
    check(!oc::damage(air, 90, d.threat->token, 76, air.until + .01f), "outside the observation window");
    check(oc::damage(air, 90, d.threat->token, 76, .18f), "dagger after an air dash");
    oc::states(air, T::Effect::Sleep, "asleep", false, false, .216f);
    oc::verdict(air, line, sizeof line);
    check(strstr(line, "failed, hit, 76 damage") && strstr(line, "asleep"), "damage and sleep override movement", "%s", line);
    check(!oc::over(w, 100.5f) && oc::over(w, 101.2f), "over once it can't land and its report can't come");

    // A stun during the window carries no source attribution.
    th::Danger s{};
    s.threat = T::by_id("citadel_ability_psychic_lift");
    if (!s.threat) return skip("no Telekinesis in the table");
    s.earliest = s.latest = .3f;
    oc::Watch g = oc::start(s, 9, 50, .1f, 1.43f, "Quantum Entanglement", "Wraith's Telekinesis");
    oc::states(g, 0, nullptr, true, false, 50.11f);
    oc::states(g, 0, nullptr, false, false, 51.55f);
    oc::verdict(g, line, sizeof line);
    check(strstr(line, "clear") && strstr(line, "covered 110 ms after the press for 1.44 s"), "covered", "%s", line);
    oc::states(g, T::Effect::Stun, "stunned", false, false, 50.32f);
    oc::verdict(g, line, sizeof line);
    check(oc::result(g) == oc::Result::Unconfirmed && strstr(line, "unconfirmed, stunned") != nullptr,
          "overlapping disables cannot identify the hit", "%s", line);
}

GK_SIM_TEST(104, "command: a shot held back gets its press back when the hold ends") {
    namespace cm = gk::game::command;
    bool held = false;
    check(!cm::press_after_hold(held, false, true), "no hold: the game's own press stands");
    check(!cm::press_after_hold(held, true, false) && held, "held back: remembered");
    check(!cm::press_after_hold(held, true, false) && held, "still held");
    check(cm::press_after_hold(held, false, true) && !held, "the hold ends with the key down: pressed again");
    check(!cm::press_after_hold(held, false, true), "only once");
    cm::press_after_hold(held, true, false);
    check(!cm::press_after_hold(held, false, false) && !held, "let go during the hold: nothing to give back");
    check(!cm::press_after_hold(held, false, true), "and a later shot is yours");
}

} // namespace
