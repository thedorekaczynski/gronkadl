// script/vm.h - one script's Luau VM: its own state, sandboxed, with a cap on
// its memory and on how long any one call may run.
//
//   Vm vm(limits);
//   register the API on vm.main()       (before seal: the globals freeze then)
//   vm.seal();
//   vm.load(source, "@crypto.lua", error);   compiles and runs the top level
//   vm.call("on_tick", error);               a global function, if it has one
//
// The sandbox is Luau's: the standard libraries' globals are read-only and
// the script runs on its own thread whose globals sit in front of them. No
// file, process or module loading exists in Luau's libraries. A call that
// runs past its deadline, or any call once stop() was asked, fails at the
// VM's next safepoint (a loop's back edge, a call, a return) with an error.
// Memory past the cap fails the allocation, which is an error too.
//
// One thread at a time: a Vm is used only by the script host's thread.
#pragma once
#include <atomic>
#include <cstddef>
#include <string>
#include <string_view>

struct lua_State;

namespace gk::script {

struct VmLimits {
    size_t memory = 16u << 20;   // bytes
    double call = .025;          // seconds any callback may run
    double load = .25;           // seconds the top level may run
};

class Vm {
public:
    explicit Vm(const VmLimits& limits);
    ~Vm();
    Vm(const Vm&) = delete;
    Vm& operator=(const Vm&) = delete;

    bool ok() const { return main_ != nullptr; }
    lua_State* main() const { return main_; }       // registration, before seal()
    lua_State* thread() const { return thread_; }   // the script's: its globals, its calls
    void* owner = nullptr;                          // whoever runs it: the API's way back

    void seal();
    // Compiles and runs the script's top level. False with `error` (a syntax
    // error, a runtime error, the deadline, memory).
    bool load(std::string_view source, const char* chunk_name, std::string& error);
    // Whether the script defines a global function `name`.
    bool has(const char* name) const;
    // Calls global `name` with no arguments; true when it has none.
    bool call(const char* name, std::string& error);
    // Calls the function under `nargs` arguments on the thread's stack.
    bool pcall(int nargs, std::string& error);

    size_t memory() const { return used_; }
    size_t memory_cap() const { return limits_.memory; }
    // Makes any call running now, or later, fail at its next safepoint.
    void stop() { stopping_.store(true, std::memory_order_relaxed); }

    static Vm* of(lua_State* L);

private:
    static void* alloc(void* ud, void* ptr, size_t osize, size_t nsize);
    static void interrupt(lua_State* L, int gc);
    bool run(int nargs, double budget, std::string& error);

    VmLimits limits_;
    lua_State* main_ = nullptr;
    lua_State* thread_ = nullptr;
    int thread_ref_ = 0;
    size_t used_ = 0;
    double deadline_ = 0;          // 0: not in a call
    double budget_ = 0;            // the running call's
    unsigned ticks_ = 0;           // the clock is read every few safepoints
    bool timed_out_ = false;
    std::atomic<bool> stopping_{false};
};

} // namespace gk::script
