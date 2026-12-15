// game/screen: a hero's box (around the figure, or the bounds), units'
// boxes, sight, range.
#include "game/screen.h"
#include "tools/tests/test.h"
#include <cmath>

using namespace gk;
using namespace gk::game;
using namespace gk::test;

namespace {

Frame frame_for(const World& w, V3 eye) {
    Frame f;
    f.world = &w;
    f.screen = {1920, 1080};
    f.matrix = look(eye, 0, 0, 90, f.screen);
    f.view = true;
    return f;
}

// A plain figure: a spine, arms out, legs down. Facing the camera.
Hero standing(V3 feet, float tall) {
    Hero h{};
    h.alive = true;
    h.origin = feet;
    h.mins = {-18, -18, 0};
    h.maxs = {18, 18, tall + 6};
    auto at = [&](float side, float up) { return V3{feet.x, feet.y + side, feet.z + up}; };
    const V3 hip = at(0, .5f * tall), neck = at(0, .85f * tall);
    h.segment[h.segments++] = {hip, neck};
    h.segment[h.segments++] = {neck, at(.25f * tall, .7f * tall)};
    h.segment[h.segments++] = {neck, at(-.25f * tall, .7f * tall)};
    h.segment[h.segments++] = {hip, at(.08f * tall, 0)};
    h.segment[h.segments++] = {hip, at(-.08f * tall, 0)};
    h.head = at(0, .93f * tall);
    h.has_head = true;
    return h;
}

bool same(Rect a, Rect b) {
    return std::fabs(a.x - b.x) < .01f && std::fabs(a.y - b.y) < .01f && std::fabs(a.w - b.w) < .01f &&
           std::fabs(a.h - b.h) < .01f;
}

} // namespace

GK_TEST(55, "screen: a hero's box") {
    World w{};
    const Frame f = frame_for(w, {0, 0, 60});
    const Hero h = standing({600, 0, 0}, 80);

    Rect body, bounds;
    const bool got_body = hero_rect(f, h, Fit::Body, body), got_bounds = hero_rect(f, h, Fit::Bounds, bounds);
    check(got_body && got_bounds, "a hero in front of the camera has both boxes");
    check(body.h > bounds.h * .85f && body.h < bounds.h, "the body box runs feet to skull, inside the hull's height",
          "body %.0f px, bounds %.0f px", body.h, bounds.h);
    check(body.x == bounds.x && body.w == bounds.w, "and is as wide as the hull");
    const Point mid = body.center();
    check(std::fabs(mid.x - 960) < 2, "centred on the hero", "centre x %.1f", mid.x);

    // The trap: a box over the limbs breathes as they swing.
    Hero swinging = h;
    swinging.segment[1].b = swinging.segment[1].b + V3{-30, 25, 20};
    swinging.segment[4].b = swinging.segment[4].b + V3{25, 0, 15};
    Rect swung;
    hero_rect(f, swinging, Fit::Body, swung);
    check(same(swung, body), "swinging an arm and a leg doesn't move the box");

    Hero crouched = h;
    crouched.head.z = 50;
    Rect low;
    hero_rect(f, crouched, Fit::Body, low);
    check(low.h < body.h * .75f && std::fabs(low.b() - body.b()) < .5f, "a crouch lowers the top, not the feet",
          "%.0f px against %.0f", low.h, body.h);

    Hero headless = h;
    headless.has_head = false;
    Rect fallback;
    hero_rect(f, headless, Fit::Body, fallback);
    check(same(fallback, bounds), "with no head bone, the body box is the hull");

    Hero sunk = h;
    sunk.head = sunk.origin;
    hero_rect(f, sunk, Fit::Body, fallback);
    check(same(fallback, bounds), "nor with a head bone at the feet (a rig gone wrong)");

    Hero behind = standing({-600, 0, 0}, 80);
    Rect none;
    check(!hero_rect(f, behind, Fit::Body, none), "a hero behind the camera has no box");

    Frame blind = f;
    blind.view = false;
    check(!hero_rect(blind, h, Fit::Bounds, none), "no box without a view matrix");
}

GK_TEST(56, "screen: units, sight, range") {
    World w{};
    const Frame f = frame_for(w, {0, 0, 60});
    Unit orb{};
    orb.kind = UnitKind::Orb;
    orb.origin = {500, 0, 60};
    Rect r;
    const bool orb_box = unit_rect(f, orb, r);
    check(orb_box && r.w > 2 && r.w < 60, "an orb with no bounds gets a small box", "%.1f px wide", r.w);
    check(std::fabs(r.center().x - 960) < 1 && std::fabs(r.center().y - 540) < 1, "centred on it",
          "centre %.1f, %.1f", r.center().x, r.center().y);

    Hero h{};
    check(sight(h) == Sight::Seen, "a hero the server sends is Seen");
    h.dormant = true;
    check(sight(h) == Sight::Lost, "a dormant one is Lost");

    check(range_to(w, {300, 400, 0}) == 0, "no range without a local player");
    w.local.valid = true;
    const float d = range_to(w, {300, 400, 0});
    check(std::fabs(d - 500) < .01f, "range from the local player", "%.2f", d);
}
