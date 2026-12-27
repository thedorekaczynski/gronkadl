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
bool vcall3(void* self, int slot, void* a1, void* a2, void* a3, void** result);   // void* (self, a1, a2, a3)
// void* (self, a[0] .. a[7]); integers, bools and sizes go in as
// pointer-sized values, as the x64 convention passes them.
bool vcall8(void* self, int slot, void* const (&a)[8], void** result);
// A plain function returning a float: float (a1, a2), under the guard.
bool call_float(uintptr_t fn, void* a1, void* a2, float& out);
// The same with four arguments: float (a1, a2, a3, a4). Integers and bools
// go in as pointer-sized values, as the x64 convention passes them.
bool call_float4(uintptr_t fn, void* a1, void* a2, void* a3, void* a4, float& out);
// A plain function: void* (a1, a2, a3), under the guard.
bool call3(uintptr_t fn, void* a1, void* a2, void* a3, void** result);
// void* (a1, a2, int a3, a4, float a5), under the guard: the game's sum of
// one modifier value (game/modifier_values).
bool call_sum(uintptr_t fn, void* a1, void* a2, int a3, void* a4, float a5, void** result);
// void (self, int, const char*, bool, double), under the guard: the engine's
// console command queue (game/chat).
bool call_text(uintptr_t fn, void* self, int a1, const char* a2, bool a3, double a4);

} // namespace gk::game::engine
