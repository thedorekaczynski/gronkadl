#pragma once
// Shared synthetic network inputs. No game installation is required.
#include "game/net.h"
#include <cstdint>
#include <cstring>
#include <vector>

namespace gk::test {

// A second of commands at 64 a second: each read either after prediction
// (tick base 7 ahead, the newest acked one behind) or just after a snapshot
// (tick base at the client tick, 7 commands in flight).
inline int commands(game::net::Sample* s, int n, int lead = 7, int flight = 7) {
    for (int i = 0; i < n; ++i) {
        s[i].at = i / 64.;
        s[i].number = 1000 + i;
        s[i].tick = 5000 + i;
        const bool snapshot = i % 4 == 0;
        s[i].tick_base = snapshot ? s[i].tick : s[i].tick + lead;
        s[i].acked = snapshot ? s[i].number - flight : s[i].number - 1;
        s[i].sim = s[i].tick_base / 64.f;
    }
    return n;
}

// Writers for hand-built messages.
inline void put_varint(std::vector<uint8_t>& b, uint64_t v) {
    do {
        uint8_t c = v & 0x7F;
        v >>= 7;
        b.push_back(c | (v ? 0x80 : 0));
    } while (v);
}
inline void put_tag(std::vector<uint8_t>& b, uint32_t n, int wire) { put_varint(b, (uint64_t)n << 3 | wire); }
inline void put_float(std::vector<uint8_t>& b, uint32_t n, float f) {
    put_tag(b, n, 5);
    uint8_t x[4];
    memcpy(x, &f, 4);
    b.insert(b.end(), x, x + 4);
}
inline void put_vec(std::vector<uint8_t>& b, uint32_t n, float x, float y, float z) {
    std::vector<uint8_t> v;
    put_float(v, 1, x);
    put_float(v, 2, y);
    put_float(v, 3, z);
    put_tag(b, n, 2);
    put_varint(b, v.size());
    b.insert(b.end(), v.begin(), v.end());
}

} // namespace gk::test
