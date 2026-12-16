#include "game/modifiers.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/states.h"
#include "core/mem.h"
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gk::game::modifiers {
namespace f = fields;

int words() {
    if (!states::count.usable() || !f::modifier_prop::enabled.usable() || !f::modifier_prop::predicted.usable())
        return 0;
    const int count = states::count.get();
    if (count <= 0 || count > kMaxWords * 32) return 0;
    const int n = (count + 31) / 32;
    // The enabled mask ends before the predicted one starts.
    const int room = (f::modifier_prop::predicted - f::modifier_prop::enabled) / 4;
    return room >= n ? n : 0;
}

bool read(uintptr_t entity, States& out) {
    out = {};
    const int n = words();
    if (!entity || !n) return false;
    const uintptr_t prop = mem::rv<uintptr_t>(entity + f::entity::modifier_prop);
    if (prop < 0x10000) return false;
    if (ents::from_handle(mem::rv<uint32_t>(prop + f::modifier_prop::owner)) != entity) return false;
    uint32_t enabled[kMaxWords]{}, predicted[kMaxWords]{};
    if (!mem::read(prop + f::modifier_prop::enabled, enabled, n * 4u) ||
        !mem::read(prop + f::modifier_prop::predicted, predicted, n * 4u))
        return false;
    for (int i = 0; i < n; ++i) out.bits[i] = enabled[i] | predicted[i];
    out.words = (uint8_t)n;
    return true;
}

bool barrier(uintptr_t entity, float& out) {
    out = 0;
    if (!entity || !f::modifier_prop::modifiers.usable() || !f::barrier::current.usable()) return false;
    const uintptr_t prop = mem::rv<uintptr_t>(entity + f::entity::modifier_prop);
    if (prop < 0x10000) return false;
    if (ents::from_handle(mem::rv<uint32_t>(prop + f::modifier_prop::owner)) != entity) return false;
    // CUtlVector: the count, then the pointer to the elements.
    const uintptr_t vec = prop + f::modifier_prop::modifiers;
    int count = 0;
    uintptr_t data = 0;
    if (!mem::read(vec, &count, sizeof count) || !mem::read(vec + 8, &data, sizeof data)) return false;
    if (count < 0 || count > 512 || (count && data < 0x10000)) return false;
    for (int i = 0; i < count; ++i) {
        const uintptr_t m = mem::rv<uintptr_t>(data + (uintptr_t)i * 8);
        if (m < 0x10000) continue;
        const char* name = mem::rtti_name(m);
        if (!name || std::strcmp(name, "CCitadel_Modifier_BarrierTracker") != 0) continue;
        float hp = 0;
        if (!mem::read(m + f::barrier::current, &hp, sizeof hp) || !std::isfinite(hp) || hp < 0) return false;
        out = hp;
        return true;
    }
    return true;
}

void describe(const States& s, char* out, size_t n) {
    if (!n) return;
    snprintf(out, n, "%s", s.known() ? "-" : "?");
    if (!s.known()) return;
    size_t used = 0;
    for (int bit = 0; bit < s.words * 32; ++bit) {
        if (!s.has(bit)) continue;
        const char* name = enums::name(states::kPrefix, bit);
        const int w = name ? snprintf(out + used, n - used, "%s%s", used ? ", " : "", name)
                           : snprintf(out + used, n - used, "%s#%d", used ? ", " : "", bit);
        if (w < 0 || (size_t)w >= n - used) break;
        used += (size_t)w;
    }
}

} // namespace gk::game::modifiers
