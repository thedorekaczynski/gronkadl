#include "game/vdata.h"
#include "core/mem.h"
#include "game/fields.h"
#include <cstring>

namespace gk::game::vdata {
namespace {
constexpr int kAllocation = 0xC, kNodes = 0x10, kNodeKey = 0x10, kNodeValue = 0x18;
constexpr unsigned kMaxNodes = 512;
} // namespace

uintptr_t of(uintptr_t entity) {
    namespace f = fields;
    if (entity < 0x10000 || !f::weapon::subclass.usable()) return 0;
    const uintptr_t vd = mem::rv<uintptr_t>(entity + f::weapon::subclass + 8);
    if (vd < 0x10000) return 0;
    const char* cls = mem::rtti_name(vd);
    return cls && std::strstr(cls, "VData") ? vd : 0;
}

uintptr_t find(uintptr_t vd, const schema::Offset& map_at, const schema::Offset& size, const char* key, char* found) {
    if (vd < 0x10000 || !map_at.usable() || !size.usable()) return 0;
    const uintptr_t map = vd + map_at;
    const uint32_t alloc = mem::rv<uint32_t>(map + kAllocation) & 0x7FFFFFFF;
    const uintptr_t nodes = mem::rv<uintptr_t>(map + kNodes);
    const size_t stride = kNodeValue + (size_t)size.get();
    if (!alloc || alloc > kMaxNodes || nodes < 0x10000) return 0;
    const size_t n = key ? std::strlen(key) : 0;
    if (key && (!n || n >= 32)) return 0;
    uintptr_t only = 0;
    int named = 0;
    for (unsigned i = 0; i < alloc; ++i) {
        const uintptr_t node = nodes + i * stride;
        const uintptr_t k = mem::rv<uintptr_t>(node + kNodeKey);
        if (k < 0x10000) continue;
        char text[32]{};
        if (!key) {
            // A key is short printable text: the unused nodes' garbage isn't.
            if (!mem::read(k, text, sizeof text - 1)) continue;
            size_t len = 0;
            while (len < sizeof text - 1 && text[len] >= 0x20 && text[len] < 0x7F) ++len;
            if (!len || len >= sizeof text - 1 || text[len] != 0) continue;
            if (++named == 1) {
                only = node + kNodeValue;
                if (found) std::memcpy(found, text, len + 1);
            }
            continue;
        }
        if (!mem::read(k, text, n + 1) || std::memcmp(text, key, n + 1) != 0) continue;
        if (found) std::memcpy(found, text, n + 1);
        return node + kNodeValue;
    }
    return named == 1 ? only : 0;
}

Walk walk(uintptr_t vd, const schema::Offset& map_at, const schema::Offset& size) {
    Walk w;
    if (vd < 0x10000 || !map_at.usable() || !size.usable()) return w;
    const uintptr_t map = vd + map_at;
    const uint32_t alloc = mem::rv<uint32_t>(map + kAllocation) & 0x7FFFFFFF;
    const uintptr_t nodes = mem::rv<uintptr_t>(map + kNodes);
    if (!alloc || alloc > kMaxNodes || nodes < 0x10000) return w;
    w.nodes = nodes;
    w.stride = kNodeValue + (size_t)size.get();
    w.alloc = alloc;
    return w;
}

bool node(const Walk& w, uint32_t i, char (&key)[32], uintptr_t& value) {
    if (i >= w.alloc) return false;
    const uintptr_t at = w.nodes + i * w.stride;
    const uintptr_t k = mem::rv<uintptr_t>(at + kNodeKey);
    if (k < 0x10000) return false;
    char text[32]{};
    if (!mem::read(k, text, sizeof text - 1)) return false;
    // A key is short printable text: the unused nodes' garbage isn't.
    size_t len = 0;
    while (len < sizeof text - 1 && text[len] >= 0x20 && text[len] < 0x7F) ++len;
    if (!len || len >= sizeof text - 1 || text[len] != 0) return false;
    std::memcpy(key, text, len + 1);
    value = at + kNodeValue;
    return true;
}

} // namespace gk::game::vdata
