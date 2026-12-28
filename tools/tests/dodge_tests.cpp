// features/combat/threats and features/combat/counter: when an enemy ability
// lands on a hero, from the game's own rows (game/threats), and when Stone
// Form's cover is pressed against it.
#include "features/combat/counter.h"
#include "features/combat/landing.h"
#include "features/combat/guards.h"
#include "features/combat/threats.h"
#include "features/combat/sidestep.h"
#include "features/combat/sweep.h"
#include "features/combat/timed.h"
#include "features/dodge/ledger.h"
#include "features/parry/logic.h"
#include "game/kit.h"
#include "game/particles.h"
#include "tools/tests/test.h"
#include <cmath>
#include <fstream>

using namespace gk;
using namespace gk::test;
namespace th = gk::combat::threats;
namespace co = gk::combat::counter;
namespace T = gk::game::threats;
namespace land = gk::combat::landing;
namespace step = gk::combat::sidestep;

namespace {
GK_SIM_TEST(110, "dodge: grazing contact and a stationary segment") {
    combat::incoming::Body body{};
    body.radius = 16;
    body.high = 72;
    const combat::Sweep tangent({-32, 20, 40}, {32, 20, 40}, body, 4);
    const combat::Sweep outside({-32, 20.01f, 40}, {32, 20.01f, 40}, body, 4);
    const combat::Sweep still({0, 0, 76}, {0, 0, 76}, body, 4);
    check(std::fabs(tangent.first() - .5f) < .001f && tangent.gap() == 0, "touching at mid tick");
    check(outside.first() < 0 && outside.gap() > 0, "just beyond the radius");
    check(still.first() == 0, "touching the upper cap without relative motion");
}

// A victim standing at `at`, or running at `vel` u/s.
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

// A caster at the origin, eye 64 u up, facing +x (or `aim`).
th::Caster caster(V3 aim = {1, 0, 0}) {
    th::Caster c;
    c.handle = 3;
    c.feet = {0, 0, 0};
    c.eye = {0, 0, 64};
    c.aim = aim;
    return c;
}

const T::Threat& row(const char* id) {
    static const T::Threat none{"", 0, T::Delivery::None, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    const T::Threat* t = T::by_id(id);
    return t ? *t : none;
}

bool about(float a, float b, float tol) { return std::fabs(a - b) <= tol; }
} // namespace

GK_SIM_TEST(106, "dodge: hostile effects require a prediction for the right phase") {
    const auto& smoke = row("ability_smoke_bomb");
    const auto& strike = row("upgrade_phantom_strike");
    th::Danger d;
    const auto v = victim({200, 0, 0});
    check(smoke.delivery == T::Delivery::None && !smoke.predictable() && !combat::guards::find(smoke.id),
          "Smoke Bomb is neither an attack nor a guard");
    const auto& ava = row("ability_nano_catform");
    check(ava.token && ava.delivery == T::Delivery::None && !ava.predictable() && !combat::guards::find(ava.id),
          "Ava changes form without an enemy impact");
    const auto& revive = row("ability_frank_revive");
    check(revive.does(T::Effect::Stun) && !revive.predictable() && !revive.dashable(),
          "revival stun stays outside automatic responses");
    check(strike.does(T::Effect::Disarm) && !strike.predictable() && !strike.dashable() &&
          !th::from_cast(strike, caster(), {strike.delay, 0}, v, d), "a teleport cast delay is not a hit cue");
    int count = 0;
    const auto* all = T::all(count);
    int invalid = 0;
    for (int i = 0; i < count; ++i) {
        const auto& t = all[i];
        const bool carrier = t.attached() || t.prediction == T::Prediction::Escape;
        if (t.dashable() && (!t.predictable() || t.has(T::Flag::Movement) || t.tracking > 0 ||
            t.delivery == T::Delivery::Homing || (!carrier && (t.has(T::Flag::UnitPick) ||
            t.delivery == T::Delivery::Unit)))) ++invalid;
        if (t.sidesteppable() && (t.radius > 0 || t.size <= 0 || t.after > 0)) ++invalid;
        if (t.predictable() && ((t.delivery == T::Delivery::None && !t.charged()) ||
            (t.delivery == T::Delivery::Ground && t.prediction != T::Prediction::Daggers && !t.spot()))) ++invalid;
    }
    check(count > 100 && !invalid, "each admitted entry has compatible geometry", "%d invalid", invalid);
    for (const char* id : {"ability_blood_bomb", "citadel_ability_hornet_chain"}) {
        const auto& t = row(id);
        th::Flying f;
        f.at = {0, 0, 36};
        f.velocity = {t.speed, 0, 0};
        check(t.placed() && !t.sidesteppable() && t.dashable() &&
              !th::from_projectile(&t, f, v, d) && !th::from_cast(t, caster(), {.1f, 0}, v, d),
              "neither aim nor carrier contact proves a landing", "%s", id);
    }
}

GK_SIM_TEST(106, "dodge: eight delayed effects require their own event and window") {
    using namespace combat::timed;
    constexpr float tick = 1.f / 64;
    const auto v = victim({});
    for (const char* id : {"citadel_ability_static_charge", "citadel_ability_sticky_bomb", "ability_viper_venom",
                           "ability_fire_bomb", "ability_warden_lock_down", "ability_unicorn_luminousstrike",
                           "upgrade_ultimate_burst", "ability_artist_tether"}) {
        const auto& t = row(id);
        th::Danger d;
        th::Caster c = caster();
        c.picked = v.handle;
        th::Flying f;
        f.velocity = {1500, 0, 0};
        f.target = v.handle;
        check(t.timed() && t.after > 0 && !th::from_cast(t, c, {.2f, 0}, v, d) &&
              !th::from_projectile(&t, f, v, d), "no response on cast or delivery", "%s", id);
        combat::timed::Event e{3, v.handle, 10, 10 - t.after, 10};
        if (t.prediction == T::Prediction::Daggers) e.carrier = 0;
        if (t.prediction == T::Prediction::Combustion) e.carrier = e.caster;
        e.radius = t.radius;
        auto sees = [&](float now) { return predict(t, e, v, now, tick, 0, d); };
        check(sees(9.5f) && d.stage == th::Stage::Impact && d.sure && d.source == e.source &&
              parry::spell_pick(&d, 1, tick, .8f) < 0, "wait for center of protection", "%s", id);
        check(sees(9.75f) && d.stoppable && d.earliest == .25f && d.latest == .25f &&
              parry::spell_pick(&d, 1, tick, .8f) == 0, "expiry within protection", "%s", id);
        d.sure = false;
        check(parry::spell_pick(&d, 1, tick, .8f) == -1, "no speculative parry", "%s", id);
        check(!sees(10) && !sees(10 - tick / 2) && !sees(10 - t.after - .1f), "invalid deadlines", "%s", id);
        e.source = 0;
        check(!sees(9.9f), "missing source", "%s", id);
        e.source = 12;
        if (t.attached() || t.on_victim()) {
            check(sees(9.9f) && !d.spatial() && d.selected, "no dash against own timer", "%s", id);
            e.carrier = 4;
            check(sees(9.9f) == t.attached() && d.area == t.attached(), "bystander policy", "%s", id);
        }
        if (t.prediction == T::Prediction::Venom) {
            e.carrier = v.handle;
            e.start = 8;
            check(sees(9.9f) && !t.dashable(), "shortened venom duration");
            continue;
        }
        if (t.prediction == T::Prediction::Timer) {
            // Not reducible: a timer shorter than the data's isn't its own.
            e.carrier = v.handle;
            e.start = 8;
            check(!sees(9.9f) && !t.dashable(), "a timer keeps at least its length", "%s", id);
            // A channel's runs the caster's channel time, which duration
            // items lengthen; a proc's is the item's to a tick.
            const bool channel = t.has(T::Flag::Channelled);
            e.start = 10 - 1.4f * t.after;
            check(sees(9.9f) == channel, "only a channel's timer runs longer", "%s", id);
            check(sees(10 - 1.1f * t.after) == channel && (!channel || d.earliest > t.after),
                  "a lengthened channel's timer counts down from its own length", "%s", id);
            e.start = 10 - (kChannelStretch * t.after + .1f);
            check(!sees(9.9f), "a timer past any lengthening is a bad read", "%s", id);
            continue;
        }
        check(t.dashable() && sees(9.75f) && d.area, "observed area", "%s", id);
        e.center.x = e.radius + 100;
        check(!sees(9.75f), "clear area ignored", "%s", id);
        e.velocity.x = -800;
        const bool moving = t.attached() || t.prediction == T::Prediction::Combustion;
        check(sees(9.75f) == moving, "only moving carriers advance", "%s", id);
        e.center.x = 0;
        e.radius = NAN;
        check(!sees(9.75f), "invalid radius", "%s", id);
    }
}

GK_SIM_TEST(106, "dodge: Binding Word needs enough travel from the actual mark") {
    const auto& t = row("ability_warden_lock_down");
    constexpr float tick = 1.f / 64;
    combat::timed::Event e{3, 7, 18, 10 - t.after, 10};
    e.radius = t.radius;
    th::Danger d;
    step::Me me{};
    me.body = victim({}).body;
    step::Dash dash{393.7f, .68f, 2 * tick, 0};
    auto hit = [&](V3 velocity = {}) {
        return combat::timed::predict(t, e, victim(me.feet, velocity), 9.25f, tick, 0, d);
    };
    check(hit() && !step::best(d, me, dash, 8).clears, "a single dash cannot clear 20 m");
    th::Danger other = d;
    other.threat = &row("ability_unicorn_luminousstrike");
    other.radius = other.threat->radius;
    const th::Danger* mixed[] = {&d, &other};
    check(step::reachable(mixed, 2, me, dash, 8) == 1 && mixed[0] == &other,
          "an unreachable mark stays available for protection while a second impact can be dashed");
    me.feet.x = t.radius - dash.distance + 10;
    check(hit() && step::best(d, me, dash, 8).clears, "escape tests displacement without extra hull radius");
    check(!hit({600, 0, 0}), "running out in time");
    me.feet.x = t.radius + 1;
    check(!hit({-100, 0, 0}), "already escaped even if turning back");
}

GK_SIM_TEST(106, "dodge: a ground slow only bounds the affected dash") {
    const auto dagger = row("ability_sleep_dagger").token;
    check(T::dash_cut(dagger, false) == 45 && T::dash_cut(dagger, true) == 0, "own ability is not an enemy slow");
    check(T::dash_cut(row("ability_icebeam").token, false) == 18, "smaller reduction uses its own bound");
    check(T::dash_cut(row("ability_fire_bomb").token, false) == 0, "unrelated modifier has no cut");
    const auto& t = row("ability_unicorn_luminousstrike");
    th::Danger d;
    d.area = true;
    d.radius = t.radius;
    d.earliest = d.latest = .64f;
    step::Me me{};
    me.body = victim({}).body;
    step::Dash dash{393.7f, .68f, 2.f / 64, 0};
    step::Pick p;
    const th::Danger* one = &d;
    check(step::commit(&one, 1, me, dash, 8, 1.f / 64, p), "normal dash exits before deadline");
    dash.cut = T::dash_cut(dagger, false) / 100;
    check(!step::commit(&one, 1, me, dash, 8, 1.f / 64, p) && !p.clears, "same exit unsafe under slow");
}

GK_SIM_TEST(106, "dodge: every hero flight needs contact, enough room and a fresh source") {
    int shots = 0;
    for (const auto& a : game::kit::abilities()) {
        const auto& t = row(a.id);
        check(t.token != 0, "kit entry has a decision", "%s", a.name);
        if (!t.sidesteppable()) continue;
        ++shots;
        th::Danger d;
        th::Flying f;
        f.at = {0, 0, 36};
        f.velocity = {t.speed, 0, 0};
        f.life = 1;
        const auto hit = [&](float x, float y) {
            if (t.delivery == T::Delivery::Projectile)
                return th::from_projectile(&t, f, victim({x, y, 0}), d);
            game::fired::Shot s;
            s.as_bullet = true;
            s.origin = f.at;
            return th::from_shot(&t, s, f.age, victim({x, y, 0}), d);
        };
        const float x = t.speed * .2f + t.size + 16;
        check(hit(x, 0) && d.line && about(d.earliest, .2f, .002f), "body contact time", "%s", a.name);
        step::Me me{};
        me.body = victim({}).body;
        // Far enough for a dash to leave even the widest shot, within its range.
        const float far = t.delivery == T::Delivery::Bullet && t.range > 0 ? std::min(.6f, .9f * t.range / t.speed) : .6f;
        me.feet = {t.speed * far + t.size + 16, 0, 0};
        check(hit(me.feet.x, 0) && step::best(d, me, {}, 8).clears, "clear route in open space", "%s", a.name);
        check(!hit(x, t.size + 17), "near miss", "%s", a.name);
        me.feet.x = t.size + 16 + t.speed * .01f;
        check(hit(me.feet.x, 0) && !step::best(d, me, {}, 8).clears, "too late for movement", "%s", a.name);
        f.age = .5f;
        check(!hit(x, 0), "already passed", "%s", a.name);
    }
    check(shots > 0, "tested the direct flight set", "%d", shots);
}

GK_SIM_TEST(106, "dodge: blast and capture exits depend on the starting offset and shortened dash") {
    for (const char* id : {"ability_blood_bomb", "citadel_ability_hornet_chain"}) {
        const auto& t = row(id);
        th::Danger d;
        d.area = true;
        d.earliest = d.latest = .75f;
        d.radius = t.radius;
        step::Me me{};
        me.body = victim({}).body;
        for (float duration : {.62f, .68f, .72f}) {
            step::Dash dash{393.7f, duration, 2.f / 64, 0};
            me.feet = {};
            check(step::best(d, me, dash, 8).clears, "base dash can leave center", "%s %.2f", id, duration);
            dash.cut = T::most_dash_cut() / 100;
            check(!step::best(d, me, dash, 8).clears, "short dash fails at center", "%s %.2f", id, duration);
            me.feet.x = t.radius - 100;
            check(step::best(d, me, dash, 8).clears, "short dash clears near edge", "%s %.2f", id, duration);
        }
    }
}

GK_SIM_TEST(106, "dodge: Essence Bomb starts arming at rest and never renews the deadline") {
    const auto& t = row("ability_blood_bomb");
    constexpr float tick = 1.f / 64;
    check(about(t.after, .8f, .001f) && about(t.radius, 7 * 39.37f, .1f), "base fuse and radius");
    game::Unit u;
    u.handle = 44;
    u.born = 9;
    u.owner = 3;
    u.enemy = true;
    u.origin = {0, 0, 0};
    land::Bomb bomb;
    land::Contact hit;
    auto frame = [&](int i) { return bomb.observe(u, 10 + i * tick, tick, tick, hit); };
    check(!frame(0) && !frame(1) && !frame(2), "a stationary first sighting has no start time");
    u.origin.x = 40;
    check(!frame(3) && !frame(4) && frame(5), "observe travel and two stationary ticks");
    th::Danger d;
    const auto v = victim({40, 210, 0});
    check(land::predict(t, hit, t.radius, v, d) && d.area && !d.line &&
          about(d.earliest, t.after - 4 * tick, .001f) && about(d.latest, t.after - 3 * tick, .001f),
          "an off-axis blast with a bounded deadline including sample age");
    const float first = d.earliest;
    check(frame(6) && land::predict(t, hit, t.radius, v, d) && about(d.earliest, first - tick, .001f),
          "the timer runs down");
    check(!land::predict(t, hit, t.radius, victim({40, 210, 0}, {0, 300, 0}), d) && !d.area,
          "already running clear");
    check(!land::predict(t, hit, 0, v, d) && !land::predict(t, {{}, -1, -.9f}, t.radius, v, d),
          "unknown radius or expired impact");
    check(!frame(12), "lost samples discard the impact");
    ++u.handle;
    check(!frame(13) && !frame(14), "another projectile cannot inherit the fuse");
}

namespace {
bool floor_trace(V3 a, V3 b, float& frac) {
    frac = b.z < 0 ? a.z / (a.z - b.z) : 1.f;
    return true;
}
} // namespace

GK_SIM_TEST(106, "dodge: Stake flies its arc to the first body on your side or the world, and captures there") {
    const auto& t = row("citadel_ability_hornet_chain");
    check(t.does(T::Effect::Tether) && !t.does(T::Effect::Disarm) &&
          co::by_rule(t, co::Against::Disables) && about(t.radius, 9 * 39.37f, .1f), "capture is a tether");
    check(t.goes_off() && !t.blast() && t.placed() && t.dashable(), "flown like a blast, dashed like an area");
    // Fired level from 100 u up at 1600 u/s, falling at 800 u/s^2: the floor
    // at 0.5 s, 800 u out.
    th::Flying f;
    f.at = {0, 0, 100};
    f.velocity = {1600, 0, 0};
    f.gravity = 800;
    f.life = 3;
    th::Danger d[2];
    int n = th::from_blast(t, f, t.radius, nullptr, 0, floor_trace, victim({790, 290, 0}), d);
    // Chords 0.2 s long place it within 20 u.
    check(n == 1 && d[0].area && about(d[0].center.x, 800, 20) && about(d[0].center.z, 0, 5) &&
              about(d[0].earliest, .5f - 1.f / 64, .015f) && about(d[0].latest, .5f + 1.f / 64, .015f),
          "a body it misses is captured where it lands", "%d %.1f %.1f", n, n ? d[0].center.x : 0.f,
          n ? d[0].center.z : 0.f);
    // The server measures to a capsule as wide as the hull's diagonal.
    const float wide = t.radius + std::hypot(16.f, 16.f);
    check(n == 1 && about(d[0].radius, wide - 16, .01f), "the capture reaches the hull's corners");
    check(th::from_blast(t, f, t.radius, nullptr, 0, floor_trace, victim({800, 372, 0}), d) == 1,
          "inside the corner's reach");
    check(th::from_blast(t, f, t.radius, nullptr, 0, floor_trace, victim({800, 380, 0}), d) == 0, "outside it");
    // Lower, a teammate on the way stops it.
    f.at = {0, 0, 60};
    th::Mark mate{{300, 0, 0}, {}, victim({}).body};
    n = th::from_blast(t, f, t.radius, &mate, 1, floor_trace, victim({500, 200, 0}), d);
    check(n == 1 && d[0].area && d[0].center.x < 300 && d[0].earliest < .2f, "a teammate in the way", "%d", n);
    // At you: the direct hit, and where it lands if you leave its line.
    n = th::from_blast(t, f, t.radius, nullptr, 0, floor_trace, victim({300, 0, 0}), d);
    check(n == 2 && d[0].line && d[1].area && d[0].earliest < d[1].earliest, "a direct hit", "%d", n);
    // A lob landing 2.6 s out is traced across commands, each chord once.
    f = {};
    f.at = {0, 0, 0};
    f.velocity = {400, 0, 1040};
    f.gravity = 800;
    f.life = 3;
    th::Arc arc;
    const auto v = victim({1040, 100, 0});
    n = th::from_blast(t, f, t.radius, nullptr, 0, floor_trace, v, d, &arc);
    check(n == 0 && arc.wall < 0 && arc.clear > 2, "the first command traces part of the flight", "%.2f", arc.clear);
    n = th::from_blast(t, f, t.radius, nullptr, 0, floor_trace, v, d, &arc);
    check(n == 1 && d[0].area && about(d[0].center.x, 1040, 4) && about(d[0].earliest, 2.6f - 1.f / 64, .01f),
          "the next finds where it lands", "%d %.3f", n, n ? d[0].earliest : -1.f);
}

GK_SIM_TEST(106, "dodge: the dash deadline depends on exit distance, slowing and available paths") {
    const auto& t = row("ability_blood_bomb");
    step::Me me;
    me.body = victim({}).body;
    step::Dash dash;
    step::Pick pick;
    th::Danger d;
    const th::Danger* list[] = {&d};
    constexpr float tick = 1.f / 64;
    auto deadline = [&](float distance) {
        for (int i = 48; i > 0; --i) {
            const float time = i * tick - t.after;
            if (!land::predict(t, {{-distance, 0, 0}, time, time}, t.radius, victim({}), d)) continue;
            if (step::commit(list, 1, me, dash, 8, tick, pick)) return i;
        }
        return 0;
    };
    const int edge = deadline(200), middle = deadline(0);
    check(edge > 0 && middle > edge && middle > 20, "wide exit starts sooner", "%d vs %d", middle, edge);
    check(!step::commit(list, 1, me, dash, 8, tick, pick, 0), "no free direction");
    dash.cut = .45f;
    check(deadline(0) == 0 && deadline(200) > edge, "shortened dash cannot clear the center and needs longer at the edge");
    check(!step::commit(list, 1, me, dash, 8, 0, pick), "unknown tick");
}

GK_SIM_TEST(106, "dodge: leave room for the hull corners and travel during two command ticks") {
    constexpr float tick = 1.f / 64;
    step::Me me;
    me.body = victim({}).body;
    step::Dash dash;
    const float spare = step::margin(me, dash, tick);
    check(spare > 2 * tick * dash.distance / dash.duration && spare > 8, "reserve includes the corner");
    th::Danger d;
    d.area = true;
    d.earliest = d.latest = .9f;
    d.radius = dash.distance - me.body.radius - spare + .1f;
    const th::Danger* one = &d;
    check(step::best(d, me, dash, 8).clears && !step::best(d, me, dash, spare).clears,
          "a marginal exit is rejected even at full travel");
    d.radius -= .2f;
    check(step::best(d, me, dash, spare).clears, "past the margin a full dash works");
    dash.cut = .25f;
    check(!step::best(d, me, dash, spare).clears, "a slow puts the same exit out of reach");
    dash.twice = true;
    d.earliest = d.latest = 1.5f;
    check(step::best(d, me, dash, spare).clears, "two legal legs reach the exit");
    dash.twice = false;
    dash.cut = 0;
    d.center = {-100, 0, 0};
    d.radius = 225;
    step::Pick pick;
    bool prepared = false, pressed = false;
    for (int i = 45; i >= 1; --i) {
        d.earliest = d.latest = i * tick;
        if (step::commit(&one, 1, me, dash, spare, tick, pick)) {
            pressed = prepared && pick.way == 0 && pick.room > spare;
            break;
        }
        prepared = pick.prepare && pick.way == 0;
    }
    check(pressed, "movement is prepared one command before pressing");
    d.center = {100, 0, 0};
    check(!step::best(&one, 1, me, dash, spare, 1).clears && step::best(d, me, dash, spare).way == 4,
          "a moved landing invalidates the prepared direction");
    check(!step::best(&one, 1, me, dash, spare, 0).clears, "no route through a wall");
    d.earliest = d.latest = .9f;
    d.radius = 20;
    d.center = {300, 0, 0};
    const V3 forward{1, 0, 0};
    auto short_dash = dash;
    short_dash.distance *= .55f;
    check(step::room(d, me, dash, forward) > spare && step::room(d, me, short_dash, forward) > spare,
          "both endpoint distances clear the small area");
    dash.cut = .45f;
    check(step::room(d, me, dash, forward) < 0, "a partial slow can end inside the area between those endpoints");
}

GK_SIM_TEST(106, "threats: tracked items follow a strafing target without a tracking timeout") {
    const char* ids[] = {"upgrade_glitch", "upgrade_withering_whip", "upgrade_greater_withering_whip",
                         "upgrade_containment", "upgrade_focus_lens", "upgrade_rupture", "upgrade_spirit_sap"};
    for (const char* id : ids) {
        const auto& t = row(id);
        check(t.delivery == T::Delivery::Homing && !t.sidesteppable(), "never dash", "%s", id);
        const auto v = victim({400, 0, 0}, {0, 300, 0});
        th::Danger d;
        check(!th::from_cast(t, caster(), {t.delay, 0}, v, d), "wait for the real lock", "%s", id);
        th::Flying f;
        f.at = {0, 0, 40};
        f.launch_speed = t.speed;
        check(!th::from_projectile(&t, f, v, d), "no observed victim", "%s", id);
        f.target = v.handle;
        check(th::from_projectile(&t, f, v, d) && d.selected, "first tick with launch speed", "%s", id);
        const float first = d.earliest;
        auto close = f;
        close.at = {400 - t.size - v.body.radius - .005f * t.speed, 0, 36};
        close.life = .007f;
        check(th::from_projectile(&t, close, victim({400, 0, 0}), d) && about(d.earliest, .005f, .00001f)
              && !d.line && d.selected, "contact in the last partial tick", "%s", id);
        close.life = .004f;
        check(!th::from_projectile(&t, close, victim({400, 0, 0}), d), "expires before contact", "%s", id);
        f.at.x = 320;
        check(th::from_projectile(&t, f, v, d) && d.earliest < first, "contact approaches", "%s", id);
        f.life = 0;
        check(!th::from_projectile(&t, f, v, d), "expired", "%s", id);
        f.life = th::kAhead;
        f.velocity = {t.speed, 0, 0};
        f.target = v.handle + 0x8000;
        check(!th::from_projectile(&t, f, v, d), "same index, wrong serial", "%s", id);
        f.target = v.handle;
        check(th::from_projectile(&t, f, v, d) && !d.line && !d.sure, "in flight", "%s", id);
        check(co::wanted(d, co::Wants{co::Against::TrackedItems}), "guard eligible", "%s", id);
        f.target = v.handle + 1;
        check(!th::from_projectile(&t, f, v, d), "teammate targeted", "%s", id);
        f.target = 0;
        f.velocity.x *= -1;
        check(!th::from_projectile(&t, f, v, d), "travelling away", "%s", id);
    }
}

GK_SIM_TEST(106, "threats: continuous contact and finite tracking") {
    const auto& t = row("ability_sleep_dagger");
    th::Danger d;
    th::Flying f;
    f.at = {0, 0, 36};
    f.velocity = {8000, 0, 0};
    f.radius = 4;
    const auto v = victim({60, 0, 0});
    check(th::from_projectile(&t, f, v, d) && d.line && about(d.earliest, .005f, .00001f),
          "straight flight passes through the entire body between samples");
    combat::sidestep::Me me;
    me.feet = v.path.p[0];
    me.body = v.body;
    check(about(combat::sidestep::room(d, me, {}, {}), -20, .001f), "dash clearance sees the same contact");
    f.at.z = 76.01f;
    check(!th::from_projectile(&t, f, v, d), "above the rounded cap");
    f.at.z = 76;
    check(th::from_projectile(&t, f, v, d) && about(d.earliest, .0075f, .00001f), "grazes the cap");
    f.at.z = 36;
    f.velocity = {1000, 0, 0};
    f.tracking = 1.f / 64;
    const auto crossing = victim({500, 0, 0}, {0, 300, 0});
    check(!th::from_projectile(nullptr, f, crossing, d), "steering stops at its deadline");
    f.tracking = 1;
    check(th::from_projectile(nullptr, f, crossing, d) && !d.line, "longer tracking reaches the moving target");
}

GK_SIM_TEST(106, "threats: Telekinesis lifts the hero Wraith picked, as its delay ends") {
    const T::Threat& lift = row("citadel_ability_psychic_lift");
    check(lift.delivery == T::Delivery::Unit, "the row is there");
    th::Danger d;
    const th::Victim v = victim({300, 0, 0});
    auto chosen = caster();
    check(!th::from_cast(lift, chosen, {.45f, 1.25f}, v, d), "aim alone cannot confirm the lift");
    chosen.picked = v.handle;
    check(!th::from_cast(lift, chosen, {0, 1.25f}, v, d), "channel has begun");
    check(th::from_cast(lift, chosen, {.45f, 1.25f}, v, d) && d.selected, "pending confirmed lift");
    check(about(d.earliest, .45f, .001f) && about(d.latest, .45f, .001f), "once, as the delay ends", "%.3f %.3f",
          d.earliest, d.latest);
    check(d.stoppable && d.stage == th::Stage::Casting && d.attacker == 3 && d.victim == 7,
          "invulnerability stops it; still casting");
    // Picked as the cast starts: running out of its reach during the delay
    // doesn't save you.
    th::Danger run;
    check(th::from_cast(lift, chosen, {.45f, 1.25f}, victim({300, 0, 0}, {346, 0, 0}), run) &&
              about(run.earliest, .45f, .001f),
          "running away doesn't save you", "%.3f s", run.earliest);
    // 30 degrees off the aim: someone else is picked.
    const float a = 30 * 3.14159265f / 180;
    check(!th::from_cast(lift, caster(), {.45f, 1.25f}, victim({300 * std::cos(a), 300 * std::sin(a), 0}), d),
          "off the aim: not picked");
    auto locked = caster({-1, 0, 0});
    locked.picked = v.handle;
    check(th::from_cast(lift, locked, {.12f, 1.25f}, victim({600, 0, 0}), d) &&
              about(d.earliest, .12f, .001f) && !d.line, "confirmed victim after turning away and leaving range");
    locked = caster();
    locked.picked = v.handle + 1;
    check(!th::from_cast(lift, locked, {.12f, 1.25f}, v, d), "selected teammate even while facing us");
    // Out of its 10 m.
    check(!th::from_cast(lift, caster(), {.45f, 1.25f}, victim({600, 0, 0}), d), "out of reach: nothing");
}

GK_SIM_TEST(106, "threats: Telekinesis on you from its cast particle, with no server") {
    namespace pt = game::particles;
    const T::Threat& lift = row("citadel_ability_psychic_lift");
    const auto* kit = game::kit::ability("citadel_ability_psychic_lift");
    check(kit && lift.delay > 0, "the kit and the delay are there");
    if (!kit) return;
    // Wraith (index 5, an enemy holding it) and you (index 7, the victim's handle).
    game::Hero heroes[2];
    heroes[0].handle = 5 | 3u << 15; heroes[0].enemy = true; heroes[0].alive = true;
    heroes[0].slot[3].kit = kit;
    heroes[1].handle = 9 | 3u << 15; heroes[1].alive = true;
    const th::Victim v = victim({300, 0, 0});
    // As a match logged it: on the hero it lifts, Wraith on points 0 and 2.
    pt::Particle p;
    p.name = pt::hash("particles/abilities/wraith/wraith_psychic_lift_cast.vpcf");
    p.first = pt::named(p.name, p.named);
    p.index = 40;
    p.entity = 7;
    p.points = 4;
    for (int i = 0; i < 4; ++i) { p.point[i].point = i; p.point[i].entity = i % 2 ? 7 : 5; }
    th::Danger d;
    check(th::lift_from_particle(p, heroes, 2, v, .05f, .12f, d), "the particle on you names the lift");
    check(d.selected && d.stage == th::Stage::Casting && d.attacker == heroes[0].handle && d.source == 40,
          "Wraith's lift, picked, still casting");
    check(about(d.earliest, lift.delay - .17f, .001f) && about(d.latest, d.earliest, .001f),
          "the delay less the particle's age at the command", "%.3f", d.earliest);
    check(parry::spell_pick(&d, 1, 1.f / 64, .8f) == 0, "Counterspell takes it");
    check(!th::lift_from_particle(p, heroes, 2, v, lift.delay, .12f, d), "its moment gone: nothing");
    p.ended = 1;
    check(!th::lift_from_particle(p, heroes, 2, v, .05f, .12f, d), "a cast cut short: nothing");
    p.ended = 0;
    p.entity = 9;
    for (int i = 1; i < 4; i += 2) p.point[i].entity = 9;
    check(!th::lift_from_particle(p, heroes, 2, v, .05f, .12f, d), "on a teammate: not yours");
    p.entity = 7;
    for (int i = 1; i < 4; i += 2) p.point[i].entity = 7;
    heroes[0].slot[3].kit = nullptr;
    check(!th::lift_from_particle(p, heroes, 2, v, .05f, .12f, d), "no involved enemy holds it: nothing");
}

GK_SIM_TEST(106, "threats: Knockdown's stun lands 2 s after the cast") {
    const T::Threat& knock = row("upgrade_target_stun");
    th::Danger d;
    check(th::from_cast(knock, caster(), {.1f, 0}, victim({1200, 0, 0}), d), "picked within 45 m");
    check(about(d.earliest, 2.1f, .001f), "the cast delay, then its stun delay", "%.3f s", d.earliest);
}

GK_SIM_TEST(106, "threats: a straight shot misses a hero strafing out of its line") {
    T::Threat shot = row("citadel_ability_hook");
    shot.delivery = T::Delivery::Projectile;
    shot.speed = 1200;
    shot.size = 10;
    shot.range = 2000;
    th::Danger d;
    check(th::from_cast(shot, caster(), {.2f, 0}, victim({900, 0, 0}), d), "standing in its line: hit");
    check(about(d.earliest, .2f + (900 - 26) / 1200.f, .03f), "when it gets there", "%.3f s", d.earliest);
    check(!th::from_cast(shot, caster(), {.2f, 0}, victim({900, 0, 0}, {0, 350, 0}), d), "strafing at 350 u/s: miss");
}

GK_SIM_TEST(106, "threats: Death Slam locks after its lock time, and keeps trying for its channel") {
    const T::Threat& slam = row("citadel_ability_lash_ultimate");
    th::Danger d;
    check(th::from_cast(slam, caster(), {.3f, 2.3f}, victim({500, 100, 0}), d), "in front within 20 m");
    check(about(d.earliest, 1.f, .01f) && about(d.latest, 2.6f, .01f) && about(d.grace, .7f, .01f),
          "locked 0.7 s after it goes off, until the channel ends", "%.2f %.2f %.2f", d.earliest, d.latest, d.grace);
    check(!th::from_cast(slam, caster({-1, 0, 0}), {.3f, 2.3f}, victim({500, 0, 0}), d), "behind Lash: no lock");
}

GK_SIM_TEST(106, "threats: Scorn and Affliction pulse around the caster at the end of their own delays") {
    constexpr float metre = 39.37f;
    std::ofstream log(folder() + "/circles.csv");
    log << "ability,facing_step,start_m,speed_mps,delay_s,contact_s\n";
    const struct { const char* id; float delay; } effects[] = {
        {"ability_intimidate", .2f}, {"synth_affliction", .6f},
    };
    for (const auto& effect : effects) {
        const auto& t = row(effect.id);
        const auto* kit = game::kit::ability(effect.id);
        check(kit && kit->aim == game::kit::Aim::Self && t.delivery == T::Delivery::Around,
              "self-centred, no directional selection", "%s", effect.id);
        check(about(t.radius, 9 * metre, .1f) && about(t.delay, effect.delay, .0001f) &&
              t.after == 0 && t.channel == 0, "one application, distinct from subsequent ticks", "%s", effect.id);
        auto c = caster();
        c.feet = {215, -387, 42};
        c.eye = c.feet + V3{0, 0, 64};
        th::Danger d;
        auto contact = [&](float x, float y, float speed = 0) {
            const auto v = victim(c.feet + V3{x * metre, y * metre, 0}, {speed * metre, 0, 0});
            return th::from_cast(t, c, {t.delay, t.channel}, v, d);
        };
        int failures = 0, inward = 0, outward = 0;
        for (int i = 0; i < 16; ++i) {
            const float angle = i * .3926990817f;
            c.aim = {std::cos(angle), std::sin(angle), 0};
            if (!contact(-8, 0) || !contact(0, -8) || !contact(0, 8) || !contact(8, 0) ||
                !about(d.earliest, effect.delay, .0001f) || d.earliest != d.latest ||
                contact(8, 7) || contact(0, 10) || contact(-10, 0)) ++failures;
            auto crossing = [&](float start, float speed) {
                const bool hit = contact(start, 0, speed);
                log << effect.id << ',' << i << ',' << start << ',' << speed << ',' << t.delay << ',';
                if (hit) {
                    if (!about(d.earliest, effect.delay, .0001f) || d.earliest != d.latest) ++failures;
                    log << d.earliest;
                }
                log << '\n';
                return hit;
            };
            outward += crossing(7.9f, 4);
            inward += crossing(10.9f, -4);
        }
        check(failures == 0, "turning leaves the circular footprint unchanged", "%s", effect.id);
        // The dash leaves it as an impact area: the circle where the caster
        // stands, at the data's radius until the live one is read.
        c.aim = {1, 0, 0};
        check(t.dashable() && contact(-8, 0) && d.area && d.spatial() && !d.line && length(d.center - c.feet) < .001f &&
                  about(d.radius, t.radius, .001f),
              "an area the dash can leave", "%s", effect.id);
        const bool longer = effect.delay > .4f;
        check(outward == (longer ? 0 : 16), "walking out during the longer windup", "%s", effect.id);
        check(inward == (longer ? 16 : 0), "walking in during the longer windup", "%s", effect.id);
    }
    log.close();
    check(bool(log), "wrote the circle crossing samples");
}

GK_SIM_TEST(106, "threats: Crippling Slash and the satchel's burst are circles the dash can leave") {
    const T::Threat& slash = row("ability_werewolf_cripplingslash");
    const T::Threat& satchel = row("synth_pulse");
    check(slash.prediction == T::Prediction::Pulse && slash.dashable() && slash.channel == 0,
          "Crippling Slash: once, as its delay ends");
    check(satchel.prediction == T::Prediction::Pulse && satchel.delivery == T::Delivery::Around &&
              satchel.dashable() && satchel.channel > 0,
          "the satchel: around Pocket, at its channel's end");
    th::Danger d;
    check(th::from_cast(slash, caster(), {.15f, 0}, victim({300, 0, 0}), d) && d.area &&
              about(d.earliest, .15f, .001f) && d.earliest == d.latest,
          "inside 10 m: an area at the delay's end");
    check(!th::from_cast(slash, caster(), {.15f, 0}, victim({500, 0, 0}), d), "outside it: nothing");
    // Half a second into its 1.5 s channel: it may burst at any moment until the end.
    check(th::from_cast(satchel, caster(), {-.5f, 1.5f}, victim({400, 0, 0}), d) && d.area &&
              d.earliest == 0 && about(d.latest, 1.f, .001f),
          "in the channel: from now to its end", "%.2f %.2f", d.earliest, d.latest);
    check(!th::from_cast(satchel, caster(), {-.5f, 1.5f}, victim({600, 0, 0}), d), "past 12 m: nothing");
}

GK_SIM_TEST(106, "threats: Paige's area and Icicle Drop land where they were cast, after their delay") {
    for (const char* id : {"ability_bookworm_aoemagic", "upgrade_icicle_drop"}) {
        const T::Threat& t = row(id);
        check(t.spot() && t.dashable() && t.after > 0 && t.radius > 0, "a hit at the cast's ground point", "%s", id);
        const V3 at{1000, 200, 0};
        th::Danger d;
        check(th::from_spot(t, at, t.radius, 1, victim(at + V3{100, 0, 0}), d) && d.area && d.spatial() &&
                  length(d.center - at) < .001f && d.radius == t.radius && about(d.earliest, 1, .001f) &&
                  about(d.latest, 1 + th::kSpotThink, .001f),
              "standing in it: the area, until the next think", "%s", id);
        check(!th::from_spot(t, at, t.radius, 1, victim(at + V3{t.radius + 60, 0, 0}), d), "outside: nothing",
              "%s", id);
        check(!th::from_spot(t, at, t.radius, 1, victim(at + V3{t.radius - 40, 0, 0}, {200, 0, 0}), d),
              "walking out before it lands: nothing", "%s", id);
        check(!th::from_spot(t, at, t.radius, 1, victim(at + V3{0, 0, t.radius + 100}), d), "a floor above: nothing",
              "%s", id);
        check(th::from_spot(t, at, t.radius, -.05f, victim(at), d) && d.earliest == 0,
              "due this think: still coming", "%s", id);
        check(!th::from_spot(t, at, t.radius, -.2f, victim(at), d), "gone off already: nothing", "%s", id);
    }
    const T::Threat& slash = row("ability_werewolf_cripplingslash");
    th::Danger d;
    check(!th::from_spot(slash, {}, 300, 1, victim({}), d), "only for a ground point");
}

GK_SIM_TEST(106, "threats: Seismic Impact around Abrams, Bullet Dance through invulnerability") {
    const T::Threat& leap = row("citadel_ability_bull_leap");
    th::Danger d;
    check(th::from_cast(leap, caster(), {.1f, 0}, victim({0, 300, 0}), d), "within its radius");
    check(!th::from_cast(leap, caster(), {.1f, 0}, victim({0, 500, 0}), d), "outside it");
    const T::Threat& dance = row("ability_bullet_flurry");
    check(th::from_cast(dance, caster(), {.4f, 0}, victim({200, 0, 0}), d) && !d.stoppable,
          "Bullet Dance lands, and invulnerability doesn't stop it");
}

GK_SIM_TEST(106, "threats: a projectile already flying, straight and homing") {
    th::Flying f;
    f.at = {0, 0, 40};
    f.velocity = {1500, 0, 0};
    f.radius = 12;
    th::Danger d;
    check(th::from_projectile(nullptr, f, victim({600, 0, 0}), d) && d.sure, "straight at us: sure");
    check(about(d.earliest, (600 - 28) / 1500.f, .03f), "when", "%.3f s", d.earliest);
    check(!th::from_projectile(nullptr, f, victim({600, 0, 0}, {0, 400, 0}), d), "sidestepped");
    f.velocity = {675, 0, 0};
    f.tracking = 1;
    check(!th::from_projectile(T::by_id("citadel_ability_psychic_lift"), f, victim({400, 0, 0}), d),
          "no second hit from the visual trail");
    check(th::from_projectile(nullptr, f, victim({400, 60, 0}, {0, 300, 0}), d) &&
              !d.sure,
          "homing: follows the strafe");
}

GK_SIM_TEST(106, "threats: an ability bullet the server said was fired, aged from when it arrived") {
    const T::Threat* dagger = T::by_id("ability_sleep_dagger");
    if (!dagger) return skip("the table lacks Sleep Dagger");
    game::fired::Shot s;
    s.as_bullet = true;
    s.origin = {0, 0, 40};
    s.angles = {0, 0, 0};          // along +x
    s.speed = 2000;
    s.radius = 10;
    s.range = 3000;
    th::Danger d;
    check(th::from_shot(dagger, s, 0, victim({1000, 0, 0}), d) && d.sure && d.stage == th::Stage::Flying,
          "fired at us: it lands, sure");
    check(about(d.earliest, (1000 - 26) / 2000.f, .03f), "when it gets there", "%.3f s", d.earliest);
    th::Danger later;
    check(th::from_shot(dagger, s, .25f, victim({1000, 0, 0}), later) && about(later.earliest, d.earliest - .25f, .03f),
          "a quarter second old: a quarter second sooner", "%.3f s", later.earliest);
    check(later.line && about(later.from.x, 500, 1), "a line from where it is now", "%.1f", later.from.x);
    check(!th::from_shot(dagger, s, 0, victim({1000, 0, 0}, {0, 400, 0}), d), "strafing out of its line: miss");
    check(!th::from_shot(dagger, s, 0, victim({3500, 0, 0}), d), "past its range: nothing");
    s.angles = {0, 90, 0};         // along +y
    check(!th::from_shot(dagger, s, 0, victim({1000, 0, 0}), d), "fired the other way: nothing");
    // Without speed or range in the message: the threat's own.
    s.angles = {0, 0, 0};
    s.speed = 0;
    s.range = 0;
    check(th::from_shot(dagger, s, 0, victim({1000, 0, 0}), d) &&
              about(d.earliest, (1000 - 26) / dagger->speed, .03f),
          "the row's speed when the message has none", "%.3f s at %.0f u/s", d.earliest, dagger->speed);
    s.removed = true;
    check(!th::from_shot(dagger, s, 0, victim({1000, 0, 0}), d), "ended early by the server: nothing");
    s.removed = false;
    s.as_bullet = false;
    check(!th::from_shot(dagger, s, 0, victim({1000, 0, 0}), d), "a gun's bullet: not an ability's");
}

GK_SIM_TEST(106, "counter: the rule, then each one set apart from it") {
    const T::Threat* dagger = T::by_id("ability_sleep_dagger");
    const T::Threat* sap = T::by_id("upgrade_spirit_sap");
    const T::Threat* dance = T::by_id("ability_bullet_flurry");
    if (!dagger || !sap || !dance) return skip("the table lacks Sleep Dagger, Spirit Sap or Bullet Dance");
    co::Wants w{co::Against::Disables};
    check(co::wanted(*dagger, w) && !co::wanted(*sap, w), "Disables: the dagger sleeps, Spirit Sap doesn't");
    const uint32_t on[] = {sap->token, dance->token};
    const uint32_t off[] = {dagger->token};
    w.on = on;
    w.n_on = 2;
    w.off = off;
    w.n_off = 1;
    check(co::wanted(*sap, w), "Spirit Sap picked: dodged");
    check(!co::wanted(*dagger, w), "Sleep Dagger set apart: not dodged");
    check(!co::wanted(*dance, w), "Bullet Dance picked: still not, it goes through invulnerability");
    check(co::stoppable(*sap) && !co::stoppable(*dance), "what invulnerability can stop");
}

GK_SIM_TEST(106, "counter: Stone Form's cover goes up just before the hit, never after") {
    const T::Threat* lift = T::by_id("citadel_ability_psychic_lift");
    const T::Threat* dance = T::by_id("ability_bullet_flurry");
    const T::Threat* slam = T::by_id("citadel_ability_lash_ultimate");
    if (!lift || !dance || !slam) return skip("the table lacks Telekinesis, Bullet Dance or Death Slam");
    const co::Cover cover{2 / 64.f, 1.8f};
    th::Danger d{};
    d.threat = lift;
    d.stoppable = true;
    d.earliest = d.latest = .8f;
    check(co::decide(&d, 1, cover, .15f, co::Against::Ultimates) < 0, "0.8 s out: not yet");
    d.earliest = d.latest = .15f;
    check(co::decide(&d, 1, cover, .15f, co::Against::Ultimates) == 0, "0.15 s out: now");
    d.earliest = d.latest = .005f;
    check(co::decide(&d, 1, cover, .15f, co::Against::Ultimates) < 0, "before the cover can start: too late");
    // A lock-on: pressed before the lock fills, the cover outlasting all but
    // less than a fresh lock of its channel.
    th::Danger l{};
    l.threat = slam;
    l.stoppable = true;
    l.earliest = .15f;
    l.latest = .15f + 1.6f;
    l.grace = .7f;
    check(co::decide(&l, 1, cover, .15f, co::Against::Disables) == 0, "Death Slam: before the lock fills");
    l.latest = .15f + 3;
    check(co::decide(&l, 1, cover, .15f, co::Against::Disables) < 0, "a lock that could fill again after: wait");
    // Through invulnerability: never.
    th::Danger b{};
    b.threat = dance;
    b.stoppable = false;
    b.earliest = b.latest = .1f;
    check(co::decide(&b, 1, cover, .15f, co::Against::Everything) < 0, "Bullet Dance: no point");
    // The filter: a non-ultimate disable only when Disables or Everything.
    th::Danger s{};
    s.threat = T::by_id("ability_sleep_dagger");
    s.stoppable = true;
    s.earliest = s.latest = .1f;
    check(s.threat && co::decide(&s, 1, cover, .15f, co::Against::Ultimates) < 0 &&
              co::decide(&s, 1, cover, .15f, co::Against::Disables) == 0,
          "Sleep Dagger: a disable, not an ultimate");
}

GK_SIM_TEST(106, "dodge: a falling shot drops into a body it would pass over straight") {
    static const T::Threat lob{"test_lob", 1, T::Delivery::Projectile, 0, 0, 0, 0, 0, 1000, 10,
                               0, 0, 0, 0, 0, T::Prediction::Direct, 1};
    th::Flying f;
    f.at = {0, 0, 200};
    f.velocity = {1000, 0, 0};
    f.life = 2;
    th::Danger d;
    const auto v = victim({600, 0, 0});
    check(!th::from_projectile(&lob, f, v, d), "straight: over the head");
    f.gravity = 800;
    check(th::from_projectile(&lob, f, v, d) && d.line && d.gravity == 800 && d.earliest > .5f && d.earliest < .6f,
          "falling: into the body", "%.3f s", d.earliest);
    check(about(d.line_at(.5f).z, 100, .01f), "half a second down: 100 u lower");
    step::Me me{};
    me.body = v.body;
    me.feet = {600, 0, 0};
    check(step::room(d, me, {}, {}) <= 0, "the planner bends the line into you");
    th::Danger straight = d;
    straight.gravity = 0;
    check(step::room(straight, me, {}, {}) > 0, "unbent it passes over");
    // An ability bullet's fall: the message's scale, else the row's, times sv_gravity.
    game::fired::Shot s;
    s.as_bullet = true;
    s.origin = {0, 0, 200};
    s.speed = 1000;
    s.range = 2000;
    check(th::from_shot(&lob, s, 0, v, d, 800) && d.gravity == 800, "a shot falls at the row's scale");
    s.gravity = .5f;
    th::Flying sf;
    check(th::shot_flight(&lob, s, .1f, 800, sf) && sf.gravity == 400 && about(sf.at.z, 197.6875f, .001f) &&
              about(sf.velocity.z, -43.125f, .001f), "the message's scale, aged, in ticks");
    // 32 ticks of 1/64 s, speed first: 800 x (1/64)^2 x 32 x 33 / 2 = 103.125 u down.
    s.origin = {0, 0, 100};
    s.speed = 1600;
    s.gravity = 1;
    check(th::shot_flight(&lob, s, .5f, 800, sf) && about(sf.at.x, 800, .01f) && about(sf.at.z, -3.125f, .001f),
          "level at 1600 u/s, half a second: the server's stepped fall", "%.4f, %.4f", sf.at.x, sf.at.z);
}

namespace {
float g_wall = 0;   // x of a wall across the world; 0: none
bool wall_trace(V3 a, V3 b, float& frac) {
    frac = 1;
    if (g_wall > 0 && a.x < g_wall && b.x >= g_wall) frac = (g_wall - a.x) / (b.x - a.x);
    return true;
}
bool blind_trace(V3, V3, float&) { return false; }
int g_traces = 0, g_allowed = 1000;   // traces made; how many more answer
bool counted_trace(V3 a, V3 b, float& frac) {
    if (g_allowed-- <= 0) return false;
    ++g_traces;
    return wall_trace(a, b, frac);
}
} // namespace

GK_SIM_TEST(106, "dodge: a blast goes off on you, a teammate or the world") {
    const auto& pillow = row("ability_familiar_ability02");
    check(pillow.blast() && pillow.dashable() && !pillow.sidesteppable() && pillow.radius > 0,
          "Pillow Toss is a blast");
    // Vexing Bolt flies down the aim before any recast turns it; Alchemical
    // Flask goes off by its class's touch. Both also at their lifetime's end.
    for (const char* id : {"ability_magician_magicbolt", "ability_warden_crowd_control"}) {
        const auto& t = row(id);
        check(t.blast() && t.dashable() && !t.has(T::Flag::UnitPick) && t.has(T::Flag::EndBlast) && t.radius > 100,
              "a blast that also goes off where its flight ends", "%s", id);
    }
    const float r = pillow.radius;
    th::Flying f;
    f.at = {0, 0, 40};
    f.velocity = {pillow.speed, 0, 0};
    f.life = 1.2f;
    th::Danger d[2];
    // At you, a wall behind: the direct hit and where it would go off past you.
    g_wall = 800;
    int n = th::from_blast(pillow, f, r, nullptr, 0, wall_trace, victim({400, 0, 0}), d);
    check(n == 2 && d[0].line && d[0].sure && d[1].area && about(d[1].center.x, 800, 1) &&
              about(d[1].radius, r + pillow.speed / 64, .01f) &&
              d[0].earliest < d[1].earliest && about(d[0].life, 800 / pillow.speed, .02f),
          "direct hit and the wall behind", "%d", n);
    step::Me me{};
    me.body = victim({}).body;
    me.feet = {400, 0, 0};
    const th::Danger* both[2] = {&d[0], &d[1]};
    check(step::best(both, 2, me, {}, 8).clears, "a dash leaves both");
    // Off to the side, a wall just past you: only the blast reaches.
    g_wall = 420;
    n = th::from_blast(pillow, f, r, nullptr, 0, wall_trace, victim({400, 150, 0}), d);
    check(n == 1 && d[0].area && d[0].stage == th::Stage::Impact, "the blast beside you", "%d", n);
    // Off to the side, open ground: it goes off on nothing near you.
    g_wall = 0;
    check(th::from_blast(pillow, f, r, nullptr, 0, wall_trace, victim({400, 150, 0}), d) == 0, "a clean miss");
    // A teammate in front takes it, unless they step aside: the blast at
    // them, and the direct hit on you behind them, its line flown on past you.
    th::Mark mate{{200, 0, 0}, {}, victim({}).body};
    g_wall = 800;
    n = th::from_blast(pillow, f, r, &mate, 1, wall_trace, victim({450, 0, 0}), d);
    check(n == 2 && d[0].line && d[0].shielded && d[1].area && !d[1].shielded && d[1].center.x < 200 &&
              about(d[0].life, 800 / pillow.speed, .02f),
          "a teammate in front: the blast at them, the shielded hit on you", "%d", n);
    // Along the line no longer counts as clear: the pillow reaches you there too.
    me.feet = {450, 0, 0};
    step::Way way[8];
    step::ways(0, way);
    const th::Danger* shield[2] = {&d[0], &d[1]};
    const step::Pick around = step::best(shield, 2, me, {}, 8);
    check(around.clears && around.way >= 0 && std::fabs(way[around.way].dir.y) > .5f,
          "a dash leaves both, off the line rather than along it", "way %d: line %.0f %.0f %.0f, area %.0f %.0f %.0f",
          around.way, step::room(d[0], me, {}, way[0].dir), step::room(d[0], me, {}, way[2].dir),
          step::room(d[0], me, {}, way[4].dir), step::room(d[1], me, {}, way[0].dir),
          step::room(d[1], me, {}, way[2].dir), step::room(d[1], me, {}, way[4].dir));
    // A guard doesn't spend its cooldown on what the teammate takes.
    th::Danger open = d[0];
    open.shielded = false;
    const co::Cover cover{0, 3};
    check(co::decide(&open, 1, cover, 1, co::Against::Everything) == 0 &&
              co::decide(&d[0], 1, cover, 1, co::Against::Everything) < 0,
          "guards skip the shielded hit");
    g_wall = 0;
    n = th::from_blast(pillow, f, r, &mate, 1, wall_trace, victim({600, 0, 0}), d);
    check(n == 2 && d[0].shielded && d[1].area && length(d[1].center - V3{600, 0, 0}) > d[1].radius + 16,
          "a teammate far in front: their blast out of reach, the hit if they step aside", "%d", n);
    // Unknown geometry: the direct hit alone.
    n = th::from_blast(pillow, f, r, nullptr, 0, blind_trace, victim({400, 0, 0}), d);
    check(n == 1 && d[0].line, "no trace: the line only", "%d", n);
    // Past you already: nothing.
    f.age = .5f;
    g_wall = 0;
    check(th::from_blast(pillow, f, r, nullptr, 0, wall_trace, victim({400, 0, 0}), d) == 0, "already past");
    // A removal blast also goes off where its range runs out in the open.
    const auto& frost = row("ability_ice_grenade");
    check(frost.blast() && frost.has(T::Flag::EndBlast) && !pillow.has(T::Flag::EndBlast), "Frost Grenade ends in a blast");
    game::fired::Shot s;
    s.as_bullet = true;
    s.origin = {0, 0, 300};
    s.speed = frost.speed;
    s.range = 800;
    th::Flying sf;
    check(th::shot_flight(&frost, s, 0, 800, sf), "its flight");
    n = th::from_blast(frost, sf, frost.radius, nullptr, 0, wall_trace, victim({850, 100, 0}), d);
    check(n == 1 && d[0].area && about(d[0].earliest, 800 / frost.speed - 1 / 64.f, .01f), "at the end of its range", "%d", n);
    check(th::from_blast(pillow, sf, pillow.radius, nullptr, 0, wall_trace, victim({850, 100, 0}), d) == 0,
          "a touch blast fizzles there");
}

GK_SIM_TEST(106, "dodge: a blast's arc is traced once and kept as it flies") {
    const auto& pillow = row("ability_familiar_ability02");
    th::Flying f;
    f.at = {0, 0, 40};
    f.velocity = {pillow.speed, 0, 0};
    f.life = 1.2f;
    th::Danger d[2];
    g_wall = 800;
    g_traces = 0;
    g_allowed = 1000;
    th::Arc arc;
    int n = th::from_blast(pillow, f, pillow.radius, nullptr, 0, counted_trace, victim({400, 0, 0}), d, &arc);
    const int first = g_traces;
    check(n == 2 && first > 0 && about(arc.wall, 800 / pillow.speed, .01f), "traced to the wall", "%d, %d traces", n,
          first);
    n = th::from_blast(pillow, f, pillow.radius, nullptr, 0, counted_trace, victim({400, 0, 0}), d, &arc);
    check(n == 2 && g_traces == first && about(d[1].center.x, 800, 1), "kept: no trace again", "%d traces", g_traces);
    // Out of traces after one chord: the rest is traced on the next call.
    g_traces = 0;
    g_allowed = 1;
    th::Arc part;
    n = th::from_blast(pillow, f, pillow.radius, nullptr, 0, counted_trace, victim({400, 0, 0}), d, &part);
    check(n == 1 && d[0].line && part.wall < 0 && part.clear > 0, "one chord: the line only", "%d", n);
    g_allowed = 1000;
    n = th::from_blast(pillow, f, pillow.radius, nullptr, 0, counted_trace, victim({400, 0, 0}), d, &part);
    check(n == 2 && about(part.wall, arc.wall, .001f) && g_traces == first, "then on from where it stopped",
          "%d, %d traces", n, g_traces);
    g_wall = 0;
}

GK_SIM_TEST(106, "threats: a projectile's flight read from its launch arc") {
    // Pillow Toss: 1300 u/s across, 120 up, falling at 400 u/s2.
    const V3 at{0, 0, 40}, v0{1300, 0, 120};
    const float g = 400;
    th::ArcFit fit;
    check(th::fit_launch(at, v0, g, {650, 0, 50}, fit) && about(fit.flown, .5f, .001f) && fit.off < .01f &&
              about(fit.velocity.x, 1300, .01f) && about(fit.velocity.z, -80, .01f),
          "on the arc: half a second flown, falling 80 u/s", "%.3f s, %.1f off, z %.1f", fit.flown, fit.off,
          fit.velocity.z);
    check(th::fit_launch(at, v0, g, {650, 6, 47}, fit) && fit.off > 6 && fit.off < 8, "a few units off still fits",
          "%.1f", fit.off);
    check(!th::fit_launch(at, v0, g, {650, 0, 150}, fit) && fit.off > 90, "a bounce leaves the arc", "%.1f", fit.off);
    check(!th::fit_launch(at, v0, g, {650, 120, 50}, fit), "a turn leaves the arc");
    check(!th::fit_launch(at, v0, g, {-200, 0, 40}, fit), "behind its launch");
    check(!th::fit_launch(at, {20, 0, 900}, g, {5, 0, 200}, fit), "near vertical: across tells nothing");
    check(!th::fit_launch({}, {}, g, {650, 0, 50}, fit), "no launch read");
    // Aimed down the lane at an angle: the time comes from the distance
    // along its heading, whatever its direction.
    const V3 diag{919.2f, 919.2f, 120};
    const float t = .8f;
    const V3 seen = at + diag * t - V3{0, 0, .5f * g * t * t};
    const bool diagonal = th::fit_launch(at, diag, g, seen, fit);
    check(diagonal && about(fit.flown, t, .001f) && about(fit.velocity.z, 120 - g * t, .1f), "aimed diagonally",
          "%.3f s", fit.flown);
    // From the arc's velocity the pillow lands where the arc does; from a
    // velocity that has lost its rise it lands far short.
    const float land = (120 + std::sqrt(120.f * 120 + 2 * g * 40)) / g;   // z 40 to 0
    const float flown = .05f;
    const V3 now = at + v0 * flown - V3{0, 0, .5f * g * flown * flown};
    th::fit_launch(at, v0, g, now, fit);
    const float left_arc = (fit.velocity.z + std::sqrt(fit.velocity.z * fit.velocity.z + 2 * g * now.z)) / g;
    const float left_flat = std::sqrt(2 * now.z / g);
    check(about(flown + left_arc, land, .001f) && left_flat < left_arc - .2f,
          "the arc's velocity lands on time, a flat one early", "%.2f s against %.2f s", left_arc, left_flat);
}

GK_SIM_TEST(106, "dodge: Kinetic Carbine needs a fired gun bullet and a reachable exit") {
    const auto& carbine = row("citadel_ability_chrono_kinetic_carbine");
    check(carbine.charged() && carbine.dashable() && carbine.predictable(), "Kinetic Carbine is a charged shot");
    constexpr float tick = 1.f / 64;
    game::fired::Shot s;
    s.shooter = 3;
    s.time = 10;
    s.origin = {0, 0, 48};
    s.shot_id = 42;
    th::Danger d[1];
    const auto far = victim({5000, 0, 0});
    check(!th::from_cast(carbine, caster(), {}, far, d[0]) &&
          !th::charged_shot(carbine, s, 9, 0, tick), "looking along the line during charge is harmless");
    s.from_gun = true;
    s.radius = 4;
    check(!th::charged_shot(carbine, s, 9, 0, tick), "ordinary gun radius");
    s.radius = carbine.size;
    check(!th::charged_shot(carbine, s, 10.1, 0, tick) && !th::charged_shot(carbine, s, 9, 9.8, tick),
          "a charge that starts later or ended earlier is unrelated");
    check(th::charged_shot(carbine, s, 9, 10 - tick, tick) && th::charged_shot(carbine, s, 9, 0, tick),
          "a charge ending with the shot, either arrival order");
    s.removed = true;
    check(!th::from_shot(&carbine, s, 0, far, d[0]), "removed bullet ignored");
    s.removed = false;
    check(!th::from_shot(&carbine, s, .4f, far, d[0]) &&
          !th::from_shot(&carbine, s, 0, victim({5000, 120, 0}), d[0]), "spent and off-target bullets ignored");
    step::Me me;
    me.body = far.body;
    me.feet = {1000, 0, 0};
    const th::Danger* one = d;
    step::Pick p;
    step::Dash dash;
    check(th::from_shot(&carbine, s, 0, victim(me.feet), d[0]) &&
          !step::commit(&one, 1, me, dash, 8, tick, p) && !p.clears, "no dash for a shot too close to escape");
    me.feet = {5000, 0, 0};
    check(th::from_shot(&carbine, s, .10f, far, d[0], 800) && d[0].line && d[0].stage == th::Stage::Flying &&
          d[0].launch == 0 && d[0].gravity > 0 && d[0].earliest > .12f && d[0].earliest < .15f,
          "a real shot ages along the gun trajectory");
    check(step::commit(&one, 1, me, dash, 8, tick, p) && (p.way == 2 || p.way == 6),
          "a sufficiently distant shot allows a sideways dash", "way %d", p.way);
    d[0].source = s.shot_id;
    d[0].attacker = 3;
    dodge::Ledger l;
    l.answer(d[0], dodge::kByDash, 10);
    check(l.held(d[0], dodge::kByDash, 10.1) && !l.held(d[0], dodge::kByDash, 11), "one answer for this flight");
    auto other = d[0];
    ++other.source;
    check(!l.held(other, dodge::kByDash, 10.1), "a different bullet is independent");
    l.take_back(dodge::kByDash, 10);
    check(!l.held(d[0], dodge::kByDash, 10.2), "a press that started no dash holds nothing");
    // A dash still waiting for its moment holds the others off briefly.
    dodge::Ledger q;
    q.plan(d[0], dodge::kByDash, 20, .05);
    check(q.taken(d[0], dodge::kBySpell, 20.02) && !q.taken(d[0], dodge::kBySpell, 20.06),
          "a plan holds the others off until it lapses");
    check(!q.held(d[0], dodge::kByDash, 20.02), "a plan isn't an answer: a charged shot still gets its dash");
    q.answer(d[0], dodge::kByDash, 20.02);
    q.plan(d[0], dodge::kByDash, 20.03, .05);
    check(q.held(d[0], dodge::kByDash, 20.1), "a plan never undoes an answer");
}

GK_SIM_TEST(106, "threats: Hotel Guest's cast is never answered, its gate is recorded") {
    const T::Threat& hotel = row("ability_doorman_hotel");
    check(hotel.delivery == T::Delivery::Unit && !hotel.predictable() && hotel.has(T::Flag::Gated) &&
              hotel.spell_blockable() && hotel.delay == 0,
          "the row: unit target, no cast delay, gated, blockable, no prediction");
    check(!hotel.through_invulnerable(), "its gate is stopped by invulnerability, its later modifiers' Ignores or not");
    const T::Threat& lift = row("citadel_ability_psychic_lift");
    check(lift.prediction == T::Prediction::SelectedLift && !lift.has(T::Flag::Gated), "Telekinesis isn't gated");
}
