// game/camera: the view the camera renders from, found by shape in the
// installed client.dll, and refused when the getter and setter disagree.
#include "core/mem.h"
#include "game/camera.h"
#include "game/layout.h"
#include "tools/tests/image.h"
#include "tools/tests/test.h"
#include <cstdio>
#include <cstring>

using namespace gk;
using namespace gk::test;
namespace cam = gk::game::camera;
namespace L = gk::game::layout;

GK_TEST(99, "camera: the view's getter and setter found in the installed client.dll") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const cam::Found f = cam::locate(img.m);
    check((bool)f, "GetViewAngles and SetViewAngles", "%s", f.why);
    if (!f) return;
    printf("        %s\n", f.why);
    check(f.records == f.count + 8, "the samples' array right after their count", "count +0x%X, records +0x%X",
          f.count, f.records);
    check(f.angles < f.count, "the input's own angles before its samples", "angles +0x%X", f.angles);
}

GK_TEST(99, "camera: a getter reading other fields is refused") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const cam::Found f = cam::locate(img.m);
    if (!f) { check(false, "found first", "%s", f.why); return; }
    img.duplicate();
    const int32_t other = 0x123;
    std::memcpy((void*)(img.in_copy(f.get) + L::kGetAngles), &other, 4);
    const cam::Found broken = cam::locate(img.c);
    check(!broken, "refused", "%s", broken.why);
    check(std::strstr(broken.why, "different fields") != nullptr, "and says why", "%s", broken.why);
    check(!cam::available(), "nothing turns the view in the tests");
}
