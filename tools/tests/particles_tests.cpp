// game/particles: a particle's path hashed as the server sends it, the
// table naming each by its ability (every row's hash its path's), the
// message's field numbers by name from the installed client's descriptor,
// and a particle's life from hand-built messages: created on an entity, a
// control point attached and moved, released, destroyed, and the destroys
// naming an entity (involving, named) ending what the client's handler ends.
// combat/cues: an enemy's cast particle read as aimed at the other hero it
// carries.
#include "features/combat/cues.h"
#include "game/kit.h"
#include "game/netmsg.h"
#include "game/particles.h"
#include "game/properties.h"
#include "game/protobuf.h"
#include "tools/tests/image.h"
#include "tools/tests/simulation_inputs.h"
#include "tools/tests/test.h"
#include <cstring>
#include <vector>

using namespace gk;
using namespace gk::test;
namespace pb = gk::game::pb;
namespace pt = gk::game::particles;

namespace {

void put_fixed64(std::vector<uint8_t>& b, uint32_t n, uint64_t v) {
    put_tag(b, n, 1);
    for (int i = 0; i < 8; ++i) b.push_back((uint8_t)(v >> (8 * i)));
}
void put_sub(std::vector<uint8_t>& b, uint32_t n, const std::vector<uint8_t>& sub) {
    put_tag(b, n, 2);
    put_varint(b, sub.size());
    b.insert(b.end(), sub.begin(), sub.end());
}
// A message: the slot, then one sub-message.
std::vector<uint8_t> message(const pt::Numbers& k, uint32_t index, uint32_t sub, const std::vector<uint8_t>& body) {
    std::vector<uint8_t> b;
    put_tag(b, 1, 0); put_varint(b, 4);   // type, as sent; not read
    put_tag(b, k.index, 0); put_varint(b, index);
    put_sub(b, sub, body);
    return b;
}
// The handle the server sends for entity `index` (a serial above the 14 index bits).
uint32_t handle(int index) { return (uint32_t)index | 37u << 14; }

// The field numbers as usermessages.proto has them.
pt::Numbers numbers() {
    pt::Numbers k{};
    k.index = 2; k.create = 4; k.destroy = 5; k.involving = 6; k.release = 3; k.ent = 12; k.transform = 30;
    k.fallback = 10; k.named = 26; k.c_name = 1; k.c_attach = 2; k.c_entity = 3; k.c_modifiers = 4; k.c_team = 6;
    k.e_point = 1; k.e_entity = 2; k.e_attach = 3; k.e_attachment = 4; k.t_point = 1; k.t_position = 2;
    k.t_orientation = 3;
    k.f_point = 1; k.f_position = 2; k.i_entity = 3; k.d_now = 1; k.n_name = 1; k.n_entity = 2; k.n_now = 3;
    return k;
}

// Decodes and applies one message; false when it doesn't decode.
bool send(const pt::Numbers& k, const std::vector<uint8_t>& m, double now) {
    pt::Update u;
    if (!pt::decode(m.data(), m.size(), k, u)) return false;
    pt::apply(u, now);
    return true;
}

std::vector<uint8_t> create(const pt::Numbers& k, uint32_t slot, uint64_t name, int entity, int attach) {
    std::vector<uint8_t> c;
    put_fixed64(c, k.c_name, name);
    put_tag(c, k.c_attach, 0); put_varint(c, (uint32_t)attach);
    put_tag(c, k.c_entity, 0); put_varint(c, handle(entity));
    return message(k, slot, k.create, c);
}

std::vector<uint8_t> attach(const pt::Numbers& k, uint32_t slot, int point, int entity) {
    std::vector<uint8_t> e;
    put_tag(e, k.e_point, 0); put_varint(e, (uint32_t)point);
    put_tag(e, k.e_entity, 0); put_varint(e, handle(entity));
    return message(k, slot, k.ent, e);
}

// The kept particle in `slot` created at `time`; null when none.
const pt::Particle* kept(pt::Particle* got, int n, uint32_t slot, double time) {
    for (int i = 0; i < n; ++i)
        if (got[i].index == slot && got[i].time == time) return &got[i];
    return nullptr;
}

} // namespace

GK_TEST(113, "particles: paths hash as the server sends them") {
    // Values seen in recorded matches.
    check(pt::hash("particles/abilities/melee_impact.vpcf") == 0x42ED9E633D334582ull, "the melee impact", "%016llX",
          (unsigned long long)pt::hash("particles/abilities/melee_impact.vpcf"));
    const char* lash = "particles/abilities/lash/lash_final_strike_cast_enemy.vpcf";
    check(pt::hash(lash) == 0x6C41E6C8A9F47C66ull, "Death Slam's enemy cast", "%016llX",
          (unsigned long long)pt::hash(lash));
    check(pt::hash("PARTICLES\\Abilities\\Lash\\lash_final_strike_cast_enemy.vpcf") == pt::hash(lash),
          "case and backslashes don't matter");
    // Every tail length mixes in (0 to 7 bytes past the last 8).
    bool distinct = true;
    for (int n = 1; n < 16; ++n) {
        char a[24] = {}, b[24] = {};
        memset(a, 'a', n);
        memset(b, 'a', n);
        b[n - 1] = 'b';
        distinct = distinct && pt::hash(a) != pt::hash(b);
    }
    check(distinct, "the last byte of every length counts");
}

GK_TEST(113, "particles: the table names each particle by its ability and field") {
    int n = 0;
    const pt::Named* t = pt::table(n);
    check(n > 1000, "rows from the game's data", "%d", n);
    bool sorted = true, hashed = true;
    for (int i = 0; i < n; ++i) {
        if (i && t[i - 1].hash > t[i].hash) sorted = false;
        if (pt::hash(t[i].path) != t[i].hash) hashed = false;
    }
    check(sorted, "sorted by hash");
    check(hashed, "each row's hash is its path's, as this DLL computes it");
    int count = 0;
    const pt::Named* r = pt::named(pt::hash("particles/abilities/lash/lash_final_strike_cast_enemy.vpcf"), count);
    check(r && count >= 1 && !strcmp(r->ability, "citadel_ability_lash_ultimate") && !strcmp(r->owner, "lash"),
          "Death Slam's enemy cast is Lash's ultimate", "%s", r ? r->ability : "none");
    check(r && !strcmp(r->field, "m_UltimateCastEnemyParticle") && (r->roles & pt::Role::Enemy) &&
              (r->roles & pt::Role::Cast),
          "by its field, for the enemy, a cast", "%s %02X", r ? r->field : "", r ? r->roles : 0);
    r = pt::named(pt::hash("particles/abilities/lash/lash_ultimate_locked_symbol_victim.vpcf"), count);
    check(r && (r->roles & pt::Role::Warning) && (r->roles & pt::Role::Target) && (r->roles & pt::Role::Modifier),
          "the locked victim's symbol: a warning on the target, held by a modifier", "%s",
          r ? r->field : "none");
    r = pt::named(pt::hash("particles/abilities/warden/warden_lockdown_cast.vpcf"), count);
    check(r && r->token != 0 && !strcmp(r->owner, "warden"), "Lockdown's cast is Warden's", "%s",
          r ? r->ability : "none");
    check(!pt::named(0x1234567812345678ull, count) && count == 0, "an unknown hash names nothing");
}

GK_TEST(113, "particles: every hero's own melee, by the game's name for it") {
    namespace pr = game::properties;
    check(pt::melee_of("atlas", pr::ability_id("citadel_ability_melee_bull")), "Abrams' melee is the bull's");
    check(!pt::melee_of("atlas", pr::ability_id("citadel_ability_melee_atlas")), "not a name from its code");
    check(pt::melee_of("krill", pr::ability_id("ability_melee_digger")) &&
              pt::melee_of("synth", pr::ability_id("citadel_ability_melee_genericperson")),
          "Mo & Krill's and Pocket's");
    check(!pt::melee_of("drifter", pr::ability_id("citadel_ability_melee_bull")), "another hero's isn't");
    int missing = 0;
    const char* first = "";
    for (const auto& h : game::kit::heroes()) {
        bool any = false;
        int n = 0;
        const pt::Named* t = pt::table(n);
        for (int i = 0; i < n && !any; ++i)
            any = !strcmp(t[i].owner, h.code) && pt::melee_of(h.code, t[i].token);
        if (!any && !missing++) first = h.name;
    }
    check(!missing, "every hero in the kit has one", "%d missing, first %s", missing, first);
}

GK_TEST(113, "particles: the message's fields by name in the installed client") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const pb::File f = pb::file(img.m, "usermessages.proto");
    check((bool)f, "usermessages.proto is in client.dll");
    int v = 0;
    const bool has = pb::enum_value(f, "EBaseUserMessages", "UM_ParticleManager", v);
    check(has && v == 145, "UM_ParticleManager is 145", "%d", v);
    const pt::Numbers k = pt::numbers(f);
    check(k.ok(), "the slot, create_particle, particle_name_index");
    check(k.index == 2 && k.create == 4 && k.destroy == 5 && k.involving == 6 && k.release == 3 && k.ent == 12 &&
              k.transform == 30 && k.fallback == 10,
          "the sub-messages", "%u %u %u %u %u %u %u %u", k.index, k.create, k.destroy, k.involving, k.release, k.ent,
          k.transform, k.fallback);
    check(k.c_name == 1 && k.c_attach == 2 && k.c_entity == 3 && k.c_modifiers == 4 && k.c_team == 6,
          "CreateParticle's, nested by name", "%u %u %u %u %u", k.c_name, k.c_attach, k.c_entity, k.c_modifiers,
          k.c_team);
    check(k.e_point == 1 && k.e_entity == 2 && k.t_point == 1 && k.t_position == 2 && k.t_orientation == 3 && k.f_position == 2 &&
              k.i_entity == 3 && k.d_now == 1,
          "the updates'");
    check(k.named == 26 && k.n_name == 1 && k.n_entity == 2 && k.n_now == 3, "the named destroy's",
          "%u %u %u %u", k.named, k.n_name, k.n_entity, k.n_now);
    check(pb::field(f, "CUserMsg_ParticleManager.NoSuchMessage", "control_point") == 0 &&
              pb::field(f, "CUserMsg_ParticleManager.CreateParticle.", "x") == 0,
          "no field from a message that isn't there");
}

GK_SIM_TEST(113, "particles: created, attached, moved, released and destroyed") {
    const pt::Numbers k = numbers();
    pt::clear();
    const uint64_t cast = pt::hash("particles/abilities/warden/warden_lockdown_cast.vpcf");

    std::vector<uint8_t> c;
    put_fixed64(c, k.c_name, cast);
    put_tag(c, k.c_attach, 0); put_varint(c, 1);
    put_tag(c, k.c_entity, 0); put_varint(c, handle(5));
    put_tag(c, k.c_modifiers, 0); put_varint(c, handle(5));
    std::vector<uint8_t> m = message(k, 77, k.create, c);
    pt::Update u;
    check(pt::decode(m.data(), m.size(), k, u) && u.kind == pt::Kind::Create && u.index == 77 && u.name == cast &&
              u.entity == 5 && u.modifiers == 5 && u.attach == 1,
          "a create: slot, name, entity and owner from their handles", "%d %u %d %d", (int)u.kind, u.index, u.entity,
          u.modifiers);
    pt::apply(u, 10.0);

    std::vector<uint8_t> e;
    put_tag(e, k.e_point, 0); put_varint(e, 1);
    put_tag(e, k.e_entity, 0); put_varint(e, handle(9));
    m = message(k, 77, k.ent, e);
    check(pt::decode(m.data(), m.size(), k, u) && u.kind == pt::Kind::Entity && u.point == 1 && u.entity == 9,
          "control point 1 on entity 9");
    pt::apply(u, 10.02);

    std::vector<uint8_t> t;
    put_tag(t, k.t_point, 0); put_varint(t, 3);
    put_vec(t, k.t_position, 100, -200, 50);
    std::vector<uint8_t> q;
    put_float(q, 2, -.70710677f);
    put_float(q, 4, .70710677f);
    put_sub(t, k.t_orientation, q);
    m = message(k, 77, k.transform, t);
    check(pt::decode(m.data(), m.size(), k, u) && u.kind == pt::Kind::Position && u.point == 3 &&
              u.position.x == 100 && u.position.y == -200 && u.position.z == 50,
          "control point 3 moved");
    pt::apply(u, 10.03);

    pt::Particle got[8];
    int n = pt::recent(got, 8, 10.5, 2);
    check(n == 1 && got[0].named >= 1 && !strcmp(got[0].first->owner, "warden"), "kept, named Warden's", "%d", n);
    check(n == 1 && got[0].point_entity(1) == 9 && got[0].involves(9) && got[0].involves(5) && !got[0].involves(6),
          "the victim on control point 1, the caster its owner");
    check(n == 1 && got[0].points == 2 && got[0].point[1].positioned && got[0].point[1].position.y == -200 &&
              got[0].point[1].forward.z > .999f,
          "the moved point's position");
    check(n == 1 && got[0].first && pt::for_ability(got[0].first->token, got, 8, 10.5, 2) == 1 &&
          pt::for_ability(UINT32_MAX, got, 8, 10.5, 2) == 0, "filter recent effects by ability");

    m = message(k, 77, k.release, {});
    check(pt::decode(m.data(), m.size(), k, u) && u.kind == pt::Kind::Release, "a release");
    pt::apply(u, 11.0);
    n = pt::recent(got, 8, 11.0, 2);
    check(n == 1 && got[0].released && !got[0].destroyed && got[0].ended == 11.0, "released, not destroyed");

    // The slot reused: a new particle, the update goes to it.
    c.clear();
    put_fixed64(c, k.c_name, 0xABCDull);
    put_tag(c, k.c_entity, 0); put_varint(c, handle(12));
    m = message(k, 77, k.create, c);
    pt::decode(m.data(), m.size(), k, u);
    pt::apply(u, 11.5);
    m = message(k, 77, k.ent, e);
    pt::decode(m.data(), m.size(), k, u);
    pt::apply(u, 11.6);
    n = pt::recent(got, 8, 11.6, 5);
    check(n == 2 && got[0].name == 0xABCDull && !got[0].named && got[0].point_entity(1) == 9 && got[1].points == 2,
          "a reused slot is a new particle, unnamed when the data doesn't");

    std::vector<uint8_t> inv;
    put_tag(inv, k.i_entity, 0); put_varint(inv, handle(12));
    m = message(k, 0, k.involving, inv);
    check(pt::decode(m.data(), m.size(), k, u) && u.kind == pt::Kind::Involving && u.entity == 12,
          "everything on entity 12 ends");
    pt::apply(u, 12.0);
    n = pt::recent(got, 8, 12.0, 5);
    check(n == 2 && got[0].destroyed && got[0].ended == 12.0, "ended with its entity");
    check(pt::recent(got, 8, 20.0, 2) == 0, "nothing created in the last 2 s");

    check(pt::recent(got, 8, 9.0, 5) == 0, "future cues are ignored");
    m = message(k, 4, k.release, {0x80});
    check(!pt::decode(m.data(), m.size(), k, u), "truncated release cannot end a live particle");
    m = message(k, 4, k.create, c);
    put_sub(m, k.release, {});
    check(!pt::decode(m.data(), m.size(), k, u), "mixed operations cannot reuse fields");

    // Malformed or slotless messages are refused.
    std::vector<uint8_t> none;
    put_sub(none, k.create, c);
    check(!pt::decode(none.data(), none.size(), k, u), "no slot, no update");
    std::vector<uint8_t> nameless;
    put_tag(nameless, k.c_entity, 0); put_varint(nameless, handle(3));
    m = message(k, 4, k.create, nameless);
    check(!pt::decode(m.data(), m.size(), k, u), "a create without a name is refused");
    m = message(k, 4, k.create, c);
    m.pop_back();
    check(!pt::decode(m.data(), m.size(), k, u), "a cut message is refused");
    std::vector<uint8_t> nohandle;
    put_fixed64(nohandle, k.c_name, cast);
    put_tag(nohandle, k.c_entity, 0); put_varint(nohandle, 0xFFFFFF);
    m = message(k, 8, k.create, nohandle);
    check(pt::decode(m.data(), m.size(), k, u) && u.entity == -1 && u.modifiers == -1, "no entity reads as -1");
    pt::clear();
}

GK_SIM_TEST(113, "particles: a destroy naming an entity ends what the client ends") {
    const pt::Numbers k = numbers();
    pt::clear();
    const uint64_t x = pt::hash("particles/abilities/warden/warden_lockdown_cast.vpcf");
    const uint64_t y = pt::hash("particles/abilities/lash/lash_final_strike_cast_enemy.vpcf");
    // Entity 12 goes away. On it: a cast from entity 3 aimed at 12 on control
    // point 1, one at the world origin, one whose control point 0 moved to 4,
    // two following it.
    check(send(k, create(k, 10, x, 3, 1), 1.0) && send(k, attach(k, 10, 1, 12), 1.0), "a cast aimed at 12");
    check(send(k, create(k, 11, x, 12, pt::kWorldOrigin), 1.1), "at the world origin, on 12");
    check(send(k, create(k, 12, y, 12, 1), 1.2) && send(k, attach(k, 12, 0, 4), 1.2), "control point 0 moved to 4");
    check(send(k, create(k, 13, y, 12, 1), 1.3), "following 12");
    check(send(k, create(k, 14, x, 12, 5), 1.4), "on an attachment of 12");

    std::vector<uint8_t> inv;
    put_tag(inv, k.i_entity, 0); put_varint(inv, 0xFFFFFF);
    check(send(k, message(k, 0, k.involving, inv), 2.0), "an involving for no entity");
    pt::Particle got[16];
    int n = pt::recent(got, 16, 2.0, 5);
    bool none_ended = n == 5;
    for (int i = 0; i < n; ++i) none_ended = none_ended && got[i].ended == 0;
    check(none_ended, "ends nothing", "%d", n);

    inv.clear();
    put_tag(inv, k.i_entity, 0); put_varint(inv, handle(12));
    check(send(k, message(k, 0, k.involving, inv), 3.0), "an involving for 12");
    n = pt::recent(got, 16, 3.0, 5);
    const pt::Particle* aimed = kept(got, n, 10, 1.0);
    const pt::Particle* world = kept(got, n, 11, 1.1);
    const pt::Particle* moved = kept(got, n, 12, 1.2);
    const pt::Particle* follow = kept(got, n, 13, 1.3);
    const pt::Particle* point = kept(got, n, 14, 1.4);
    check(aimed && aimed->destroyed && aimed->ended == 3.0, "ends the cast with 12 on a control point");
    check(follow && follow->ended == 3.0 && point && point->ended == 3.0, "ends what follows 12");
    check(world && world->ended == 0, "keeps the one at the world origin: no control point on 12");
    check(moved && moved->ended == 0, "keeps the one whose control point 0 moved off 12");

    // Named: every particle of that name created on that entity, control
    // points aside; another name or entity is kept.
    std::vector<uint8_t> nm;
    put_fixed64(nm, k.n_name, y);
    put_tag(nm, k.n_entity, 0); put_varint(nm, handle(3));
    put_tag(nm, k.n_now, 0); put_varint(nm, 1);
    pt::Update u;
    std::vector<uint8_t> m = message(k, 0, k.named, nm);
    check(pt::decode(m.data(), m.size(), k, u) && u.kind == pt::Kind::Named && u.name == y && u.entity == 3 && u.now,
          "a named destroy: name, entity, immediately");
    check(send(k, m, 4.0), "the name on entity 3");
    n = pt::recent(got, 16, 4.0, 5);
    moved = kept(got, n, 12, 1.2);
    check(moved && moved->ended == 0, "another entity's is kept");
    nm.clear();
    put_fixed64(nm, k.n_name, y);
    put_tag(nm, k.n_entity, 0); put_varint(nm, handle(12));
    check(send(k, message(k, 0, k.named, nm), 5.0), "the name on entity 12");
    n = pt::recent(got, 16, 5.0, 5);
    moved = kept(got, n, 12, 1.2);
    world = kept(got, n, 11, 1.1);
    check(moved && moved->destroyed && moved->ended == 5.0, "ends the one created on 12, its control point 0 aside");
    check(world && world->ended == 0, "another name is kept");
    nm.clear();
    put_fixed64(nm, k.n_name, x);
    check(send(k, message(k, 0, k.named, nm), 6.0), "a name with no entity");
    n = pt::recent(got, 16, 6.0, 6);
    world = kept(got, n, 11, 1.1);
    check(world && world->ended == 0, "ends nothing: the client finds no entity");
    nm.clear();
    put_tag(nm, k.n_entity, 0); put_varint(nm, handle(12));
    m = message(k, 0, k.named, nm);
    check(!pt::decode(m.data(), m.size(), k, u), "a named destroy without a name is refused");

    // The rule on its own.
    pt::Particle p;
    p.entity = 7;
    check(p.ends_with(7) && !p.ends_with(8) && !p.ends_with(-1), "control point 0 is its entity");
    p.attach = pt::kWorldOrigin;
    check(!p.ends_with(7), "not at the world origin");
    p.points = 1;
    p.point[0].point = 0; p.point[0].entity = 7;
    check(p.ends_with(7), "until an update attaches control point 0 to it");
    p.attach = 1;
    p.point[0].entity = 4;
    check(!p.ends_with(7) && p.ends_with(4), "the update replaces its entity");
    p.modifiers = 9;
    check(!p.ends_with(9) && p.involves(9), "the modifier owner holds no control point");
    pt::clear();
}

GK_SIM_TEST(113, "cues: an enemy's cast particle names the hero it is aimed at") {
    namespace cu = gk::combat::cues;
    const auto* lockdown = game::kit::ability("ability_warden_lock_down");
    const auto* slam = game::kit::ability("citadel_ability_lash_ultimate");
    check(lockdown && slam, "Lockdown and Death Slam in the kit");
    if (!lockdown || !slam) return;
    // Warden (index 5, an enemy), an ally (7), a second enemy (11), you (9).
    game::Hero heroes[3];
    heroes[0].handle = 5 | 3u << 15; heroes[0].enemy = true; heroes[0].slot[2].kit = lockdown;
    heroes[1].handle = 7 | 3u << 15;
    heroes[2].handle = 11 | 3u << 15; heroes[2].enemy = true; heroes[2].slot[3].kit = slam;
    const uint32_t me = 9 | 3u << 15;

    // Recorded: the caster on its entity and control point 0, the target on 2 and 3.
    pt::Particle p;
    p.name = pt::hash("particles/abilities/warden/warden_lockdown_cast.vpcf");
    p.first = pt::named(p.name, p.named);
    p.time = 4;
    p.entity = 5;
    p.points = 2;
    p.point[0].point = 0; p.point[0].entity = 5;
    p.point[1].point = 2; p.point[1].entity = 9;
    cu::Cue c;
    check(cu::read(p, heroes, 3, me, c) && c.you && c.caster == heroes[0].handle && c.target == me &&
              !std::strcmp(c.row->ability, "ability_warden_lock_down"),
          "Lockdown from Warden, aimed at you");
    p.point[1].entity = 7;
    check(cu::read(p, heroes, 3, me, c) && !c.you && c.target == heroes[1].handle, "aimed at a teammate");
    p.points = 1;
    check(cu::read(p, heroes, 3, me, c) && !c.you && c.target == 0, "nobody else on it: no target");
    p.points = 3;
    p.point[1].entity = 7;
    p.point[2].point = 3; p.point[2].entity = 9;
    check(!cu::read(p, heroes, 3, me, c), "two others: which one isn't known");
    // Lockdown held by nobody involved: not a cue.
    p.points = 2;
    p.point[1].entity = 9;
    p.entity = 11;
    p.point[0].entity = 11;
    check(!cu::read(p, heroes, 3, me, c), "the involved enemy doesn't hold the ability");
    // Death Slam's cast shown to the enemy team: only Lash on it.
    pt::Particle s;
    s.name = pt::hash("particles/abilities/lash/lash_final_strike_cast_enemy.vpcf");
    s.first = pt::named(s.name, s.named);
    s.entity = 11;
    check(cu::read(s, heroes, 3, me, c) && c.caster == heroes[2].handle && c.target == 0 && !c.you,
          "Death Slam cast: the caster, no target");
    check(cu::slam_phase(s, c) && !strcmp(cu::slam_phase(s, c), "cast"), "cast identifies no victim");
    s.points = 2;
    s.point[0].point = 0; s.point[0].entity = 11;
    s.point[1].point = 1; s.point[1].entity = 9;
    const char* names[] = {"particles/abilities/lash/lash_ultimate_lock_on_cable.vpcf",
                           "particles/abilities/lash/lash_ultimate_locked_cable_taut.vpcf",
                           "particles/abilities/lash/lash_ultimate_throw_target_cable.vpcf"};
    const char* phases[] = {"locking", "locked", "grab"};
    for (int i = 0; i < 3; ++i) {
        s.name = pt::hash(names[i]);
        s.first = pt::named(s.name, s.named);
        check(cu::read(s, heroes, 3, me, c) && c.you && cu::slam_phase(s, c) &&
              !strcmp(cu::slam_phase(s, c), phases[i]), "cable phase", "%s", phases[i]);
    }
    s.point[1].point = 2;
    check(!cu::slam_phase(s, c), "the wrong target socket is not a grab");
    s.point[1].point = 1;
    heroes[1].handle = me;
    check(cu::read(s, heroes, 3, me, c) && c.you, "the local pawn is counted once");
    heroes[0].slot[3].kit = slam;
    s.point[1].entity = 5;
    check(!cu::read(s, heroes, 3, me, c), "two possible casters are ambiguous");
    pt::Particle u;
    u.name = 0x1234ull;
    u.entity = 5;
    check(!cu::read(u, heroes, 3, me, c), "an unnamed particle is no cue");
}
