// game/netsend, game/mapline and features/mapdraw: the client message
// sender's pieces found by shape in the installed client.dll and
// networksystem.dll and refused when a shape is gone; protobuf written the
// way the reader reads it; a map line's bytes; an enemy's arrow and when it
// is drawn again.
#include "core/mem.h"
#include "features/mapdraw/logic.h"
#include "game/mapline.h"
#include "game/netsend.h"
#include "game/protobuf.h"
#include "tools/tests/image.h"
#include "tools/tests/test.h"
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace gk;
using namespace gk::test;
namespace ns = gk::game::netsend;
namespace ml = gk::game::mapline;
namespace pb = gk::game::pb;
namespace md = gk::mapdraw;

GK_TEST(101, "netsend: protobuf written as the reader reads it") {
    uint8_t buf[64];
    pb::Writer w(buf, sizeof buf);
    w.int32(1, -3);
    w.uint32(2, 300);
    w.boolean(3, true);
    w.f32(4, 1.5f);
    w.vec(5, {1, -2, 3});
    const uint8_t text[] = {'h', 'i'};
    w.bytes(6, text, 2);
    check(w.ok(), "every field fits");
    pb::Field f;
    check(pb::valid(w.data(), w.size()), "the whole message reads");
    const bool got = pb::find(w.data(), w.size(), 1, f);
    check(got && f.i32() == -3, "an int32 negative comes back", "%d", f.i32());
    check(pb::find(w.data(), w.size(), 1, f) && f.size == 0 && w.data()[1] == 0xFD, "as a ten-byte varint, as protobuf writes it");
    check(pb::find(w.data(), w.size(), 2, f) && f.u32() == 300, "a uint32");
    check(pb::find(w.data(), w.size(), 3, f) && f.on(), "a bool");
    check(pb::find(w.data(), w.size(), 4, f) && f.f32() == 1.5f, "a float");
    V3 v;
    check(pb::find(w.data(), w.size(), 5, f) && pb::vec(f, v) && v.x == 1 && v.y == -2 && v.z == 3, "a CMsgVector");
    check(pb::find(w.data(), w.size(), 6, f) && f.size == 2 && !memcmp(f.data, text, 2), "bytes");

    uint8_t small[4];
    pb::Writer s(small, sizeof small);
    check(s.varint(1, 5) && s.size() == 2, "a field that fits");
    check(!s.f32(2, 1.f) && s.size() == 2, "one that doesn't isn't half written");
    check(!s.ok() && !s.varint(3, 1), "and nothing is written after it");
}

GK_TEST(101, "netsend: a map line point's bytes") {
    ml::Fields f;
    f.mapline = 1;
    f.x = 1;
    f.y = 2;
    f.initial = 3;
    uint8_t buf[32];
    size_t n = 0;
    check(ml::encode(f, -4512, 7034, true, buf, sizeof buf, n), "a point encodes");
    pb::Field line, x, y, init;
    check(pb::find(buf, n, 1, line) && line.wire == pb::Wire::Len, "the message holds the line");
    check(pb::find(line.data, line.size, 1, x) && x.i32() == -4512, "x in world units", "%d", x.i32());
    check(pb::find(line.data, line.size, 2, y) && y.i32() == 7034, "y in world units", "%d", y.i32());
    check(pb::find(line.data, line.size, 3, init) && init.on(), "it starts a stroke");
    check(ml::encode(f, 0, 0, false, buf, sizeof buf, n) && pb::find(buf, n, 1, line) &&
              pb::find(line.data, line.size, 3, init) && !init.on(),
          "a point that continues one says so");
    ml::Fields none;
    check(!ml::encode(none, 0, 0, true, buf, sizeof buf, n), "no field numbers, no bytes");
}

GK_TEST(101, "netsend: the map line message's fields from the installed client.dll") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const char* why = nullptr;
    const pb::File c = pb::file(img.m, "citadel_clientmessages.proto", &why);
    const pb::File g = pb::file(img.m, "citadel_gcmessages_common.proto", &why);
    const pb::File u = pb::file(img.m, "citadel_usermessages.proto", &why);
    check(c && g && u, "the three .proto files", "%s", why ? why : "");
    if (!c || !g || !u) return;
    check(pb::field(c, "CCitadelClientMsg_MapLine", "mapline") == 1, "CCitadelClientMsg_MapLine.mapline is 1");
    check(pb::field(g, "CMsgMapLine", "x") == 1 && pb::field(g, "CMsgMapLine", "y") == 2 &&
              pb::field(g, "CMsgMapLine", "initial") == 3,
          "CMsgMapLine: x 1, y 2, initial 3");
    check(pb::field(u, "CCitadelUserMsg_MapLine", "sender_player_slot") == 1 &&
              pb::field(u, "CCitadelUserMsg_MapLine", "mapline") == 2,
          "CCitadelUserMsg_MapLine: sender_player_slot 1, mapline 2");
    int id = 0;
    check(pb::enum_value(c, "ECitadelClientMessages", "CITADEL_CM_MapLine", id), "the client message enum names it");
    const ns::Type t = ns::locate_type(img.m, "CCitadelClientMsg_MapLine");
    check((bool)t, "its class, binding, factory and size", "%s", t.why);
    if (!t) return;
    printf("        %s\n", t.why);
    check(t.id == id, "the class's id is the enum's", "%d against %d", t.id, id);
    check(t.size >= 0x40 && t.size <= 0x200, "an object of a plausible size", "%u", t.size);
    check(mem::function_start(img.m, t.factory) == t.factory, "the factory is a function's start");
}

GK_TEST(101, "netsend: a message the client doesn't have is refused") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const ns::Type t = ns::locate_type(img.m, "CCitadelClientMsg_NoSuchThing");
    check(!t, "nothing is found");
    check(strstr(t.why, "NoSuchThing") != nullptr, "and the reason names it", "%s", t.why);
}

GK_TEST(101, "netsend: the game's MapLine send and its post found in the installed client.dll") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const ns::Post p = ns::locate_post(img.m);
    check((bool)p, "globals followed by a slot read", "%s", p.why);
    if (!p) return;
    printf("        %s\n", p.why);
    bool slot16 = false;
    for (int i = 0; i < p.n; ++i) {
        printf("        global client+0x%llX, slot %d\n", (unsigned long long)(p.global[i] - img.m.base), p.slot[i]);
        slot16 = slot16 || p.slot[i] == 16;
    }
    // engine2's CGameEventSystem: slot 16 posts to a client list (the
    // client's own sends), slot 15 through a recipient filter (the server's).
    check(slot16, "one of them calls the event system's post (slot 16)");
}

GK_TEST(101, "netsend: networksystem.dll's protobuf parse found") {
    Image img;
    if (!img.load_networksystem()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const ns::Parse p = ns::locate_parse(img.m);
    check((bool)p, "the parse CNetworkMessages' unserialize calls", "%s", p.why);
    if (!p) return;
    printf("        %s\n", p.why);
    check(mem::function_start(img.m, p.fn) == p.fn, "it is a function's start");
}

GK_TEST(101, "netsend: a networksystem.dll that names no failed parse is refused") {
    Image img;
    if (!img.load_networksystem()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    img.duplicate();
    const char* s = "Protobuf parse failed";
    int renamed = 0;
    for (size_t i = 0; i + strlen(s) < img.copy.size(); ++i)
        if (!memcmp(&img.copy[i], s, strlen(s))) {
            img.copy[i] = 'X';
            ++renamed;
        }
    check(renamed > 0, "the message is in the copy");
    const ns::Parse p = ns::locate_parse(img.c);
    check(!p, "nothing is found", "%s", p.why);
}

GK_TEST(101, "mapdraw: skip enemies the team already sees on the map") {
    using md::Source;
    const md::Row shown{4, true, 120}, hidden{4, false, 120}, dead{4, true, 0};
    check(md::source(false, &shown, true) == Source::None && md::source(true, &shown, true) == Source::None,
          "a visible icon needs no arrow from either source");
    check(md::source(false, &hidden, true) == Source::Pawn && md::source(true, &hidden, true) == Source::None,
          "a hidden icon can only use a current pawn");
    check(md::source(false, nullptr, true) == Source::None, "wait for the team's row when filtering");
    check(md::source(false, nullptr, false) == Source::Pawn && md::source(false, &shown, false) == Source::Pawn,
          "without the filter a current pawn always wins");
    check(md::source(true, &shown, false) == Source::Map && md::source(true, &dead, false) == Source::None &&
          md::source(true, nullptr, false) == Source::None, "only a living, visible row can place a dormant enemy");
}

GK_TEST(101, "mapdraw: a centred shaft and an open head point where the enemy faces") {
    V3 a[md::kPoints];
    md::arrow({100, 200, 0}, 90, 100, a);
    check(std::fabs(a[0].x - 100) < .01f && std::fabs(a[0].y - 150) < .01f &&
          std::fabs(a[1].x - 100) < .01f && std::fabs(a[1].y - 250) < .01f, "full shaft along +y at 90 degrees");
    check(a[1].x == a[3].x && a[1].y == a[3].y, "the stroke returns to the tip between wings");
    check(a[2].y < a[1].y && a[2].y > 200 && std::fabs(a[2].y - a[4].y) < .01f, "open head ahead of centre");
    check(a[2].x < 100 && a[4].x > 100, "wings straddle the shaft");
    md::diamond({0, 0, 0}, 100, a);
    check(a[0].x > 0 && a[1].y > 0 && a[2].x < 0 && a[3].y < 0 && a[4].x == a[0].x, "a diamond when the facing isn't known");
    check(md::turn(350, 10) == 20 && md::turn(-90, 90) == 180, "turns wrap around");
}

GK_TEST(101, "mapdraw: an enemy's arrow is drawn again when it moves, turns or would fade") {
    const float len = 250, every = 2;
    md::Target t;
    t.index = 3;
    t.at = {0, 0, 0};
    t.facing = true;
    t.yaw = 0;
    check(md::due(nullptr, t, 10, every, len), "never drawn: now");
    md::Drawn d{3, 10, {0, 0, 0}, true, 0};
    md::Target moved = t;
    moved.at = {200, 0, 0};
    check(!md::due(&d, moved, 11, every, len), "moved, but sooner than `every`");
    check(md::due(&d, moved, 12, every, len), "moved half an arrow after `every`");
    check(!md::due(&d, t, 12, every, len), "standing still and facing the same way: no");
    md::Target turned = t;
    turned.yaw = 40;
    check(md::due(&d, turned, 12, every, len), "turned 40 degrees");
    turned.yaw = 20;
    check(!md::due(&d, turned, 12, every, len), "a 20 degree turn isn't enough");
    check(md::due(&d, t, 10 + game::mapline::kFull, every, len), "about to fade: drawn again even standing still");
    check(md::kArrowGap >= .2f - 1e-6f, "an arrow's five points at the game's drawing pace", "%.3f", md::kArrowGap);
}

GK_TEST(101, "mapdraw: a heading from where an enemy's map icon went") {
    md::Track tr;
    float yaw = 0;
    check(!md::heading(tr, {0, 0, 0}, 0, 64, yaw), "one position: no heading");
    check(!md::heading(tr, {0, 300, 0}, .1, 64, yaw), "too soon after it");
    const bool moving = md::heading(tr, {0, 400, 0}, .3, 64, yaw);
    check(moving && std::fabs(yaw - 90) < .01f, "moving +y: 90 degrees", "%.1f", yaw);
    check(md::heading(tr, {0, 400, 0}, 1.0, 64, yaw), "it holds a while after it stops");
    check(!md::heading(tr, {0, 400, 0}, 2.0, 64, yaw), "then it's gone");
    md::Track still;
    md::heading(still, {0, 0, 0}, 0, 64, yaw);
    check(!md::heading(still, {30, 0, 0}, .5, 64, yaw), "a step smaller than `min_move` is no heading");
}
