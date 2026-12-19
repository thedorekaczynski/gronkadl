// script/runner.h - one loaded script on the script thread: its VM, its box,
// its store and what it has waiting (requests, clicks). Internal to
// script/: host.cpp runs it, api.cpp is what its Lua calls reach.
#pragma once
#include "script/host.h"
#include "script/store.h"
#include "script/vm.h"
#include "nlohmann/json.hpp"
#include <deque>
#include <map>
#include <memory>
#include <string>

namespace gk::script {

struct Runner {
    std::string file, stem, name;
    Header header;
    std::unique_ptr<Vm> vm;
    std::shared_ptr<Box> box;
    std::unique_ptr<Store> store;      // with the store permission
    nlohmann::json saved;              // settings.json as loaded: applied as settings are declared
    uint64_t net_owner = 0;            // net.h's key for this load

    int window = -1;
    bool loading = false;              // the top level is running: declarations allowed
    double clock = 0;                  // now() of the call in progress
    bool has_tick = false, has_draw = false;
    double next_tick = 0, next_draw = 0;

    // net.get: callbacks by request id, and requests held back by the rate limit.
    struct Waiting { uint64_t id; std::string host, path; };
    std::map<uint64_t, int> net_callbacks;   // id -> Lua ref
    std::deque<Waiting> net_waiting;
    uint64_t next_request = 1;
    double next_net = 0;

    // notify: a bucket of 5, one more every 2 s.
    double notify_tokens = 5, notify_at = 0;
    // chat: a bucket of 3, one more every 5 s (game/chat then sends one a second).
    double chat_tokens = 3, chat_at = 0;

    // Buttons' Lua functions, by widget index.
    std::map<int, int> button_refs;

    // timer.after / timer.every.
    struct Timer { double due, every; int ref; };   // every 0: once
    std::map<uint64_t, Timer> timers;
    uint64_t next_timer = 1;

    // The drawing being made by on_draw, reserved to the last one's sizes.
    std::unique_ptr<Frame> building;
    struct Sizes { size_t panels = 0, markers = 0, rings = 0, ops = 0, tips = 0, values = 0, times = 0, chars = 0; } last;
    int drawing_panel = -1;            // index into building->panels, or -1 outside hud.begin
    std::map<int, double> pulses;      // panel index -> when hud.pulse was last called

    // print(): the newest lines, for the Scripts page.
    std::deque<std::string> output;
    bool output_changed = false;

    // Errors and cost.
    int errors = 0;
    std::string last_error;
    double spent = 0;                  // seconds in calls since the last sample
    float cost_ms = 0;
    uint32_t saved_version = 0;        // the box's settings_version() last written
    double next_save = 0, next_flush = 0;
};

// Registers every global a script can reach (before the VM is sealed).
void install_api(Runner& r);
// The script thread's runner of `L`, from the VM's owner pointer.
Runner& runner_of(lua_State* L);
// print() and errors: a line on the Scripts page and in gronkadl's log.
void say(Runner& r, const std::string& line);

} // namespace gk::script
