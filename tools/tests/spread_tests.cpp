// game/spread: the client's spread function and the wrapper a shot uses,
// found by shape in the installed client.dll, and refused when the shape is
// gone.
#include "core/mem.h"
#include "game/fields.h"
#include "game/spread.h"
#include "tools/tests/image.h"
#include "tools/tests/test.h"
#include <cstdio>
#include <cstring>

using namespace gk;
using namespace gk::test;
namespace sp = gk::game::spread;
namespace f = gk::game::fields;

namespace {
sp::Found locate(mem::Module m, int perfect_shift = 0) {
    return sp::locate(m, f::weapon::current_spread.dumped(), f::weapon::spread_penalty.dumped(), f::weapon::fire_spread.dumped(),
                      f::weapon_info::perfect_first.dumped() + perfect_shift);
}
} // namespace

GK_TEST(99, "spread: the shot's spread function found in the installed client.dll") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const sp::Found found = locate(img.m);
    check((bool)found, "the one wrapper around the one spread sum", "%s", found.why);
    if (!found) return;
    printf("        %s\n", found.why);
    check(found.getter != found.wrapper, "the wrapper is its own function");
    check(mem::function_start(img.m, found.wrapper) == found.wrapper, "the wrapper is a function's start");
    check(mem::function_start(img.m, found.getter) == found.getter, "the sum is a function's start");
    uintptr_t call = 0;
    const int calls = mem::call_refs(img.m, found.getter, &call, 1);
    check(calls >= 1, "the sum is called", "%d calls", calls);
}

GK_TEST(99, "spread: another layout finds nothing") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    // The sum's fields in another order: no function adds them that way.
    const sp::Found swapped = sp::locate(img.m, f::weapon::current_spread.dumped(), f::weapon::fire_spread.dumped(),
                                         f::weapon::spread_penalty.dumped(), f::weapon_info::perfect_first.dumped());
    check(!swapped, "the penalty and the fire spread swapped", "%s", swapped.why);
    // A record field the wrapper doesn't compare: the sum is found, no wrapper.
    const sp::Found other = locate(img.m, 8);
    check(!other && other.getter != 0, "another record field: the sum, but no wrapper", "%s", other.why);
    check(std::strstr(other.why, "perfect first shot") != nullptr, "and says why", "%s", other.why);
}

GK_TEST(99, "spread: a wrapper that stops checking the perfect first shot isn't called") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const sp::Found found = locate(img.m);
    if (!found) { check(false, "found first", "%s", found.why); return; }
    img.duplicate();
    // Every `cmp byte [r+perfect], 0` in the copy's wrapper now compares another field.
    const int perfect = f::weapon_info::perfect_first.dumped();
    const size_t n = mem::function_size(img.m, found.wrapper);
    uint8_t* body = img.copy.data() + (found.wrapper - img.m.base);
    int moved = 0;
    for (size_t p = 0; p + 7 <= n; ++p) {
        int32_t d;
        std::memcpy(&d, body + p + 2, 4);
        if (body[p] != 0x80 || (body[p + 1] & 0xF8) != 0xB8 || d != perfect) continue;
        const int32_t other = perfect + 8;
        std::memcpy(body + p + 2, &other, 4);
        ++moved;
    }
    check(moved == 1, "the copy's wrapper compared it once", "%d", moved);
    const sp::Found broken = locate(img.c);
    check(!broken, "refused", "%s", broken.why);
}
