// features/combat/incoming and features/parry/logic: which melee will
// connect and when, and when the parry is pressed.
#include "features/combat/incoming.h"
#include "features/parry/logic.h"
#include "features/parry/heard.h"
#include "features/parry/lunge.h"
#include "game/items.h"
#include "game/particles.h"
#include "game/sounds.h"
#include "tools/tests/test.h"
#include "tools/tests/fake_los.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>

using namespace gk;
using namespace gk::test;
namespace inc = gk::combat::incoming;
namespace M = gk::game::melee;
using gk::parry::Act;

GK_SIM_TEST(106, "parry: Death Slam replays keep channel, grab, throw and impact separate") {
    // Caster sounds and first matching victim impact in four recordings.
    // Ticks from the channel sound. A missing observation is -1.
    std::ifstream casts(GK_SOURCE_DIR "/tools/tests/death_slam.csv");
    std::string line;
    if (!std::getline(casts, line)) return check(false, "recorded intervals available");
    const auto* slam = game::threats::by_id("citadel_ability_lash_ultimate");
    const auto* item = game::items::by_name("upgrade_counterspell");
    float duration = 0;
    const bool found = slam && item && game::items::property(*item, "SpellParryDuration", duration);
    check(found, "ability and item timing available");
    if (!found) return;
    int first = 1000, last = 0, grabs = 0, throws = 0, impacts = 0, outside = 0, misses = 0, total = 0;
    while (std::getline(casts, line)) {
        int grab, release, impact, end, miss, victims, damage;
        ++total;
        if (std::sscanf(line.c_str(), "%d,%d,%d,%d,%d,%d,%d", &grab, &release, &impact, &end,
                        &miss, &victims, &damage) != 7)
            return check(false, "valid timing row", "cast %d", total);
        if (grab < 0) {
            misses += miss >= 0;
            if (release >= 0 || impact >= 0 || end >= 0 || victims || damage) ++outside;
            continue;
        }
        ++grabs;
        if (grab < first) first = grab;
        if (grab > last) last = grab;
        if (grab < std::ceil(slam->lock * 64) || grab > std::ceil(slam->channel * 64) || miss >= 0) ++outside;
        if (release < 0) continue;
        throws += release - grab == 64;
        impacts += impact > release && end >= impact && victims > 0 && damage > 0;
    }
    check(total == 29 && grabs == 23 && misses == 5, "missing outcomes are distinct from confirmed misses");
    check(!outside && first == 45 && last == 100, "grab times span the channel after the minimum lock");
    check(throws == 22 && impacts == 21, "a throw and a landing need their own observations");
    check(last - first > duration * 64, "one fixed window cannot cover all recorded grabs");
    check(std::ceil(64 * slam->delay) == 20 && std::ceil(64 * slam->channel) == 148,
          "cast delay precedes the channel and the full search ends separately");
}

GK_SIM_TEST(106, "parry: Death Slam is a channel, outside the single-impact responses") {
    combat::threats::Danger d{};
    d.threat = game::threats::by_id("citadel_ability_lash_ultimate");
    d.stage = combat::threats::Stage::Casting;
    d.selected = true;
    d.earliest = d.latest = .25f;
    check(d.threat && !d.threat->sidesteppable(), "Death Slam is outside the straight projectile dash list");
    check(parry::spell_pick(&d, 1, 1.f / 64, .8f) < 0, "a Death Slam lock does not trigger Counterspell");
}

GK_SIM_TEST(106, "parry: Counterspell follows the anvil on the victim until the drop") {
    const auto* item = game::threats::by_id("upgrade_target_stun");
    const auto* counter = game::items::by_name("upgrade_counterspell");
    float window = 0;
    if (!item || !counter || !game::items::property(*counter, "SpellParryDuration", window))
        return check(false, "both item records available");
    check(item->delay == .1f && item->after == 2 && window == .8f, "cast, delay and parry window are distinct");
    combat::threats::Danger cast{};
    cast.threat = item;
    cast.selected = true;
    cast.earliest = cast.latest = item->delay;
    check(!item->dashable() && parry::spell_pick(&cast, 1, 1.f/64, window) < 0, "no response on the cast");
    const game::modifiers::DelayedStun timer{42, item->token, 10, item->after};
    for (int rate : {32, 64, 128}) {
        const float tick = 1.f / rate;
        parry::Pending answered{};
        int presses = 0;
        for (int i = 0; i <= 2 * rate; ++i) {
            const float clock = 10 + i * tick;
            const auto drop = parry::knockdown(1, &timer, 1, clock, tick);
            if (!drop.due(tick, window, answered)) continue;
            check(drop.left <= window / 2 && drop.left + tick > window / 2, "first tick inside midpoint");
            check(parry::spell_state(true, false, false, false, true, clock, 0, 0, window, drop.left, tick) ==
                  parry::SpellState::Ready, "a ready parry covers the drop");
            answered = drop;
            ++presses;
        }
        check(presses == 1, "one press per application despite repeated samples", "%d Hz", rate);
    }
}

GK_SIM_TEST(106, "parry: Knockdown needs a current timer and enough time to act") {
    const auto* item = game::threats::by_id("upgrade_target_stun");
    if (!item) return check(false, "Knockdown available");
    constexpr float tick = 1.f / 64;
    game::modifiers::DelayedStun timers[] = {{21, item->token, 10.25f, 2}, {22, item->token, 10, 2}};
    const auto next = [&](int n, float clock = 11.75f) { return parry::knockdown(1, timers, n, clock, tick); };
    const auto first = next(2);
    check(first.serial == 22 && first.left == .25f, "earliest of two anvils");
    check(!first.due(tick, .4f, {}) && first.due(tick, .5f, {}), "use current window");
    check(!first.due(tick, .8f, first), "no duplicate press");
    check(!next(0).serial && !next(-1).serial, "dispel and missing list leave no pending press");
    check(next(2, 12).serial == 21, "expired first anvil leaves the second");
    check(next(2, 12 - tick).due(tick, .8f, {}), "one full tick left");
    check(!next(2, 12 - tick / 2).due(tick, .4f, {}), "too late for the first and too early for the second");
    check(!next(2, 9).serial && !next(2, NAN).serial && !next(2, 13).serial, "future, unknown and expired");
    timers[0].ability = 0;
    check(!next(1).serial, "another source cannot trigger a parry");
    timers[0] = timers[1];
    timers[0].duration = NAN;
    check(!next(1).serial, "unreadable delay");
    timers[0].duration = .5f;
    check(!next(1, 10.25f).serial, "stun length is not the countdown");
    timers[0].duration = 2;
    timers[0].applied += tick;
    check(next(1).due(tick, .8f, first), "reapplication has a new deadline");
    check(!parry::knockdown(0, timers, 1, 11.75f, tick).serial, "missing victim");
}

GK_SIM_TEST(106, "parry: Hotel Guest's checkout is pressed for once, its hit in the window's middle") {
    constexpr float window = .8f;
    for (int rate : {32, 64, 128}) {
        const float tick = 1.f / rate;
        const game::modifiers::Checkout stay{77, 0x123, 20, 6.5f};
        parry::Pending answered{};
        int presses = 0;
        for (int i = 0; i <= 7 * rate; ++i) {
            const float clock = 20 + i * tick;
            const auto hit = parry::checkout(1, stay, clock, tick);
            if (!hit.due(tick, window, answered)) continue;
            check(hit.left <= window / 2 && hit.left + tick > window / 2, "first tick inside midpoint", "%d Hz", rate);
            check(parry::spell_state(true, false, false, false, true, clock, 0, 0, window, hit.left, tick) ==
                  parry::SpellState::Ready, "a ready parry covers the hit");
            answered = hit;
            ++presses;
        }
        check(presses == 1, "one press per stay", "%d Hz", rate);
    }
    constexpr float tick = 1.f / 64;
    game::modifiers::Checkout stay{77, 0x123, 20, 6.5f};
    check(parry::checkout(1, stay, 26, tick).left == .5f, "left: the timer's own length");
    check(!parry::checkout(1, stay, 26.5f, tick).serial, "over");
    check(!parry::checkout(1, stay, 26.5f - tick / 2, tick).serial, "less than a tick left");
    check(!parry::checkout(1, stay, 19, tick).serial, "applied after now");
    check(!parry::checkout(1, stay, NAN, tick).serial, "unknown clock");
    check(!parry::checkout(0, stay, 26, tick).serial, "missing victim");
    check(!parry::checkout(1, {}, 26, tick).serial, "no timer");
    stay.duration = NAN;
    check(!parry::checkout(1, stay, 26, tick).serial, "unreadable length");
    stay.duration = 6.5f;
    const auto first = parry::checkout(1, stay, 26.25f, tick);
    check(first.due(tick, window, {}) && !first.due(tick, window, first), "no duplicate press");
    stay.applied = 30;
    check(parry::checkout(1, stay, 36.25f, tick).due(tick, window, first), "a new stay is pressed for again");
}

GK_SIM_TEST(106, "parry: Naptime is pressed for once a channel, its end in the window's middle") {
    constexpr float window = .8f, length = 1.9f;
    for (int rate : {32, 64, 128}) {
        const float tick = 1.f / rate;
        for (bool estimated : {false, true}) {
            parry::Pending answered{};
            int presses = 0;
            for (int i = 0; i <= 3 * rate; ++i) {
                const float clock = 20 + i * tick;
                // From the gaze particle, the start moves a little each command.
                const float start = 20 + (estimated ? (i % 3 - 1) * .004f : 0.f);
                const auto nap = parry::naptime(1, true, 0x77, start, length, clock, tick, answered);
                if (!nap.due(tick, window, answered)) continue;
                check(nap.left <= window / 2 && nap.left + tick + .005f > window / 2, "first tick inside midpoint",
                      "%d Hz%s", rate, estimated ? ", estimated start" : "");
                answered = nap;
                ++presses;
            }
            check(presses == 1, "one press per channel", "%d Hz%s", rate, estimated ? ", estimated start" : "");
        }
    }
    constexpr float tick = 1.f / 64;
    auto at = [&](float clock, bool gazed = true, float start = 20, float len = 1.9f, uint32_t caster = 0x77,
                  uint32_t pawn = 1) { return parry::naptime(pawn, gazed, caster, start, len, clock, tick, {}); };
    check(std::fabs(at(21.5f).left - .4f) < 1e-4f, "left: start plus the channel's length");
    check(!at(21.5f, false).serial, "the gaze doesn't hold us");
    check(at(21.8f).due(tick, window, {}), "a gaze found late still gets a press with a tick left");
    check(!at(21.9f).serial && !at(21.9f - tick / 2).serial, "over, or less than a tick left");
    check(!at(19.5f).serial, "the channel starts after now");
    check(!at(21.5f, true, NAN).serial && !at(NAN).serial, "unknown start or clock");
    check(!at(21.5f, true, 20, 0).serial && !at(21.5f, true, 20, NAN).serial && !at(21.5f, true, 20, 40).serial,
          "no channel length");
    check(!at(21.5f, true, 20, length, 0).serial && !at(21.5f, true, 20, length, 0x77, 0).serial,
          "missing caster or victim");
    check(std::fabs(at(22, true, 20, 2.28f).left - .28f) < 1e-4f, "a longer channel with Rem's items");
    const auto first = at(21.5f);
    check(!parry::naptime(1, true, 0x77, 20.02f, length, 21.52f, tick, first).serial, "the same channel, estimated anew");
    check(parry::naptime(1, true, 0x78, 20, length, 21.5f, tick, first).due(tick, window, first),
          "another Rem's channel is pressed for");
    check(parry::naptime(1, true, 0x77, 165, length, 166.5f, tick, first).due(tick, window, first),
          "the next channel is pressed for again");
}

GK_SIM_TEST(106, "parry: Counterspell uses confirmed single impacts inside the window") {
    using State = parry::SpellState;
    auto state = [](bool owned, bool cooling, bool disabled, bool immune, bool ready, float end, float start = 0) {
        return parry::spell_state(owned, cooling, disabled, immune, ready, 10, start, end, .8f, .3f, 1.f/64);
    };
    check(state(true, false, false, false, true, 10) == State::Ready, "both available");
    check(state(false, false, false, false, true, 0) == State::Unavailable, "not bought");
    check(state(true, true, false, false, true, 0) == State::Unavailable, "item on cooldown");
    check(state(true, false, true, false, true, 0) == State::Unavailable, "item disabled");
    check(state(true, false, false, true, true, 0) == State::Unavailable, "already protected");
    check(state(true, false, false, false, false, 0) == State::Unavailable, "cast refused");
    check(state(true, false, false, false, true, 11) == State::Unavailable, "parry on cooldown");
    check(state(true, false, false, false, false, 11, 9.9f) == State::Covered, "no second response while covered");
    namespace th = combat::threats;
    th::Danger d[2]{};
    d[0].threat = game::threats::by_id("upgrade_glitch");
    d[0].earliest = d[0].latest = .2f;
    const auto pick = [&] { return parry::spell_pick(d, 2, 1.f/64, .8f); };
    check(pick() < 0, "no blind parry on an item windup");
    d[0].stage = th::Stage::Flying;
    check(pick() < 0, "missing item lock");
    d[0].selected = true;
    check(pick() == 0, "Cursed Relic in flight");
    d[0].earliest = d[0].latest = .6f;
    check(pick() < 0, "a tracked item 0.6 s out waits: a chase can land after a window opened now");
    d[0].earliest = d[0].latest = .3f;
    check(pick() < 0, "and still at 0.3 s: its flight is foreseen at its soonest");
    d[0].earliest = d[0].latest = .8f * parry::kSpellPlaceTracked;
    check(pick() == 0, "pressed with its hit a third into the window, more of it after");
    d[0].earliest = d[0].latest = .2f;
    for (const char* id : {"upgrade_glitch", "upgrade_withering_whip", "upgrade_greater_withering_whip",
                           "upgrade_containment", "upgrade_focus_lens", "upgrade_rupture", "upgrade_spirit_sap"}) {
        d[0].threat = game::threats::by_id(id);
        check(pick() == 0, "selected item inside the spell window", "%s", id);
        d[0].selected = false;
        check(pick() < 0, "ignore unconfirmed victim", "%s", id);
        d[0].selected = true;
    }
    d[1].threat = game::threats::by_id("citadel_ability_psychic_lift");
    d[1].earliest = d[1].latest = .15f;
    check(pick() == 0, "unconfirmed lift cannot displace the item");
    d[1].selected = true;
    check(pick() == 1, "earlier lift wins");
    d[1].latest = .9f;
    d[0].threat = game::threats::by_id("upgrade_mystical_piano");
    check(pick() < 0, "no delayed zone or impact outlasting the window");
    d[0].threat = game::threats::by_id("ability_sleep_dagger");
    d[0].line = d[0].sure = true;
    check(pick() == 0, "flying Sleep Dagger");
    d[0].threat = game::threats::by_id("citadel_ability_hook");
    check(pick() == 0, "in-flight hook");
    d[0].sure = false;
    check(pick() < 0, "uncertain hook");
    check(parry::spell_pick(d, 2, 0, .8f) < 0, "missing tick");
    d[0].sure = true;
    d[0].latest = d[0].earliest - .01f;
    check(pick() < 0, "a reversed contact window cannot qualify");
    d[0].latest = NAN;
    check(pick() < 0, "missing end of the contact window");
}

namespace {
constexpr float kTick = 1 / 64.f;
constexpr uint32_t kMe = 0x1234, kHim = 0x5678;

// A straight path from `from` at `vel` units/s for `seconds`.
combat::Track line(V3 from, V3 vel, float seconds = 1.5f) {
    combat::Track t;
    t.dt = kTick;
    t.n = (int)(seconds / t.dt) + 1;
    for (int i = 0; i < t.n; ++i) t.p[i] = from + vel * (i * t.dt);
    return t;
}

// A light dash by `kHim` at the origin, facing +x, its state started
// `elapsed` ago; the server's clock at 100.
inc::Swing dash(float elapsed, V3 target, V3 attacker_vel = {}, V3 target_vel = {}) {
    inc::Swing c;
    M::Swing& s = c.swing;
    s.known = true;
    s.pawn = kHim;
    s.now = 100;
    s.phase = M::Phase::Dashing;
    s.kind = M::Kind::Light;
    s.state_start = s.dash_start = 100 - elapsed;
    s.attack = {true, false, true, false, false, false, .3f, 0};
    s.min_dash = .05f;
    s.collision = 50;
    s.reach = 5 / .0254f;   // MeleeAttackLength 5m
    s.half_angle = 30;
    s.facing = {0, 0, 0};
    c.attacker = line({0, 0, 0}, attacker_vel);
    c.target = line(target, target_vel);
    s.attack.cone = 48;
    c.delay_max = .16f;
    return c;
}

inc::Body me() {
    inc::Body b;
    b.handle = kMe;
    return b;
}

bool near(float a, float b, float eps = .02f) { return std::fabs(a - b) <= eps; }
} // namespace

GK_SIM_TEST(103, "incoming: both the sphere and the trace frustum must touch our bounds") {
    const auto hit = [](V3 feet, float pitch = 0, float range = 196.85f) {
        return inc::overlaps({0, 0, 36}, {pitch, 0, 0}, range, 30, 48, feet, me());
    };
    check(hit({212, 0, 0}) && !hit({213, 0, 0}), "nearest hull face crosses five metres");
    check(hit({66, 0, 0}, 0, 50) && !hit({67, 0, 0}, 0, 50), "contact adds no attacker radius");
    check(hit({20, 60, 0}) && !hit({20, 80, 0}), "wide near ring, even at close range");
    check(!hit({-17, 0, 0}), "entire hull behind the near plane");
    check(!hit({100, 0, 150}) && hit({100, 0, 150}, -55), "a pitched swing reaches above");
    check(!hit({100, 0, -150}) && hit({100, 0, -150}, 55), "a pitched swing reaches below");
    check(!hit({0, 0, 250}, -90), "straight up but beyond the sphere");
    check(!hit({100, 90, 100}), "lateral and vertical offsets share one radial budget");
    check(!hit({0, 0, NAN}) && !hit({10, 0, 0}, NAN), "unknown geometry cannot press");
}

GK_SIM_TEST(103, "incoming: level swings against a vertical sweep of standing hulls") {
    // At y=0 the box and both 16-sided rings have a vertex in the XZ plane.
    // Independently intersect their vertical intervals and the sphere.
    int mismatches = 0, tested = 0;
    for (float range : {50.f, 196.85f}) {
        const float slope = std::tan(3.14159265f / 6) - 48 / range;
        for (int x = -30; x <= 225; x += 3) {
            const float lo = std::max(0.f, x - 16.f), hi = std::min(range, x + 16.f);
            const float width = 48 + slope * (slope > 0 ? hi : lo);
            for (int z = -240; z <= 240; z += 3) {
                const float dz = std::max(0.f, std::fabs(float(z)) - 36.f);
                const bool expected = lo <= hi && dz <= width && lo*lo + dz*dz <= range*range;
                const bool got = inc::overlaps({0,0,36}, {}, range, 30, 48, {float(x),0,float(z)}, me());
                mismatches += expected != got;
                ++tested;
            }
        }
    }
    check(!mismatches, "height and range sweep", "%d differences over %d cases", mismatches, tested);
}

GK_SIM_TEST(103, "incoming: cover across either the strike or the dash blocks a prediction") {
    const V3 start{0, 0, 36};
    const inc::Impact hit{{160, 0, 36}, {260, 0, 36}};
    fake::reset();
    fake::attach_ready(hit.target);
    check(inc::clear_path(kHim, start, hit), "both segments clear");
    fake::wall({50, -50, 0}, {60, 50, 100});
    check(!inc::clear_path(kHim, start, hit), "cannot travel through cover");
    fake::wall({200, -50, 0}, {210, 50, 100});
    check(!inc::clear_path(kHim, hit.origin, hit), "cannot strike through cover");
    game::los::reset();
    check(!inc::clear_path(kHim, start, hit), "an unavailable trace does not confirm a strike");
}

GK_SIM_TEST(103, "incoming: a hit queued on us is sure, with the server's deadline") {
    inc::Swing c = dash(.35f, {500, 0, 0});
    c.swing.phase = M::Phase::Attacking;
    c.swing.pending = 2;
    c.swing.hits[0] = {0x9999, 100.05f, true};
    c.swing.hits[1] = {kMe, 100.08f, true};
    const inc::Danger d = inc::assess(c, me());
    check(d.from == inc::From::Queued && d.sure, "queued and sure", "%s", inc::from_name(d.from));
    check(near(d.earliest, .08f, .001f) && near(d.latest, .08f, .001f), "lands at the deadline", "%.3f %.3f", d.earliest,
          d.latest);
    check(d.parryable && d.attacker == kHim, "parryable, from him");
    c.swing.hits[1].victim = 0x9999;
    check(!inc::assess(c, me()).coming(), "queued on someone else: nothing for us");
}

GK_SIM_TEST(103, "incoming: a dash triggers at its timeout and catches us in front") {
    const inc::Danger d = inc::assess(dash(.1f, {150, 0, 0}), me());
    check(d.from == inc::From::Dash && !d.sure, "a predicted dash", "%s", inc::from_name(d.from));
    check(near(d.earliest, .2f) && near(d.latest, d.earliest + 11 * kTick, .001f),
          "triggers 0.2 s from now, dealt on the first tick 0.16 s after", "%.3f %.3f", d.earliest, d.latest);
    check(!inc::assess(dash(.1f, {400, 0, 0}), me()).coming(), "out of reach: nothing");
    check(!inc::assess(dash(.1f, {-150, 0, 0}), me()).coming(), "behind it: nothing");
    inc::Swing charge = dash(.1f, {150, 0, 0});
    charge.swing.phase = M::Phase::Charging;
    check(!inc::assess(charge, me()).coming(), "a charge alone: nothing");
}

GK_SIM_TEST(103, "incoming: contact triggers a dash early") {
    // He closes at 500 u/s from 200 u: within 50 + our 16 after 0.268 s; his
    // timeout (0.3 s after the start) would be later.
    const inc::Danger d = inc::assess(dash(0, {200, 0, 0}, {500, 0, 0}), me());
    check(d.from == inc::From::Dash, "a dash", "%s", inc::from_name(d.from));
    check(near(d.earliest, .268f, kTick), "triggers on contact", "%.3f", d.earliest);
    // Contact isn't checked before m_flMinDashTime.
    inc::Swing c = dash(0, {60, 0, 0});
    c.swing.min_dash = .1f;
    const inc::Danger e = inc::assess(c, me());
    check(near(e.earliest, .1f, kTick), "already in contact: at the minimum dash time", "%.3f", e.earliest);
}

GK_SIM_TEST(103, "incoming: another of its enemies in front ends the dash short of us") {
    // He closes at 500 u/s from the origin; his timeout, 0.3 s after the
    // start, puts him at 150 u, and his strike reaches us at 350 u.
    const auto trooper = [](V3 feet, V3 velocity = {}) {
        inc::Other o;
        o.handle = 0x777;
        o.feet = feet;
        o.velocity = velocity;
        o.body = inc::body_from({-16, -16, 0}, {16, 16, 72}, o.handle);
        return o;
    };
    inc::Swing c = dash(0, {350, 0, 0}, {500, 0, 0});
    const inc::Danger alone = inc::assess(c, me());
    check(alone.coming() && near(alone.earliest, .3f, kTick), "alone: at its timeout", "%.3f", alone.earliest);
    // A trooper at 100 u: contact 0.068 s in, at 34 u, 300 u short of us.
    const inc::Other one[] = {trooper({100, 0, 0})};
    c.others = one;
    c.others_n = 1;
    const inc::Danger d = inc::assess(c, me());
    check(!d.coming(), "its strike from the trooper misses us", "%s %.3f", inc::from_name(d.from), d.earliest);
    check(d.stopped_by == 0x777 && near(d.stopped_at, .068f, kTick), "the trooper named, with its contact time",
          "0x%X %.3f", d.stopped_by, d.stopped_at);
    // Beside the path, well out of the contact distance: nothing changes.
    const inc::Other aside[] = {trooper({100, 200, 0})};
    c.others = aside;
    const inc::Danger e = inc::assess(c, me());
    check(e.coming() && near(e.earliest, .3f, kTick) && !e.stopped_by, "a body aside changes nothing", "%.3f",
          e.earliest);
    // At the path's edge it stops the dash; walking out of the way before he
    // gets there, it doesn't.
    const inc::Other edge[] = {trooper({100, 60, 0})};
    c.others = edge;
    check(inc::assess(c, me()).stopped_by == 0x777, "a body at the path's edge stops it");
    const inc::Other walking[] = {trooper({100, 60, 0}, {0, 400, 0})};
    c.others = walking;
    check(inc::assess(c, me()).coming(), "a body walking out of the path doesn't stop it");
    // A teammate just in front of us: contact with them first, and the strike
    // from there still reaches us, sooner.
    inc::Swing close = dash(0, {200, 0, 0}, {500, 0, 0});
    const inc::Other mate[] = {trooper({170, 0, 0})};
    close.others = mate;
    close.others_n = 1;
    const inc::Danger f = inc::assess(close, me());
    check(f.coming() && near(f.earliest, .208f, kTick) && f.impact.contact && !f.stopped_by,
          "a teammate just in front: still hit, on their contact", "%s %.3f", inc::from_name(f.from), f.earliest);
    // A body that stops a dash which never reached us isn't named.
    inc::Swing far = dash(0, {900, 0, 0}, {500, 0, 0});
    far.others = one;
    far.others_n = 1;
    const inc::Danger g = inc::assess(far, me());
    check(!g.coming() && !g.stopped_by, "a dash that wouldn't have reached us names nothing");
}

GK_SIM_TEST(106, "parry: a heard heavy whose dash ends on a trooper first is left") {
    namespace L = parry::lunge;
    L::Target target;
    target.body = me();
    target.body.measured = true;
    target.feet = {300, 0, 0};
    L::Attacker a;
    a.t = 0;
    check(L::predict(a, target, kTick).reachable, "alone, the lunge reaches 300 u");
    inc::Other trooper;
    trooper.handle = 0x777;
    trooper.feet = {90, 0, 0};
    trooper.body = inc::body_from({-16, -16, 0}, {16, 16, 72}, trooper.handle);
    target.others = &trooper;
    target.others_n = 1;
    const auto v = L::predict(a, target, kTick);
    check(!v.reachable && v.stopped_by == 0x777, "a trooper in front stops it short", "0x%X", v.stopped_by);
    const parry::Heard cue{kHim, false, {}, 10, 10.36};
    const auto d = L::from_sound(cue, a, target, 10.36, 6 * kTick, .16f, kTick);
    check(!d.coming() && d.stopped_by == 0x777, "from its sound: nothing coming, the trooper named");
}

GK_SIM_TEST(103, "incoming: the bodies a dash can touch are our teammates and troopers") {
    static game::World w;
    w.local.valid = true;
    w.local.pawn = kMe;
    w.local.team = 2;
    w.heroes = 4;
    const auto hero = [](game::Hero& h, uint32_t handle, bool enemy, V3 at) {
        h.handle = handle;
        h.enemy = enemy;
        h.alive = true;
        h.origin = at;
        h.mins = {-16, -16, 0};
        h.maxs = {16, 16, 72};
    };
    hero(w.hero[0], kHim, true, {0, 0, 0});
    hero(w.hero[1], 0x101, false, {100, 0, 0});    // a teammate
    hero(w.hero[2], 0x102, true, {120, 0, 0});     // another enemy
    hero(w.hero[3], 0x103, false, {2000, 0, 0});   // a teammate too far
    w.units = 3;
    const auto unit = [&](game::Unit& u, uint32_t handle, int team, V3 at) {
        u.handle = handle;
        u.kind = game::UnitKind::Trooper;
        u.team = team;
        u.enemy = team != w.local.team;
        u.origin = at;
        u.mins = {-16, -16, 0};
        u.maxs = {16, 16, 72};
    };
    unit(w.unit[0], 0x201, 2, {50, 0, 0});    // ours
    unit(w.unit[1], 0x202, 3, {60, 0, 0});    // his
    unit(w.unit[2], 0x203, 2, {80, 0, 0});
    w.unit[2].kind = game::UnitKind::Orb;
    inc::Other out[8];
    const int n = inc::others(w, kHim, {0, 0, 0}, 700, out, 8);
    bool mate = false, own = false, other = false;
    for (int i = 0; i < n; ++i) {
        mate |= out[i].handle == 0x101;
        own |= out[i].handle == 0x201;
        other |= out[i].handle != 0x101 && out[i].handle != 0x201;
    }
    check(n == 2 && mate && own && !other, "the teammate and our trooper only", "%d", n);
    check(inc::others(w, kHim, {0, 0, 0}, 700, out, 1) == 1 && out[0].handle == 0x201, "a full list keeps the nearest");
    w.hero[1].dormant = true;
    check(inc::others(w, kHim, {0, 0, 0}, 700, out, 8) == 1, "a dormant teammate is left out");
}

GK_SIM_TEST(103, "incoming: what can't be parried, and an air dash waiting for the ground") {
    inc::Swing c = dash(.1f, {150, 0, 0});
    c.swing.attack.parryable = false;
    const inc::Danger d = inc::assess(c, me());
    check(d.coming() && !d.parryable, "coming, not parryable");
    inc::Swing air = dash(.1f, {150, 0, 0});
    air.swing.attack.wait_ground = true;
    air.land_in = 1.2f;
    const inc::Danger a = inc::assess(air, me());
    check(a.coming() && near(a.earliest, 1.2f, kTick), "waits for the landing", "%.3f", a.earliest);
}

GK_SIM_TEST(103, "incoming: Puddle Punch from its windup, where it comes out") {
    M::Punch p;
    p.known = true;
    p.pawn = kHim;
    p.state = (int)M::punch_state::windup.checked();
    p.now = 100;
    p.next = 100.1f;
    p.windup = .2f;
    p.attack = .1f;
    p.radius = 4 / .0254f;
    p.half_height = 5.5f / .0254f;
    p.at = {100, 0, 0};
    const inc::Danger d = inc::assess(p, line({0, 0, 0}, {}), me());
    check(d.from == inc::From::Punch && near(d.earliest, .1f, .001f) && d.latest == d.earliest, "at attack entry",
          "%s %.3f %.3f", inc::from_name(d.from), d.earliest, d.latest);
    check(!inc::assess(p, line({400, 0, 0}, {}), me()).coming(), "standing outside it: nothing");
    p.state = (int)M::punch_state::attack.checked();
    check(!inc::assess(p, line({0, 0, 0}, {}), me()).coming(), "the attack has already checked its victims");
    p.state = (int)M::punch_state::enemy_telegraph.checked();
    check(p.coming() && !inc::assess(p, line({0, 0, 0}, {}), me()).coming(), "a telegraph opens no window yet");
}

GK_SIM_TEST(103, "parry: a paired Puddle Punch uses the portal surface, radius and enemy caster") {
    namespace P = game::particles;
    static game::World w;
    w.local.pawn = 81;
    w.heroes = 1;
    auto& h = w.hero[0];
    h.handle = 75;
    h.alive = h.enemy = true;
    h.slot[2].kit = game::kit::ability("viscous_telepunch");
    auto body = me();
    body.measured = true;
    P::Particle ps[3]{};
    auto& cast = ps[0];
    auto& portal = ps[1];
    portal.time = 10;
    portal.attach = P::kWorldOrigin;
    portal.name = P::hash("particles/abilities/viscous/viscous_puddle_punch_telegraph.vpcf");
    portal.first = P::named(portal.name, portal.named);
    portal.points = 3;
    portal.point[0] = {0, -1, true, {0, 0, 0}};
    portal.point[1] = {1, -1, true, {0, 0, 0}, {0, 0, 1}};
    portal.point[2] = {2, -1, true, {157.5f, 157.5f, 157.5f}};
    portal.released = true;
    portal.ended = portal.time;
    cast.time = 10 + 29 * kTick;
    cast.name = P::hash("particles/abilities/viscous/viscous_portal_cast.vpcf");
    cast.first = P::named(cast.name, cast.named);
    cast.entity = 75;
    cast.points = 2;
    cast.point[0] = {3, 75};
    cast.point[1] = portal.point[2];
    auto predict = [&](float elapsed = .5f, int count = 2) {
        return parry::portal(ps, count, w, body, 10 + elapsed, .1f, kTick);
    };
    auto d = predict();
    check(d.from == inc::From::Punch && d.attacker == 75 && near(d.earliest, 43*kTick - .6f, .001f),
          "portal to impact in 43 ticks including the zero-length state", "%.4f", d.earliest);
    check(d.earliest <= parry::press_lead(d.earliest, d.latest, .75f, kTick) &&
          parry::decide(&d, 1, {true,0,.75f,0}, 20, kTick, -1, .12f).act == Act::Press, "press before impact");
    check(!predict(.4f).coming() && !predict(.6f).coming(), "missing cast or too late at command arrival");
    h.enemy = false;
    check(!predict().coming(), "allied cast");
    h.enemy = true;
    portal.destroyed = true;
    check(!predict().coming(), "cancelled warning");
    portal.destroyed = false;
    ps[2] = cast;
    check(!predict(.5f,3).coming(), "ambiguous caster");
    ps[2] = portal;
    check(!predict(.5f,3).coming(), "ambiguous warning");
    for (const float step : {1.f / 32, 1.f / 128}) {
        namespace md = parry::melee_data;
        const auto phase = [&](float s) { return std::max(1.f, std::ceil(s / step)) * step; };
        cast.time = portal.time + phase(md::kPortalTime);
        const auto at_cast = parry::portal(ps, 2, w, body, cast.time, .1f, step);
        check(at_cast.coming() && near(at_cast.earliest, phase(md::kSelfTime) + phase(md::kPunchWindup) - .1f, .001f),
              "each state rounds independently at the current rate", "%.3f", at_cast.earliest);
    }
    cast.time = 10 + 29 * kTick;
    w.local.origin = {190, 0, 0};
    check(!predict().coming(), "outside the base radius");
    portal.point[2].position = {217,217,217};
    check(!predict().coming(), "mismatched cast and portal");
    cast.point[1] = portal.point[2];
    check(predict().coming(), "upgraded radius from the warning");
    portal.point[2].position = {277.1f,277.1f,277.1f};
    cast.point[1].position = {278.3f,278.3f,278.3f};
    const auto scaled = predict();
    check(scaled.coming() && near(scaled.impact.reach, 278.3f, .001f), "small scaling change uses the cast radius");
    portal.point[2].position = cast.point[1].position = {217,217,217};
    w.local.velocity = {500,0,0};
    check(!predict().coming(), "leaving the circle");
    w.local.velocity = {};
    w.local.origin = {0,0,500};
    check(!predict().coming(), "above the entire cylinder");
    w.local.origin = {0,0,310};
    check(predict().coming(), "the centre is one half-height above a ground portal");
    portal.point[1].forward = {1,0,0};
    check(!predict().coming(), "wall cylinder runs sideways");
    w.local.origin = {320,0,0};
    check(predict().coming(), "in front of the wall");
    w.local.origin = {-100,0,0};
    check(!predict().coming(), "behind the wall");
    portal.point[1].forward = {0,0,-1};
    w.local.origin = {0,0,-310};
    check(predict().coming(), "below a ceiling portal");
    portal.point[1].forward = {};
    check(!predict().coming(), "no orientation");
}

GK_SIM_TEST(103, "parry: Counterspell's pass after the dash takes where a blast or Stake lands") {
    namespace th = combat::threats;
    th::Danger d{};
    d.threat = game::threats::by_id("citadel_ability_hornet_chain");
    d.stage = th::Stage::Impact;
    d.area = d.sure = true;
    d.source = 5;
    d.radius = 360;
    d.earliest = .3f;
    d.latest = .33f;
    const auto pick = [&](bool areas) { return parry::spell_pick(&d, 1, kTick, .8f, areas); };
    check(d.threat && d.threat->spell_blockable() && pick(true) == 0, "Stake's capture, in the window's middle");
    check(pick(false) < 0, "left to the dash in the pass before it");
    d.latest = .5f;
    check(pick(true) < 0, "not while it lands past the window's middle");
    d.latest = .33f;
    d.sure = false;
    check(pick(true) < 0, "a landing not traced to the end");
    d.sure = true;
    d.threat = game::threats::by_id("ability_familiar_ability02");
    check(d.threat && d.threat->blast() && pick(true) == 0, "Pillow Toss where it goes off");
    d.area = false;
    d.line = true;
    d.stage = th::Stage::Flying;
    check(pick(true) < 0, "a direct hit isn't a landing");
    d.threat = game::threats::by_id("ability_sleep_dagger");
    check(pick(true) < 0 && pick(false) == 0, "a disabling shot stays in the first pass");
}

GK_SIM_TEST(103, "parry: Counterspell opens its window as Death Slam's lock on us fills") {
    namespace P = game::particles;
    static game::World w;
    w.local.pawn = 90;
    w.heroes = 1;
    auto& h = w.hero[0];
    h.handle = 78;
    h.enemy = h.alive = true;
    h.slot[3].kit = game::kit::ability("citadel_ability_lash_ultimate");
    const auto* ability = game::threats::by_id("citadel_ability_lash_ultimate");
    const bool timed = ability && near(ability->lock, .7f, .001f) && near(ability->channel, 2.3f, .001f);
    check(timed, "lock and channel");
    if (!timed) return;
    // Server ticks from the lock filling (the taut cable) to the grab, in
    // 24 recordings: 79 grabs. 103 is the channel's end.
    const int grabs[] = {0,0,0,2,2,2,2,2,4,5,6,6,6,6,7,7,7,8,8,8,10,11,11,11,11,11,11,12,12,12,12,12,12,14,14,14,
                         14,14,15,15,15,15,16,16,16,16,16,17,18,18,18,18,21,21,24,25,27,27,27,27,31,32,32,35,37,48,51,
                         56,57,63,63,63,67,67,67,67,103,103,103};
    P::Particle ps[2]{};
    auto& p = ps[1];
    const auto cable = [](P::Particle& q, const char* path, double time) {
        q = {};
        q.name = P::hash(path);
        q.first = P::named(q.name, q.named);
        q.entity = 78;
        q.time = time;
        q.points = 3;
        q.point[0] = {0,78};
        q.point[1] = {1,90};
        q.point[2] = {2,90};
    };
    cable(p, "particles/abilities/lash/lash_ultimate_lock_on_cable.vpcf", 10);
    const float lead = .1f;
    auto at = [&](double dt, const parry::Pending& answered = {}) {
        return parry::slam(ps, 2, w, 10+dt, lead, kTick, .8f, answered);
    };
    check(!at(.1).press.serial && !at(.5).press.serial, "not while the lock is far from full");
    // Step the commands until the first press.
    parry::Slam first;
    double when = 0;
    for (double dt = 0; dt < 1 && !first.press.serial; dt += kTick)
        if (at(dt).press.due(kTick, .8f, {})) first = at(dt), when = dt;
    check(first.press.serial == 78 && !first.taut && first.lock_in > 0 && first.lock_in <= parry::kSlamEarly * kTick,
          "pressed from the locking rope, its window opening at most two ticks before the lock fills",
          "%.4f s", first.lock_in);
    check(near(float(when + lead + first.lock_in), .7f, .001f), "the lock fills TimeToGainLockonStack after the rope");
    int covered = 0;
    for (int g : grabs) covered += g * kTick + first.lock_in < .8f;
    check(covered == 66, "the window covers 66 of the 79 recorded grabs", "%d", covered);
    check(!at(when + kTick, first.press).press.serial, "one press per slam");
    const auto late = at(.66);
    check(late.press.due(kTick, .8f, {}) && late.lock_in < 0, "a late press still goes out");
    check(!at(.8).press.serial, "a rope still locking past a round trip is a paused lock");
    p.point[1].entity = p.point[2].entity = 76;
    check(!at(when).press.serial, "someone else's rope");
    p.point[1].entity = p.point[2].entity = 90;
    p.ended = 10.3;
    check(!at(when).press.serial, "the lock was lost");
    p.ended = 0;
    h.enemy = false;
    check(!at(when).press.serial, "friendly Lash");
    h.enemy = true;
    h.alive = false;
    check(!at(when).press.serial, "Lash died before the grab");
    h.alive = true;

    // The taut cable shows with no press yet: press at once, while the
    // channel can still grab.
    p.ended = 10.72;
    cable(ps[0], "particles/abilities/lash/lash_ultimate_locked_cable_taut.vpcf", 10.72);
    const auto taut = at(.75);
    check(taut.press.due(kTick, .8f, {}) && taut.taut && taut.lock_in < 0, "pressed from the taut cable");
    check(!at(.75, first.press).press.serial, "not again for a slam already pressed for");
    check(at(2.1).press.serial && !at(2.3).press.serial, "until the channel ends");
    ps[0].ended = 10.9;
    check(!at(.95).press.serial, "the slam on us is over");
    cable(ps[0], "particles/abilities/lash/lash_ultimate_throw_target_cable.vpcf", 10.74);
    check(!at(.75).press.serial, "grabbed already");
}

GK_SIM_TEST(103, "parry: pressed in time, held while it can't reach, never twice") {
    gk::parry::Own own{true, 50, .75f, 90};
    inc::Danger d;
    d.from = inc::From::Dash;
    d.parryable = true;
    d.earliest = .2f;
    d.latest = .36f;
    check(gk::parry::decide(&d, 1, own, 100, kTick, -1, .12f).act == Act::Wait, "recheck a steering dash");
    d.earliest = 2 * kTick;
    check(gk::parry::decide(&d, 1, own, 100, kTick, -1, .12f).act == Act::Press, "two ticks to contact");
    check(gk::parry::decide(&d, 1, own, 100, kTick, 600, .12f).act == Act::Press,
          "a press before the map clock reset cannot suppress a new parry");
    check(gk::parry::decide(&d, 1, own, 100, 0, -1, .12f).act == Act::Unknown, "missing tick prevents a press");
    check(gk::parry::decide(&d, 1, {true, 50, .75f, NAN}, 100, kTick, -1, .12f).act == Act::Unknown,
          "unreadable cooldown cannot count as ready");
    inc::Danger far = d;
    far.earliest = 1.2f;
    far.latest = 1.36f;
    check(gk::parry::decide(&far, 1, own, 100, kTick, -1, .12f).act == Act::Wait, "1.2 s off: wait");
    check(gk::parry::decide(&d, 1, {true, 99.9f, .75f, 104}, 100, kTick, 99.89f, .12f).act == Act::Covered,
          "up since 0.1 s ago: covered");
    check(gk::parry::decide(&d, 1, {true, 50, .75f, 104}, 100, kTick, -1, .12f).act == Act::Cooldown, "on cooldown");
    check(gk::parry::decide(&d, 1, own, 100, kTick, 99.95f, .12f).act == Act::Pressed, "pressed 0.05 s ago: wait for it");
    check(gk::parry::decide(&d, 1, own, 100, kTick, 99.8f, .12f).act == Act::Press, "pressed 0.2 s ago, nothing started: again");
    inc::Danger late = d;
    late.earliest = late.latest = 0;
    check(gk::parry::decide(&late, 1, own, 100, kTick, -1, .12f).act == Act::Late, "landing now: too late");
    inc::Danger no = d;
    no.parryable = false;
    check(gk::parry::decide(&no, 1, own, 100, kTick, -1, .12f).act == Act::Unparryable, "can't be parried: never pressed");
    check(gk::parry::decide(nullptr, 0, own, 100, kTick, -1, .12f).act == Act::Idle, "nothing coming: idle");
    check(gk::parry::decide(&d, 1, gk::parry::Own{}, 100, kTick, -1, .12f).act == Act::Unknown, "our parry unread: nothing");
}

GK_SIM_TEST(106, "parry: a heavy heard by its sounds is parried just before its lunge") {
    float e = 0, l = 0;
    // The charge heard now, a 100 ms round trip: the lunge reaches the server
    // 0.25 s after a press sent now would.
    const bool from_charge = parry::heard_window(10.0, 0, 10.0, .1f, .16f, e, l);
    const float lunge_in = parry::kHoldToLunge - .1f;
    check(from_charge && std::fabs(e - lunge_in) < 1e-4f && std::fabs(l - (lunge_in + parry::kLunge + .16f)) < 1e-4f,
          "from the charge: the lunge and the latest hit", "%.3f %.3f", e, l);
    // The lunge heard: its own time wins over the charge's forecast.
    check(parry::heard_window(10.0, 10.36, 10.4, .1f, .16f, e, l) && std::fabs(e + .14f) < 1e-4f &&
              std::fabs(l - .42f) < 1e-4f, "from the lunge", "%.3f %.3f", e, l);
    check(!parry::heard_window(10.0, 0, 10.92, .1f, .16f, e, l), "a charge whose lunge never came is let go");
    check(!parry::heard_window(10.0, 10.35, 11.0, .1f, .16f, e, l), "over once its latest hit has passed");
    check(!parry::heard_window(10.0, 0, 10.0, -1, .16f, e, l) && !parry::heard_window(0, 0, 10.0, .1f, .16f, e, l),
          "nothing from a bad round trip or no sound");

    // Command by command from the charge: the press goes when the lunge is
    // two ticks off, and the parry it raises spans the lunge and the hit's
    // delay.
    const float tick = 1.f / 64, rtt = .11f, active = .75f;
    parry::Own own{true, 0, active, 0};
    float pressed = -1;
    for (int k = 0; k < 64 && pressed < 0; ++k) {
        const double t = 10.0 + k * tick;
        if (!parry::heard_window(10.0, 0, t, rtt, .16f, e, l)) break;
        if (e > 2 * tick) continue;
        combat::incoming::Danger d{};
        d.from = combat::incoming::From::Heard;
        d.parryable = true;
        d.earliest = std::fmax(0.f, e);
        d.latest = l;
        if (parry::decide(&d, 1, own, 100.f + k * tick, tick, -1, .12f).act == Act::Press) pressed = (float)(t - 10.0);
    }
    // At the server: the parry is up from the press's arrival (sent + rtt).
    const float up = pressed + rtt, lunge = parry::kHoldToLunge, last = lunge + parry::kLunge + .16f;
    check(pressed >= 0 && up <= lunge && up + active >= last, "up before the lunge, still up at its latest hit",
          "pressed %.3f s after the charge, up %.3f to %.3f, needs %.3f to %.3f", pressed, up, up + active, lunge, last);
}

GK_SIM_TEST(106, "parry: a ground heavy must reach the flying target at the strike") {
    namespace L = parry::lunge;
    L::Attacker a;
    L::Target target;
    for (float tick : {1.f / 32, 1.f / 64, 1.f / 128}) {
        target.feet = {60, 0, 400};
        check(!L::predict(a, target, tick).reachable, "ground melee underneath a flying hero");
        target.feet = {400, 0, 0};
        target.velocity = {0, 0, 900};
        check(!L::predict(a, target, tick).reachable, "ascending out of reach before timeout");
        target.feet.z = 360;
        target.velocity.z = -900;
        check(L::predict(a, target, tick).reachable, "descending into the actual strike");
        target.velocity = {};
        target.feet = {-60, 0, 0};
        check(!L::predict(a, target, tick).reachable, "a nearby heavy facing away");
    }
}

GK_SIM_TEST(106, "parry: long ground lunge reaches a stationary hull at timeout") {
    namespace L = parry::lunge;
    L::Target target;
    target.body.measured = true;
    target.feet.x = 10.4f * 39.37f;
    L::Attacker attacker;
    attacker.view_yaw = 15;
    const auto initial = L::predict(attacker, target, kTick);
    check(initial.reachable && !initial.impact.contact, "10.4 m at 15 degrees", "gap %.1f, limit %.1f",
          initial.impact.gap, initial.impact.reach);
    const parry::Heard cue{kHim, false, {}, 10, 10.36};
    for (const float lag : {kTick, 6*kTick, 9*kTick}) {
        attacker.t = 0;
        combat::Track path;
        L::path(attacker, kTick, path);
        bool due = false;
        for (int i = 0; i < path.n; ++i) {
            auto a = attacker;
            a.feet = path.p[i];
            const auto hit = L::from_sound(cue, a, target, cue.lunge + i*kTick, lag, .16f, kTick);
            if (hit.coming() && hit.earliest <= parry::press_lead(hit.earliest, hit.latest, .75f, kTick) &&
                parry::decide(&hit, 1, {true,0,.75f,0}, 20, kTick, -1, .12f).act == Act::Press) due = true;
        }
        check(due, "a timely press is possible under fixed aim and level travel", "lead %.3f", lag);
    }
}

GK_SIM_TEST(106, "parry: a confirmed lunge can still be in the hit delay on arrival") {
    parry::lunge::Target target{{60, 0, 0}, {}, me()};
    target.body.measured = true;
    parry::Heard cue{kHim, false, {}, 0, 10};
    auto predict = [&](float lag) { return parry::lunge::from_sound(cue, {}, target, 10.001, lag, .16f, kTick); };
    const auto d = predict(.1f);
    check(d.coming() && d.earliest == 0 && near(d.latest, .06f, .001f), "only the remaining delay", "%.3f", d.latest);
    check(parry::decide(&d, 1, {true,0,.75f,0}, 20, kTick, -1, .12f).act == Act::Press, "last chance");
    check(parry::decide(&d, 1, {true,0,.75f,21}, 20, kTick, -1, .12f).act == Act::Cooldown, "still respects cooldown");
    check(!predict(.15f).coming(), "less than a command remains");
    cue = {kHim, false, {}, 9.67, 0};
    check(!predict(.1f).coming(), "a charge alone cannot use hit delay");
}

GK_SIM_TEST(106, "parry: an air lunge keeps its launch direction and scales only its climb") {
    namespace L = parry::lunge;
    L::Attacker a;
    a.air = true;
    a.pitch = 60;
    a.feet = {0, 0, 240};
    L::Target victim;
    victim.feet = {150, 0, 0};
    combat::Track track;
    check(L::path(a, kTick, track), "air path available");
    const auto end = track.at(L::duration());
    check(near(end.x, 125, 5) && near(end.z, 23, 5), "dive travels forward and down", "%.1f %.1f", end.x, end.z);
    check(L::predict(a, victim, kTick).reachable, "a dive into the victim");
    a.dash_dir = {0, 1, 0};
    check(!L::predict(a, victim, kTick).reachable, "turning the view cannot redirect an air dash");
    a.dash_dir = {};
    a.pitch = -45;
    a.feet = {};
    check(L::path(a, kTick, track) && near(track.at(L::duration()).z, 18, 2), "upward travel is limited");
    a.air = false;
    check(L::path(a, kTick, track) && track.at(L::duration()).z == 0, "ground travel stays flat");
    a.view_yaw = NAN;
    check(!L::predict(a, victim, kTick).reachable, "unreadable facing");
    a.view_yaw = 0;
    a.pitch = 0;
    a.t = L::duration() + .5f * kTick;
    check(L::path(a, kTick, track) && track.n == 1 && L::predict(a, victim, kTick).reachable,
          "the tick after the curve ends still strikes, from where it stopped");
    a.t = L::duration() + kTick;
    check(!L::predict(a, victim, kTick).reachable, "expired attack");
}

GK_SIM_TEST(106, "parry: an unconfirmed charge expires at launch") {
    float e = 0, l = 0;
    check(!parry::heard_window(10, 0, 10.4, .05f, .16f, e, l), "no phantom chase after cancellation");
    check(parry::heard_window(10, 10.65, 10.7, .05f, .16f, e, l), "a late dash has its own clock");
    check(!parry::heard_window(11, 0, 10, .05f, .16f, e, l), "future cue");
    check(!parry::heard_window(10, 9, 10, .05f, .16f, e, l), "dash older than charge");
}

GK_SIM_TEST(106, "parry: the heavy lunge as the server moves it") {
    namespace L = parry::lunge;
    // The curve covers 268 u in its 0.4 s.
    float d = 0;
    for (float t = 0; t < L::duration(); t += 1.f / 512) d += L::speed(t + 1.f / 1024) / 512;
    check(std::fabs(d - 268) < 4, "the lunge covers 268 u", "%.1f", d);
    check(L::turn_scale(0) == 1 && L::turn_scale(.5f) == 1 && L::turn_scale(.88f) < .3f && L::turn_scale(1) >= .01f,
          "full turning for 60 %, a quarter near the end");

    const float tick = 1.f / 64;
    L::Target me;
    me.feet = {300, 0, 0};
    L::Attacker a;
    a.view_yaw = 0;
    // Straight at us from 300 u, standing still: contact before the timeout.
    L::Verdict v = L::predict(a, me, tick);
    check(v.reachable && v.trigger > 0 && v.trigger < v.end, "straight at us from 300 u: caught on contact",
          "trigger %.3f end %.3f", v.trigger, v.end);
    // From 400 u it stops 132 u short: caught at the timeout, in its reach.
    me.feet = {400, 0, 0};
    v = L::predict(a, me, tick);
    check(v.reachable && v.trigger >= v.end, "from 400 u: caught at the timeout", "trigger %.3f", v.trigger);
    // A possible future turn cannot justify a press.
    a.view_yaw = 90;
    v = L::predict(a, me, tick);
    check(!v.reachable, "looking away: no predicted strike");
    // From 600 u it can't reach a target standing still: 268 u of travel
    // and 197 u of attack.
    a.view_yaw = 0;
    me.feet = {600, 0, 0};
    v = L::predict(a, me, tick);
    check(!v.reachable, "600 u away: out of reach");
    // Crushing Fists' +60 % travel brings it into reach.
    a.travel = 1.6f;
    v = L::predict(a, me, tick);
    check(v.reachable, "with +60 % travel it reaches 600 u");
    // Running away at 300 u/s from 450 u: out of reach without items.
    a.travel = 1;
    me.feet = {450, 0, 0};
    me.velocity = {300, 0, 0};
    v = L::predict(a, me, tick);
    check(!v.reachable, "running away from 450 u escapes it");
    // Half way into a lunge already heading past us near its end: the turn
    // curve leaves too little to come back.
    me.feet = {150, 260, 0};
    me.velocity = {};
    a.t = .3f;
    a.velocity = {800, 0, 0};
    a.view_yaw = 0;
    v = L::predict(a, me, tick);
    check(!v.reachable, "late in a lunge heading past us: it misses on its heading");
    // Before it starts: the press waits for the lunge.
    a = {};
    me.feet = {60, 0, 0};
    a.t = -.2f;
    v = L::predict(a, me, tick);
    check(v.reachable && v.trigger >= .19f && v.trigger < .23f, "next to us: caught the moment it starts",
          "trigger %.3f", v.trigger);
}

GK_SIM_TEST(106, "parry: one press per heavy, none while its parry would be up") {
    // A heavy heard by its charge and then its lunge, a command every tick,
    // and our parry not seen up: the client shows a press only a round trip
    // after it is sent, and a second press would restart the parry.
    const float tick = 1.f / 64, rtt = .11f, active = .75f, lag = std::fmax(.12f, rtt + 4 * tick);
    const parry::Own own{true, 0, active, 0};
    parry::PressGate gate;
    int asked = 0, pressed = 0;
    for (int k = 0; k < 96; ++k) {
        const double t = 10.0 + k * tick;
        float e = 0, l = 0;
        if (!parry::heard_window(10.0, t >= 10.36 ? 10.36 : 0, t, rtt, .16f, e, l)) continue;
        if (e > parry::press_lead(e, l, active, tick)) continue;
        combat::incoming::Danger d{};
        d.from = combat::incoming::From::Heard;
        d.parryable = true;
        d.earliest = std::fmax(0.f, e);
        d.latest = l;
        if (parry::decide(&d, 1, own, 100.f + k * tick, tick, -1, .12f).act != Act::Press) continue;
        ++asked;
        if (!gate.open(t, 1)) continue;
        gate.pressed(t, 1, active, lag);
        ++pressed;
    }
    check(asked > 1, "the decision alone asks again while the parry isn't seen", "%d", asked);
    check(pressed == 1, "one press for one heavy", "%d presses", pressed);

    const double at = gate.at;
    check(!gate.open(at + .3, 2), "another heavy while the parry would be up: no press");
    check(!gate.open(at + active + lag - tick, 2), "nor just before it would be over");
    check(gate.open(at + active + lag + tick, 2), "once it would be over: a new press");
    check(!gate.open(at + 10, 1), "the heavy already answered: never again");
    check(!gate.open(at - tick, 2), "a clock behind the press keeps it held");
    parry::PressGate unread;
    unread.pressed(at, 0, NAN, lag);
    check(!unread.open(at + 2, 0) && unread.open(at + 6, 0), "an unread parry length holds for the longest it lasts");
    check(parry::PressGate{}.open(at, 0) && !parry::PressGate{}.open(NAN, 0), "never pressed: open, on a real clock");

    // The parry it raised is over early (it blocked a hit): released, the
    // heavy it answered still never pressed for again.
    gate.release(false);
    check(gate.open(at + .3, 2) && !gate.open(at + .3, 1), "released: another heavy at once, not the same one");
    // The press raised no parry: released and forgotten, the same heavy again.
    gate.pressed(at, 1, active, lag);
    gate.release(true);
    check(gate.open(at + lag, 1), "a press that raised nothing: the same heavy can be pressed for again");
}

GK_SIM_TEST(106, "parry: a blocked parry is over at its success end") {
    // Up at 10 for 0.75 s; a block at 10.2 sets the success end 0.3 s later.
    check(parry::parry_end(10, .75f, 10.5f) == 10.5f, "blocked: over at the success end");
    check(parry::parry_end(10, .75f, 9.4f) == 10.75f, "an older parry's success: the full length");
    check(parry::parry_end(10, .75f, 0) == 10.75f, "never blocked: the full length");
    check(parry::parry_end(10, .75f, 11) == 10.75f, "a success end past the length doesn't lengthen it");
    check(parry::parry_end(10, .75f, NAN) == 10.75f, "unread: the full length");
    // A heavy landing at 10.6: the blocked parry no longer covers it.
    combat::incoming::Danger d{};
    d.from = combat::incoming::From::Heard;
    d.parryable = true;
    d.earliest = .4f;
    d.latest = .5f;
    const float tick = 1.f / 64;
    check(parry::decide(&d, 1, {true, 10, .75f, 0, 0}, 10.2f, tick, -1, .12f).act == Act::Covered,
          "unblocked, it covers a hit at 10.6");
    check(parry::decide(&d, 1, {true, 10, .75f, 0, 10.5f}, 10.2f, tick, -1, .12f).act != Act::Covered,
          "blocked at 10.2, it doesn't");
    // Counterspell's window the same way.
    check(parry::spell_state(true, false, false, false, true, 10.2f, 10, 0, .8f, .4f, tick) == parry::SpellState::Covered,
          "Counterspell's window unblocked: covered");
    check(parry::spell_state(true, false, false, false, true, 10.2f, 10, 0, .8f, .4f, tick, 10.5f) ==
          parry::SpellState::Ready, "blocked at 10.2: ready to press again");
}

GK_SIM_TEST(106, "parry: the press leads the soonest hit by half the parry's spare room") {
    const float tick = 1.f / 64;
    // Adjacent: caught at once, dealt by the lunge's end plus the delay
    // (0.56 s). 0.75 s leaves 0.17 s spare: lead by half of it.
    float lead = parry::press_lead(0, .56f, .75f, tick);
    check(std::fabs(lead - (.75f - .56f - tick) * .5f) < 1e-4f, "half the spare room", "%.3f", lead);
    // Far: caught only at the timeout, dealt 0.16 s later: lots of room, but
    // never more than 0.1 s early.
    lead = parry::press_lead(.3f, .46f, .75f, tick);
    check(std::fabs(lead - .1f) < 1e-4f, "at most 0.1 s early", "%.3f", lead);
    // No room at all: two ticks, as before.
    lead = parry::press_lead(0, .74f, .75f, tick);
    check(std::fabs(lead - 2 * tick) < 1e-4f, "two ticks without room", "%.3f", lead);
    // The parry then covers both ends.
    const float e = .2f, l = .76f;
    lead = parry::press_lead(e, l, .75f, tick);
    check(e - lead <= e && e - lead + .75f >= l, "the parry covers the soonest and the latest", "lead %.3f", lead);
}

GK_SIM_TEST(106, "parry: concurrent charge sounds stay with their pawn and serial") {
    parry::HeardBook book;
    book.record(70, 10, true, false, {});
    book.record(134, 10.1, true, false, {});
    check(book.record(70, 10.35, false, true, {0, 1, 0}) == 10, "first attacker kept its charge");
    check(book.record(134, 10.45, false, false, {}) == 10.1, "second attacker kept its charge");
    book.record(70, 10.2, true, false, {});
    book.record(70, NAN, true, false, {});
    check(book.entries[0].air && book.entries[0].launch.y == 1 && book.entries[0].lunge == 10.35,
          "older or invalid cues cannot overwrite an air launch");
    book.record(70, 12, true, false, {});
    check(!book.record(70 | (1u << 15), 12.35, false, false, {}), "a reused index cannot inherit the charge");
    check(!book.record(70, 14, false, false, {}), "an expired charge cannot identify another lunge");
}

GK_SIM_TEST(106, "parry: a block closes the heavy it could have stopped, not the next one") {
    const double to_lunge = parry::kHoldToLunge, span = parry::kLunge + .16 + .11;
    parry::HeardBook book;
    // Charged at 10, lunged at 10.36: the parry blocks at 10.47.
    book.record(70, 10, true, false, {});
    book.record(70, 10.36, false, false, {});
    // Another enemy only charging: its strike can't have come yet.
    book.record(134, 10.3, true, false, {});
    uint32_t out[4]{};
    check(book.blocked(10.47, to_lunge, span, out, 4) == 1 && out[0] == 70, "the lunging heavy is closed");
    parry::Heard left[2];
    int n = 0;
    for (const auto& h : book.entries)
        if (h.handle && n < 2) left[n++] = h;
    check(n == 1 && left[0].handle == 134 && left[0].hold == 10.3, "the one still charging is kept");
    // A charge with no lunge heard, due before the block: closed too.
    book.record(90, 20, true, false, {});
    check(book.blocked(20.5, to_lunge, span) == 1, "a heavy whose lunge was due is closed");
    // A lunge long before the block isn't the hit it stopped.
    book.record(91, 30, false, false, {});
    check(book.blocked(31.5, to_lunge, span) == 0, "an old lunge stays");
    check(book.blocked(NAN, to_lunge, span) == 0, "an unread block closes nothing");
}

GK_SIM_TEST(106, "parry: the parry we raised, through a block") {
    using parry::Raised;
    const float tick = 1.f / 64;
    // Raised at 10 for 0.75 s.
    check(parry::raised(10, 10, .75f, 0, 10.4f, tick) == Raised::Up, "up within its length");
    check(parry::raised(10, 10, .75f, 0, 10.8f, tick) == Raised::Over, "over after it");
    // A block at 10.2: the server zeroes the start and sets the success end.
    check(parry::raised(10, 0, .75f, 10.5f, 10.4f, tick) == Raised::Up, "blocked: still ours until the success end");
    check(parry::raised(10, 0, .75f, 10.5f, 10.52f, tick) == Raised::Over, "and over after it");
    check(parry::raised(10, 0, .75f, 9.5f, 10.4f, tick) == Raised::Other, "an older success: not this parry");
    check(parry::raised(10, 11, .75f, 0, 11.2f, tick) == Raised::Other, "a newer start: not ours");
    check(parry::raised(10, 0, .75f, 10.5f, NAN, tick) == Raised::Up, "no clock: held");
}

GK_SIM_TEST(106, "parry: a hit checked before a block's success end is covered") {
    combat::incoming::Danger d{};
    d.from = combat::incoming::From::Heard;
    d.parryable = true;
    const float tick = 1.f / 64;
    // Blocked: start zeroed, the success end at 10.5; now 10.3.
    const parry::Own own{true, 0, .75f, 0, 10.5f};
    d.earliest = .05f;
    d.latest = .2f;
    check(parry::decide(&d, 1, own, 10.3f, tick, -1, .12f).act == Act::Covered, "queued at 10.35: covered");
    d.earliest = .3f;
    d.latest = .5f;
    check(parry::decide(&d, 1, own, 10.3f, tick, -1, .12f).act == Act::Press, "queued at 10.6: pressed for");
    check(parry::decide(&d, 1, {true, 0, .75f, 0, 9.0f}, 10.3f, tick, -1, .12f).act == Act::Press,
          "an old success end covers nothing");
}

GK_SIM_TEST(106, "parry: a press accounts for at most one observed start") {
    const parry::Feedback sent{18, 0, 10, 10.9};
    auto f = sent;
    check(!f.observe(18, 0, 10.01) && f.observe(18, 15, 10.1), "first start visible after the press");
    check(!f.observe(18, 16, 10.3), "another start is not attributed to the same press");
    f = sent;
    check(!f.observe(19, 15, 10.1) && !f.observe(18, 16, 10.2), "pawn changes cancel pending feedback");
    f = sent;
    check(!f.observe(18, 15, 11), "late starts are not counted");
    f = sent;
    check(!f.observe(18, 15, 9.99), "clock rollback cancels pending feedback");
    f = sent;
    f.previous = 8;
    check(!f.observe(18, 8, 10.1) && f.observe(18, 10, 10.2), "old parry is not the new start");
}

GK_SIM_TEST(106, "parry: decoded heavy charge predicts contact across round trips and heights") {
    // Fixed32 sound hash and varint entity in a minimal sound message.
    namespace snd = game::sounds;
    const uint32_t hash = snd::hash("Player.Melee.Hold.Shared");
    const uint8_t wire[] = {13, uint8_t(hash), uint8_t(hash >> 8), uint8_t(hash >> 16), uint8_t(hash >> 24), 16, 70};
    snd::Sound sound;
    check(snd::decode(wire, sizeof wire, {1, 2}, sound) && sound.hash == 558424367u && sound.entity == 70,
          "charge and attacker decode together");
    parry::HeardBook book;
    book.record(sound.entity, 10, true, false, {});
    const auto& charge = book.entries[0];
    const parry::Own own{true, 0, .75f, 0};
    for (float rtt : {.02f, .11f, .20f}) {
        for (float z : {0.f, 400.f}) {
            parry::lunge::Target me;
            me.feet = {60, 0, z};
            me.body.measured = true;
            parry::PressGate gate;
            int presses = 0;
            float arrival = -1;
            for (int k = 0; k < 32; ++k) {
                const double t = 10.0 + k * kTick;
                const auto hit = parry::lunge::from_sound(charge, {}, me, t, rtt, .16f, kTick);
                if (!hit.coming() || hit.earliest > parry::press_lead(hit.earliest, hit.latest, own.active, kTick)) continue;
                if (!gate.open(t, 1) || parry::decide(&hit, 1, own, 100 + k * kTick, kTick, -1, .12f).act != Act::Press) continue;
                gate.pressed(t, 1, own.active, rtt + 4 * kTick);
                arrival = k * kTick + rtt;
                ++presses;
            }
            check(z > 0 ? presses == 0 : presses == 1 && arrival <= parry::kHoldToLunge + kTick,
                  "one timely press at ground level, none overhead", "z %.0f, RTT %.3f, presses %d, arrival %.3f",
                  z, rtt, presses, arrival);
        }
    }
}
