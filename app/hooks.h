// app/hooks.h - detours, through MinHook (vendored in third_party/minhook).
//
// Every detour opens with an InFlight scope. Unload disables the hooks, waits
// until no thread is inside one of ours, and only then frees the trampolines
// and the DLL: a thread that entered Present a moment before the hook came
// off is still running our code, and it must not go away under it.
#pragma once

namespace gk::app::hooks {

bool init();
// Detours `target` to `detour` and enables it at once; `*original` gets the
// trampoline. `name` is for the log. False (and logged) on any failure.
bool create(void* target, void* detour, void** original, const char* name);

// Unload, in this order:
// 1. Puts every original prologue back. False if one could not be: the
//    detour stays live, so unloading must stop here.
bool disable_all();
// 2. Waits up to `ms` for threads still inside a detour. False on timeout.
bool drain(int ms);
// 3. Frees the trampolines and stops MinHook.
void release();

struct InFlight {
    InFlight();
    ~InFlight();
    InFlight(const InFlight&) = delete;
    InFlight& operator=(const InFlight&) = delete;
};
int in_flight();

} // namespace gk::app::hooks
