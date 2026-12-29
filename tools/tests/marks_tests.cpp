// features/combat/damage and features/abilities/marks_logic: spirit damage
// in the server's order, and the rules behind the hero cards' marks.
#include "features/abilities/hero_values.h"
#include "features/abilities/marks_logic.h"
#include "features/combat/damage.h"
#include "game/rules.h"
#include "game/world.h"
#include "tools/tests/test.h"
#include <cmath>
#include <cstring>

using namespace gk;
using namespace gk::test;
namespace cb = gk::combat;
namespace mk = gk::abilities::marks;
namespace hv = gk::abilities::values;

namespace {
bool near(float a, float b, float eps = .01f) { return std::fabs(a - b) <= eps; }
} // namespace

GK_TEST(59, "spirit damage: amplified, resisted, then the barrier") {
    const cb::SpiritHit h = cb::spirit_hit(100, 20, 25, 30);
    check(near(h.dealt, 90), "100 x 1.2 x 0.75 = 90 dealt", "%.2f", h.dealt);
    check(near(h.to_health, 60), "the barrier takes 30 of it", "%.2f", h.to_health);
    const cb::SpiritHit neg = cb::spirit_hit(100, 0, -10, 0);
    check(near(neg.to_health, 110), "a negative resist adds to it", "%.2f", neg.to_health);
    const cb::SpiritHit big = cb::spirit_hit(50, 0, 0, 80);
    check(big.to_health == 0, "a barrier bigger than the hit leaves health alone", "%.2f", big.to_health);
    const cb::SpiritHit damp = cb::spirit_hit(100, -150, 0, 0);
    check(big.to_health == 0 && damp.dealt == 0, "amplification never goes below nothing", "%.2f", damp.dealt);
    check(cb::kills(cb::spirit_hit(100, 0, 0, 0), 90, 10) && !cb::kills(cb::spirit_hit(100, 0, 0, 0), 91, 10),
          "a kill needs the health and the margin");
}

GK_TEST(59, "marks: a missing Owl target retains its own cooldown") {
    mk::OwlHistory history;
    check(history.update(7, 1, 0) && history.update(8, 2, .1), "separate targets");
    check(!history.update(7, 1, .8) && history.update(7, 2, 1), "lethal promotion after a visibility gap");
    check(!history.update(7, 2, 4) && history.update(7 + 0x8000, 2, 4), "only a new serial alerts again");
    check(history.update(7, 2, 12) && !history.update(0, 2, 13), "long gap and missing handle");
    check(mk::owl_gap(cb::spirit_hit(200, 0, 0, 0), 100, 0, 22) < 0, "missing maximum is unknown");
}

GK_TEST(59, "marks: Guided Owl kills, or executes after the hit") {
    // 300 damage into 1000 max: 400 health dies, 520 is left at 220 = 22 %.
    const cb::SpiritHit hit = cb::spirit_hit(300, 0, 0, 0);
    check(mk::owl_gap(hit, 400, 1000, 0) == 100 && mk::owl_gap(hit, 300, 1000, 0) == 0, "base owl buffer");
    check(mk::owl_gap(hit, 520, 1000, 22) == 1 && mk::owl_gap(hit, 519, 1000, 22) == 0, "strict execute gap");
    check(mk::owl_gap(cb::spirit_hit(300, 0, 20, 40), 300, 1000, 0) == 100, "resistance and barrier");
    auto mark = [](int gap, bool ready = true, bool known = true, bool immune = false, bool near = true) {
        return mk::owl_level(gap, 100, ready, known, immune, near);
    };
    check(mark(0) == 2 && mark(100) == 1 && mark(101) == 0, "red, orange and outside buffer");
    check(!mark(0, false) && !mark(0, true, false) && !mark(0, true, true, true) &&
          !mark(0, true, true, false, false), "cooldown, missing data, immune and outside range");
    mk::OwlAlerts alerts;
    check(alerts.update(1, 0) && !alerts.update(1, .1) && alerts.update(2, .2), "immediate lethal promotion");
    check(!alerts.update(1, .3) && !alerts.update(2, .4), "threshold bounce does not repeat the lethal alert");
    check(!alerts.update(0, 1) && !alerts.update(1, 9) && !alerts.update(0, 10) && alerts.update(1, 11),
          "re-entry is throttled, then eligible again");
    check(!alerts.update(0, 11.1) && alerts.update(2, 11.2), "one missed sample cannot hide the lethal update");
    check(alerts.update(1, 0), "a fresh clock forgets old notifications");
    check(!mk::owl(hit, 200, 1000, 22, true, 0).kills, "immune to the direct hit");
    mk::Owl o = mk::owl(hit, 300, 1000, 22, false, 0);
    check(o.kills && !o.executes, "300 health: the hit kills");
    o = mk::owl(hit, 519, 1000, 22, false, 0);
    check(!o.kills && o.executes, "519: 219 left is under 22 %: executed", "%.1f", o.left);
    o = mk::owl(hit, 520, 1000, 22, false, 0);
    check(!o.executes, "520: 220 left is exactly 22 %: the rule is strict");
    o = mk::owl(hit, 519, 1000, 0, false, 0);
    check(!o.executes, "below T3 the threshold is 0: no execute");
    o = mk::owl(hit, 519, 1000, 22, true, 0);
    check(!o.executes, "an invulnerable target isn't executed");
}

GK_TEST(59, "marks: Killing Blow's threshold") {
    check(mk::executable(17, 100, 18, false), "17 % under 18 %: executed");
    check(!mk::executable(18, 100, 18, false), "18 % is not under 18 %");
    check(!mk::executable(10, 100, 18, true), "immune: never");
    check(!mk::executable(10, 0, 18, false), "an unknown max health: never");
    check(mk::executable(259, 1000, 26, false), "T3's 26 %: 25.9 % is in");
}

GK_TEST(59, "marks: Assassinate's charge and the charge a kill needs") {
    check(mk::clear_contact(true, 100, 100, 0, 2) && mk::clear_contact(true, 80, 100, 2, 2) &&
          !mk::clear_contact(true, 80, 100, 3, 2) && !mk::clear_contact(false, 100, 100, 0, 2) &&
          !mk::clear_contact(true, 100, 100, 0, 0), "clear path to a swept target, earlier cover and missing traces");
    mk::LethalWindow window;
    check(!window.ready(1, 0) && !window.ready(1, .039) && window.ready(1, .04) &&
          !window.ready(2, .05) && !window.ready(0, .1) && !window.ready(2, .11),
          "automatic shots wait for one lethal target and reset on loss");
    mk::Snipe s;
    s.damage = 200;
    s.min_charge = .5f;
    s.full_time = 1;
    s.headshot = 20;
    check(mk::charge(s, 0, 50) == 0, "not scoped: no charge");
    check(near(mk::charge(s, 10, 10), .5f), "at the scope: the minimum");
    check(near(mk::charge(s, 10, 10.5f), .75f), "half way: 75 %");
    check(near(mk::charge(s, 10, 13), 1), "past full: 100 %");
    check(near(mk::snipe_damage(90, 90, 50, 499, 1000), 180) && near(mk::snipe_damage(90, 90, 50, 500, 1000), 90),
          "the low-health bonus only under the threshold (strict)");
    check(mk::snipe_damage(90, 90, 50, 490, 1000, 15) == 90, "regeneration margin crosses bonus threshold");
    check(mk::kill_charge(s, 0, 0, 0, 189, 0) == .95f && mk::kill_charge(s, 0, 0, 0, 190, 0) == .95f,
          "a 95 percent mark covers 94.5 and 95 percent kills");
    s.min_scope = .25f;
    check(!mk::scope_ready(s, 10, 10.2f, 0) && mk::scope_ready(s, 10, 10.25f, 0) &&
          !mk::scope_ready(s, 10, 11, .2), "green and automatic fire share scope time and freshness");
    s.min_scope = 0;
    const float body = mk::charge_needed(s, false, 0, 0, 0, 150, 0);
    check(near(body, .75f), "150 health from 200: 75 %", "%.3f", body);
    const float head = mk::charge_needed(s, true, 0, 0, 0, 150, 0);
    check(near(head, .625f), "on the head: 62.5 %", "%.3f", head);
    const float resisted = mk::charge_needed(s, false, 0, 25, 30, 120, 0);
    check(near(resisted, 1), "25 % resist and a 30 barrier: (120 + 30) / 150", "%.3f", resisted);
    check(near(mk::time_for(s, .75f), .5f) && mk::time_for(s, .4f) == 0 && std::isinf(mk::time_for(s, 1.2f)),
          "the scope time a charge takes");
    // The server's order: the barrier comes off before what is taken past it
    // is reduced.
    mk::Snipe raw;
    raw.damage = 200;
    const float plain = mk::charge_needed(raw, false, 0, 0, 30, 150, 0);
    const float reduced = mk::charge_needed(raw, false, 0, 0, 30, 150, 0, {1, .75f});
    const float weaker = mk::charge_needed(raw, false, 0, 0, 30, 150, 0, {.75f, 1});
    check(near(plain, .9f) && near(reduced, 1.15f), "a 25 % reduction past the barrier: 1.15, no charge kills",
          "%.3f / %.3f", plain, reduced);
    check(near(weaker, .9f / .75f), "a 0.75 multiplier before it scales the need by 1 / 0.75", "%.3f", weaker);
    check(std::isinf(mk::charge_needed(raw, false, 0, 0, 30, 150, 0, {1, 0})), "no damage past the barrier: never");
    check(std::isinf(mk::kill_charge(raw, 0, 0, 30, 150, 0, {1, .35f})) &&
          std::isinf(mk::kill_charge(raw, 0, 0, 30, 150, 0, {.88f, 1})),
          "kill estimates include both factors");
    s.min_scope = .2f;
    check(near(mk::charge(s, 10, 10.1f), .5f), "MinScopeTimeToShoot 0.2: the minimum at 0.1 s");
    check(near(mk::charge(s, 10, 10.7f), .75f), "and 75 % at 0.7 s");
    check(near(mk::time_for(s, .75f), .7f) && near(mk::time_for(s, .4f), .2f), "its wait comes first");
}

GK_TEST(59, "marks: Assassinate's kill charge with the caster's multiplier and the target's reduction") {
    // A body shot of 180, a margin of 15, 150 health: 165 / 180 needs 92 %.
    mk::Snipe s;
    s.damage = 180;
    check(mk::kill_charge(s, 0, 0, 0, 150, 15) == .92f, "nothing else: 92 %", "%.4f",
          mk::kill_charge(s, 0, 0, 0, 150, 15));
    // The server at 92 %: 180 x 0.92 x 0.70 = 115.92, 115 dealt; 180 x 0.92 x
    // 0.85 = 140.76, 140 dealt. Neither takes 165.
    check((int)(180 * .92f * .70f) == 115 && (int)(180 * .92f * .85f) == 140, "what the server deals at 92 %");
    const float inhibited = mk::charge_needed(s, false, 0, 0, 0, 150, 15, {.70f, 1});
    check(near(inhibited, 165.f / 126) && std::isinf(mk::kill_charge(s, 0, 0, 0, 150, 15, {.70f, 1})),
          "an ALL_DAMAGE_MULTIPLIER of 0.70 (Inhibitor): 1.31 needed, never lethal", "%.4f", inhibited);
    const float banner = mk::charge_needed(s, false, 0, 0, 0, 150, 15, {1, .85f});
    check(near(banner, 165.f / .85f / 180) && std::isinf(mk::kill_charge(s, 0, 0, 0, 150, 15, {1, .85f})),
          "an ALL_DAMAGE_TAKEN_REDUCTION of 15 (Standard Bearer): 1.08 needed, never lethal", "%.4f", banner);
    // A bonus raises the hit: 1.2 x 180 = 216, 165 / 216 = 76.4 %, shown 77.
    check(mk::kill_charge(s, 0, 0, 0, 150, 15, {1.2f, 1}) == .77f, "a multiplier over 1 lowers the need", "%.4f",
          mk::kill_charge(s, 0, 0, 0, 150, 15, {1.2f, 1}));
}

GK_TEST(59, "marks: Assassinate calls nothing lethal that the server's terms don't confirm") {
    hv::Snipe v;
    v.s.damage = 180;
    v.s.min_charge = .5f;
    v.s.full_time = 1;
    v.charge = .92f;
    v.can_damage = true;
    game::Hero h;
    h.health = 150;
    h.max_health = 4000;
    h.states.words = 12;   // read, none set
    hv::Target t;
    t.read = true;
    t.saves = gk::game::kNoSaves;
    t.multiplier_why = t.left_why = nullptr;
    const auto run = [&](const float* measured = nullptr) { return hv::assess(v, h, t, 0, 0, 0, 15, measured); };

    hv::Estimate k = run();
    check(k.known && k.lethal && k.need == .92f, "nothing else: lethal at 92 %", "%.4f", k.need);
    t.multiplier = .70f;
    k = run();
    check(k.known && !k.lethal && std::isinf(k.need) && k.terms.before == .70f,
          "Inhibitor's 0.70 on the caster: never lethal at 92 %");
    v.charge = 1;
    k = run();
    check(k.known && !k.lethal, "nor at a full charge: 126 of 165");
    t.multiplier = 1;
    v.charge = .92f;
    t.left = .85f;
    k = run();
    check(k.known && !k.lethal && k.terms.after == .85f, "Standard Bearer's 15 on the target: never lethal at 92 %");

    // What can't be confirmed is unknown, never lethal, and says which part.
    const auto unknown_as = [&](const char* why) {
        const hv::Estimate e = run();
        return !e.known && !e.lethal && e.why && !std::strcmp(e.why, why);
    };
    t.left = 1;
    t.left_why = "their damage taken reduction is unreadable";
    check(unknown_as(t.left_why), "the target's reduction unread: unknown", "%s", run().why);
    t.left_why = "their damage taken reduction is filtered for prediction";
    check(unknown_as(t.left_why), "the target's reduction filtered: unknown, said apart", "%s", run().why);
    t.left_why = nullptr;
    t.multiplier_why = "your damage multiplier is unreadable";
    check(unknown_as(t.multiplier_why), "the caster's multiplier on them unread: unknown", "%s", run().why);
    t.multiplier_why = nullptr;
    v.unconfirmed = "a next-cast bonus is on Assassinate";
    check(unknown_as(v.unconfirmed), "a next-cast bonus bound to Assassinate: unknown", "%s", run().why);
    v.unconfirmed = nullptr;
    v.no_clock = "the match is paused";
    check(unknown_as(v.no_clock), "no running clock: unknown, with the reason", "%s", run().why);
    v.no_clock = nullptr;
    v.can_damage = false;
    check(unknown_as("your damage is stopped or unreadable"), "the caster's damage stopped or unread: unknown", "%s",
          run().why);
    v.can_damage = true;
    t.immune = true;
    check(unknown_as("they can't be killed now"), "an item's immunity on the target: unknown", "%s", run().why);
    t.immune = false;
    t.read = false;
    check(unknown_as("their modifiers are unreadable"), "the target's modifiers unread: unknown, said as such", "%s",
          run().why);
    t.read = true;
    h.states.words = 0;
    check(unknown_as("their states are unreadable"), "the target's states unread: unknown, said as such", "%s",
          run().why);
    h.states.words = 12;
    check(run().known, "all read again: known");

    // A measured resist (10 % here) holds only when nothing since could have
    // changed it and no reduction past the barrier would be counted twice.
    const float measured = 10;
    k = run(&measured);
    check(k.known && k.measured && k.resist == 10, "a measured resist is used", "%.1f", k.resist);
    t.left = .85f;
    k = run(&measured);
    check(k.known && !k.measured && k.resist == 0, "not with a reduction past the barrier");
    t.left = 1;
    t.resist_changed = true;
    k = run(&measured);
    check(k.known && !k.measured, "not after a temporary resist change");
}

GK_TEST(59, "marks: Assassinate uses running time for the scope and the charge") {
    game::rules::Pause p{true};
    mk::Snipe s;
    s.damage = 600;
    check(p.ability_time(10, 0) == 10, "no paused ticks need no interval");
    p.total_ticks = 96 * 64;
    const float clock = p.ability_time(106.25f, 1.f / 64);
    const float charge = mk::charge(s, 10, clock);
    check(clock == 10.25f && charge == .625f, "a quarter second scoped after a long pause", "%.3f", charge);
    check(charge < mk::kill_charge(s, 0, 10, 0, 450, 15), "a partial charge cannot claim full damage");
    check(mk::charge(s, 10, p.ability_time(107, 1.f / 64)) == 1, "a full second of running time");
    s.min_scope = .5f;
    check(!mk::scope_ready(s, 10, clock, 0), "a pause cannot cover the minimum scope time");
    check(p.ability_time(106.25f, 1.f / 32) != clock && p.ability_time(202.25f, 1.f / 32) == clock,
          "uses the supplied tick length");
    check(!std::isfinite(p.ability_time(3, 1.f / 64)) && !std::isfinite(p.ability_time(110, NAN)) &&
          !std::isfinite(p.ability_time(110, 0)) && !std::isfinite(p.ability_time(INFINITY, 1.f / 64)),
          "impossible paused time, missing tick length or missing simulation time");
    p.paused = true;
    check(!std::isfinite(p.ability_time(110, 1.f / 64)) &&
          !std::isfinite(game::rules::Pause{}.ability_time(110, 1.f / 64)), "paused or unknown");
}

GK_TEST(59, "rules: the ability clock a cooldown is compared with") {
    game::rules::Pause p{true};
    p.total_ticks = 96 * 64;
    check(p.clock(106.25f, 1.f / 64, 0) == 10.25f, "the pause taken off the simulation time");
    p.paused = true;
    check(p.clock(140, 1.f / 64, 10.25f) == 10.25f, "held while paused: that clock stands still");
    check(p.clock(140, 1.f / 64, 0) == 0, "paused with nothing held: unknown");
    p.paused = false;
    check(p.clock(106.25f, 0, 9) == 0, "paused ticks with no tick length: unknown, not the raw time");
    check(game::rules::Pause{}.clock(50, 0, 0) == 50, "no pause count read: the simulation time");
    check(p.clock(0, 1.f / 64, 10) == 0 && p.clock(NAN, 1.f / 64, 10) == 0, "no simulation time: unknown");
}

GK_TEST(59, "rules: an entity's own times are read on the ability clock after a pause") {
    // A match paused 33 s: the server's entity times run that far behind
    // the simulation time (a projectile made now reads 33 s old on it).
    static game::World w;
    w.clock = 2000;
    w.ability_clock = 1967;
    check(game::entity_clock(w) == 1967, "the pause taken off");
    game::Unit orb;
    orb.from = 1967.5f;
    orb.until = 1972;
    check(game::rising(orb, game::entity_clock(w)), "an orb still rising stays rising");
    check(!game::rising(orb, w.clock), "on the simulation time it would read as long open");
    // Loaded during a pause: nothing held yet, so the ability clock reads 0
    // (Pause::clock). The simulation time would be ahead by every earlier
    // pause, so it is never used in its place: unknown stays unknown.
    w.ability_clock = 0;
    check(game::entity_clock(w) == 0, "ability clock unknown: the entity clock is unknown, not the simulation time");
    check(!game::rising(orb, game::entity_clock(w)), "an unknown clock calls no orb rising");
    // With no pause count at all, the ability clock is the simulation time
    // itself (Pause::clock), and so is the entity clock.
    w.ability_clock = game::rules::Pause{}.clock(w.clock, 0, 0);
    check(game::entity_clock(w) == 2000, "pause count unknown: the simulation time");
}

GK_TEST(59, "marks: Assassinate's sweep against a hero's bones") {
    const game::Segment spine{{100, 0, 0}, {100, 0, 60}};
    const V3 x{1, 0, 0};
    const float centre = mk::sweep_contact({0, 0, 30}, x, 1000, &spine, 1, 4, {});
    check(near(centre, 100), "through the spine: contact 100 u out", "%.2f", centre);
    check(mk::sweep_contact({0, 10, 30}, x, 1000, &spine, 1, 4, {}) < 0,
          "10 u to the side, inside the body: no contact");
    check(mk::sweep_contact({0, 3, 30}, x, 1000, &spine, 1, 4, {}) > 0, "3 u off a standing hero: contact");
    check(mk::sweep_contact({0, 3, 30}, x, 1000, &spine, 1, 4, {0, -400.f / 64, 0}) < 0,
          "3 u off one running 400 u/s across: a tick back it is out of reach");
    const game::Segment behind{{-100, 0, 0}, {-100, 0, 60}};
    check(mk::sweep_contact({0, 0, 30}, x, 1000, &behind, 1, 4, {}) < 0, "behind the eye: none");
    check(mk::sweep_contact({0, 0, 30}, x, 50, &spine, 1, 4, {}) < 0, "past the range: none");
    check(mk::sweep_contact({0, 0, 30}, x, 1000, nullptr, 0, 4, {}) < 0, "no bones: none");
    const game::Segment two[2] = {{{300, 0, 0}, {300, 0, 60}}, spine};
    check(near(mk::sweep_contact({0, 0, 30}, x, 1000, two, 2, 4, {}), 100), "the nearest bone counts");
    float along = 0;
    check(near(mk::segment_gap({0, 0, 0}, {10, 0, 0}, {0, 2, 0}, {10, 2, 0}, along), 2), "parallel: 2 apart");
}

GK_TEST(59, "marks: Stone Form's flight and reach") {
    mk::Flight f;
    f.lift_height = 180;
    f.lift_time = 1;
    f.rising_time = .5f;
    f.speed = 314.96f;
    const float flat = mk::airtime(f, 0);
    check(near(flat, 1.2495f, .002f), "flat ground: about 1.25 s in the air", "%.4f", flat);
    check(near(mk::reach(f, 0), 393.5f, 1), "about 394 u along the ground", "%.1f", mk::reach(f, 0));
    check(mk::airtime(f, 100) > flat && mk::airtime(f, -100) < flat, "a lower landing is a longer fall");
    check(mk::airtime(f, -400) == 0, "a landing above the rise can't be reached");
}
