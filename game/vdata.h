// game/vdata.h - an entity's VData (a weapon's or an ability's designer
// data) and the keyed maps inside it, read the way client.dll reads them.
//
// The VData follows the entity's subclass id; its class is checked by RTTI
// (a name with "VData" in it). A map is the game's ordered map: the node
// allocation count (top bit a flag) at +0xC, the nodes at +0x10; each node is
// its tree links, then the key (a pointer to its text) at +0x10, then the
// value at +0x18. Unused nodes hold garbage, which the guarded reads and the
// key's shape skip.
#pragma once
#include "game/schema.h"
#include <cstdint>

namespace gk::game::vdata {

// `entity`'s VData, or 0.
uintptr_t of(uintptr_t entity);

// The value under `key` in the map at `vd + map`, whose values are `size`
// bytes; 0 when it isn't there. A null `key` takes the map's one entry (0
// when it has several). `found` (32 chars, may be null) gets the key's text.
uintptr_t find(uintptr_t vd, const schema::Offset& map, const schema::Offset& size, const char* key,
               char* found = nullptr);

// Every entry of that map whose key is short printable text, in node order:
// `f(key, value address)` until it returns false. Returns how many it saw.
template <class F> int each(uintptr_t vd, const schema::Offset& map, const schema::Offset& size, F&& f);

// The walk behind each(): the node at `i` of the map's `alloc`, its key into
// `key` (32 chars). False for an unused node.
struct Walk {
    uintptr_t nodes = 0;
    size_t stride = 0;
    uint32_t alloc = 0;
};
Walk walk(uintptr_t vd, const schema::Offset& map, const schema::Offset& size);
bool node(const Walk& w, uint32_t i, char (&key)[32], uintptr_t& value);

template <class F> int each(uintptr_t vd, const schema::Offset& map, const schema::Offset& size, F&& f) {
    const Walk w = walk(vd, map, size);
    int n = 0;
    for (uint32_t i = 0; i < w.alloc; ++i) {
        char key[32];
        uintptr_t value;
        if (!node(w, i, key, value)) continue;
        ++n;
        if (!f((const char*)key, value)) break;
    }
    return n;
}

} // namespace gk::game::vdata
