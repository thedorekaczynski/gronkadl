#include "game/abilities.h"
#include "core/mem.h"
#include "game/entities.h"
#include "game/enums.h"
#include "game/fields.h"
#include "game/kit.h"
#include "platform/probe.h"
#include <cmath>
#include <cstdio>
#include <cstring>

namespace gk::game::abilities {

namespace f = fields;

namespace {

Probe p_slots{"Abilities", "Slots (last read)"};

// EAbilitySlots_t's signature slots, read from the running client (game/enums).
enums::Value kSignature[4] = {
    {"ESlot_Signature_", "1", 0}, {"ESlot_Signature_", "2", 1}, {"ESlot_Signature_", "3", 2}, {"ESlot_Signature_", "4", 3}};

// The ability handles in a pawn's component: count, then the handles.
int handles_of(uintptr_t pawn, uint32_t (&out)[64]) {
    if (!pawn) return 0;
    // C_NetworkUtlVectorBase: count at +0, the handles' allocation at +8.
    const uintptr_t vec = pawn + f::pawn::ability_component + f::ability_component::abilities;
    int count = 0;
    uintptr_t data = 0;
    if (!mem::read(vec, &count, sizeof count) || !mem::read(vec + 8, &data, sizeof data)) return 0;
    if (count <= 0 || count > 64 || !data) return 0;
    if (!mem::read(data, out, sizeof(uint32_t) * (size_t)count)) return 0;
    return count;
}

// handle -> game/kit ability, per thread: a designer name is read once per
// ability entity (a handle carries its serial, so a new entity is a new key).
const kit::Ability* kit_of(uint32_t handle, uintptr_t e) {
    struct Cached { uint32_t handle; const kit::Ability* kit; };
    static thread_local Cached cache[128];
    static thread_local int next = 0;
    for (const Cached& c : cache)
        if (c.handle == handle) return c.kit;
    const char* name = ents::designer_name(e);
    const kit::Ability* k = name ? kit::ability(name) : nullptr;
    cache[next] = {handle, k};
    next = (next + 1) % 128;
    return k;
}

int slot_index(int16_t raw) {
    for (int i = 0; i < 4; ++i)
        if (kSignature[i].usable() && raw == kSignature[i].get()) return i;
    return -1;
}

} // namespace

int list(uintptr_t pawn, Held* out, int max) {
    if (!out || max <= 0) return 0;
    uint32_t handles[64];
    const int count = handles_of(pawn, handles);
    int n = 0;
    for (int i = 0; i < count && n < max; ++i) {
        const uintptr_t e = ents::from_handle(handles[i]);
        if (!e) continue;
        Held& h = out[n++];
        h = {};
        h.handle = handles[i];
        h.entity = e;
        if (const char* c = ents::class_name(e)) snprintf(h.cls, sizeof h.cls, "%s", c);
        if (const char* d = ents::designer_name(e)) snprintf(h.name, sizeof h.name, "%s", d);
    }
    return n;
}

int handles(uintptr_t pawn, uint32_t (&out)[64]) { return handles_of(pawn, out); }

uintptr_t find(uintptr_t pawn, const char* cls) {
    Held held[kMax];
    const int n = list(pawn, held, kMax);
    for (int i = 0; i < n; ++i)
        if (!strcmp(held[i].cls, cls)) return held[i].entity;
    return 0;
}

bool signature(uintptr_t pawn, Slot out[4]) {
    for (int i = 0; i < 4; ++i) out[i] = {};
    uint32_t handles[64];
    const int count = handles_of(pawn, handles);
    if (!count) return false;
    int claims[4] = {};
    char seen[600] = "";
    size_t at = 0;
    for (int i = 0; i < count; ++i) {
        const uintptr_t e = ents::from_handle(handles[i]);
        if (!e) continue;
        const int16_t raw = mem::rv<int16_t>(e + f::ability::slot);
        const uintptr_t owner = ents::from_handle(mem::rv<uint32_t>(e + f::entity::owner));
        if (at < sizeof seen - 40) {
            const char* d = ents::designer_name(e);
            at += (size_t)snprintf(seen + at, sizeof seen - at, "%s%.18s:%d%s", at ? " " : "", d ? d + (strncmp(d, "citadel_ability_", 16) ? 0 : 16) : "?",
                                   raw, owner == pawn ? "" : "!o");
        }
        const int s = slot_index(raw);
        if (s < 0) continue;
        // Its owner must be this pawn: a recycled handle can point elsewhere.
        if (owner != pawn) continue;
        if (++claims[s] > 1) { out[s] = {}; continue; }
        Slot& o = out[s];
        const uint8_t cooling = mem::rv<uint8_t>(e + f::ability::cooling);
        const float start = mem::rv<float>(e + f::ability::cooldown_start);
        const float end = mem::rv<float>(e + f::ability::cooldown_end);
        const int charges = mem::rv<int>(e + f::ability::charges);
        if (cooling > 1 || !std::isfinite(start) || !std::isfinite(end) || start < 0 || end < 0 ||
            (end > 0 && (end < start || end - start > 3600)) || charges < -1 || charges > 100)
            continue;   // not an ability's numbers: leave the slot unknown
        o.known = true;
        o.entity = e;
        o.handle = handles[i];
        o.kit = kit_of(handles[i], e);
        o.cooling = cooling != 0;
        o.cooldown_start = start;
        o.cooldown_end = end;
        o.charges = charges;
    }
    for (int s = 0; s < 4; ++s)
        if (claims[s] > 1) out[s] = {};
    int resolved = 0;
    for (int i = 0; i < count; ++i) resolved += ents::from_handle(handles[i]) != 0;
    p_slots.set("%d of %d ability entities here: %s", resolved, count, seen);
    return true;
}

void ultimate(uintptr_t controller, Slot& ult) {
    if (ult.known || !controller) return;
    const uintptr_t pd = controller + f::controller::player_data;
    const uint8_t trained = mem::rv<uint8_t>(pd + f::player_data::ult_trained);
    const float start = mem::rv<float>(pd + f::player_data::ult_cooldown_start);
    const float end = mem::rv<float>(pd + f::player_data::ult_cooldown_end);
    if (trained > 1 || !std::isfinite(start) || !std::isfinite(end) || start < 0 || end < 0 ||
        (end > 0 && (end < start || end - start > 3600)))
        return;
    ult.known = true;
    ult.locked = !trained;
    ult.cooldown_start = start;
    ult.cooldown_end = end;
    ult.cooling = end > 0;   // remaining() compares it with the clock
}

} // namespace gk::game::abilities
