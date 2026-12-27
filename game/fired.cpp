#include "game/fired.h"
#include "game/netmsg.h"
#include "platform/event.h"
#include <windows.h>
#include <atomic>
#include <cmath>

namespace gk::game::fired {
namespace {

constexpr int kKept = 128;
SRWLOCK g_lock = SRWLOCK_INIT;
Shot g_ring[kKept];
int g_next = 0, g_count = 0;

// Field numbers, found on the first message (the game's main thread).
Numbers g_fire{};
RemoveNumbers g_remove{};
bool g_looked = false;

void received(const netmsg::Message& m) {
    if (m.known != netmsg::Known::FireBullets && m.known != netmsg::Known::RemoveBullet) return;
    if (!g_looked) {
        g_looked = true;
        const pb::File f = netmsg::proto("citadel_gameevents.proto");
        g_fire = numbers(f);
        g_remove = remove_numbers(f);
    }
    if (m.known == netmsg::Known::FireBullets) {
        Shot s;
        if (!g_fire.ok() || !decode(m.data, m.size, g_fire, s)) return;
        s.time = m.received;
        add(s);
        return;
    }
    if (!g_remove.ok()) return;
    pb::Field a, b;
    if (pb::find(m.data, m.size, g_remove.shooter, a) && pb::find(m.data, m.size, g_remove.shot_id, b))
        remove(a.i32(), b.u32());
}
GK_SUBSCRIBE(netmsg::on_message, received, 0);

} // namespace

Numbers numbers(const pb::File& f) {
    const char* m = "CMsgFireBullets";
    Numbers k{};
    k.origin = pb::field(f, m, "origin");
    k.angles = pb::field(f, m, "angles");
    k.shooter = pb::field(f, m, "shooter_entity");
    k.ability = pb::field(f, m, "ability");
    k.spread = pb::field(f, m, "spread");
    k.from_gun = pb::field(f, m, "fired_from_gun");
    k.bullets = pb::field(f, m, "bullets_override");
    k.subclass = pb::field(f, m, "weapon_subclass_id");
    k.range = pb::field(f, m, "max_range");
    k.shot_id = pb::field(f, m, "shot_id");
    k.radius = pb::field(f, m, "bullet_radius_override");
    k.speed = pb::field(f, m, "bullet_speed_override");
    k.gravity = pb::field(f, m, "bullet_gravity_override");
    k.as_bullet = pb::field(f, m, "ability_as_bullet");
    k.weapon_info = pb::field(f, m, "weapon_info_id");
    return k;
}

RemoveNumbers remove_numbers(const pb::File& f) {
    return {pb::field(f, "CMsgRemoveBullet", "shooter_entindex"), pb::field(f, "CMsgRemoveBullet", "shot_id")};
}

bool decode(const uint8_t* data, size_t size, const Numbers& k, Shot& out) {
    out = {};
    if (!data || !size || !k.ok()) return false;
    Shot s;
    bool origin = false, angles = false;
    const auto read_vector = [](const pb::Field& field, V3& v) {
        return pb::vec(field, v) && std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    };
    pb::Reader r(data, size);
    pb::Field f;
    while (r.next(f)) {
        const uint32_t n = f.number;
        if (!n) continue;
        if (n == k.origin) {
            if (!read_vector(f, s.origin)) return false;
            origin = true;
            continue;
        }
        if (n == k.angles) {
            if (!read_vector(f, s.angles)) return false;
            angles = true;
            continue;
        }
        if (n == k.spread || n == k.range || n == k.radius || n == k.speed || n == k.gravity) {
            if (f.wire != pb::Wire::I32 || !std::isfinite(f.f32())) return false;
            if ((n == k.speed || n == k.radius || n == k.range) && f.f32() < 0) return false;
        }
        if ((n == k.shooter || n == k.ability || n == k.as_bullet || n == k.from_gun ||
             n == k.bullets || n == k.shot_id || n == k.subclass) &&
            f.wire != pb::Wire::Varint) return false;
        if (n == k.weapon_info && f.wire != pb::Wire::Varint && f.wire != pb::Wire::I32) return false;
        if (n == k.shooter) s.shooter = f.i32();
        else if (n == k.ability) s.ability = f.i32();
        else if (n == k.spread) s.spread = f.f32();
        else if (n == k.from_gun) s.from_gun = f.on();
        else if (n == k.bullets) s.bullets = f.u32();
        else if (n == k.subclass) s.subclass = f.u32();
        else if (n == k.range) s.range = f.f32();
        else if (n == k.shot_id) s.shot_id = f.u32();
        else if (n == k.radius) s.radius = f.f32();
        else if (n == k.speed) s.speed = f.f32();
        else if (n == k.gravity) s.gravity = f.f32();
        else if (n == k.as_bullet) s.as_bullet = f.on();
        else if (n == k.weapon_info) s.weapon_info = f.u32();
    }
    if (r.bad() || !origin || !angles || s.shooter < 0) return false;
    out = s;
    return true;
}

void add(const Shot& s) {
    AcquireSRWLockExclusive(&g_lock);
    g_ring[g_next] = s;
    g_next = (g_next + 1) % kKept;
    if (g_count < kKept) ++g_count;
    ReleaseSRWLockExclusive(&g_lock);
}

void remove(int shooter, uint32_t shot_id) {
    AcquireSRWLockExclusive(&g_lock);
    for (int i = 0; i < g_count; ++i)
        if (g_ring[i].shooter == shooter && g_ring[i].shot_id == shot_id) g_ring[i].removed = true;
    ReleaseSRWLockExclusive(&g_lock);
}

void clear() {
    AcquireSRWLockExclusive(&g_lock);
    g_next = g_count = 0;
    ReleaseSRWLockExclusive(&g_lock);
}

int recent(Shot* out, int max, double t, double within, bool threats_only) {
    if (!out || max <= 0 || !std::isfinite(t) || !(within >= 0) || !std::isfinite(within)) return 0;
    int n = 0;
    AcquireSRWLockShared(&g_lock);
    for (int i = 1; i <= g_count && n < max; ++i) {
        const Shot& s = g_ring[(g_next - i + kKept) % kKept];
        if (threats_only && (s.removed || !(s.as_bullet || (s.from_gun && s.radius > 0)))) continue;
        if (!(s.time <= t && t - s.time <= within)) continue;
        out[n++] = s;
    }
    ReleaseSRWLockShared(&g_lock);
    return n;
}

} // namespace gk::game::fired
