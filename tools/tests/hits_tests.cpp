// game/hits: the server's damage reports, decoded by the installed client's
// own descriptor, and the spirit damage a target took, measured from them.
// The hits are a recorded match's: one attacker's same ability on Infernus
// before Spirit Resilience, while held above and below its 50 % health
// threshold, and after a heal back above it.
#include "game/hits.h"
#include "game/items.h"
#include "game/protobuf.h"
#include "tools/tests/image.h"
#include "tools/tests/test.h"
#include <cmath>
#include <cstring>
#include <vector>

using namespace gk;
using namespace gk::test;
namespace pb = gk::game::pb;
namespace hits = gk::game::hits;

namespace {

constexpr int kAbility = 2;   // ECitadelDamageType CITADEL_DAMAGETYPE_ABILITY

hits::Hit recorded(int damage, float pre, int health_new, int health_max, double time = 0) {
    hits::Hit h;
    h.time = time;
    h.victim = 76;
    h.attacker = 92;
    h.ability_id = 3443575800u;
    h.type = kAbility;
    h.damage = damage;
    h.pre = pre;
    h.health_max = health_max;
    h.health_new = health_new;
    h.health_lost = damage;
    return h;
}
// Before the item, held at 51 % and at 49.96 %, and after a heal to 60 %.
const hits::Hit kBefore = recorded(103, 127.490005f, 790, 3559);
const hits::Hit kHeld = recorded(75, 133.55096f, 2023, 4105);
const hits::Hit kBelow = recorded(42, 95.23717f, 2009, 4105);
const hits::Hit kHealed = recorded(50, 89.674385f, 2421, 4105);

void put_varint(std::vector<uint8_t>& b, uint64_t v) {
    do {
        uint8_t c = v & 0x7F;
        v >>= 7;
        b.push_back(c | (v ? 0x80 : 0));
    } while (v);
}
void put_int(std::vector<uint8_t>& b, uint32_t n, int64_t v) {
    put_varint(b, (uint64_t)n << 3);
    put_varint(b, (uint64_t)v);
}
void put_float(std::vector<uint8_t>& b, uint32_t n, float f) {
    put_varint(b, (uint64_t)n << 3 | 5);
    uint8_t x[4];
    memcpy(x, &f, 4);
    b.insert(b.end(), x, x + 4);
}

} // namespace

GK_TEST(114, "hits: a recorded match's spirit hits measure Spirit Resilience") {
    float before = 0, held = 0, below = 0, healed = 0, hp = 0, hp_held = 0, hp_below = 0;
    const bool b1 = hits::measure(kBefore, kAbility, before, hp);
    const bool b2 = hits::measure(kHeld, kAbility, held, hp_held);
    const bool b3 = hits::measure(kBelow, kAbility, below, hp_below);
    check(b1 && std::fabs(before - .808f) < .001f, "before: 0.808", "%.4f", before);
    check(b2 && std::fabs(hp_held - .511f) < .001f, "held at 51 % health", "%.4f", hp_held);
    check(b3 && hp_below < .5f, "held at 49.96 % health", "%.4f", hp_below);
    check(hits::measure(kHealed, kAbility, healed, hp) && hp > .5f, "healed above it");
    check(std::fabs(held / before - .70f) < .01f, "30 % TechResist: x0.70 on what the target already had", "%.3f",
          held / before);
    check(std::fabs(below / held - .55f / .70f) < .01f, "below 50 %: 30 + 15, x0.55 in place of x0.70", "%.3f",
          below / held);
    check(std::fabs(healed - held) < .5f / 89.674385f + .5f / 133.55096f, "back above it: x0.70 again");

    hits::Hit h = kHeld;
    float m = 0;
    h.type = 1;
    check(!hits::measure(h, kAbility, m, hp), "bullet damage isn't measured");
    h = kHeld;
    h.pre = 12;
    h.damage = 7;
    check(!hits::measure(h, kAbility, m, hp), "under 20 before mitigation, rounding swamps it");
    h = kHeld;
    h.pre = NAN;
    check(!hits::measure(h, kAbility, m, hp), "an unreadable pre_damage");
    h = kHeld;
    h.health_max = 0;
    check(!hits::measure(h, kAbility, m, hp), "an unreadable health");
    h = kHeld;
    h.damage = 0;
    h.absorbed = 75;
    check(hits::measure(h, kAbility, m, hp) && std::fabs(m - held) < .01f, "what the barrier took counts too");
}

GK_TEST(114, "hits: the newest measurement, per victim and attacker, while it lasts") {
    hits::clear();
    hits::Hit a = kHeld, b = kBelow, other = kHeld;
    a.time = 100;
    b.time = 101;
    other.time = 101.5;
    other.attacker = 90;
    hits::add(a, kAbility);
    hits::add(b, kAbility);
    hits::add(other, kAbility);
    hits::Taken t;
    const bool newest = hits::taken(76, 92, 102, 10, t);
    check(newest && std::fabs(t.multiplier - .441f) < .001f && t.health_before < .5f,
          "the newest of yours: below the threshold", "%.4f", t.multiplier);
    check(t.hits == 2 && t.agree == 1, "two hits, the older one disagrees", "%d %d", t.hits, t.agree);
    check(hits::taken(76, 90, 102, 10, t) && t.hits == 1, "another attacker's are its own");
    check(!hits::taken(77, 92, 102, 10, t), "nothing on another victim");
    check(!hits::taken(76, 92, 112, 10, t), "gone 10 s later");
    hits::Hit bullet = kHeld;
    bullet.time = 103;
    bullet.type = 1;
    hits::add(bullet, kAbility);
    check(hits::taken(76, 92, 104, 10, t) && t.time == 101, "a bullet hit isn't kept");
    hits::clear();
    check(!hits::taken(76, 92, 102, 10, t), "cleared");
}

GK_TEST(114, "hits: an ability report is distinct from a later health sample and other effects") {
    hits::clear();
    auto shot = recorded(80, 125, 100, 1000, 1.1);
    shot.absorbed = 20;
    auto proc = shot;
    ++proc.ability_id;
    proc.damage = 70;
    auto other = shot;
    ++other.attacker;
    hits::add(shot, kAbility);
    hits::add(proc, kAbility);
    hits::add(other, kAbility);
    hits::Hit h;
    check(hits::unique_hit(76, 92, shot.ability_id, 1, 1.3, h) && h.pre == 125 && h.absorbed == 20 &&
          h.damage == 80 && h.health_lost == 80 && h.health_new == 100, "only that caster, hero and ability");
    check(!hits::unique_hit(77, 92, shot.ability_id, 1, 1.3, h) &&
          !hits::unique_hit(76, 92, shot.ability_id, 1.2, 1.3, h) &&
          !hits::unique_hit(76, 92, shot.ability_id, 0, 1, h) &&
          !hits::unique_hit(76, 92, 0, 1, 1.3, h), "missing id, another hero or outside the window");
    hits::add(shot, kAbility);
    check(!hits::unique_hit(76, 92, shot.ability_id, 1, 1.3, h), "ambiguous reports stay unknown");
    hits::clear();
}

GK_TEST(114, "hits: a measurement across Spirit Resilience's health threshold") {
    const auto* resilience = game::items::by_name("upgrade_tech_purge");
    const auto* burn = game::items::by_name("upgrade_spirit_burn");
    check(resilience && burn, "Spirit Resilience and Spirit Burn are in the items table");
    if (!resilience || !burn) return;
    game::Hero h;
    h.max_health = 4105;
    h.item[0] = burn->id;
    h.item[1] = resilience->id;
    h.items = 2;
    hits::Taken t;
    t.health_before = .511f;
    h.health = 3000;
    check(hits::still_applies(t, h), "measured above 50 %, still above");
    h.health = 1500;
    check(!hits::still_applies(t, h), "measured above 50 %, now below: another resist");
    t.health_before = .4996f;
    check(hits::still_applies(t, h), "measured below, still below");
    h.item[1] = 0;
    h.items = 1;
    h.health = 3000;
    check(hits::still_applies(t, h), "after selling it, health doesn't matter");
    h.items = -1;
    check(!hits::still_applies(t, h), "items unread: unknown");
}

GK_TEST(114, "hits: a damage report decoded by the installed client's descriptor") {
    Image img;
    if (!img.load()) { skip("no installed Deadlock found (set GK_CLIENT_DLL)"); return; }
    const pb::File um = pb::file(img.m, "citadel_usermessages.proto");
    const hits::Numbers k = hits::numbers(um);
    check(k.ok() && k.pre == 27 && k.absorbed == 28 && k.victim == 6 && k.type == 4, "the numbers by name",
          "pre %u absorbed %u victim %u type %u", k.pre, k.absorbed, k.victim, k.type);
    int v = 0;
    check(pb::enum_value(um, "CitadelUserMessageIds", "k_EUserMsg_Damage", v) && v == 300, "k_EUserMsg_Damage is 300",
          "%d", v);
    std::vector<uint8_t> b;
    put_int(b, k.damage, kHeld.damage);
    put_int(b, k.type, kAbility);
    put_int(b, k.victim, kHeld.victim);
    put_int(b, k.attacker, kHeld.attacker);
    put_int(b, k.health_max, kHeld.health_max);
    put_int(b, k.health_new, kHeld.health_new);
    put_int(b, k.ability_id, kHeld.ability_id);
    put_int(b, k.health_lost, kHeld.health_lost);
    put_float(b, k.pre, kHeld.pre);
    put_float(b, k.absorbed, 0);
    hits::Hit h;
    check(hits::decode(b.data(), b.size(), k, h), "decoded");
    check(h.damage == 75 && h.pre == kHeld.pre && h.victim == 76 && h.attacker == 92 && h.type == kAbility &&
              h.health_max == 4105 && h.health_new == 2023 && h.health_lost == 75 && h.ability_id == 3443575800u,
          "every field");
    std::vector<uint8_t> none;
    put_int(none, k.damage, 5);
    check(!hits::decode(none.data(), none.size(), k, h), "no victim or attacker");
    put_int(none, k.victim, 76);
    put_int(none, k.attacker, 92);
    put_int(none, k.type, kAbility);
    float multiplier = 0, hp = 0;
    check(hits::decode(none.data(), none.size(), k, h) && h.damage == 5 && !hits::measure(h, kAbility, multiplier, hp),
          "a report without pre_damage is logged but cannot measure resistance");
    b.resize(b.size() - 2);
    check(!hits::decode(b.data(), b.size(), k, h), "cut short");
}
