// features/combat and features/aim's pure parts, over the made-up match
// (tools/scene): who is a candidate and where, which one aim keeps, the
// headshot limit, and the feel the settings make.
#include "features/aim/feel.h"
#include "features/aim/headshots.h"
#include "features/aim/limits.h"
#include "features/aim/pick.h"
#include "features/aim/shot.h"
#include "features/combat/lead.h"
#include "features/combat/targets.h"
#include "game/fields.h"
#include "game/layout.h"
#include "game/skeleton.h"
#include "tools/scene.h"
#include "tools/tests/test.h"
#include <cmath>
#include <cstring>
#include <memory>

using namespace gk;
using namespace gk::test;
using combat::Filter;
using combat::Kind;
using combat::Target;

namespace {

struct Match {
    std::unique_ptr<game::World> w = std::make_unique<game::World>();
    scene::Camera cam = scene::camera();
    Match() { scene::build(*w); }
    game::Angles view() const { return {cam.pitch, cam.yaw}; }
    int gather(const Filter& f, Target* out, int max = 64) const {
        return combat::gather(*w, cam.eye, view(), f, out, max);
    }
};

int count(const Target* t, int n, Kind k) {
    int c = 0;
    for (int i = 0; i < n; ++i) c += t[i].kind == k;
    return c;
}
const Target* named(const Target* t, int n, const char* name) {
    for (int i = 0; i < n; ++i) if (!strcmp(t[i].name, name)) return &t[i];
    return nullptr;
}

} // namespace

GK_TEST(62, "aim: hit chance draws once per shot") {
    aim::ShotChance chance;
    static int draws;
    draws = 0;
    auto roll = []() -> uint32_t { return ++draws % 2 ? 0x7fffffffu : 0x80000000u; };
    check(!chance.hit(0, 1, 7, roll) && chance.hit(100, 1, 7, roll) && !draws,
          "never and always need no weapon data or randomness");
    bool held = true;
    for (int i = 0; i < 64; ++i) held &= chance.hit(50, 1, 7, roll);
    check(held && draws == 1, "waiting to align cannot reroll the shot");
    check(!chance.hit(50, 1, 8, roll) && draws == 2, "next bullet draws again even during a burst");
    check(!chance.hit(50, 0, 0, roll) && !chance.hit(50, 1, 8, roll) && draws == 2,
          "losing and recovering the counter keeps the decision");
    check(chance.hit(50, 2, 8, roll) && draws == 3, "weapon swap starts a new shot");
    chance.reset();
    check(!chance.hit(50, 0, 0, roll) && !chance.hit(50, 0, 0, roll) && draws == 4,
          "without a counter one draw covers the press");
    chance.reset();
    check(chance.hit(50, 0, 0, roll) && draws == 5, "releasing fire ends that press");
}

GK_TEST(62, "aim: hit chance selects deliberate misses") {
    aim::ShotChance chance;
    static uint32_t sample;
    auto roll = []() -> uint32_t { return sample; };
    bool percentages = true;
    for (int percent = 0; percent <= 100; ++percent) {
        int hits = 0;
        for (uint32_t i = 0; i < 100; ++i) {
            sample = uint32_t(((2ull * i + 1) << 32) / 200);
            hits += chance.hit(percent, 1, i, roll);
        }
        percentages &= hits == percent;
    }
    check(percentages, "each slider value selects its share of 100 evenly spaced rolls");

    aim::Miss miss;
    const V3 eye{40, -20, 10}, half{18, 24, 40}, pad{5, 5, 5};
    // From level to nearly straight down, all the way round, at near and far
    // range: the miss clears the padded box (half its margin in, too), and
    // the turn from the aim stays a near miss.
    bool clear = true, near = true, both = true;
    float widest = 0;
    for (int pitch = -60; pitch <= 85; pitch += 5) {
        for (int yaw = -180; yaw <= 180; yaw += 15) {
            for (float range : {120.f, 400.f, 1500.f}) {
                const V3 center = eye + game::forward({(float)pitch, (float)yaw}) * range;
                const V3 lo = center - half, hi = center + half;
                bool sides[2]{};
                for (int side : {-1, 1}) {
                    if (!miss.plan(eye, center, lo, hi, center, pad.x, side)) {
                        clear = false;
                        continue;
                    }
                    const V3 out = miss.direction(), edge = miss.direction(miss.margin() * .5f);
                    clear &= !game::ray_box(eye, out, lo - pad, hi + pad) &&
                             !game::ray_box(eye, edge, lo - pad, hi + pad);
                    const V3 aim = (center - eye) * (1.f / range);
                    const float turn = std::acos(std::fmin(1.f, dot(aim, out))) * 57.29578f;
                    // Two box half-widths at that range, padded, and the margin.
                    const float bound =
                        std::atan((length(half + pad) + 1) / (range - length(half + pad))) * 57.29578f * 1.25f + .3f;
                    near &= turn <= bound;
                    widest = std::fmax(widest, turn / bound);
                    // Off to the drawn side on the screen.
                    const float sx = dot(out, miss.right);
                    sides[side > 0] = side * sx > -1e-4f;
                }
                both &= sides[0] && sides[1];
            }
        }
    }
    check(clear, "the miss clears the projectile-expanded box from every angle, at half its margin too");
    check(near, "the miss turns no further than the box's own size on screen", "worst %.2f of the bound", widest);
    check(both, "each drawn side misses to its own side of the screen");

    // Straight down onto a target under the shooter: a yaw-only miss swings
    // far round; this one stays a few degrees off.
    {
        const V3 below = eye + V3{30, 10, -300};
        check(miss.plan(eye, below, below - half, below + half, below, pad.x, 1), "a target below has a side");
        V3 aim = below - eye;
        aim = aim * (1.f / length(aim));
        const float turn = std::acos(std::fmin(1.f, dot(aim, miss.direction()))) * 57.29578f;
        check(turn < 12.f && !game::ray_box(eye, miss.direction(), below - half - pad, below + half + pad),
              "below the shooter the miss stays a few degrees off and clear", "%.1f degrees", turn);
    }

    // A lead raised for drop keeps its raise: the box moves with the aim.
    {
        const V3 meet = eye + V3{800, 0, 0}, raised = meet + V3{0, 0, 60};
        check(miss.plan(eye, raised, meet - half, meet + half, meet, pad.x, -1), "a raised lead has a side");
        const V3 at = eye + miss.direction() * 800;
        check(std::fabs(at.z - raised.z) < 40, "the miss stays at the raised height when level is shortest",
              "%.0f u", at.z - raised.z);
    }
    check(!miss.plan(eye, eye + V3{1, 0, 0} * 2, eye - half, eye + half, eye, 5, 1),
          "inside the target there is no clear side");
}

GK_TEST(60, "combat: Healing Needles target teammates for this clip only") {
    using game::weapon::Clip;
    using game::weapon::needle_state;
    check(needle_state(true, 1) == Clip::Needles && needle_state(true, 0) == Clip::Normal, "equipped and stowed");
    check(needle_state(false, 0) == Clip::Unknown && needle_state(true, 2) == Clip::Unknown, "invalid reads");
    Match m;
    auto& me = m.w->local;
    Target t[64];
    const auto targets = [&](Clip clip, bool automatic = true) {
        Filter f;
        f.troopers = f.orbs = true;
        me.clip = clip;
        combat::apply_clip(f, me, automatic);
        return m.gather(f, t);
    };
    const int normal = targets(Clip::Normal);
    check(normal > 2 && !named(t, normal, "Dynamo"), "normal clip respects ordinary filter");
    check(targets(Clip::Needles) == normal && !me.needles_loaded(), "a stale clip cannot affect another hero");
    strcpy_s(me.hero, "Nurse Harrow");
    me.form = true;
    check(!me.needles_loaded() && targets(Clip::Needles) == 0, "no healing while transformed");
    me.form = false;
    check(me.needles_loaded(), "Harrow magazine status returns with the hero");
    check(targets(Clip::Needles) == 1 && named(t, 1, "Dynamo"), "only friendly heroes, no troopers or souls");
    check(targets(Clip::Unknown) == 0, "no automatic shot on an unreadable clip");
    check(targets(Clip::Normal) == normal && named(t, normal, "Haze"), "stowing restores enemies immediately");
    check(targets(Clip::Needles, false) == normal, "switch off leaves filter alone");
    me.team = 0;
    check(targets(Clip::Needles) == 0, "unknown team cannot qualify");
    me.team = 2;
    me.health = 0;
    check(targets(Clip::Needles) == 0, "no stale healing after death");
}

GK_TEST(60, "combat: who is a candidate") {
    const Match m;
    Target t[64];
    Filter f;
    f.half_fov = 45;
    int n = m.gather(f, t);
    check(n == 2 && named(t, n, "Haze") && named(t, n, "Abrams"),
          "enemy heroes being sent: not the dormant Vyper, not the friendly Dynamo", "%d", n);
    f.enemies_only = false;
    n = m.gather(f, t);
    check(n == 3 && named(t, n, "Dynamo"), "teammates when asked", "%d", n);

    f = {};
    f.heroes = false;
    f.troopers = f.orbs = true;
    f.half_fov = 45;
    n = m.gather(f, t);
    check(count(t, n, Kind::Trooper) == 4, "the four enemy troopers, not the friendly one", "%d",
          count(t, n, Kind::Trooper));
    check(count(t, n, Kind::Orb) == 3, "every orb whose window is open, anyone's; not the one still rising", "%d",
          count(t, n, Kind::Orb));

    f = {};
    f.half_fov = 10;
    check(m.gather(f, t) == 0, "nothing outside the cone (both heads are 18+ degrees off)");
    f.half_fov = 45;
    const int max = m.gather(f, t, 1);
    check(max == 1, "and never more than asked for");
}

GK_TEST(60, "combat: Graves' summons as candidates") {
    Match m;
    game::World& w = *m.w;
    const auto summon = [&](game::UnitKind k, V3 at, bool enemy, int health, V3 mins, V3 maxs) {
        game::Unit u;
        u.handle = 0x7000 + (uint32_t)w.units;
        u.kind = k;
        u.origin = at;
        u.enemy = enemy;
        u.team = enemy ? 3 : w.local.team;
        u.health = u.max_health = health;
        u.mins = mins;
        u.maxs = maxs;
        w.unit[w.units++] = u;
    };
    // In front of the camera, near the heroes the scene aims at.
    const game::Hero& haze = w.hero[0];
    const V3 skull_at = haze.origin + V3{0, 40, 60};
    summon(game::UnitKind::Deadhead, skull_at, true, 20, {}, {});              // no collision box read
    summon(game::UnitKind::Deadhead, haze.origin + V3{0, -40, 60}, false, 20, {}, {});
    summon(game::UnitKind::Ghoul, haze.origin + V3{60, 0, 0}, true, 180, {-14, -14, 0}, {14, 14, 72});
    summon(game::UnitKind::Ghoul, haze.origin + V3{-60, 0, 0}, true, 0, {-14, -14, 0}, {14, 14, 72});   // dead

    Target t[64];
    Filter f;
    f.half_fov = 45;
    int n = m.gather(f, t);
    check(count(t, n, Kind::Deadhead) == 0 && count(t, n, Kind::Ghoul) == 0, "off unless asked for");
    f.heroes = false;
    f.deadheads = f.ghouls = true;
    n = m.gather(f, t);
    check(count(t, n, Kind::Deadhead) == 1 && count(t, n, Kind::Ghoul) == 1,
          "the enemy skull and the living enemy Ghoul, not the friendly skull or the dead one", "%d, %d",
          count(t, n, Kind::Deadhead), count(t, n, Kind::Ghoul));
    const Target* skull = named(t, n, "Deadhead");
    const Target* ghoul = named(t, n, "Ghoul");
    check(skull && length(skull->point - skull_at) < 1e-3f, "a Deadhead is aimed at its origin, its one hitbox's centre");
    check(skull && skull->hi.x - skull->lo.x >= 44 && skull->hi.z - skull->lo.z >= 44 &&
              length((skull->lo + skull->hi) * .5f - skull_at) < 1e-3f,
          "its box holds that 22 u sphere, so a planned miss clears it", "%.0f wide",
          skull ? skull->hi.x - skull->lo.x : 0.f);
    check(ghoul && std::fabs(ghoul->point.z - (ghoul->lo.z + ghoul->hi.z) * .5f) < 1e-3f, "a Ghoul at its box's centre");
    f.enemies_only = false;
    check(count(t, m.gather(f, t), Kind::Deadhead) == 2, "teammates' too when asked");

    game::LocalPlayer me;
    me.clip = game::weapon::Clip::Needles;
    strcpy_s(me.hero, "Nurse Harrow");
    combat::apply_clip(f, me, true);
    check(!f.deadheads && !f.ghouls, "Healing Needles never aim at summons");
}

GK_TEST(60, "aim: heroes before summons, summons before troopers, troopers before orbs") {
    Target hero, skull, ghoul, trooper, orb;
    hero.kind = Kind::Hero; hero.handle = 1; hero.off = 20; hero.health = 2400;
    skull.kind = Kind::Deadhead; skull.handle = 2; skull.off = 1; skull.health = 20;
    ghoul.kind = Kind::Ghoul; ghoul.handle = 3; ghoul.off = 2; ghoul.health = 180;
    trooper.kind = Kind::Trooper; trooper.handle = 4; trooper.off = .5f; trooper.health = 10;
    orb.kind = Kind::Orb; orb.handle = 5; orb.off = .1f;
    for (auto p : {aim::ByCrosshair, aim::ByLowestHealth, aim::ByHighestHealth}) {
        check(aim::better(hero, skull, p) && !aim::better(skull, hero, p), "a hero before a closer 20-health skull",
              "priority %d", (int)p);
        check(aim::better(ghoul, trooper, p) && aim::better(skull, trooper, p), "a summon before a trooper",
              "priority %d", (int)p);
        check(aim::better(trooper, orb, p), "a trooper before an orb", "priority %d", (int)p);
    }
    check(aim::better(skull, ghoul, aim::ByCrosshair) && aim::better(skull, ghoul, aim::ByLowestHealth) &&
              aim::better(ghoul, skull, aim::ByHighestHealth),
          "between summons, the priority decides");
}

GK_TEST(60, "combat: where on a hero") {
    const Match m;
    const game::Hero& haze = m.w->hero[0];
    Target t[8];
    Filter f;
    f.half_fov = 45;
    m.gather(f, t);
    const Target* h = named(t, 2, "Haze");
    check(h && h->head && h->point.z == haze.head.z, "Head is the head bone");
    check(std::fabs(h->off - game::off_axis(m.cam.eye, m.view(), haze.head)) < 1e-4f,
          "off is the head's angle from the crosshair", "%.2f degrees", h ? h->off : -1);

    f.deny_head = true;
    m.gather(f, t);
    h = named(t, 2, "Haze");
    check(h && !h->head && h->point.z == haze.chest.z, "a denied head aims at the chest instead");

    bool head = true;
    const V3 p = combat::point_on(haze, combat::Pelvis, m.cam.eye, m.view(), false, &head);
    check(p.z == haze.pelvis.z && !head, "Pelvis is the pelvis");

    // Nearest: looking at Haze's pelvis picks it; looking at the head, the head.
    game::Angles at;
    game::angles_to(m.cam.eye, haze.pelvis, at);
    combat::point_on(haze, combat::Nearest, m.cam.eye, at, false, &head);
    const V3 low = combat::point_on(haze, combat::Nearest, m.cam.eye, at, false);
    check(low.z == haze.pelvis.z && !head, "Nearest follows the crosshair down to the pelvis");
    game::angles_to(m.cam.eye, haze.head, at);
    const V3 high = combat::point_on(haze, combat::Nearest, m.cam.eye, at, false, &head);
    check(high.z == haze.head.z && head, "and up to the head");
    const V3 denied = combat::point_on(haze, combat::Nearest, m.cam.eye, at, true, &head);
    check(denied.z == haze.chest.z && !head, "but not to a denied head");

    // Hexed (the rabbit, the pigeon): the middle of the form, whatever is chosen.
    game::Hero hexed = haze;
    hexed.form = true;
    const V3 middle = (hexed.chest + hexed.pelvis) * .5f;
    bool any_head = false, all_middle = true;
    for (combat::Point pt : {combat::Head, combat::Chest, combat::Pelvis, combat::Nearest})
        for (bool deny : {false, true}) {
            const V3 q = combat::point_on(hexed, pt, m.cam.eye, at, deny, &head);
            all_middle = all_middle && q.x == middle.x && q.y == middle.y && q.z == middle.z;
            any_head = any_head || head;
        }
    check(all_middle && !any_head, "a hexed hero is aimed at the middle of its body, never the head, for every setting");

    f = {};
    f.heroes = false;
    f.troopers = true;
    f.half_fov = 45;
    const int n = m.gather(f, t);
    const game::Unit& u = m.w->unit[0];
    check(n > 0 && t[0].point.z == u.origin.z + (u.mins.z + u.maxs.z) * .5f, "a trooper is aimed at its box's centre");
}

GK_TEST(60, "aim: a crossing hyperline trooper is led at bottle height") {
    namespace L = game::layout;
    namespace N = game::fields::node;
    uint8_t node[1024]{}, model[512]{}, pose[3 * L::kBoneStride]{};
    const char bones[3][64] = {"root_motion", "zipline_drive", "bottle"};
    const char* names[] = {bones[0], bones[1], bones[2]};
    int16_t parents[] = {-1, 0, 1};
    auto put = [](uint8_t* to, auto value) { memcpy(to, &value, sizeof value); };
    uint8_t* binding = model;
    put(node + N::model_state + N::model, &binding);
    put(node + N::model_state + L::kBoneArrayInModelState, pose);
    put(model + L::kModelBoneNameCount, 3);
    put(model + L::kModelBoneParentCount, 3);
    put(model + L::kModelBoneNames, names);
    put(model + L::kModelBoneParents, parents);

    Match m;
    m.w->units = 1;
    auto& u = m.w->unit[0];
    u.origin = {1000, 0, 200};
    u.mins = {-30, -30, 0};
    u.maxs = {30, 30, 100};
    u.velocity = {0, 600, 0};
    Filter f;
    f.heroes = false;
    f.troopers = true;
    Target t[1]{};
    game::skeleton::forget();
    for (float height : {220.f, 225.f}) {
        put(pose + 2 * L::kBoneStride, V3{1000, 0, height});
        u.has_bottle = game::skeleton::carrier_bottle((uintptr_t)node, u.origin, u.bottle);
        combat::Lead ld;
        check(u.has_bottle && m.gather(f, t, 1) == 1 && t[0].point.z == height &&
              combat::lead(*m.w, t[0], {}, {5000}, ld) && ld.aim.y > 0 && std::fabs(ld.aim.z - height) < .01f,
              "horizontal lead keeps the current bottle height");
    }
    put(pose + 2 * L::kBoneStride, V3{});
    u.has_bottle = game::skeleton::carrier_bottle((uintptr_t)node, u.origin, u.bottle);
    check(!u.has_bottle && m.gather(f, t, 1) == 1 && t[0].point.z == 250, "no stale bottle on a bad pose");
    game::skeleton::forget();
    names[2] = bones[1];
    put(pose + 2 * L::kBoneStride, u.origin);
    check(!game::skeleton::carrier_bottle((uintptr_t)node, u.origin, u.bottle), "another three-bone model is ignored");
    game::skeleton::forget();
}

GK_TEST(61, "aim: the picker keeps what it chose") {
    Target a, b, c;
    a.handle = 1; a.off = 4; a.health = 900;
    b.handle = 2; b.off = 9; b.health = 200;
    c.handle = 3; c.off = 2; c.health = 600;
    aim::Picker p;
    aim::PickRules r;

    Target both[] = {a, b};
    check(p.choose(both, 2, false, 0, r) == 0 && !p.held(), "not active: the closest, as a preview only");
    check(p.choose(both, 2, true, 1, r) == 0 && p.held() == 1, "pressing commits to it");

    Target closer[] = {a, b, c};
    check(p.choose(closer, 3, true, 1.01, r) == 0 && p.held() == 1, "something closer doesn't take it over");

    Target gone[] = {b, c};
    const int paused = p.choose(gone, 2, true, 1.05, r);   // taken before why() is read
    check(paused == -1 && p.held() == 1, "missing briefly: aim pauses, still held", "%s", p.why());
    check(p.choose(closer, 3, true, 1.08, r) == 0, "and resumes on the same target when it's back");
    check(p.choose(gone, 2, true, 1.1, r) == -1, "missing again");
    const int next = p.choose(gone, 2, true, 1.25, r);
    check(next == 1 && p.held() == 3, "gone longer than the loss time: the next best is taken", "%s", p.why());

    check(p.choose(both, 2, false, 2, r) == 0 && !p.held(), "letting go lets go");

    r.priority = aim::ByLowestHealth;
    check(p.choose(closer, 3, true, 3, r) == 1, "lowest health first, whatever the distance");
    p.reset();
    r.priority = aim::ByHighestHealth;
    check(p.choose(closer, 3, true, 4, r) == 0, "or highest");
    p.reset();
    Target tie1 = a, tie2 = a;
    tie2.handle = 0;
    Target tie[] = {tie1, tie2};
    r.priority = aim::ByCrosshair;
    check(p.choose(tie, 2, true, 5, r) == 1, "an exact tie goes to the lower handle, not the list order");
}

GK_TEST(61, "aim: mouse aim's acquisition cone and switch delay") {
    Target a, b;
    a.handle = 1; a.off = 6;
    b.handle = 2; b.off = 1.5f;
    aim::Picker p;
    aim::PickRules r;
    r.acquire = 2;
    r.dwell = .16;
    Target far[] = {a};
    check(p.choose(far, 1, true, 0, r) == -1, "a new target outside the acquisition cone isn't taken");
    Target near[] = {a, b};
    check(p.choose(near, 2, true, .01, r) == 1 && p.held() == 2, "one inside it is, at once: the press's first");
    b.off = 12;   // the held target swings wide: still held, the cone is only for new ones
    Target wide[] = {a, b};
    check(p.choose(wide, 2, true, .02, r) == 1, "a held target is kept outside the cone");

    // Lost mid-press: the replacement waits out the switch delay.
    a.off = 1;
    Target only_a[] = {a};
    p.choose(only_a, 1, true, .2, r);   // b gone past the loss time
    const int early = p.choose(only_a, 1, true, .25, r);
    const int later = p.choose(only_a, 1, true, .4, r);
    check(early == -1 && later == 0 && p.held() == 1, "a replacement waits out the switch delay", "%s", p.why());
}

GK_TEST(62, "aim: what Unsafe mode unlocks") {
    aim::unsafe_mode.reset();
    check(!aim::unsafe_mode && aim::point == aim::Chest && aim::limit_heads &&
              aim::legit_chance == aim::kSafeHitChance && aim::aggressive_chance == aim::kSafeHitChance,
          "ships off, with defaults it allows: Chest, Limit headshots on, Hit chance 75");
    check(!aim::unsafe_mode.bindable(), "takes no key: let go, it would lock everything again");

    // What a command applies.
    aim::Caps c = aim::caps(false, 100, false, 100, aim::Chest);
    check(c.percent == 75 && c.heads && c.ceiling == 45 && !c.head_locked,
          "off: Hit chance 75, the headshot limit on at 45");
    c = aim::caps(false, 100, true, 100, aim::Chest);
    check(c.heads && c.ceiling == 45, "off: Limit headshots on with a ceiling of 100 still stops at 45");
    c = aim::caps(false, 60, false, 30, aim::Head);
    check(c.percent == 60 && c.ceiling == 30 && c.head_locked, "off: lower values stand; Head aims at nothing");
    c = aim::caps(true, 100, false, 100, aim::Head);
    check(c.percent == 100 && !c.heads && c.ceiling == 100 && !c.head_locked, "on: everything as set");

    // What can be chosen: the sliders' tops and the list's locks.
    check(aim::legit_chance.top() == 75 && aim::aggressive_chance.top() == 75 && aim::head_ceiling.top() == 45,
          "off: Hit chance and the ceiling end at their caps");
    check(aim::point.locked(aim::Head) && !aim::point.locked(aim::Chest) && !aim::point.locked(aim::Pelvis) &&
              !aim::point.locked(aim::Closest) && aim::point.lock.why && *aim::point.lock.why,
          "off: only Head is locked, with a reason");
    aim::unsafe_mode.set(true);
    check(aim::legit_chance.top() == 100 && aim::head_ceiling.top() == 100 && !aim::point.locks(),
          "on: nothing locked");

    // Nothing past a limit is kept: saved values and keys' values.
    aim::legit_chance.set(100);
    aim::head_ceiling.set(80);
    aim::point.set(aim::Head);
    aim::limit_heads.set(false);
    binds::set(&aim::point, 'H', binds::Mode::Hold, aim::Head);
    binds::set(&aim::aggressive_chance, 'J', binds::Mode::Hold, 95);
    aim::hold_limits();
    check(aim::legit_chance.stored() == 100 && aim::head_ceiling.stored() == 80 && aim::point.stored() == aim::Head &&
              !aim::limit_heads.stored() && binds::find(&aim::point)->value == (double)aim::Head,
          "on: nothing is changed");
    aim::unsafe_mode.set(false);
    aim::hold_limits();
    check(aim::legit_chance.stored() == 75 && aim::head_ceiling.stored() == 45, "off: saved values come down to the caps");
    check(aim::point.stored() == aim::Chest && aim::limit_heads.stored(), "off: Head moves to Chest, Limit headshots on");
    const auto on_point = binds::find(&aim::point);
    const auto on_chance = binds::find(&aim::aggressive_chance);
    check(on_point && on_point->value == (double)aim::Chest && on_point->vk == 'H' && on_chance && on_chance->value == 75 &&
              on_chance->vk == 'J',
          "off: a key's value too, on the same key");

    binds::set(&aim::point, 0, binds::Mode::Hold);
    binds::set(&aim::aggressive_chance, 0, binds::Mode::Hold);
    for (cfg::Var* v : std::initializer_list<cfg::Var*>{&aim::unsafe_mode, &aim::legit_chance, &aim::aggressive_chance,
                                                         &aim::head_ceiling, &aim::point, &aim::limit_heads})
        v->reset();
}

GK_TEST(62, "aim: Limit correction measures the turn where the target is") {
    const aim::Bounds b;
    check(b.x == 100 && b.y == 80 && b.z == 80 && b.total == 170, "100 / 80 / 80 / 170 u");
    for (cfg::Var* v : std::initializer_list<cfg::Var*>{&aim::bounds_enabled, &aim::bounds_x, &aim::bounds_y,
                                                         &aim::bounds_z, &aim::bounds_total})
        v->reset();
    check(!aim::bounds_enabled && aim::bounds_x == 100 && aim::bounds_y == 80 && aim::bounds_z == 80 &&
              aim::bounds_total == 170,
          "the settings ship the same limits, switched off");

    // No turn is nothing, whatever bias and recoil both shots carry.
    check(length(aim::correction({-3.5f, 40}, {-3.5f, 40}, 1600)) < 1e-3f && aim::inside({-3.5f, 40}, {-3.5f, 40}, 2000, b),
          "no turn is inside at any range");

    // Sideways is Y and up and down is Z, the same whichever way you face:
    // at 500 u, 8 degrees is 69.6 u, 10 degrees is 86.8 u.
    for (const float yaw : {0.f, 45.f, 90.f, -135.f, 179.f}) {
        const V3 side = aim::correction({0, yaw}, {0, yaw + 8}, 500);
        check(std::fabs(std::fabs(side.y) - 69.6f) < .2f && std::fabs(side.z) < .01f && side.x < 0 && side.x > -5,
              "a sideways turn is on Y", "yaw %.0f: %.1f %.1f %.1f", yaw, side.x, side.y, side.z);
        check(aim::inside({0, yaw}, {0, yaw + 8}, 500, b) && !aim::inside({0, yaw}, {0, yaw + 10}, 500, b),
              "the same verdict facing any way", "yaw %.0f", yaw);
    }
    const V3 up = aim::correction({0, 30}, {8, 30}, 500);
    check(std::fabs(std::fabs(up.z) - 69.6f) < .2f && std::fabs(up.y) < .01f, "a turn down is on Z",
          "%.1f %.1f %.1f", up.x, up.y, up.z);
    check(aim::inside({0, 30}, {8, 30}, 500, b) && !aim::inside({0, 30}, {-10, 30}, 500, b), "Z holds at 80");

    // The measure only grows with the turn: 30 degrees at 300 u is refused,
    // and so is 85.
    check(!aim::inside({0, 0}, {0, 30}, 300, b) && !aim::inside({0, 0}, {0, 85}, 300, b), "a bigger turn is never inside");
    // Beside or behind the view: never, however close.
    check(!aim::inside({0, 0}, {0, 90}, 40, b) && !aim::inside({0, 0}, {0, 180}, 10, b) &&
              !aim::inside({0, 0}, {0, -120}, 10, b) && aim::inside({0, 0}, {0, 60}, 10, b),
          "a turn of 90 degrees or more is never inside");
    // In units at the target: 2.5 degrees is 109 u at 2500 u and 44 u at 1000 u.
    check(!aim::inside({0, 0}, {0, 2.5f}, 2500, b) && aim::inside({0, 0}, {0, 2.5f}, 1000, b),
          "the same angle is refused far and allowed near");
    // Why pSilent drops candidates past the limits before it picks: the one
    // closest to the crosshair (2.5 degrees at 2500 u, 109 u) is out, a
    // wider one nearer (5 degrees at 500 u, 44 u) is in.
    check(!aim::inside({0, 0}, {0, 2.5f}, 2500, b) && aim::inside({0, 0}, {0, 5}, 500, b),
          "the nearest to the crosshair can be out while another is in");
    // The total: 73 u sideways and 73 u down is 103 u in all.
    const aim::Bounds tight{500, 500, 500, 100};
    check(!aim::inside({0, 0}, {6, 6}, 700, tight) && aim::inside({0, 0}, {6, 6}, 700, b), "the total holds");
    check(!aim::inside({NAN, 0}, {0, 0}, 500, b) && !aim::inside({0, 0}, {0, 1}, NAN, b), "unknown is outside");
}

namespace {
uint32_t g_draw = 0;
uint32_t fixed() { return g_draw; }
// A uniform 32-bit source with a fixed seed (xorshift32): the same draws
// every run, so a rate measured over them is the same every run.
uint32_t g_seed = 2463534242u;
uint32_t seeded() {
    g_seed ^= g_seed << 13;
    g_seed ^= g_seed >> 17;
    g_seed ^= g_seed << 5;
    return g_seed;
}
} // namespace

GK_TEST(62, "aim: the headshot limit") {
    aim::HeadshotLimit h;
    check(h.head_allowed() && h.achieved() < 0, "no engagement yet: heads allowed, no rate");

    h.engage(true, 7, 0, fixed);
    check(!h.head_allowed(), "a 0% ceiling never allows one");
    h.engage(false, 0, 0, fixed);
    h.engage(true, 7, 100, fixed);
    check(h.head_allowed(), "a 100% ceiling always does");

    // One draw per engagement: the same target keeps its decision.
    h.reset();
    g_draw = 0xFFFFFFFF;   // above any chance under 100: denied
    h.engage(true, 7, 45, fixed);
    g_draw = 0;            // would allow, but the engagement already decided
    h.engage(true, 7, 45, fixed);
    check(!h.head_allowed(), "the decision holds for the whole engagement");
    h.engage(true, 8, 45, fixed);
    check(h.head_allowed(), "a new target is a new engagement");

    // Counted once per engagement.
    h.reset();
    h.engage(true, 1, 45, fixed);
    h.observe(true);
    h.observe(true);
    check(std::fabs(h.engagements() - 1) < 1e-4f && h.achieved() == 100, "observed once per engagement");

    // The chance stays a draw: within 20 points of the ceiling, never pinned.
    h.reset();
    for (int i = 0; i < 40; ++i) { h.engage(true, 100 + i, 100, fixed); h.observe(true); h.engage(false, 0, 0, fixed); }
    const float high = h.chance(45);
    check(high >= 25 && high < 45, "a run of heads lowers the chance, but not below the band", "%.1f%%", high);

    // Over many engagements the rate settles near the ceiling.
    h.reset();
    g_seed = 2463534242u;
    for (int i = 0; i < 4000; ++i) {
        h.engage(true, 1000 + i, 45, seeded);
        h.observe(h.head_allowed());
        h.engage(false, 0, 0, nullptr);
    }
    check(std::fabs(h.achieved() - 45) < 15, "the recent rate wanders around the ceiling", "%.1f%%", h.achieved());
    // What the game uses instead: the system's source, not one draw repeated.
    const uint32_t a = aim::HeadshotLimit::system_random(), b = aim::HeadshotLimit::system_random(),
                   c = aim::HeadshotLimit::system_random();
    check(a != b || b != c, "the system source draws different numbers");
}


#include <filesystem>
#include <fstream>
#include <sstream>
GK_TEST(62, "aim: pSilent moves aim only, never the trigger") {
    // Your click is yours: aim may change where a shot goes, never whether
    // or when it fires. Nothing under features/aim/ may hold, release or
    // press the attack.
    namespace fs = std::filesystem;
    const fs::path dir = fs::path(GK_SOURCE_DIR) / "features" / "aim";
    int files = 0;
    std::string found;
    for (const auto& e : fs::directory_iterator(dir)) {
        if (e.path().extension() != ".cpp" && e.path().extension() != ".h") continue;
        ++files;
        std::ifstream in(e.path());
        std::stringstream ss;
        ss << in.rdbuf();
        const std::string text = ss.str();
        for (const char* call : {"hold_attack(", "release_attack(", "press_attack("})
            if (text.find(call) != std::string::npos) found += e.path().filename().string() + ": " + call + " ";
    }
    check(files > 5, "read the aim sources", "%d files", files);
    check(found.empty(), "no attack hold, release or press in aim", "%s", found.c_str());
}
