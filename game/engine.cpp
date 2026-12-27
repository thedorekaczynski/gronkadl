#include "game/engine.h"
#include "core/crash.h"
#include <windows.h>

namespace gk::game::engine {
namespace {
using CreateInterfaceFn = void* (*)(const char*, int*);
using Call2 = void* (__fastcall*)(void*, void*, void*);
using CallOut = void (__fastcall*)(void*, void**, const char*);
using Call3 = void* (__fastcall*)(void*, void*, void*, void*);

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
bool guarded_call3(Call3 fn, void* self, void* a1, void* a2, void* a3, void** out) {
    __try { *out = fn(self, a1, a2, a3); return true; }
    __except (handle_all(GetExceptionCode())) { return false; }
}
using Call8 = void* (__fastcall*)(void*, void*, void*, void*, void*, void*, void*, void*, void*);
bool guarded_call8(Call8 fn, void* self, void* const (&a)[8], void** out) {
    __try { *out = fn(self, a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7]); return true; }
    __except (handle_all(GetExceptionCode())) { return false; }
}
using CallFloat = float (__fastcall*)(void*, void*);
bool guarded_float(CallFloat fn, void* a1, void* a2, float* out) {
    __try { *out = fn(a1, a2); return true; }
    __except (handle_all(GetExceptionCode())) { return false; }
}
using CallFloat4 = float (__fastcall*)(void*, void*, void*, void*);
bool guarded_float4(CallFloat4 fn, void* a1, void* a2, void* a3, void* a4, float* out) {
    __try { *out = fn(a1, a2, a3, a4); return true; }
    __except (handle_all(GetExceptionCode())) { return false; }
}
using CallPlain3 = void* (__fastcall*)(void*, void*, void*);
bool guarded_plain3(CallPlain3 fn, void* a1, void* a2, void* a3, void** out) {
    __try { *out = fn(a1, a2, a3); return true; }
    __except (handle_all(GetExceptionCode())) { return false; }
}

using CallSum = void* (__fastcall*)(void*, void*, int, void*, float);
bool guarded_sum(CallSum fn, void* a1, void* a2, int a3, void* a4, float a5, void** out) {
    __try { *out = fn(a1, a2, a3, a4, a5); return true; }
    __except (handle_all(GetExceptionCode())) { return false; }
}

using CallText = void (__fastcall*)(void*, int, const char*, bool, double);
bool guarded_text(CallText fn, void* self, int a1, const char* a2, bool a3, double a4) {
    __try { fn(self, a1, a2, a3, a4); return true; }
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

bool vcall3(void* self, int slot, void* a1, void* a2, void* a3, void** result) {
    void* fn = self ? slot_of(self, slot) : nullptr;
    *result = nullptr;
    if (!fn) return false;
    crash::Expected e;
    return guarded_call3((Call3)fn, self, a1, a2, a3, result);
}

bool vcall8(void* self, int slot, void* const (&a)[8], void** result) {
    void* fn = self ? slot_of(self, slot) : nullptr;
    *result = nullptr;
    if (!fn) return false;
    crash::Expected e;
    return guarded_call8((Call8)fn, self, a, result);
}

bool call_float(uintptr_t fn, void* a1, void* a2, float& out) {
    out = 0;
    if (fn < 0x10000) return false;
    crash::Expected e;
    return guarded_float((CallFloat)fn, a1, a2, &out);
}

bool call_float4(uintptr_t fn, void* a1, void* a2, void* a3, void* a4, float& out) {
    out = 0;
    if (fn < 0x10000) return false;
    crash::Expected e;
    return guarded_float4((CallFloat4)fn, a1, a2, a3, a4, &out);
}

bool call3(uintptr_t fn, void* a1, void* a2, void* a3, void** result) {
    *result = nullptr;
    if (fn < 0x10000) return false;
    crash::Expected e;
    return guarded_plain3((CallPlain3)fn, a1, a2, a3, result);
}

bool call_sum(uintptr_t fn, void* a1, void* a2, int a3, void* a4, float a5, void** result) {
    *result = nullptr;
    if (fn < 0x10000) return false;
    crash::Expected e;
    return guarded_sum((CallSum)fn, a1, a2, a3, a4, a5, result);
}

bool call_text(uintptr_t fn, void* self, int a1, const char* a2, bool a3, double a4) {
    if (fn < 0x10000 || !self) return false;
    crash::Expected e;
    return guarded_text((CallText)fn, self, a1, a2, a3, a4);
}

} // namespace gk::game::engine
