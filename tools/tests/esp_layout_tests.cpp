// features/esp/layout: where ESP elements go around a box, and what a drag
// does to them.
#include "features/esp/layout.h"
#include "tools/tests/test.h"

using namespace gk;
using namespace gk::esp::layout;
using namespace gk::test;

namespace {

const Rect kBox{400, 300, 80, 200};

// The defaults: health left, names on top, portrait right, abilities under.
void defaults(Item (&it)[kElements]) {
    it[Health] = {true, Left, 0, {80, 4}, {4, 200}, true};
    it[HeroName] = {true, Top, 0, {40, 14}, {40, 14}};
    it[PlayerName] = {true, Top, 1, {60, 12}, {60, 12}};
    it[Portrait] = {true, Right, 0, {24, 24}, {24, 24}};
    it[Abilities] = {true, Bottom, 0, {72, 18}, {16, 84}};
}

bool outside(Rect r, Rect b) { return r.r() <= b.x || r.x >= b.r() || r.b() <= b.y || r.y >= b.b(); }
bool overlap(Rect a, Rect b) { return a.x < b.r() && b.x < a.r() && a.y < b.b() && b.y < a.b(); }

} // namespace

GK_TEST(89, "esp layout: the defaults sit where the ESP drew them") {
    Item it[kElements];
    defaults(it);
    const Placed p = place(kBox, it, 3);
    const Rect h = p.rect[Health];
    check(h.r() == kBox.x - 3 && h.y == kBox.y && h.h == kBox.h, "the health bar stands left of the box, its height",
          "%.0f,%.0f %.0fx%.0f", h.x, h.y, h.w, h.h);
    const Rect hero = p.rect[HeroName], player = p.rect[PlayerName];
    check(hero.b() == kBox.y - 3 && player.b() == hero.y - 3, "the hero's name is nearest the top, the player's above it",
          "hero %.0f..%.0f, player %.0f..%.0f", hero.y, hero.b(), player.y, player.b());
    check(hero.center().x == kBox.center().x, "top elements are centred on the box", "%.0f vs %.0f", hero.center().x, kBox.center().x);
    check(p.rect[Portrait].x == kBox.r() + 3 && p.rect[Portrait].y == kBox.y, "the portrait at the box's right, its top",
          "%.0f,%.0f", p.rect[Portrait].x, p.rect[Portrait].y);
    check(p.rect[Abilities].y == kBox.b() + 3, "the abilities under the box", "%.0f", p.rect[Abilities].y);
    bool all_out = true, apart = true;
    for (int a = 0; a < kElements; ++a) {
        all_out &= outside(p.rect[a], kBox);
        for (int b = a + 1; b < kElements; ++b) apart &= !overlap(p.rect[a], p.rect[b]);
    }
    check(all_out && apart, "nothing inside the box, nothing on top of another", "%s, %s", all_out ? "out" : "INSIDE",
          apart ? "apart" : "OVERLAP");
}

GK_TEST(89, "esp layout: a side shared by a bar and labels") {
    Item it[kElements];
    defaults(it);
    // Everything on the left: the bar first, then a lane of labels, the
    // portrait, the ability column.
    for (int e = 0; e < kElements; ++e) move(it, e, Left, 99);
    const Placed p = place(kBox, it, 3);
    const Rect bar = p.rect[Health], hero = p.rect[HeroName], player = p.rect[PlayerName];
    check(bar.r() == kBox.x - 3 && p.vertical[Health], "the bar keeps the nearest lane", "%.0f", bar.r());
    check(hero.r() == bar.x - 3 && player.r() == bar.x - 3, "the labels share the next lane, aligned to it",
          "hero %.0f, player %.0f, bar %.0f", hero.r(), player.r(), bar.x);
    check(hero.y == kBox.y && player.y == hero.b() + 3, "stacked down from the box's top", "hero %.0f, player %.0f", hero.y, player.y);
    check(p.rect[Abilities].h == 84 && p.rect[Abilities].w == 16, "the abilities stand up as a column on a side",
          "%.0fx%.0f", p.rect[Abilities].w, p.rect[Abilities].h);
    bool apart = true;
    for (int a = 0; a < kElements; ++a)
        for (int b = a + 1; b < kElements; ++b) apart &= !overlap(p.rect[a], p.rect[b]);
    check(apart, "nothing on top of another", "%s", apart ? "apart" : "OVERLAP");
    // A bar after labels starts a lane beyond them.
    move(it, Health, Left, 99);
    const Placed q = place(kBox, it, 3);
    float widest = 0;
    for (int e : {HeroName, PlayerName, Portrait, Abilities}) widest = std::max(widest, q.rect[e].w);
    check(q.rect[Health].r() == kBox.x - 3 - widest - 3, "a bar after labels goes past their lane", "%.0f, lane %.0f wide",
          q.rect[Health].r(), widest);
}

GK_TEST(89, "esp layout: dragging picks the side past the box and the slot along it") {
    check(side_at(kBox, {300, 400}, Top) == Left, "left of the box", "");
    check(side_at(kBox, {600, 400}, Top) == Right, "right of the box", "");
    check(side_at(kBox, {440, 100}, Left) == Top, "above it", "");
    check(side_at(kBox, {440, 650}, Left) == Bottom, "under it", "");
    check(side_at(kBox, {440, 400}, Right) == Right, "through the middle keeps the side", "");
    check(side_at(kBox, {200, 120}, Top) == Left, "past a corner: the side it's further past", "");

    Item it[kElements];
    defaults(it);
    const Placed p = place(kBox, it, 3);
    // The player name dragged to just above the box: before the hero name.
    const int o = order_at(p, it, PlayerName, Top, {440, kBox.y - 4});
    check(o == 0, "dropped nearer the box than the hero name, it goes first", "%d", o);
    move(it, PlayerName, Top, o);
    check(it[PlayerName].order == 0 && it[HeroName].order == 1, "and the hero name moves out one", "player %d, hero %d",
          it[PlayerName].order, it[HeroName].order);
    // The hero name onto the bottom, past the abilities.
    const Placed q = place(kBox, it, 3);
    const int ob = order_at(q, it, HeroName, Bottom, {440, kBox.b() + 60});
    move(it, HeroName, Bottom, ob);
    check(it[HeroName].side == Bottom && it[HeroName].order == 1 && it[Abilities].order == 0, "past the abilities, it goes after them",
          "order %d", it[HeroName].order);
    check(it[PlayerName].order == 0, "the top closes the gap it left", "%d", it[PlayerName].order);
}

GK_TEST(89, "esp layout: saved values that make no sense still lay out outside the box") {
    Item it[kElements];
    defaults(it);
    it[HeroName].order = it[PlayerName].order = 7;   // a tie: element order decides
    it[Portrait].side = Top;
    it[Portrait].order = -3;
    const Placed p = place(kBox, it, 0);
    bool all_out = true, apart = true;
    for (int a = 0; a < kElements; ++a) {
        all_out &= outside(p.rect[a], kBox);
        for (int b = a + 1; b < kElements; ++b) apart &= !overlap(p.rect[a], p.rect[b]);
    }
    check(all_out && apart, "outside and apart even with no gap", "%s, %s", all_out ? "out" : "INSIDE", apart ? "apart" : "OVERLAP");
    check(p.rect[Portrait].b() == kBox.y, "the lowest order is nearest", "%.0f", p.rect[Portrait].b());
}
