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

// MSVC RTTI: the vtable of a class by its mangled name (".?AVCFoo@@").
uintptr_t rtti_vtable(Module m, const char* mangled, int this_offset = -1);
// The demangled-ish class name of an object (from its vtable's RTTI), or null.
const char* rtti_name(uintptr_t object);

} // namespace gk::mem
