// game/entities.h - the entity system: handles, the identity chunks, class
// names. Worker thread, except where a function says otherwise.
//
// The CGameEntitySystem pointer is re-read every tick, never kept from
// injection: it is null at the main menu and changes when a map loads, and a
// copy taken early makes every handle resolve through a dead pointer.
#pragma once
#include "game/layout.h"
#include <cstdint>

namespace gk::game::ents {

// Finds the global that holds the entity system (a signature, once), then
// reads it. True when the system changed since the last call: a new world.
bool refresh();
uintptr_t system();          // current CGameEntitySystem*, 0 when none
bool located();              // the signature resolved

// Handle -> entity; 0 when the slot is empty or holds a different serial.
// Any thread (guarded reads only).
uintptr_t from_handle(uint32_t handle);
// The entity's own handle (from its identity), 0 when unreadable.
uint32_t handle_of(uintptr_t entity);
// The handle the game's own code writes for the entity (its stat context
// builder, its damage-info filler): handle_of with the serial one lower
// while bit 0 of the identity's m_flags is set, as those compute it. 0 when
// unreadable. Any thread.
uint32_t ref_handle(uintptr_t entity);

// The C++ class (RTTI, "C_CitadelPlayerPawn") and the entity's registered
// class name ("citadel_pickup_assigned_gold"); null when unreadable. The
// returned text lives until the next call on the same thread.
const char* class_name(uintptr_t entity);
const char* designer_name(uintptr_t entity);
bool is_class(uintptr_t entity, const char* needle);   // substring of class_name

// The identity chunks, for walking every slot.
uintptr_t chunk(int index);                 // 0 when that chunk isn't allocated
uintptr_t slot(uintptr_t chunk, int index); // the entity in that slot, 0 when empty

// Every live entity, in index order: fn(entity, index) -> keep going.
template <class F> void each(F fn) {
    for (int c = 0; c < layout::kChunks; ++c) {
        const uintptr_t base = chunk(c);
        if (!base) continue;
        for (int s = 0; s < layout::kChunkSlots; ++s) {
            const uintptr_t e = slot(base, s);
            if (e && !fn(e, c * layout::kChunkSlots + s)) return;
        }
    }
}

} // namespace gk::game::ents
