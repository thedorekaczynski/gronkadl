#include "game/hits.h"
#include "game/enums.h"
#include "game/items.h"
#include "game/netmsg.h"
#include "platform/event.h"
#include <windows.h>
#include <cmath>

namespace gk::game::hits {
namespace {

inline enums::Value ability_damage{"ECitadelDamageType::", "CITADEL_DAMAGETYPE_ABILITY", 2};

struct Kept {
    Hit hit;
    float multiplier, health_before;
};
constexpr int kKept = 256;
SRWLOCK g_lock = SRWLOCK_INIT;
Kept g_ring[kKept];
int g_next = 0, g_count = 0;

// Field numbers, found on the first message (the game's main thread).
Numbers g_numbers{};
bool g_looked = false;

void received(const netmsg::Message& m) {
    if (m.known != netmsg::Known::Damage) return;
    if (!g_looked) {
        g_looked = true;
        g_numbers = numbers(netmsg::proto("citadel_usermessages.proto"));
    }
    Hit h;
    if (!g_numbers.ok() || !decode(m.data, m.size, g_numbers, h)) return;
    h.time = m.received;
    on_hit.emit(h);
    if (ability_damage.usable()) add(h, ability_damage);
}
GK_SUBSCRIBE(netmsg::on_message, received, 0);

// Whole-point damage: the multiplier of a hit is known to within 0.5 / pre.
float rounding(float pre) { return .5f / pre; }

} // namespace

Numbers numbers(const pb::File& f) {
    const char* m = "CCitadelUserMessage_Damage";
    Numbers k{};
    k.damage = pb::field(f, m, "damage");
    k.pre = pb::field(f, m, "pre_damage");
    k.absorbed = pb::field(f, m, "damage_absorbed");
    k.victim = pb::field(f, m, "entindex_victim");
    k.attacker = pb::field(f, m, "entindex_attacker");
    k.ability_id = pb::field(f, m, "ability_id");
    k.type = pb::field(f, m, "citadel_type");
    k.health_max = pb::field(f, m, "victim_health_max");
    k.health_new = pb::field(f, m, "victim_health_new");
    k.health_lost = pb::field(f, m, "health_lost");
    return k;
}

bool decode(const uint8_t* data, size_t size, const Numbers& k, Hit& out) {
    Hit h;
    pb::Reader r(data, size);
    pb::Field f;
    bool report = false;
    while (r.next(f)) {
        const uint32_t n = f.number;
        if (!n) continue;
        if (n == k.damage && f.wire == pb::Wire::Varint) { h.damage = f.i32(); report = true; }
        else if (n == k.pre && f.wire == pb::Wire::I32) { h.pre = f.f32(); report = true; }
        else if (n == k.absorbed && f.wire == pb::Wire::I32) { h.absorbed = f.f32(); report = true; }
        else if (n == k.victim) h.victim = f.i32();
        else if (n == k.attacker) h.attacker = f.i32();
        else if (n == k.ability_id) h.ability_id = f.u32();
        else if (n == k.type) h.type = f.i32();
        else if (n == k.health_max) h.health_max = f.i32();
        else if (n == k.health_new) h.health_new = f.i32();
        else if (n == k.health_lost) h.health_lost = f.i32();
    }
    // Missing pre_damage disqualifies a resistance measurement. It need
    // not hide an otherwise identifiable hit from the victim's log.
    if (r.bad() || !report || h.victim < 0) return false;
    out = h;
    return true;
}

bool measure(const Hit& h, int ability, float& multiplier, float& health_before) {
    if (h.type != ability || h.victim < 0 || h.attacker < 0) return false;
    if (!std::isfinite(h.pre) || !std::isfinite(h.absorbed) || h.pre < kMinPre || h.absorbed < 0 || h.damage < 0)
        return false;
    if (h.health_max <= 0 || h.health_new < 0 || h.health_lost < 0) return false;
    const float m = ((float)h.damage + h.absorbed) / h.pre;
    if (!std::isfinite(m) || m < 0 || m > 2) return false;
    multiplier = m;
    health_before = (float)(h.health_new + h.health_lost) / (float)h.health_max;
    return true;
}

void add(const Hit& h, int ability) {
    float m = 0, before = 0;
    if (!measure(h, ability, m, before)) return;
    AcquireSRWLockExclusive(&g_lock);
    g_ring[g_next] = {h, m, before};
    g_next = (g_next + 1) % kKept;
    if (g_count < kKept) ++g_count;
    ReleaseSRWLockExclusive(&g_lock);
}

void clear() {
    AcquireSRWLockExclusive(&g_lock);
    g_next = g_count = 0;
    ReleaseSRWLockExclusive(&g_lock);
}

bool unique_hit(int victim, int attacker, uint32_t ability, double from, double until, Hit& out) {
    if (!ability || victim < 0 || attacker < 0 || !std::isfinite(from) || !std::isfinite(until) || until < from)
        return false;
    AcquireSRWLockShared(&g_lock);
    const Hit* match = nullptr;
    for (int i = 0; i < g_count; ++i) {
        const Hit& h = g_ring[i].hit;
        if (h.victim != victim || h.attacker != attacker || h.ability_id != ability ||
            !(h.time >= from && h.time <= until)) continue;
        if (match) { match = nullptr; break; }
        match = &h;
    }
    if (match) out = *match;
    ReleaseSRWLockShared(&g_lock);
    return match != nullptr;
}

bool taken(int victim, int attacker, double t, double within, Taken& out) {
    Taken r;
    float pre = 0;
    AcquireSRWLockShared(&g_lock);
    for (int i = 1; i <= g_count; ++i) {
        const Kept& k = g_ring[(g_next - i + kKept) % kKept];
        if (t - k.hit.time > within) break;
        if (k.hit.time > t || k.hit.victim != victim || k.hit.attacker != attacker) continue;
        if (!r.hits) {
            r.multiplier = k.multiplier;
            r.health_before = k.health_before;
            r.time = k.hit.time;
            pre = k.hit.pre;
        }
        ++r.hits;
        if (std::fabs(k.multiplier - r.multiplier) <= rounding(pre) + rounding(k.hit.pre)) ++r.agree;
    }
    ReleaseSRWLockShared(&g_lock);
    if (!r.hits) return false;
    out = r;
    return true;
}

bool still_applies(const Taken& t, const Hero& target) {
    if (target.items < 0 || target.max_health <= 0 || target.health < 0) return false;
    const float now_fraction = (float)target.health / (float)target.max_health;
    for (int i = 0; i < target.items && i < Hero::kMaxItems; ++i) {
        const items::Item* it = items::by_id(target.item[i]);
        float threshold = 0, below = 0;
        if (!it || !items::property(*it, "TechResistBelowThreshold", below) ||
            !items::property(*it, "HealthThreshold", threshold))
            continue;
        const float at = threshold / 100;
        if ((t.health_before < at) != (now_fraction < at)) return false;
    }
    return true;
}

} // namespace gk::game::hits
