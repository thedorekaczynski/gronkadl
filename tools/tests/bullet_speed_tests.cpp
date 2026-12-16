// game/bullet_speed: the game's bullet speed resolver found in the installed
// client.dll, and refused when its code or the schema disagree with the call.
#include "core/mem.h"
#include "game/bullet_speed.h"
#include "game/fields.h"
#include "tools/tests/image.h"
#include "tools/tests/test.h"
#include <cstdio>
#include <cstring>

using namespace gk;
using namespace gk::test;
namespace w = gk::game::fields::weapon_info;
namespace bs = gk::game::bullet_speed;

GK_TEST(84, "bullet speed: the resolver on the installed client.dll") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const bs::Found f = bs::locate(img.m, w::speed.get(), w::speed_random.get());
    check((bool)f, "one function names \"BulletSpeed\", loads 0xB2 and reads a bullet as it's called", "%s", f.why);
    if (!f) return;
    printf("        %s\n", f.why);
    check(f.shooter < f.record && f.record % 8 == 0, "the shooter handle comes before an aligned record pointer",
          "shooter +0x%X, record +0x%X", f.shooter, f.record);
    const size_t n = mem::function_size(img.m, f.fn);
    check(n > 0, "it has an unwind entry", "");
    for (size_t at : {(size_t)1, n / 2, n - 1})
        check(mem::function_start(img.m, f.fn + at) == f.fn, "function_start walks back to it from inside",
              "from +0x%zX", at);
}

GK_TEST(84, "bullet speed: a resolver that reads otherwise isn't used") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const bs::Found f = bs::locate(img.m, w::speed.get(), w::speed_random.get());
    if (!f) { check(false, "the resolver is found first", "%s", f.why); return; }
    // The schema moving the record's speed: the code's read no longer agrees.
    const bs::Found moved = bs::locate(img.m, w::speed.get() + 4, w::speed_random.get());
    check(!moved, "a speed field the schema puts elsewhere is refused", "%s", moved.why);
    // Without its 0xB2 load nothing is left that both names it and loads it.
    img.duplicate();
    const size_t n = mem::function_size(img.m, f.fn);
    uint8_t* body = img.copy.data() + (f.fn - img.m.base);
    static const uint8_t kLoad[] = {0x41, 0xB8, 0xB2, 0x00, 0x00, 0x00};
    size_t at = 0;
    while (at + sizeof kLoad <= n && std::memcmp(body + at, kLoad, sizeof kLoad) != 0) ++at;
    check(at + sizeof kLoad <= n, "its 0xB2 load is in its body", "");
    body[at + 2] = 0xB3;
    const bs::Found gone = bs::locate(img.c, w::speed.get(), w::speed_random.get());
    check(!gone, "without the 0xB2 load it isn't found", "%s", gone.why);
    body[at + 2] = 0xB2;
    // Its shooter read changed to another register: not a bullet read as called.
    const uintptr_t keep_at = [&] {
        static const uint8_t kShooter[] = {0x8B, 0x57};
        for (size_t i = 0; i + 8 <= n; ++i)
            if (std::memcmp(body + i, kShooter, 2) == 0 && body[i + 3] == 0x8B && body[i + 4] == 0xCA) return i;
        return (size_t)-1;
    }();
    check(keep_at != (size_t)-1, "its shooter read is in its body", "");
    if (keep_at == (size_t)-1) return;
    body[keep_at + 1] = 0x56;   // mov edx,[rsi+X]
    const bs::Found other = bs::locate(img.c, w::speed.get(), w::speed_random.get());
    check(!other, "a shooter read through another register is refused", "%s", other.why);
}
