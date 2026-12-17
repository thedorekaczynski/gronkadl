// game/orders: the client's own cast check, found by shape in the installed
// client.dll, refused when the shape is gone, and its reasons in words.
#include "core/mem.h"
#include "game/enums.h"
#include "game/fields.h"
#include "game/orders.h"
#include "tools/tests/image.h"
#include "tools/tests/test.h"
#include <cstdio>
#include <cstring>

using namespace gk;
using namespace gk::test;
namespace od = gk::game::orders;
namespace a = gk::game::fields::ability;

namespace {
od::Shape dumped() {
    od::Shape s;
    s.upgrade_info = a::upgrade_info.dumped() + 2;
    s.in_cast_delay = a::in_cast_delay.dumped();
    s.toggle = a::toggle_state.dumped();
    s.slot = a::slot.dumped();
    s.post_cast_end = a::post_cast_end.dumped();
    s.not_learned = 4;
    s.no_charges = 7;
    return s;
}
} // namespace

GK_TEST(112, "orders: the cast check found in the installed client.dll") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    // The reasons' numbers the shape is matched by, as the game's enum has them.
    const game::enums::Table t = game::enums::read(img.m, "ECitadelAbilityOrder_");
    check(t.ok, "the order reasons' table", "%s", t.why);
    const game::enums::Entry* nl = t.find("Invalid_NotLearned");
    const game::enums::Entry* nc = t.find("Invalid_NoCharges");
    check(nl && nl->value == 4 && nc && nc->value == 7, "NotLearned 4, NoCharges 7");
    const od::Found found = od::locate(img.m, dumped());
    check((bool)found, "the one function that checks a cast", "%s", found.why);
    if (!found) return;
    printf("        %s\n", found.why);
    check(mem::function_start(img.m, found.fn) == found.fn, "a function's start");
    // Its virtual: each class puts its own rules there. Djinn's Mark's is
    // not the base's (not active until its marks are on someone).
    check(found.slot > 0, "its virtual slot in C_CitadelBaseAbility", "%d", found.slot);
    if (found.slot <= 0) return;
    const uintptr_t base = mem::rtti_vtable(img.m, ".?AVC_CitadelBaseAbility@@", 0);
    const uintptr_t djinn = mem::rtti_vtable(img.m, ".?AVCAbility_Mirage_SandPhantom@@", 0);
    const auto entry = [&](uintptr_t vt) {
        uintptr_t v = 0;
        mem::read(vt + 8ull * found.slot, &v, sizeof v);
        return mem::image_address(img.m, v);
    };
    check(base && djinn && entry(djinn) && entry(djinn) != entry(base), "Djinn's Mark has its own");
    check(mem::is_code(img.m, entry(djinn)) && !mem::is_code(img.m, base), "code, and the vtable isn't");
}

GK_TEST(112, "orders: another layout finds nothing") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    od::Shape s = dumped();
    s.toggle += 8;   // a field it doesn't read
    const od::Found other = od::locate(img.m, s);
    check(!other, "a field moved: no match", "%s", other.why);
    check(std::strstr(other.why, "checks a cast") != nullptr, "and says why", "%s", other.why);
    s = dumped();
    s.no_charges = 66;   // a reason it never returns
    check(!od::locate(img.m, s), "a reason it doesn't return: no match");
    check(!od::locate(mem::Module{}, dumped()), "no image: nothing");
}

GK_TEST(112, "orders: the reasons in plain words") {
    char w[48];
    check(!std::strcmp(od::words(od::kSuccess, w, sizeof w), "ready"), "0 is ready");
    check(!std::strcmp(od::words(od::kUnknown, w, sizeof w), "unknown"), "-1 is unknown");
    // The words are the game's name split at its capitals and underscores.
    check(!std::strcmp(od::words_of("Invalid_InCooldown", w, sizeof w), "in cooldown"), "in cooldown", "%s", w);
    check(!std::strcmp(od::words_of("Success", w, sizeof w), "ready"), "Success is ready");
    check(!std::strcmp(od::words_of(nullptr, w, sizeof w), "unknown"), "no name is unknown");
    char tiny[6];
    check(!std::strcmp(od::words_of("Invalid_InCooldown", tiny, sizeof tiny), "in c"), "cut to fit", "%s", tiny);
    // Every reason the installed client has reads as words.
    Image img;
    if (!img.load()) return skip("no installed Deadlock found (set GK_CLIENT_DLL)");
    const game::enums::Table t = game::enums::read(img.m, "ECitadelAbilityOrder_");
    int bad = 0;
    for (const game::enums::Entry& e : t.entries) {
        od::words_of(e.name, w, sizeof w);
        bool ok = w[0] && w[0] != ' ';
        for (const char* p = w; *p; ++p) ok &= (*p >= 'a' && *p <= 'z') || *p == ' ' || (*p >= '0' && *p <= '9');
        if (!ok && bad++ < 3) printf("        %s: \"%s\"\n", e.name, w);
    }
    check(t.entries.size() > 50 && bad == 0, "every reason in lowercase words", "%zu reasons, %d odd", t.entries.size(), bad);
    od::words_of("Invalid_Silence_Movement_Abilities", w, sizeof w);
    check(!std::strcmp(w, "silence movement abilities"), "underscores", "%s", w);
}
