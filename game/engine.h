// game/engine.h - the engine's modules and its CreateInterface registry.
#pragma once
#include "core/mem.h"

namespace gk::game::engine {

// client.dll, once it is loaded (re-checked until then).
mem::Module client();
// `name` (a versioned interface such as "SchemaSystem_001") from `module`'s
// CreateInterface export, or null.
void* interface(const char* module, const char* name);
// Calls a virtual function of an engine object under a fault guard: the game's
// own code, on our thread, with arguments we built. False when it faulted.
// (Wrappers for the few signatures the game layer needs.)
bool vcall(void* self, int slot, void* a1, void* a2, void** result);   // void* (self, a1, a2)
bool vcall_out(void* self, int slot, void** out, const char* a2);      // void  (self, &out, a2)

} // namespace gk::game::engine
