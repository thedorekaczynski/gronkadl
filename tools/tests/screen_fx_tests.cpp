// game/screen_fx: the whiteout panel's update and the post-process
// controller's update found by shape in the installed client.dll (and
// refused once the shape is gone), and the particle names it may blank.
#include "core/mem.h"
#include "game/particles.h"
#include "game/screen_fx.h"
#include "game/states.h"
#include "tools/tests/image.h"
#include "tools/tests/test.h"
#include <cstdio>
#include <cstring>

using namespace gk;
using namespace gk::test;
namespace fx = gk::game::screen_fx;

GK_TEST(99, "screen effects: the whiteout panel's update in the installed client.dll") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const fx::Panel p = fx::locate_whiteout(img.m);
    check((bool)p, "the one function the whiteout panel registers that names whiteout_strength", "%s", p.why);
    if (!p) return;
    printf("        %s\n", p.why);
    check(mem::function_start(img.m, p.update) == p.update, "it is a function's start");
    // The panel tests your hero's state by its number: the update holds it
    // as an immediate (mov edx,state), the one game/states resolves.
    const size_t n = mem::function_size(img.m, p.update);
    const int32_t state = (int32_t)game::states::screen_whiteout.checked();
    uint8_t mov[5] = {0xBA};   // mov edx,state
    std::memcpy(mov + 1, &state, 4);
    bool tests = false;
    for (size_t i = 0; i + sizeof mov <= n && !tests; ++i)
        tests = std::memcmp((const void*)(p.update + i), mov, sizeof mov) == 0;
    check(tests, "it tests SCREEN_WHITEOUT on your hero", "%d", state);
}

GK_TEST(99, "screen effects: a whiteout update that no longer names its strength isn't hooked") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const fx::Panel p = fx::locate_whiteout(img.m);
    if (!p) { check(false, "found first", "%s", p.why); return; }
    const uintptr_t name = mem::find_string(img.m, "whiteout_strength");
    img.duplicate();
    const size_t n = mem::function_size(img.m, p.update);
    uint8_t* body = img.copy.data() + (p.update - img.m.base);
    int moved = 0;
    for (size_t i = 0; i + 7 <= n; ++i) {
        if ((body[i] & 0xFB) != 0x48 || body[i + 1] != 0x8D || (body[i + 2] & 0xC7) != 0x05) continue;
        int32_t d;
        std::memcpy(&d, body + i + 3, 4);
        if (p.update + i + 7 + (intptr_t)d != name) continue;
        d += 1;
        std::memcpy(body + i + 3, &d, 4);
        ++moved;
    }
    check(moved > 0, "the copy's update loaded the name", "%d", moved);
    const fx::Panel broken = fx::locate_whiteout(img.c);
    check(!broken, "refused", "%s", broken.why);
    check(std::strstr(broken.why, "names whiteout_strength") != nullptr, "and says why", "%s", broken.why);
}

GK_TEST(99, "screen effects: the post-process controller's update in the installed client.dll") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const fx::Controller c = fx::locate_post_process(img.m);
    check((bool)c, "the one slot of CCitadelPostProcessingController's vtable that walks its states", "%s", c.why);
    if (!c) return;
    printf("        %s\n", c.why);
    check(mem::function_start(img.m, c.update) == c.update, "it is a function's start");
    // The PostProcState_ enum has a record per state, Blinded among them.
    check(c.states == 6, "six states, one record each (Killed to MatchIntro)", "%d", c.states);
    check(c.table > 0 && c.record >= 0x18 && c.data == 8, "a record: the count, then the entries", "+0x%X, 0x%X, data +%d",
          c.table, c.record, c.data);
    check(c.entry == 0x24 && c.end == 4 && c.owner == 8, "an entry: start, end, the pawn's handle",
          "0x%X, end +%d, pawn +%d", c.entry, c.end, c.owner);
}

GK_TEST(99, "screen effects: an update that no longer checks the pawn isn't hooked") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const fx::Controller c = fx::locate_post_process(img.m);
    if (!c) { check(false, "found first", "%s", c.why); return; }
    img.duplicate();
    const size_t n = mem::function_size(img.m, c.update);
    uint8_t* body = img.copy.data() + (c.update - img.m.base);
    int changed = 0;
    for (size_t i = 0; i + 4 <= n; ++i) {
        if (body[i] != 0x45 || body[i + 1] != 0x39 || body[i + 2] != 0x67 || body[i + 3] != (uint8_t)c.owner) continue;
        body[i + 2] = 0x6F;   // cmp [r15+owner],r13d: no longer the local handle
        ++changed;
    }
    check(changed == 1, "the copy compared each entry's pawn once", "%d", changed);
    const fx::Controller broken = fx::locate_post_process(img.c);
    check(!broken, "refused", "%s", broken.why);
    check(std::strstr(broken.why, "walks its states") != nullptr, "and says why", "%s", broken.why);
}

GK_TEST(60, "screen effects: each name it blanks has its path in the particle table") {
    char why[192];
    const int n = fx::unlisted(why);
    check(n == 0, "every name has the path it must read as", "%d: %s", n, why);
}

GK_TEST(60, "screen effects: a particle name read as the client reads it") {
    // A CResourceName: the length, the flags, then the text or a pointer to it.
    alignas(8) uint8_t field[0xE0]{};
    const uint32_t inline_flags = 0x40000000u | 0x40;
    std::memcpy(field + 4, &inline_flags, 4);
    std::memcpy(field + 8, "particles/x.vpcf", 17);
    check(fx::name_text((uintptr_t)field) == (uintptr_t)field + 8, "kept inside the field");
    static char text[] = "particles/event/christmas/snowball_tgt_screen.vpcf";
    const uint32_t heap_flags = 0x40;
    const uintptr_t ptr = (uintptr_t)text;
    std::memcpy(field + 4, &heap_flags, 4);
    std::memcpy(field + 8, &ptr, 8);
    check(fx::name_text((uintptr_t)field) == ptr, "behind a pointer");
    const uint32_t none = 0;
    std::memcpy(field + 4, &none, 4);
    check(fx::name_text((uintptr_t)field) == 0, "no capacity: no text");
    check(fx::name_text(0) == 0, "no field: no text");
}
