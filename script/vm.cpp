#include "script/vm.h"
#include "core/clock.h"
#include "lua.h"
#include "luacode.h"
#include "lualib.h"
#include <cstdlib>
#include <cstring>

namespace gk::script {

void* Vm::alloc(void* ud, void* ptr, size_t osize, size_t nsize) {
    Vm* vm = (Vm*)ud;
    if (nsize == 0) {
        free(ptr);
        vm->used_ -= osize;
        return nullptr;
    }
    if (nsize > osize && vm->used_ - osize + nsize > vm->limits_.memory) return nullptr;   // "not enough memory"
    void* p = realloc(ptr, nsize);
    if (p) vm->used_ = vm->used_ - osize + nsize;
    return p;
}

void Vm::interrupt(lua_State* L, int gc) {
    if (gc >= 0) return;   // inside the collector: no errors there
    Vm* vm = of(L);
    if (!vm) return;
    if (vm->stopping_.load(std::memory_order_relaxed)) {
        vm->timed_out_ = true;
        luaL_error(L, "stopped");
    }
    if (vm->deadline_ > 0 && (++vm->ticks_ & 63) == 0 && now() > vm->deadline_) {
        vm->timed_out_ = true;
        luaL_error(L, "ran too long (over %.0f ms)", vm->budget_ * 1000);
    }
}

Vm::Vm(const VmLimits& limits) : limits_(limits) {
    main_ = lua_newstate(alloc, this);
    if (!main_) return;
    lua_callbacks(main_)->userdata = this;
    lua_callbacks(main_)->interrupt = interrupt;
    // The heap may grow to 125 % of what the script holds (Luau's default is
    // 200 %), with the step multiplier lua.h pairs with that goal. A script's
    // live data is small, so the extra collecting costs little, and the memory
    // the Scripts page shows stays near what it keeps instead of climbing
    // toward double that between cycles.
    lua_gc(main_, LUA_GCSETGOAL, 125);
    lua_gc(main_, LUA_GCSETSTEPMUL, 400);
    // luaL_openlibs less os (clock, dates, environment) and debug (frames,
    // locals): a script gets time from our time table.
    static constexpr luaL_Reg kLibs[] = {
        {"", luaopen_base},
        {LUA_COLIBNAME, luaopen_coroutine},
        {LUA_TABLIBNAME, luaopen_table},
        {LUA_STRLIBNAME, luaopen_string},
        {LUA_MATHLIBNAME, luaopen_math},
        {LUA_UTF8LIBNAME, luaopen_utf8},
        {LUA_BITLIBNAME, luaopen_bit32},
        {LUA_BUFFERLIBNAME, luaopen_buffer},
        {LUA_VECLIBNAME, luaopen_vector},
    };
    for (const luaL_Reg& lib : kLibs) {
        lua_pushcfunction(main_, lib.func, nullptr);
        lua_pushstring(main_, lib.name);
        lua_call(main_, 1, 0);
    }
}

Vm::~Vm() {
    if (main_) lua_close(main_);
}

Vm* Vm::of(lua_State* L) { return L ? (Vm*)lua_callbacks(L)->userdata : nullptr; }

void Vm::seal() {
    if (!main_ || thread_) return;
    luaL_sandbox(main_);
    thread_ = lua_newthread(main_);
    thread_ref_ = lua_ref(main_, -1);
    lua_pop(main_, 1);
    luaL_sandboxthread(thread_);
}

bool Vm::run(int nargs, double budget, std::string& error) {
    budget_ = budget;
    deadline_ = now() + budget;
    ticks_ = 0;
    timed_out_ = false;
    const int base = lua_gettop(thread_) - nargs - 1;
    const int status = lua_pcall(thread_, nargs, 0, 0);
    deadline_ = 0;
    if (status == LUA_OK) return true;
    if (status == LUA_ERRMEM) error = "out of memory (over " + std::to_string(limits_.memory >> 20) + " MB)";
    else {
        const char* msg = lua_tostring(thread_, -1);
        error = msg ? msg : "an error with no message";
    }
    lua_settop(thread_, base < 0 ? 0 : base);
    // Luau has no emergency collection: what the failed call built stays
    // until a cycle runs, so a VM left near its cap couldn't run anything.
    if (status == LUA_ERRMEM || used_ > limits_.memory / 4 * 3) lua_gc(main_, LUA_GCCOLLECT, 0);
    return false;
}

bool Vm::load(std::string_view source, const char* chunk_name, std::string& error) {
    if (!thread_) { error = "the VM isn't ready"; return false; }
    // Level 2 adds inlining of local functions and loop unrolling to level
    // 1's folding; errors still carry line numbers (debug level 1).
    lua_CompileOptions opts{};
    opts.optimizationLevel = 2;
    opts.debugLevel = 1;
    size_t size = 0;
    char* bytecode = luau_compile(source.data(), source.size(), &opts, &size);
    if (!bytecode) { error = "the compiler failed"; return false; }
    const int loaded = luau_load(thread_, chunk_name, bytecode, size, 0);
    free(bytecode);
    if (loaded != 0) {
        const char* msg = lua_tostring(thread_, -1);
        error = msg ? msg : "it doesn't compile";
        lua_pop(thread_, 1);
        return false;
    }
    return run(0, limits_.load, error);
}

bool Vm::has(const char* name) const {
    if (!thread_) return false;
    lua_getglobal(thread_, name);
    const bool fn = lua_type(thread_, -1) == LUA_TFUNCTION;
    lua_pop(thread_, 1);
    return fn;
}

bool Vm::call(const char* name, std::string& error) {
    if (!thread_) return true;
    lua_getglobal(thread_, name);
    if (lua_type(thread_, -1) != LUA_TFUNCTION) {
        lua_pop(thread_, 1);
        return true;
    }
    return run(0, limits_.call, error);
}

bool Vm::pcall(int nargs, std::string& error) { return run(nargs, limits_.call, error); }

} // namespace gk::script
