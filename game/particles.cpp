#include "game/particles.h"
#include "game/netmsg.h"
#include "game/particles.generated.h"
#include "platform/events.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstring>
#include <iterator>

namespace gk::game::particles {
namespace {

constexpr int kKept = 512;
SRWLOCK g_lock = SRWLOCK_INIT;
Particle g_ring[kKept];
int g_head = 0;    // the next slot written
int g_count = 0;

std::atomic<long> g_received{0}, g_decoded{0}, g_created{0}, g_named{0}, g_updates{0}, g_ended{0};
Numbers g_numbers{};
bool g_looked = false;

// CMsgQuaternion (x,y,z,w). The portal transform turns +X onto the
// deployment normal. A missing or broken orientation has no direction.
V3 direction(const pb::Field& q) {
    if (q.wire != pb::Wire::Len) return {};
    pb::Reader reader(q.data, q.size);
    pb::Field f;
    float v[4]{};
    while (reader.next(f))
        if (f.number >= 1 && f.number <= 4 && f.wire == pb::Wire::I32) v[f.number - 1] = f.f32();
    const auto [x, y, z, w] = v;
    const float n = x*x + y*y + z*z + w*w;
    if (reader.bad() || !(n > .98f && n < 1.02f)) return {};
    return {1 - 2*(y*y + z*z)/n, 2*(x*y + w*z)/n, 2*(x*z - w*y)/n};
}

// The newest kept particle in slot `index` not yet ended; -1 when none.
// Under the lock.
int live(uint32_t index) {
    for (int i = 0; i < g_count; ++i) {
        const int at = (g_head - 1 - i + kKept) % kKept;
        const Particle& p = g_ring[at];
        if (p.index == index) return p.ended > 0 ? -1 : at;
    }
    return -1;
}

void end(Particle& p, bool destroyed, double now) {
    if (p.ended > 0) return;
    p.destroyed = destroyed;
    p.released = !destroyed;
    p.ended = now;
    g_ended.fetch_add(1, std::memory_order_relaxed);
}

void received(const netmsg::Message& m) {
    if (m.known != netmsg::Known::ParticleManager) return;
    g_received.fetch_add(1, std::memory_order_relaxed);
    if (!g_looked) {
        g_looked = true;
        g_numbers = numbers(netmsg::proto("usermessages.proto"));
    }
    Update u;
    if (!g_numbers.ok() || !decode(m.data, m.size, g_numbers, u)) return;
    g_decoded.fetch_add(1, std::memory_order_relaxed);
    apply(u, m.received);
}
GK_SUBSCRIBE(netmsg::on_message, received, 0);

void reset(const char*) { clear(); }
GK_SUBSCRIBE(ev::session_reset, reset, 0);

} // namespace

uint64_t hash(const char* path) {
    // MurmurHash64B: two 32-bit lanes.
    constexpr uint32_t m = 0x5bd1e995;
    constexpr uint64_t seed = 0xEDABCDEF;
    const size_t n = path ? strlen(path) : 0;
    auto at = [&](size_t i) {
        const char c = path[i] == '\\' ? '/' : (char)tolower((unsigned char)path[i]);
        return (uint32_t)(uint8_t)c;
    };
    auto word = [&](size_t i) { return at(i) | at(i + 1) << 8 | at(i + 2) << 16 | at(i + 3) << 24; };
    auto mix = [&](uint32_t h, uint32_t k) {
        k *= m;
        k ^= k >> 24;
        k *= m;
        return (h * m) ^ k;
    };
    uint32_t h1 = (uint32_t)seed ^ (uint32_t)n, h2 = (uint32_t)(seed >> 32);
    size_t i = 0, left = n;
    for (; left >= 8; i += 8, left -= 8) {
        h1 = mix(h1, word(i));
        h2 = mix(h2, word(i + 4));
    }
    if (left >= 4) {
        h1 = mix(h1, word(i));
        i += 4;
        left -= 4;
    }
    switch (left) {
    case 3: h2 ^= at(i + 2) << 16; [[fallthrough]];
    case 2: h2 ^= at(i + 1) << 8; [[fallthrough]];
    case 1: h2 ^= at(i); h2 *= m;
    }
    h1 ^= h2 >> 18; h1 *= m;
    h2 ^= h1 >> 22; h2 *= m;
    h1 ^= h2 >> 17; h1 *= m;
    h2 ^= h1 >> 19; h2 *= m;
    return (uint64_t)h1 << 32 | h2;
}

const Named* named(uint64_t h, int& count) {
    const Named* b = std::begin(data::kNamed);
    const Named* e = std::end(data::kNamed);
    const Named* lo = std::lower_bound(b, e, h, [](const Named& r, uint64_t v) { return r.hash < v; });
    const Named* hi = lo;
    while (hi != e && hi->hash == h) ++hi;
    count = (int)(hi - lo);
    return count ? lo : nullptr;
}

const Named* table(int& count) {
    count = (int)std::size(data::kNamed);
    return data::kNamed;
}

bool melee_of(const char* hero, uint32_t token) {
    if (!hero || !*hero || !token) return false;
    constexpr char kAttacks[] = "m_mapAttacks.";
    for (const Named& r : data::kNamed)
        if (r.token == token && !strcmp(r.owner, hero) && !strncmp(r.field, kAttacks, sizeof kAttacks - 1))
            return true;
    return false;
}

Numbers numbers(const pb::File& f) {
    const char* pm = "CUserMsg_ParticleManager";
    Numbers k{};
    k.index = pb::field(f, pm, "index");
    k.create = pb::field(f, pm, "create_particle");
    k.destroy = pb::field(f, pm, "destroy_particle");
    k.involving = pb::field(f, pm, "destroy_particle_involving");
    k.release = pb::field(f, pm, "release_particle_index");
    k.ent = pb::field(f, pm, "update_particle_ent");
    k.transform = pb::field(f, pm, "update_particle_transform");
    k.fallback = pb::field(f, pm, "update_particle_fallback");
    k.named = pb::field(f, pm, "destroy_particle_named");
    const char* c = "CUserMsg_ParticleManager.CreateParticle";
    k.c_name = pb::field(f, c, "particle_name_index");
    k.c_attach = pb::field(f, c, "attach_type");
    k.c_entity = pb::field(f, c, "entity_handle");
    k.c_modifiers = pb::field(f, c, "entity_handle_for_modifiers");
    k.c_team = pb::field(f, c, "team_behavior");
    const char* e = "CUserMsg_ParticleManager.UpdateParticleEnt";
    k.e_point = pb::field(f, e, "control_point");
    k.e_entity = pb::field(f, e, "entity_handle");
    k.e_attach = pb::field(f, e, "attach_type");
    k.e_attachment = pb::field(f, e, "attachment");
    const char* t = "CUserMsg_ParticleManager.UpdateParticleTransform";
    k.t_point = pb::field(f, t, "control_point");
    k.t_position = pb::field(f, t, "position");
    k.t_orientation = pb::field(f, t, "orientation");
    const char* fb = "CUserMsg_ParticleManager.UpdateParticleFallback";
    k.f_point = pb::field(f, fb, "control_point");
    k.f_position = pb::field(f, fb, "position");
    k.i_entity = pb::field(f, "CUserMsg_ParticleManager.DestroyParticleInvolving", "entity_handle");
    k.d_now = pb::field(f, "CUserMsg_ParticleManager.DestroyParticle", "destroy_immediately");
    const char* n = "CUserMsg_ParticleManager.DestroyParticleNamed";
    k.n_name = pb::field(f, n, "particle_name_index");
    k.n_entity = pb::field(f, n, "entity_handle");
    k.n_now = pb::field(f, n, "destroy_immediately");
    return k;
}

bool decode(const uint8_t* data, size_t size, const Numbers& k, Update& out) {
    Update u;
    bool has_index = false, has_operation = false;
    pb::Reader r(data, size);
    pb::Field f;
    // A handle field absent from the message keeps its default, none.
    const auto handle = [](const pb::Field& x) { return index_of(x.u32()); };
    while (r.next(f)) {
        if (f.number == k.index && f.wire == pb::Wire::Varint) {
            u.index = f.u32();
            has_index = true;
            continue;
        }
        if (f.wire != pb::Wire::Len || !f.number) continue;
        pb::Reader s(f.data, f.size);
        pb::Field g;
        if (f.number == k.create) {
            u.kind = Kind::Create;
            bool has_name = false;
            while (s.next(g)) {
                if (g.number == k.c_name && g.wire == pb::Wire::I64) { u.name = g.value; has_name = true; }
                else if (g.number == k.c_attach && g.wire == pb::Wire::Varint) u.attach = g.i32();
                else if (g.number == k.c_entity && g.wire == pb::Wire::Varint) u.entity = handle(g);
                else if (g.number == k.c_modifiers && g.wire == pb::Wire::Varint) u.modifiers = handle(g);
                else if (g.number == k.c_team && g.wire == pb::Wire::Varint) u.team = g.i32();
            }
            if (!has_name) return false;
        } else if (f.number == k.ent) {
            u.kind = Kind::Entity;
            while (s.next(g)) {
                if (g.number == k.e_point && g.wire == pb::Wire::Varint) u.point = g.i32();
                else if (g.number == k.e_entity && g.wire == pb::Wire::Varint) u.entity = handle(g);
                else if (g.number == k.e_attach && g.wire == pb::Wire::Varint) u.attach = g.i32();
                else if (g.number == k.e_attachment && g.wire == pb::Wire::Varint) u.attachment = g.i32();
            }
        } else if (f.number == k.transform || f.number == k.fallback) {
            u.kind = Kind::Position;
            const uint32_t point = f.number == k.transform ? k.t_point : k.f_point;
            const uint32_t position = f.number == k.transform ? k.t_position : k.f_position;
            bool has_position = false;
            while (s.next(g)) {
                if (g.number == point && g.wire == pb::Wire::Varint) u.point = g.i32();
                else if (f.number == k.transform && g.number == k.t_orientation) u.forward = direction(g);
                else if (g.number == position) {
                    if (!pb::vec(g, u.position)) return false;
                    has_position = true;
                }
            }
            if (!has_position) u.kind = Kind::Other;
        } else if (f.number == k.destroy) {
            u.kind = Kind::Destroy;
            while (s.next(g))
                if (g.number == k.d_now && g.wire == pb::Wire::Varint) u.now = g.on();
        } else if (f.number == k.release) {
            if (!pb::valid(f.data, f.size)) return false;
            u.kind = Kind::Release;
        } else if (f.number == k.involving) {
            u.kind = Kind::Involving;
            while (s.next(g))
                if (g.number == k.i_entity && g.wire == pb::Wire::Varint) u.entity = handle(g);
        } else if (f.number == k.named) {
            u.kind = Kind::Named;
            bool has_name = false;
            while (s.next(g)) {
                if (g.number == k.n_name && g.wire == pb::Wire::I64) { u.name = g.value; has_name = true; }
                else if (g.number == k.n_entity && g.wire == pb::Wire::Varint) u.entity = handle(g);
                else if (g.number == k.n_now && g.wire == pb::Wire::Varint) u.now = g.on();
            }
            if (!has_name) return false;
        } else {
            continue;
        }
        if (s.bad() || has_operation) return false;
        has_operation = true;
    }
    if (r.bad() || !has_index) return false;
    out = u;
    return true;
}

bool Particle::has_field(const char* ability, const char* field) const {
    for (int i = 0; first && i < named; ++i)
        if (first[i].hash == name && !strcmp(first[i].ability, ability) && !strcmp(first[i].field, field))
            return true;
    return false;
}

int Particle::point_entity(int cp) const {
    for (int i = 0; i < points; ++i)
        if (point[i].point == cp) return point[i].entity;
    return -1;
}

bool Particle::involves(int e) const {
    if (e < 0) return false;
    if (entity == e || modifiers == e) return true;
    for (int i = 0; i < points; ++i)
        if (point[i].entity == e) return true;
    return false;
}

bool Particle::ends_with(int e) const {
    if (e < 0) return false;
    // The client keeps one entry per control point; attaching it to an
    // entity replaces the entry.
    int zero = attach == kWorldOrigin ? -1 : entity;
    for (int i = 0; i < points; ++i) {
        if (point[i].entity < 0) continue;
        if (point[i].point == 0) zero = point[i].entity;
        else if (point[i].entity == e) return true;
    }
    return zero == e;
}

void apply(const Update& u, double now) {
    Particle copy;
    enum { None, Created, Pointed } raise = None;
    AcquireSRWLockExclusive(&g_lock);
    switch (u.kind) {
    case Kind::Create: {
        const int old = live(u.index);
        if (old >= 0) end(g_ring[old], true, now);
        Particle& p = g_ring[g_head];
        p = Particle{};
        p.index = u.index;
        p.name = u.name;
        p.time = now;
        p.attach = u.attach;
        p.entity = u.entity;
        p.modifiers = u.modifiers;
        p.team = u.team;
        p.first = named(u.name, p.named);
        g_head = (g_head + 1) % kKept;
        if (g_count < kKept) ++g_count;
        g_created.fetch_add(1, std::memory_order_relaxed);
        if (p.named) g_named.fetch_add(1, std::memory_order_relaxed);
        copy = p;
        raise = Created;
        break;
    }
    case Kind::Entity:
    case Kind::Position: {
        const int at = live(u.index);
        if (at < 0 || u.point < 0) break;
        Particle& p = g_ring[at];
        int i = 0;
        while (i < p.points && p.point[i].point != u.point) ++i;
        if (i == p.points) {
            if (p.points == kPoints) break;
            ++p.points;
            p.point[i] = Point{};
            p.point[i].point = u.point;
        }
        if (u.kind == Kind::Entity) {
            p.point[i].entity = u.entity;
        } else {
            p.point[i].positioned = true;
            p.point[i].position = u.position;
            p.point[i].forward = u.forward;
        }
        g_updates.fetch_add(1, std::memory_order_relaxed);
        copy = p;
        raise = Pointed;
        break;
    }
    case Kind::Destroy:
    case Kind::Release: {
        const int at = live(u.index);
        if (at >= 0) end(g_ring[at], u.kind == Kind::Destroy, now);
        break;
    }
    case Kind::Involving:
    case Kind::Named:
        // No entity: the client finds none and ends nothing.
        if (u.entity < 0) break;
        for (int i = 0; i < g_count; ++i) {
            Particle& p = g_ring[(g_head - 1 - i + kKept) % kKept];
            const bool ends = u.kind == Kind::Named ? p.entity == u.entity && p.name == u.name : p.ends_with(u.entity);
            if (ends) end(p, true, now);
        }
        break;
    case Kind::Other:
        break;
    }
    ReleaseSRWLockExclusive(&g_lock);
    if (raise == Created) on_create.emit(copy);
    else if (raise == Pointed) on_point.emit(copy);
    on_update.emit(u);
}

int for_ability(uint32_t token, Particle* out, int max, double now, double within) {
    int n = 0;
    AcquireSRWLockShared(&g_lock);
    for (int i = 0; i < g_count && n < max; ++i) {
        const Particle& p = g_ring[(g_head - 1 - i + kKept) % kKept];
        if (!(now >= p.time && now - p.time <= within)) continue;
        if (token) {
            int j = 0;
            while (j < p.named && p.first[j].token != token) ++j;
            if (j == p.named) continue;
        }
        out[n++] = p;
    }
    ReleaseSRWLockShared(&g_lock);
    return n;
}

int recent(Particle* out, int max, double now, double within) {
    return for_ability(0, out, max, now, within);
}

void clear() {
    AcquireSRWLockExclusive(&g_lock);
    g_head = 0;
    g_count = 0;
    ReleaseSRWLockExclusive(&g_lock);
}

Counts counts() {
    return {g_received.load(std::memory_order_relaxed), g_decoded.load(std::memory_order_relaxed),
            g_created.load(std::memory_order_relaxed),  g_named.load(std::memory_order_relaxed),
            g_updates.load(std::memory_order_relaxed),  g_ended.load(std::memory_order_relaxed)};
}

} // namespace gk::game::particles
