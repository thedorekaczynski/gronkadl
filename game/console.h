// game/console.h - console commands, run as typing them in the game's
// console would.
//
// A line is queued with the engine's own console command function:
//
//   - engine2.dll's CEngineClient (the object behind "Source2EngineToClient001",
//     checked by its RTTI vtable) has one method that queues console text:
//     the one of its vtable's functions that calls a function calling
//     tier0's CCommandBuffer::AddText (by its import, by name). It takes
//     (this, split-screen slot, text, unrestricted, delay).
//   - Exactly one such method is required; none or several and the console
//     is off, with the reason.
//
// post() from any thread queues a line; the game's thread sends one per
// command it builds (game::on_command), so only in a match. A line still
// waiting after kStale seconds is dropped.
//
// What uses it: game/chat (a `say` line, cleaned and paced there) and the
// live test harness (features/developer/console: any command, from a file
// only the local user writes). Scripts never reach it directly.
#pragma once
#include "core/mem.h"
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace gk::game::console {

inline constexpr size_t kMaxLine = 255;      // bytes of one line
inline constexpr int kQueue = 16;            // lines waiting at most
inline constexpr double kStale = 5.0;        // a line not sent by then is dropped (no match to send it in)

struct Found {
    uintptr_t fn = 0;       // the method
    int slot = -1;          // its vtable slot (for the log)
    uintptr_t vtable = 0;   // CEngineClient's
    const char* why = "not searched";
    explicit operator bool() const { return fn != 0; }
};

// Over engine2.dll as loaded or mapped as data. Reads only.
Found locate(mem::Module engine2);

// Whether `line` is one console line: 1 to kMaxLine bytes, no control
// characters (a newline would end it and start another). Pure.
bool one_line(std::string_view line);

// The method's command target for the server's own console: it keeps
// targets 4 and 5 as given and sends any other to the current split-screen
// slot (engine2's method, read from its code). A line typed in the client
// console reaches a listen server as the local player's command, so
// commands only the server's console may run (bot_command) need this.
inline constexpr int kServerTarget = 4;

// Queues a line for the game's thread. False when the console isn't usable,
// the line isn't one line, or kQueue lines are already waiting. `server`:
// run on the server's console (kServerTarget) instead of the client's.
bool post(std::string_view line, bool server = false);

// Worker: finds the method once engine2.dll and its interface are there.
void find();
bool searched();
// Whether the engine's method was found and the interface is its object.
bool usable();
// Why not, or what it found, for the Developer page.
const char* status();

} // namespace gk::game::console
