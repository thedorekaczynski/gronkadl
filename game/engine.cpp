#include "game/engine.h"
#include "core/crash.h"
#include <windows.h>

namespace gk::game::engine {
namespace {
using CreateInterfaceFn = void* (*)(const char*, int*);
using Call2 = void* (__fastcall*)(void*, void*, void*);
using CallOut = void (__fastcall*)(void*, void**, const char*);

int handle_all(unsigned long code) { return (code >> 30) == 3 ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH; }

bool guarded_create(CreateInterfaceFn fn, const char* name, void** out) {
    __try { int rc = 0; *out = fn(name, &rc); return true; }
    __except (handle_all(GetExceptionCode())) { return false; }
}
bool guarded_call2(Call2 fn, void* self, void* a1, void* a2, void** out) {
    __try { *out = fn(self, a1, a2); return true; }
    __except (handle_all(GetExceptionCode())) { return false; }
}
bool guarded_out(CallOut fn, void* self, void** out, const char* a2) {
    __try { fn(self, out, a2); return true; }
    __except (handle_all(GetExceptionCode())) { return false; }
}

// The function at `slot` of `self`'s vtable, read under the guard.
void* slot_of(void* self, int slot) {
    const uintptr_t vt = mem::rv<uintptr_t>((uintptr_t)self);
    return vt > 0x10000 ? (void*)mem::rv<uintptr_t>(vt + 8ull * slot) : nullptr;
}
} // namespace

mem::Module client() {
    static mem::Module m;
    if (!m) m = mem::module("client.dll");
    return m;
}

void* interface(const char* module, const char* name) {
    const HMODULE h = GetModuleHandleA(module);
    if (!h) return nullptr;
    auto fn = (CreateInterfaceFn)GetProcAddress(h, "CreateInterface");
    void* out = nullptr;
    crash::Expected e;
    return fn && guarded_create(fn, name, &out) ? out : nullptr;
}

bool vcall(void* self, int slot, void* a1, void* a2, void** result) {
    void* fn = self ? slot_of(self, slot) : nullptr;
    *result = nullptr;
    if (!fn) return false;
    crash::Expected e;
    return guarded_call2((Call2)fn, self, a1, a2, result);
}

bool vcall_out(void* self, int slot, void** out, const char* a2) {
    void* fn = self ? slot_of(self, slot) : nullptr;
    *out = nullptr;
    if (!fn) return false;
    crash::Expected e;
    return guarded_out((CallOut)fn, self, out, a2);
}

} // namespace gk::game::engine
