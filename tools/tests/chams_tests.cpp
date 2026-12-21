// game/outline and features/chams: the outline decision found in the
// installed client.dll by the console variable it reads (and refused when
// that name is gone), the colour as the outline stores it, and which heroes
// chams fills.
#include "features/chams/logic.h"
#include "game/material.h"
#include "game/outline.h"
#include "tools/tests/image.h"
#include "tools/tests/test.h"
#include <cstring>

using namespace gk;
using namespace gk::test;
namespace ol = gk::game::outline;

GK_TEST(114, "chams: model batches preserve originals and separate covered surfaces") {
    check(chams::player_relation(2, 3, true) && chams::player_relation(3, 3, false) &&
          !chams::player_relation(2, 2, true) && !chams::player_relation(3, 4, true) &&
          !chams::player_relation(0, 2, false), "reject mixed team snapshots and neutral owners");
    check(chams::same_owner(0x8002, 0x8002) && !chams::same_owner(0x10002, 0x8002) &&
          !chams::same_owner(2, 0x8002) && !chams::same_owner(0, 0), "a reused index cannot inherit a hero colour");
    using game::scene::Mesh;
    Mesh m[4]{};
    for (int i = 0; i < 4; ++i) { m[i].object = i + 1; m[i].material = 10 + i; }
    auto paint = [](uintptr_t object, const void*) -> chams::Paint {
        if (object == 2) return {101, 102};
        if (object == 4) return {103, 0};
        return {};
    };
    chams::Batch b;
    check(b.prepare(m, 4, paint, nullptr) && b.count == 1, "only the enemy submitted twice");
    check(b.behind[0].material == 102 && b.behind[0].object == 2 && b.full[1].material == 101, "two materials");
    check(b.full[0].material == 10 && b.full[2].material == 12 && b.full[3].material == 103, "other surfaces preserved");
    check(m[1].material == 11 && m[3].material == 13, "originals untouched");
    check(!b.prepare(m, 1, paint, nullptr) && b.count == 0, "no match");
    check(!b.prepare(m, game::scene::kLimit+1, paint, nullptr), "oversized batch passes through");
    char text[1536];
    chams::model_text(rgb(0xff0000), true, text, sizeof text);
    check(strstr(text, "F_IGNOREZ = 1") && strstr(text, "F_DISABLE_Z_WRITE = 1") &&
          strstr(text, "F_DISABLE_STENCIL_WRITE = 1") && strstr(text, "1.000000, 0.000000, 0.000000"), "hidden red without writes");
    chams::model_text(rgb(0x00ff00), false, text, sizeof text);
    check(strstr(text, "pbr.vfx") && !strstr(text, "F_IGNOREZ") && strstr(text, "0.000000, 1.000000, 0.000000"), "normal depth");
}

GK_TEST(114, "chams: scene draw layout in the installed engine") {
    Image img;
    auto dll = deadlock_client();
    const auto at = dll.rfind("\\citadel\\bin\\win64\\client.dll");
    if (at == std::string::npos || !img.load_file(dll.substr(0, at) + "\\bin\\win64\\scenesystem.dll")) {
        skip("no game installation");
        return;
    }
    const auto fn = game::scene::locate(img.m);
    check(fn != 0, "animatable mesh draw");
    if (!fn) return;
    img.duplicate();
    *(uint8_t*)(img.c.base + (fn - img.m.base)) = 0;
    check(!game::scene::locate(img.c), "changed layout refused");
}

GK_TEST(114, "outline: the decision in the installed client.dll, by the variable it reads") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const ol::Found f = ol::locate(img.m);
    check((bool)f, "found", "%s", f.why);
    if (!f) return;
    printf("        %s\n", f.why);
    check(f.caller && f.caller != f.decide, "and its one caller");
    img.duplicate();
    const uintptr_t at = mem::find_string(img.c, "citadel_player_outline_enemies");
    check(at != 0, "the variable's name in the copy");
    if (at) memset((void*)at, 'x', 4);
    const ol::Found t = ol::locate(img.c);
    check(!t && *t.why, "refused without it", "%s", t.why);
}

GK_TEST(114, "outline: the fill material's slot in the installed client.dll, by the material's name") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    char why[160];
    const uintptr_t slot = ol::fill_slot(img.m, why, sizeof why);
    check(slot > img.m.base && slot < img.m.base + img.m.size, "found", "%s", why);
    img.duplicate();
    const uintptr_t at = mem::find_string(img.c, "materials/dev/glow_health_color.vmat");
    if (at) memset((void*)at, 'x', 4);
    check(!ol::fill_slot(img.c, why, sizeof why), "refused without the name", "%s", why);
    char text[640];
    ol::fill_text(.5f, text, sizeof text);
    check(strstr(text, "shader = \"outline_buffer.vfx\"") && strstr(text, "g_flBottomAlpha = 0.500") &&
              strstr(text, "g_flBottomScreenBrightness = 0.500") &&
              strstr(text, "format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7}"),
          "the fill's text: the game's shader, the strength asked for, the generic format");
    ol::fill_text(3.f, text, sizeof text);
    check(strstr(text, "g_flBottomAlpha = 1.000") && strstr(text, "g_flBottomScreenBrightness = 0.000"),
          "the strength clamped to 1: one flat colour");
}

GK_TEST(114, "material: the create slot in the installed materialsystem2.dll, by shape") {
    Image img;
    if (!img.load_materialsystem()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const uintptr_t vt = mem::rtti_vtable(img.m, ".?AVCMaterialSystem2@@");
    check(vt != 0, "CMaterialSystem2's vtable");
    if (!vt) return;
    const int slot = game::material::create_slot(img.m, vt, 80);
    check(slot >= 0, "found", "slot %d", slot);
    printf("        the material system's create at slot %d\n", slot);
    // Its opening allocates the material and its body tags the name. The
    // lookup by name tags it too but allocates nothing; the copy allocates
    // only after testing the material it is given. Both come before it.
    const uintptr_t fn = mem::image_address(img.m, mem::rv<uintptr_t>(vt + 8 * slot));
    uint8_t open[0x40]{};
    mem::read(fn, open, sizeof open);
    bool alloc = false;
    for (size_t i = 0; i + 3 <= sizeof open; ++i) alloc |= open[i] == 0xFF && open[i + 1] == 0x50 && open[i + 2] == 0x08;
    check(alloc, "it opens by allocating");
    const int next = game::material::create_slot(img.m, vt + 8 * (slot + 1), 80 - slot - 1);
    check(next == 0, "and the slot after it is the create that takes a parent", "%d", next);
}

GK_TEST(114, "outline: a colour as the outline stores it, red lowest") {
    check(ol::pack({1, 0, 0, 1}) == 0xFF0000FFu, "red", "%08X", ol::pack({1, 0, 0, 1}));
    check(ol::pack(rgb(0x2050A0, .5f)) == 0x80A05020u, "r, g, b, a bytes", "%08X", ol::pack(rgb(0x2050A0, .5f)));
    check(ol::pack({2, -1, 0, 0}) == 0x000000FFu, "clamped", "%08X", ol::pack({2, -1, 0, 0}));
}

GK_TEST(114, "chams: which heroes are filled, in whose colour, how far") {
    chams::Wants w;
    w.enemies = true;
    w.enemy = {1, 0, 0, 1};
    w.team = {0, 1, 0, 1};
    const chams::Seen enemy{true, true, true, false};
    ol::Look look;
    look.mode = ol::Visible;
    check(chams::choose(w, enemy, look) && look.mode == ol::Through && look.rgba == 0xFF0000FFu && look.fill == 1,
          "a living enemy: filled red, all the way");
    w.to_health = true;
    check(chams::choose(w, enemy, look) && look.fill < 0, "fill to health: the game's own fill");
    ol::Look kept;
    kept.mode = ol::Suppressed;
    check(!chams::choose(w, {true, true, false, false}, kept) && kept.mode == ol::Suppressed, "a dead one: the game's");
    check(!chams::choose(w, {true, true, true, true}, kept), "a dormant one: the game's");
    check(!chams::choose(w, {}, kept), "a pawn the worker didn't read: the game's");
    const chams::Seen mate{true, false, true, false};
    check(!chams::choose(w, mate, kept), "a teammate, teammates off: the game's");
    w.teammates = true;
    check(chams::choose(w, mate, look) && look.rgba == 0xFF00FF00u, "teammates on: green");
    // Behind walls: an enemy line of sight calls hidden takes that colour;
    // one in sight, or not traced, keeps the visible one; teammates never.
    w.behind = true;
    w.hidden = {0, 0, 1, 1};
    const chams::Seen covered{true, true, true, false, true};
    check(chams::choose(w, covered, look) && look.rgba == 0xFFFF0000u, "an enemy behind cover: the behind walls colour");
    check(chams::choose(w, enemy, look) && look.rgba == 0xFF0000FFu, "an enemy in sight or not traced: visible colour");
    check(chams::choose(w, {true, false, true, false, true}, look) && look.rgba == 0xFF00FF00u,
          "a covered teammate keeps the teammates colour");
    w.behind = false;
    check(chams::choose(w, covered, look) && look.rgba == 0xFF0000FFu, "Behind walls off: one colour");
    w.enemies = false;
    check(!chams::choose(w, enemy, kept), "enemies off: the game's");
}
