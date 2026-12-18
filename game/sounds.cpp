#include "game/sounds.h"
#include "core/clock.h"
#include "game/netmsg.h"
#include <atomic>
#include <cctype>
#include <cstring>

namespace gk::game::sounds {
namespace {

Numbers g_numbers{};
bool g_looked = false;
std::atomic<long> g_received{0}, g_decoded{0};

void received(const netmsg::Message& m) {
    if (m.known != netmsg::Known::SoundStart) return;
    g_received.fetch_add(1, std::memory_order_relaxed);
    if (!g_looked) {
        g_looked = true;
        g_numbers = numbers(netmsg::proto("gameevents.proto"));
    }
    Sound s;
    if (!g_numbers.ok() || !decode(m.data, m.size, g_numbers, s)) return;
    g_decoded.fetch_add(1, std::memory_order_relaxed);
    s.time = now();
    on_sound.emit(s);
}
GK_SUBSCRIBE(netmsg::on_message, received, 0);

} // namespace

uint32_t hash(const char* name) {
    // MurmurHash2 (32-bit) over the lowercased name.
    constexpr uint32_t m = 0x5bd1e995, seed = 0x53524332;
    const size_t n = name ? strlen(name) : 0;
    uint32_t h = seed ^ (uint32_t)n;
    auto lower = [&](size_t i) { return (uint32_t)(uint8_t)tolower((unsigned char)name[i]); };
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        uint32_t k = lower(i) | lower(i + 1) << 8 | lower(i + 2) << 16 | lower(i + 3) << 24;
        k *= m;
        k ^= k >> 24;
        k *= m;
        h *= m;
        h ^= k;
    }
    switch (n - i) {
    case 3: h ^= lower(i + 2) << 16; [[fallthrough]];
    case 2: h ^= lower(i + 1) << 8; [[fallthrough]];
    case 1: h ^= lower(i); h *= m;
    }
    h ^= h >> 13;
    h *= m;
    h ^= h >> 15;
    return h;
}

Numbers numbers(const pb::File& f) {
    const char* msg = "CMsgSosStartSoundEvent";
    Numbers k;
    k.hash = pb::field(f, msg, "soundevent_hash");
    k.entity = pb::field(f, msg, "source_entity_index");
    return k;
}

bool decode(const uint8_t* data, size_t size, const Numbers& k, Sound& out) {
    Sound s;
    s.time = out.time;
    bool has_hash = false;
    pb::Reader r(data, size);
    pb::Field f;
    while (r.next(f)) {
        if (f.number == k.hash && (f.wire == pb::Wire::I32 || f.wire == pb::Wire::Varint)) {
            s.hash = f.u32();
            has_hash = true;
        } else if (f.number == k.entity && f.wire == pb::Wire::Varint) {
            s.entity = f.i32();
        }
    }
    if (r.bad() || !has_hash) return false;
    out = s;
    return true;
}

Counts counts() { return {g_received.load(std::memory_order_relaxed), g_decoded.load(std::memory_order_relaxed)}; }

} // namespace gk::game::sounds
