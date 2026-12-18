// game/protobuf, game/netmsg, game/fired: the wire format on a message read
// in a match, the game's own descriptors and message ids in the installed
// client.dll (each id also in the RTTI name of the class that carries it),
// a message's and a protobuf's vtable shapes there, and CNetChan's
// processing and filter slots in the installed networksystem.dll, refused
// when their shape is gone.
#include "core/mem.h"
#include "game/fired.h"
#include "game/netmsg.h"
#include "game/protobuf.h"
#include "game/sounds.h"
#include "tools/tests/image.h"
#include "tools/tests/test.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace gk;
using namespace gk::test;
namespace pb = gk::game::pb;
namespace nm = gk::game::netmsg;
namespace fd = gk::game::fired;

namespace {

std::vector<uint8_t> hex(const char* s) {
    std::vector<uint8_t> out;
    for (; s[0] && s[1]; s += 2) {
        unsigned v = 0;
        sscanf_s(s, "%2x", &v);
        out.push_back((uint8_t)v);
    }
    return out;
}

// MSVC's mangling of a template's integer argument ("$0BMC@" for 450).
std::string mangled_int(int v) {
    if (v == 0) return "$0A@";
    if (v >= 1 && v <= 10) return "$0" + std::to_string(v - 1);
    std::string h;
    for (unsigned u = (unsigned)v; u; u >>= 4) h.insert(h.begin(), (char)('A' + (u & 15)));
    return "$0" + h + "@";
}

// Writers for hand-built messages.
void put_varint(std::vector<uint8_t>& b, uint64_t v) {
    do {
        uint8_t c = v & 0x7F;
        v >>= 7;
        b.push_back(c | (v ? 0x80 : 0));
    } while (v);
}
void put_tag(std::vector<uint8_t>& b, uint32_t n, int wire) { put_varint(b, (uint64_t)n << 3 | wire); }
void put_float(std::vector<uint8_t>& b, uint32_t n, float f) {
    put_tag(b, n, 5);
    uint8_t x[4];
    memcpy(x, &f, 4);
    b.insert(b.end(), x, x + 4);
}
void put_vec(std::vector<uint8_t>& b, uint32_t n, float x, float y, float z) {
    std::vector<uint8_t> v;
    put_float(v, 1, x);
    put_float(v, 2, y);
    put_float(v, 3, z);
    put_tag(b, n, 2);
    put_varint(b, v.size());
    b.insert(b.end(), v.begin(), v.end());
}

} // namespace

GK_TEST(113, "protobuf: a message read in a match, field by field") {
    // k_EUserMsg_TriggerDamageFlash as the client received it.
    const auto b = hex("08dd1510a31718ffffffffffffffffff01200728003a0f0d0000000015000000001d00000000");
    pb::Reader r(b.data(), b.size());
    pb::Field f;
    uint32_t numbers[8] = {};
    int n = 0;
    while (r.next(f) && n < 8) numbers[n++] = f.number;
    check(!r.bad() && r.done() && n == 6, "six fields, all of it", "%d", n);
    check(numbers[0] == 1 && numbers[2] == 3 && numbers[5] == 7, "numbered 1, 2, 3, 4, 5, 7");
    const bool one = pb::find(b.data(), b.size(), 1, f);
    check(one && f.value == 2781, "a two-byte varint", "%llu", f.value);
    const bool three = pb::find(b.data(), b.size(), 3, f);
    check(three && f.i32() == -1, "a negative int32 is ten bytes", "%d", f.i32());
    V3 v{1, 1, 1};
    check(pb::find(b.data(), b.size(), 7, f) && pb::vec(f, v) && v.x == 0 && v.y == 0 && v.z == 0, "a nested vector");
    check(!pb::valid(b.data(), b.size() - 3), "cut short, it's malformed");
    check(!pb::find(b.data(), b.size(), 9, f), "a field it doesn't have");
    // A later value of a scalar wins; zigzag.
    std::vector<uint8_t> twice;
    put_tag(twice, 4, 0); put_varint(twice, 1);
    put_tag(twice, 4, 0); put_varint(twice, 3);
    check(pb::find(twice.data(), twice.size(), 4, f) && f.value == 3 && f.zigzag() == -2, "the last one wins; zigzag");
}

GK_TEST(113, "protobuf: reject malformed fields without returning partial data") {
    pb::Field f;
    for (const char* bytes : {"00", "0e", "0980", "0d8080", "0a030102", "0880",
                              "08ffffffffffffffffff02", "0a80808080808080808002"}) {
        const auto b = hex(bytes);
        pb::Reader r(b.data(), b.size());
        check(!r.next(f) && r.bad() && !r.next(f), "malformed input stays rejected", "%s", bytes);
    }
    const auto max = hex("08ffffffffffffffffff01");
    check(pb::find(max.data(), max.size(), 1, f) && f.value == UINT64_MAX, "all 64 bits of a valid varint survive");
    const auto partial = hex("08010a03ff");
    check(!pb::find(partial.data(), partial.size(), 1, f), "an incomplete tail invalidates earlier fields");
}

GK_TEST(113, "protobuf: the developer display can outlive the descriptor image") {
    pb::StoredFile saved;
    {
        Image img;
        if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
        const auto source = pb::file(img.m, "citadel_gameevents.proto");
        saved.assign(source);
        check(saved.view() && saved.view().data != source.data, "descriptor is owned");
    }
    check(pb::field(saved.view(), "CMsgFireBullets", "max_range") == 18, "field names survive image release");
    saved.assign({});
    check(!saved.view(), "missing descriptor leaves no stale bytes");
}

GK_TEST(113, "protobuf: the game's descriptors and message ids in the installed client.dll") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const char* why = nullptr;
    const pb::File ge = pb::file(img.m, "citadel_gameevents.proto", &why);
    check((bool)ge, "citadel_gameevents.proto", "%s", why ? why : "");
    check(pb::field(ge, "CMsgFireBullets", "max_range") == 18, "CMsgFireBullets max_range is 18");
    check(pb::field(ge, "CMsgFireBullets", "shooter_entity") == 5, "shooter_entity is 5");
    check(pb::field(ge, "CMsgFireBullets", "no_such_field") == 0 && pb::field(ge, "CMsgNoSuch", "origin") == 0,
          "nothing for what isn't there");
    int v = 0;
    const bool got = pb::enum_value(ge, "ECitadelGameEvents", "GE_FireBullets", v);
    check(got && v == 450, "GE_FireBullets is 450", "%d", v);
    check(!pb::file(img.m, "no_such_file.proto"), "no file that isn't there");
    // Every Known message: its id, the RTTI name of the class carrying it
    // has the same id, and its message has fields.
    const nm::Ids ids = nm::ids(img.m);
    for (int k = 0; k < (int)nm::Known::Count; ++k) {
        const nm::Known kn = (nm::Known)k;
        const int id = ids.id[k];
        const std::string rtti = ".?AV?$CNetMessagePB@" + mangled_int(id) + "V" + nm::message_of(kn) + "@@";
        const bool carried = id > 0 && mem::find_bytes(img.m, rtti.data(), rtti.size()) != 0;
        check(carried, nm::name(kn), "id %d, %s", id, rtti.c_str());
    }
}

GK_TEST(113, "protobuf: a FireBullets message decoded and described by its descriptor") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const pb::File ge = pb::file(img.m, "citadel_gameevents.proto");
    const fd::Numbers k = fd::numbers(ge);
    check(k.ok() && k.range == 18 && k.as_bullet && k.speed && k.radius, "the numbers by name");
    std::vector<uint8_t> b;
    put_vec(b, k.origin, 100, 200, 64);
    put_vec(b, k.angles, -10, 90, 0);
    put_tag(b, k.shooter, 0); put_varint(b, 5);
    put_tag(b, k.ability, 0); put_varint(b, 1234);
    put_float(b, k.range, 984.25f);
    put_float(b, k.speed, 3500);
    put_float(b, k.radius, 32.4f);
    put_tag(b, k.as_bullet, 0); put_varint(b, 1);
    put_tag(b, k.shot_id, 0); put_varint(b, 77);
    fd::Shot s;
    check(fd::decode(b.data(), b.size(), k, s), "decoded");
    check(s.origin.x == 100 && s.origin.z == 64 && s.angles.y == 90 && s.shooter == 5 && s.ability == 1234,
          "where from, which way, who, what");
    check(s.range == 984.25f && s.speed == 3500 && s.radius == 32.4f && s.as_bullet && s.shot_id == 77 && !s.from_gun,
          "range, speed, radius, as a bullet, its id");
    char d[200];
    pb::describe(ge, "CMsgFireBullets", b.data(), b.size(), d, sizeof d);
    check(strstr(d, "origin (100.0 200.0 64.0)") && strstr(d, "shooter_entity 5") && strstr(d, "max_range 984.25") &&
              strstr(d, "ability_as_bullet true"),
          "described in its own names", "%s", d);
    // Kept, newest first, and ended by a GE_RemoveBullet.
    fd::clear();
    s.time = 10;
    fd::add(s);
    s.shot_id = 78;
    s.time = 10.5;
    fd::add(s);
    fd::remove(5, 77);
    fd::Shot got[4];
    const int n = fd::recent(got, 4, 11, 2);
    check(n == 2 && got[0].shot_id == 78 && !got[0].removed && got[1].removed, "kept newest first; one ended");
    check(fd::recent(got, 4, 13, 2) == 0, "and gone from the last 2 s later");
    fd::clear();
}

GK_TEST(113, "netmsg: a message's and its protobuf's vtables in the installed client.dll") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const char* prefix = ".?AV?$CNetMessagePB@$0BMC@VCMsgFireBullets@@";
    const uintptr_t name = mem::find_bytes(img.m, prefix, strlen(prefix));
    check(name != 0, "CNetMessagePB<450, CMsgFireBullets>'s RTTI name");
    if (!name) return;
    const std::string full((const char*)name);
    const uintptr_t vt = mem::rtti_vtable(img.m, full.c_str(), 0);
    check(vt != 0, "its vtable");
    if (!vt) return;
    const auto code = [&](uintptr_t table, int slot, uint8_t* out, size_t n) {
        const uintptr_t at = mem::image_address(img.m, mem::rv<uintptr_t>(table + 8ull * slot));
        return at && mem::read(at, out, n);
    };
    uint8_t s5[8], s1[24];
    int id = 0, off = 0;
    const bool shaped = code(vt, 5, s5, sizeof s5) && code(vt, 1, s1, sizeof s1) &&
                        nm::message_shape(s5, sizeof s5, s1, sizeof s1, id, off);
    check(shaped && id == 450 && off == 0x30, "id 450, its protobuf at +0x30", "%d, +0x%X", id, off);
    uint8_t s8[8], s14[8];
    const uintptr_t pvt = mem::rtti_vtable(img.m, ".?AVCMsgFireBullets@@", 0);
    check(pvt && code(pvt, 8, s8, sizeof s8) && code(pvt, 14, s14, sizeof s14) &&
              nm::cached_size_field(s8, sizeof s8, s14, sizeof s14) == 0x14,
          "CMsgFireBullets: GetCachedSize and SetCachedSize of +0x14");
    // Other code is refused.
    uint8_t junk[24] = {0x48, 0x89, 0x5C, 0x24, 0x08};
    check(!nm::message_shape(junk, sizeof junk, s1, sizeof s1, id, off) &&
              !nm::message_shape(s5, sizeof s5, junk, sizeof junk, id, off),
          "a slot that isn't the shape: no message");
    check(nm::cached_size_field(s8, sizeof s8, junk, sizeof junk) < 0 && nm::cached_size_field(s8, 8, s8, 8) < 0,
          "a getter without its setter: no protobuf");
}

GK_TEST(113, "netmsg: CNetChan's processing and filters in the installed networksystem.dll") {
    Image img;
    if (!img.load_networksystem()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const nm::Shapes s = nm::locate(img.m);
    check(s.ok(), "found", "%s", s.why);
    if (!s.ok()) return;
    printf("        %s\n", s.why);
    check(s.install != s.uninstall && s.filters > 0, "two slots, one vector");
    // Without the name ProcessMessages gives its profiler, nothing.
    img.duplicate();
    const char* nm_name = "CNetChan::ProcessMessages";
    const uintptr_t at = mem::find_string(img.c, nm_name);
    check(at != 0, "the name in the copy");
    if (at) memset((void*)at, 'x', 4);
    const nm::Shapes t = nm::locate(img.c);
    check(!t.ok() && *t.why, "refused without it", "%s", t.why);
}

GK_TEST(113, "sounds: melee sound names hash as the server sends them") {
    namespace snd = gk::game::sounds;
    // The values seen in recorded matches, from the attacker's entity
    // before each heavy melee hit.
    check(snd::hash("Player.Melee.Hold.Shared") == 558424367u, "the heavy charge", "%u",
          snd::hash("Player.Melee.Hold.Shared"));
    check(snd::hash("Player.Melee.Dash.Ground") == 2639377287u, "the heavy lunge", "%u",
          snd::hash("Player.Melee.Dash.Ground"));
    check(snd::hash("player.melee.hold.shared") == snd::hash("PLAYER.MELEE.HOLD.SHARED"), "case doesn't matter");
    check(snd::hash("") != snd::hash("a") && snd::hash("abc") != snd::hash("abd"), "every length mixes in");
}

GK_TEST(113, "sounds: a sound event decoded by the installed client's descriptor") {
    namespace snd = gk::game::sounds;
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const pb::File f = pb::file(img.m, "gameevents.proto");
    check((bool)f, "gameevents.proto is in client.dll");
    const snd::Numbers k = snd::numbers(f);
    check(k.ok(), "soundevent_hash and source_entity_index by name", "%u %u", k.hash, k.entity);
    int v = 0;
    check(pb::enum_value(f, "EBaseGameEvents", "GE_SosStartSoundEvent", v) && v == 208, "GE_SosStartSoundEvent is 208",
          "%d", v);
    std::vector<uint8_t> b;
    put_tag(b, 1, 0); put_varint(b, 409);                      // soundevent_guid
    put_tag(b, k.hash, 5);
    const uint32_t h = 558424367u;
    for (int i = 0; i < 4; ++i) b.push_back((uint8_t)(h >> (8 * i)));
    put_tag(b, k.entity, 0); put_varint(b, 89);
    snd::Sound s;
    check(snd::decode(b.data(), b.size(), k, s) && s.hash == h && s.entity == 89, "hash and entity", "%u %d", s.hash,
          s.entity);
    std::vector<uint8_t> none;
    put_tag(none, k.entity, 0); put_varint(none, 89);
    check(!snd::decode(none.data(), none.size(), k, s), "no hash, no sound");
    std::vector<uint8_t> neg;
    put_tag(neg, k.hash, 5);
    for (int i = 0; i < 4; ++i) neg.push_back((uint8_t)(h >> (8 * i)));
    put_tag(neg, k.entity, 0); put_varint(neg, 0xFFFFFFFFFFFFFFFFull);   // -1, as int32 sends it
    check(snd::decode(neg.data(), neg.size(), k, s) && s.entity == -1, "no entity reads as -1");
}
