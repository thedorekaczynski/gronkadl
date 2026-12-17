// core/mem.h - guarded access to game memory, modules and signatures.
//
// Every read of game memory goes through read()/rv(). The game's heap is full
// of stale pointers; a raw dereference crashes the process, so there is no
// "just this once".
#pragma once
#include <cstddef>
#include <cstdint>
#include <span>

namespace gk::mem {

bool read(uintptr_t address, void* out, size_t n);
bool write(uintptr_t address, const void* in, size_t n);
template <class T> T rv(uintptr_t address) { T t{}; read(address, &t, sizeof t); return t; }
template <class T> bool wv(uintptr_t address, const T& v) { return write(address, &v, sizeof v); }
// Publish `desired` at an aligned pointer slot only if it still holds `expected`.
bool cas_ptr(uintptr_t address, uintptr_t expected, uintptr_t desired);

struct Module { uintptr_t base = 0, size = 0; explicit operator bool() const { return base != 0; } };
Module module(const char* name);

// Signature: bytes 0..255, -1 = wildcard. Returns the first match or 0.
uintptr_t scan(Module m, std::span<const int> pattern);
// The first match at or after `from`.
uintptr_t scan(Module m, std::span<const int> pattern, uintptr_t from);
// "48 8B 1D ? ? ? ?" style.
uintptr_t scan(Module m, const char* ida);
// The match only if there is exactly one: code that is about to be CALLED
// must not be the first of several look-alikes. `found`: 0, 1, or 2 for
// "more than one".
uintptr_t scan_unique(Module m, const char* ida, int* found = nullptr);
// Every match, up to `max` of them into `out`; returns how many there are
// (more than `max` when the pattern is that common).
int scan_all(Module m, const char* ida, uintptr_t* out, int max);
// The first match inside [at, at + n): a shape inside one function's body.
uintptr_t find_in(uintptr_t at, size_t n, const char* ida);

// The function (from the image's unwind table, .pdata) that starts exactly at
// `at`: its size including the chained entries right behind it, or 0 if no
// function begins there. A leaf function (no stack frame) has no entry: 0.
size_t function_size(Module m, uintptr_t at);
// The start of the function `at` is inside, by the same table, following
// chained entries back to the one that owns them; 0 when no entry covers
// `at` (a leaf function, data).
uintptr_t function_start(Module m, uintptr_t at);
// RIP-relative target: a 4-byte displacement at match+disp, instruction length len.
uintptr_t rip(uintptr_t match, int disp, int len);
// Every `lea r64,[rip+disp32]` in the image's executable sections that lands
// on `target`, the first `max` of them into `out`; returns how many there are.
int lea_refs(Module m, uintptr_t target, uintptr_t* out, int max);
// The same for every `mov r,[rip+disp32]` (a REX-prefixed 8B load).
int load_refs(Module m, uintptr_t target, uintptr_t* out, int max);
// The same for every `call rel32` to `target`. A byte that only looks like a
// call (inside another instruction) can be counted: check what calls it.
int call_refs(Module m, uintptr_t target, uintptr_t* out, int max);
// Whether `at` lies in one of the image's executable sections.
bool is_code(Module m, uintptr_t at);
// A pointer as the image stores it (a vtable entry): loaded, the relocated
// address; mapped as data, the one for its preferred base. The address it
// names in `m`, or 0 when it isn't inside the image.
uintptr_t image_address(Module m, uintptr_t stored);
// Whether code bytes hold a [reg+disp32] operand with this displacement: a
// ModRM with mod 10 right before it, or one with mod 10 and a SIB byte
// before that.
bool reads_disp(const uint8_t* code, size_t n, int32_t disp);

// The first copy of `n` bytes (at most 255) at or after `from` in the
// image, or 0.
uintptr_t find_bytes(Module m, const void* bytes, size_t n, uintptr_t from = 0);
// The first copy of `s` with its terminating zero, or 0.
uintptr_t find_string(Module m, const char* s);
// Every 8-byte aligned slot in the image that holds a pointer to `target`
// (loaded, the relocated address; mapped as data, the one for its preferred
// base), the first `max` into `out`; returns how many there are.
int pointers_to(Module m, uintptr_t target, uintptr_t* out, int max);

// MSVC RTTI: the vtable of a class by its mangled name (".?AVCFoo@@"). Also
// on an image mapped as data (the tests): its pointers are still the ones
// for its preferred base.
uintptr_t rtti_vtable(Module m, const char* mangled, int this_offset = -1);
// The demangled-ish class name of an object (from its vtable's RTTI), or null.
const char* rtti_name(uintptr_t object);
// Whether the object's class is `name` or derives from it ("C_CitadelProjectile"),
// from its RTTI class hierarchy. Pass a string literal: the cache keys on the
// pointer.
bool rtti_is(uintptr_t object, const char* name);

} // namespace gk::mem
