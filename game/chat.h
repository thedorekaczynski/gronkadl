// game/chat.h - sending a chat line in the match, as typing it would.
//
// The game's chat keys (messagemode, messagemode2) open the chat box for the
// console commands `say` and `say_team`. A line is sent as one of those,
// queued with the engine's own console command function:
//
//   - engine2.dll's CEngineClient (the object behind "Source2EngineToClient001",
//     checked by its RTTI vtable) has one method that queues console text:
//     the one of its vtable's functions that calls a function calling
//     tier0's CCommandBuffer::AddText (by its import, by name). It takes
//     (this, split-screen slot, text, unrestricted, delay).
//   - Exactly one such method is required; none or several and chat is off,
//     with the reason.
//
// The text is cleaned first (command()): control characters, quotes and
// semicolons can't end the quoted line and start another command, so a line
// sends that line and nothing else.
//
// post() from any thread queues a line; the game's thread sends at most one
// a second, as it builds a command (game::on_command), so only in a match.
// A line still waiting after kStale seconds is dropped.
#pragma once
#include "core/mem.h"
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace gk::game::chat {

inline constexpr size_t kMaxText = 127;      // bytes of the line, after cleaning
inline constexpr int kQueue = 8;             // lines waiting at most
inline constexpr double kEvery = 1.0;        // seconds between two sends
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

// `say "text"` or `say_team "text"` into `out`: the text cut to kMaxText bytes
// (at a UTF-8 boundary) with control characters dropped, '"' made '\'' and
// ';' made ','; surrounding spaces trimmed. False when nothing is left. Pure.
bool command(bool team, std::string_view text, char* out, size_t n);

// Queues a line for the game's thread. False when chat isn't usable, the
// line is empty after cleaning, or kQueue lines are already waiting.
bool post(bool team, std::string_view text);

// Worker: finds the method once engine2.dll and its interface are there.
void find();
bool searched();
// Whether the engine's method was found and the interface is its object.
bool usable();
// Why not, or what it found, for the Developer page.
const char* status();

} // namespace gk::game::chat
