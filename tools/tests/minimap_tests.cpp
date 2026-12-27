// game/minimap and features/minimap: the game's minimap update found by shape
// in the installed client.dll (and refused when it no longer reads the rows),
// positions encoded the way the game decodes them, and what each enemy's row
// is made to say.
#include "core/mem.h"
#include "features/minimap/logic.h"
#include "game/fields.h"
#include "game/minimap.h"
#include "tools/tests/image.h"
#include "tools/tests/test.h"
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace gk;
using namespace gk::test;
namespace mm = gk::game::minimap;
namespace f = gk::game::fields;

GK_TEST(99, "minimap: the update found in the installed client.dll") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const mm::Found found = mm::locate(img.m, f::team::fow.dumped());
    check((bool)found, "the one function CHudMinimap registers that reads a team's rows", "%s", found.why);
    if (!found) return;
    printf("        %s\n", found.why);
    check(mem::function_start(img.m, found.update) == found.update, "it is a function's start");
    // What the feature finds by class name at run time is in this client.
    check(mem::rtti_vtable(img.m, ".?AVC_CitadelTeam@@") != 0, "C_CitadelTeam is a class here");
    check(mem::rtti_vtable(img.m, ".?AVC_CitadelGameRulesProxy@@") != 0, "C_CitadelGameRulesProxy is a class here");
}

GK_TEST(99, "minimap: an update that no longer reads the rows isn't hooked") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const int fow = f::team::fow.dumped();
    const mm::Found found = mm::locate(img.m, fow);
    if (!found) { check(false, "found first", "%s", found.why); return; }
    // Another offset than the rows' is refused outright.
    const mm::Found other = mm::locate(img.m, fow + 0x40);
    check(!other, "an offset the update doesn't read finds nothing", "%s", other.why);
    // A copy whose update reads elsewhere: every displacement of the rows'
    // offset in its body moved.
    img.duplicate();
    const size_t n = mem::function_size(img.m, found.update);
    uint8_t* body = img.copy.data() + (found.update - img.m.base);
    int moved = 0;
    for (size_t p = 0; p + 4 <= n; ++p) {
        int32_t v;
        std::memcpy(&v, body + p, 4);
        if (v != fow) continue;
        const int32_t w = fow + 0x40;
        std::memcpy(body + p, &w, 4);
        ++moved;
    }
    check(moved > 0, "the copy's update read the rows", "%d displacements", moved);
    const mm::Found broken = mm::locate(img.c, fow);
    check(!broken, "refused", "%s", broken.why);
    check(std::strstr(broken.why, "reads a team's rows") != nullptr, "and says why", "%s", broken.why);
}

namespace {
// The game's decoding of a row's position bytes (its remap: each axis from
// min to max over 0..255, y the same way as x).
float decode_x(const mm::Bounds& b, uint8_t x) { return b.min_x + x / 255.f * (b.max_x - b.min_x); }
float decode_y(const mm::Bounds& b, uint8_t y) { return b.min_y + y / 255.f * (b.max_y - b.min_y); }
} // namespace

GK_TEST(60, "minimap: a position as the row's bytes, decoded back by the game's rule") {
    const mm::Bounds b{-10752.f, -11008.f, 10752.f, 11008.f, true};
    check(mm::plausible(b), "a map-sized box");
    const float step_x = (b.max_x - b.min_x) / 255.f, step_y = (b.max_y - b.min_y) / 255.f;
    float worst = 0;
    int ok = 0, tried = 0;
    for (float x = b.min_x; x <= b.max_x; x += 731.f)
        for (float y = b.min_y; y <= b.max_y; y += 677.f) {
            uint8_t bx = 0, by = 0;
            ++tried;
            if (!mm::encode(b, {x, y, 0}, bx, by)) continue;
            ++ok;
            worst = std::fmax(worst, std::fmax(std::fabs(decode_x(b, bx) - x) / step_x, std::fabs(decode_y(b, by) - y) / step_y));
        }
    check(ok == tried, "every point on the map encodes", "%d of %d", ok, tried);
    check(worst <= .5f + 1e-3f, "and decodes back within half a step", "%.3f steps", worst);
    uint8_t bx = 7, by = 7;
    bool on = mm::encode(b, {b.min_x, b.min_y, 0}, bx, by);
    check(on && bx == 0 && by == 0, "the mins corner is 0, 0", "%d, %d", bx, by);
    on = mm::encode(b, {b.max_x, b.max_y, 0}, bx, by);
    check(on && bx == 255 && by == 255, "the maxs corner is 255, 255", "%d, %d", bx, by);
    // A point in dl_midtown's south half decodes there, not mirrored into
    // the north.
    const mm::Bounds mid{-10752.f, -10752.f, 10752.f, 10752.f, true};
    V3 back{};
    on = mm::encode(mid, {-1280, -8034, 0}, bx, by) && mm::decode(mid, bx, by, back);
    check(on && std::fabs(back.x + 1280) < 50 && std::fabs(back.y + 8034) < 50, "a point decodes where it was",
          "%.0f, %.0f", back.x, back.y);
    check(!mm::encode(b, {b.max_x + 50, 0, 0}, bx, by), "off the map: refused");
    check(!mm::encode(b, {NAN, 0, 0}, bx, by), "not a number: refused");
    check(!mm::encode({0, 0, 0, 0, true}, {0, 0, 0}, bx, by), "a zeroed box: refused");
    check(!mm::encode({-5, -5, 5, 5, true}, {0, 0, 0}, bx, by), "a box too small to be a map: refused");
    check(!mm::encode({-1e6f, -1e6f, 1e6f, 1e6f, true}, {0, 0, 0}, bx, by), "one too large: refused");
}

GK_TEST(60, "minimap: what an enemy's row is made to say") {
    using namespace gk::minimap;
    Seen live{};
    live.found = true;
    live.living = 1;
    live.alive = true;
    live.dormant = false;
    live.health = 300;
    live.max_health = 600;
    live.placed = true;
    live.x = 40;
    live.y = 200;

    Edit e = decide(false, 128, live);
    check(e.show && e.move && e.x == 40 && e.y == 200 && !e.set_health, "networked and alive: shown where it is now");
    e = decide(true, 128, live);
    check(!e.show && e.move, "already shown: only moved");
    e = decide(false, 0, live);
    check(e.set_health && e.health == 128, "the row still dead after a respawn: its health back", "%d", e.health);
    Seen unplaced = live;
    unplaced.placed = false;
    e = decide(false, 128, unplaced);
    check(e.show && !e.move, "no map box: shown where the game placed it");

    Seen dormant = live;
    dormant.dormant = true;
    check(!decide(false, 128, dormant).any(), "not networked: left to the game");
    check(!decide(false, 0, dormant).any(), "nor its health, whatever the row says");

    Seen dead = live;
    dead.living = 0;
    dead.alive = false;
    e = decide(true, 90, dead);
    check(e.set_health && e.health == 0 && !e.show && !e.move, "dead by its data: marked dead, not revealed");
    check(!decide(false, 0, dead).any(), "already dead in the row: nothing");
    dead.dormant = true;
    e = decide(false, 90, dead);
    check(e.set_health && e.health == 0 && !e.show, "the player's data counts while the pawn isn't networked");

    Seen unread = live;
    unread.living = -1;
    check(decide(false, 128, unread).show, "data unread, pawn networked and alive: shown");
    unread.alive = false;
    e = decide(false, 128, unread);
    check(e.set_health && e.health == 0 && !e.show, "data unread, networked pawn dead: marked dead");
    unread.dormant = true;
    check(!decide(false, 128, unread).any(), "data unread, pawn not networked: unknown, so nothing");

    Seen missing{};
    check(!decide(false, 128, missing).any(), "a hero the client doesn't have: nothing");

    check(health_byte(0, 600) == 0 && health_byte(1, 100000) == 1 && health_byte(600, 600) == 255 &&
              health_byte(700, 600) == 255 && health_byte(50, 0) == 255,
          "health as a byte: 0 only when dead, at least 1 while alive, 255 full");
}
