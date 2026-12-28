// game/server and game/melee: the match server's shapes found in the
// installed server.dll (entity system, ability clock, melee timeout field,
// pending-hit vector), each refused when its shape is gone; the melee
// enumerators by name.
#include "core/mem.h"
#include "game/fields.h"
#include "game/layout.h"
#include "game/melee.h"
#include "game/server.h"
#include "tools/tests/image.h"
#include "tools/tests/test.h"
#include <cstdio>
#include <cstring>

using namespace gk;
using namespace gk::test;
namespace server = gk::game::server;
namespace melee = gk::game::melee;
namespace L = gk::game::layout;
namespace SF = gk::game::fields::server;

namespace {
constexpr const char* kNoServer = "no installed Deadlock server.dll found (set GK_CLIENT_DLL)";

// Every occurrence of `ida` in the copy gets byte `at` (from the match)
// set to `to`; returns how many.
int tamper(Image& img, const char* ida, int at, uint8_t to) {
    int n = 0;
    uintptr_t from = img.c.base;
    while (from < img.c.base + img.c.size) {
        const uintptr_t m = mem::find_in(from, img.c.base + img.c.size - from, ida);
        if (!m) break;
        *(uint8_t*)(m + at) = to;
        from = m + 1;
        ++n;
    }
    return n;
}
} // namespace

GK_TEST(102, "server: every shape found in the installed server.dll") {
    Image img;
    if (!img.load_server()) { skip(kNoServer); return; }
    const server::Shapes s = server::find(img.m);
    check(s.ok(), "all found", "%s", s.why);
    if (!s.ok()) return;
    printf("        entities +0x%llX rules +0x%llX globals +0x%llX; now +0x%X tick +0x%X; timeout +0x%X (state +0x%X); pending +0x%X\n",
           (unsigned long long)(s.entities - img.m.base), (unsigned long long)(s.rules - img.m.base),
           (unsigned long long)(s.globals - img.m.base), s.now, s.interval, s.timeout, s.timeout_state, s.pending);
    const auto in_data = [&](uintptr_t a) { return a > img.m.base && a < img.m.base + img.m.size; };
    check(in_data(s.entities) && in_data(s.rules) && in_data(s.globals), "the three globals are in the image");
    check(s.entities != s.rules && s.rules != s.globals, "and distinct");
    check(s.now != s.interval, "the current time and the tick interval are different fields", "%d %d", s.now, s.interval);
    check(s.timeout_state == SF::state_start.dumped(),
          "the timeout test reads m_flStateStartTime at its dumped offset", "0x%X", s.timeout_state);
    check(s.timeout > 0 && s.timeout < SF::attack_data.dumped(), "the timeout field is inside AttackData_t",
          "0x%X", s.timeout);
    check(s.pending > 0 && s.pending < SF::hold_melee_size.dumped(),
          "the pending vector is inside CCitadel_Ability_HoldMelee", "0x%X", s.pending);
}

GK_TEST(102, "server: the entity system signature matches once") {
    Image img;
    if (!img.load_server()) { skip(kNoServer); return; }
    int found = 0;
    mem::scan_unique(img.m, L::kEntitySystemSig, &found);
    check(found == 1, "one match", "%d", found);
}

GK_TEST(102, "server: a copy without the clock is refused") {
    Image img;
    if (!img.load_server()) { skip(kNoServer); return; }
    img.duplicate();
    // test rcx,rcx after the rules load made test rdx,rdx.
    const int n = tamper(img, L::kServerClockSig, 9, 0xD2);
    check(n == 1, "the clock is in the copy once", "%d", n);
    const server::Shapes s = server::find(img.c);
    check(!s.ok() && strstr(s.why, "clock"), "refused, and the reason names the clock", "%s", s.why);
}

GK_TEST(102, "server: a copy whose clock moved its current time is refused") {
    Image img;
    if (!img.load_server()) { skip(kNoServer); return; }
    img.duplicate();
    // The je into the current-time load sent one byte further.
    int at = 0;
    const uintptr_t m = mem::scan_unique(img.c, L::kServerClockSig, &at);
    check(m != 0, "the clock is in the copy");
    if (!m) return;
    *(uint8_t*)(m + L::kClockNowJump + 1) += 1;
    const server::Shapes s = server::find(img.c);
    check(!s.ok() && strstr(s.why, "current-time"), "refused", "%s", s.why);
}

GK_TEST(102, "server: a copy without the lagcomp message has no pending vector") {
    Image img;
    if (!img.load_server()) { skip(kNoServer); return; }
    img.duplicate();
    const char* text = L::kMeleeLagcompText;
    int renamed = 0;
    for (size_t i = 0; i + strlen(text) < img.copy.size(); ++i)
        if (!memcmp(&img.copy[i], text, strlen(text))) {
            img.copy[i] = 'X';
            ++renamed;
        }
    check(renamed >= 1, "the message is in the image", "%d", renamed);
    const server::Shapes s = server::find(img.c);
    check(!s.ok() && strstr(s.why, "pending"), "refused, and the reason names the pending hits", "%s", s.why);
}

GK_TEST(102, "server: a copy whose AddToTail grows by another size is refused") {
    Image img;
    if (!img.load_server()) { skip(kNoServer); return; }
    const server::Shapes real = server::find(img.m);
    if (!real.ok()) { skip("the shapes aren't found in the installed server"); return; }
    img.duplicate();
    const int n = tamper(img, L::kPendingStride, 2, 0x48);   // mov r9d,48h
    check(n >= 1, "the element size is in the copy", "%d", n);
    const server::Shapes s = server::find(img.c);
    check(!s.ok() && strstr(s.why, "pending"), "refused", "%s", s.why);
}

GK_TEST(102, "server: the view angles the melee aims by, in the installed server") {
    Image img;
    if (!img.load_server()) { skip(kNoServer); return; }
    const server::Shapes s = server::find(img.m);
    if (!s.ok()) { skip("the shapes aren't found in the installed server"); return; }
    check(s.melee_view >= 0x100 && !(s.melee_view & 3), "a pawn field, aligned", "0x%X", s.melee_view);
    printf("        melee view at pawn+0x%X\n", s.melee_view);
}

GK_TEST(102, "server: where a cast was aimed, outside the schema") {
    Image img;
    if (!img.load_server()) { skip(kNoServer); return; }
    const server::Shapes s = server::find(img.m);
    if (!s.ok()) { skip("the shapes aren't found in the installed server"); return; }
    // The cast-delay start's info and the point's accessor each match once,
    // and the point's two loads agree.
    check(s.cast_point >= 0x100 && s.cast_point < 0x10000 && !(s.cast_point & 3), "an ability field, aligned",
          "0x%X", s.cast_point);
    printf("        cast point at ability+0x%X\n", s.cast_point);
}

GK_TEST(102, "server: the networked handle's serial, from every encoder") {
    Image img;
    if (!img.load_server()) { skip(kNoServer); return; }
    const server::Shapes s = server::find(img.m);
    if (!s.ok()) { skip("the shapes aren't found in the installed server"); return; }
    check(s.serial_mask && !(s.serial_mask & (s.serial_mask + 1)), "a run of low bits", "0x%X", s.serial_mask);
    check(s.serial_mask < (1u << 17), "it fits above a 15-bit index", "0x%X", s.serial_mask);
    // The client's own entity handles keep the same serial: its handle table
    // lookups shift by 15 and mask by the same width.
    Image client;
    if (client.load()) {
        int found = 0;
        const uintptr_t at = mem::find_in(client.m.base, client.m.size, L::kNetHandleEncoderSig);
        found = at ? 1 : 0;
        check(found && mem::rv<uint32_t>(at + L::kNetHandleSerialMask) == s.serial_mask,
              "the client encodes the same serial", "0x%X", found ? mem::rv<uint32_t>(at + L::kNetHandleSerialMask) : 0);
    }
}

GK_TEST(102, "server: a copy whose encoders disagree on the serial is refused") {
    Image img;
    if (!img.load_server()) { skip(kNoServer); return; }
    img.duplicate();
    const uintptr_t at = mem::find_in(img.c.base, img.c.size, L::kNetHandleEncoderSig);
    check(at != 0, "an encoder is in the copy");
    if (!at) return;
    *(uint8_t*)(at + L::kNetHandleSerialMask + 1) ^= 0x04;   // 0x3FF -> 0x7FF in one of them
    const server::Shapes s = server::find(img.c);
    check(!s.ok() && strstr(s.why, "serial"), "refused, and the reason names the serial", "%s", s.why);
}

GK_TEST(102, "server: handles match on the index and the networked serial") {
    const uint32_t mask = 0x3FF;
    // The server's handle for the local pawn, and the client's for the same one.
    check(server::same_handle(0x56EA8DFAu, 0x00EA8DFAu, mask), "the wider server serial still matches");
    check(server::network_handle(0x56EA8DFAu, mask) == 0x00EA8DFAu, "ability list keeps the wire serial");
    check(!server::network_handle(UINT32_MAX, mask) && !server::network_handle(1, 0), "missing ability or serial mask");
    check(!server::same_handle(0x56EA8DFAu, 0x00EA8DFAu, 0), "no mask: nothing matches");
    check(!server::same_handle(0x56EA8DFAu, 0x00EA8DFBu, mask), "another index");
    check(!server::same_handle(0x56EA8DFAu, 0x00EB0DFAu, mask), "another serial in the networked bits");
    check(server::same_handle(0x00EA8DFAu, 0x00EA8DFAu, mask), "the same handle");
}

GK_TEST(102, "melee: phase and kind names") {
    check(!strcmp(melee::phase_name(melee::Phase::Dashing), "dashing"), "dashing");
    check(!strcmp(melee::phase_name(melee::Phase::None), "idle"), "idle");
    check(!strcmp(melee::kind_name(melee::Kind::HeavyAir), "heavy air"), "heavy air");
    check(L::vdata_after_subclass(0x388) == 0x390 && L::vdata_after_subclass(0x31C) == 0x320,
          "VData sits at the first 8-aligned slot after the subclass id");
}
