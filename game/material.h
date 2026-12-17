#pragma once
// game/material - materials made at runtime from KeyValues3 text, by the
// engine's own loader and material system (docs/chams.md).
//
// The text is a material as the game's own .vmat files hold it: a shader
// and its constants. tier0's LoadKV3 (exported by name) reads it; the
// material system's create method (materialsystem2's VMaterialSystem2
// interface, its slot found by shape) compiles it. What comes back is a
// strong handle: a pointer to the material's resource binding, whose first
// field is the material. Made materials are never released: the game may
// still draw with one after it is put back.
#include "core/mem.h"
#include <cstddef>
#include <cstdint>

namespace gk::game::material {

struct Api {
    uintptr_t load_kv3 = 0;   // bool (KeyValues3*, CUtlString* error, const char* text, const KV3ID_t&, const char*, unsigned)
    void* system = nullptr;   // the VMaterialSystem2 interface
    uintptr_t create = 0;     // void (system, handle* out, const char* name, KeyValues3*, unsigned, uint8_t)
    int slot = -1;
    char why[160] = "";
    explicit operator bool() const { return load_kv3 && system && create; }
};

// The create slot in the material system's vtable (`vtable`, `slots` long,
// in module `m`): the first slot that opens by allocating the new material
// (`call [rax+8]` on the allocator) and tags its name as a material
// resource ('vmat'). A copy tests the material it is given first; the
// plain create comes before the one that takes a parent. -1 when none.
int create_slot(mem::Module m, uintptr_t vtable, int slots);

// tier0, materialsystem2 and their pieces, once both are loaded.
Api locate();

// A new material from `text` (with its kv3 header), named `name`: its
// strong handle, or 0 with the reason.
uintptr_t make(const Api& api, const char* name, const char* text, char* why, size_t n);

} // namespace gk::game::material
