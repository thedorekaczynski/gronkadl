// game/chat.h - sending a chat line in the match, as the chat box does.
//
// Pressing Enter in the chat box calls CCitadelChatController::
// SendChatTextMessage(this, const ChatChannelID_t&, const char* text) in
// client.dll. That is what a line is sent through here, with the channel
// built the way the chat box builds it (read from its sends: Enter for the
// team, Shift+Enter for everyone):
//
//   ChatChannelID_t, 16 bytes
//     +0x00 dword  the channel type: 1 the team, 2 everyone (the send marks
//                  a line "to everyone" when it is 2)
//     +0x08 qword  the target: the send drops the line unless this equals
//                  what its own call `[gc]->vfunc(+4A0h)()` returns. That
//                  call is made here the same way, for each line.
//     +0x04, +0x10 not read by the send.
//
// Found by shape (locate_send): the send's opening bytes, exactly once in
// client.dll, then its body must hold the channel-type test, the job it
// allocates and `mov rcx,[rip+gc]; mov rax,[rcx]; call [rax+slot]`, which
// gives the global and the slot. `this` is not read: the opening (part of
// the signature) overwrites rcx before anything uses it.
//
// The text is cleaned first (clean()): control characters dropped, trimmed,
// cut at kMaxText bytes on a character boundary.
//
// post() from any thread queues a line; at most one a second is sent, on the
// game's thread as it builds a command, so only in a match. A line still
// waiting after kStale seconds is dropped.
#pragma once
#include "core/mem.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace gk::game::chat {

inline constexpr size_t kMaxText = 127;      // bytes of the line, after cleaning
inline constexpr int kQueue = 8;             // lines waiting at most
inline constexpr double kEvery = 1.0;        // seconds between two sends
inline constexpr double kStale = 5.0;        // a line not sent by then is dropped (no match to send it in)

inline constexpr uint32_t kTeam = 1, kEveryone = 2;   // ChatChannelID_t's type

// The line as it is sent: control characters dropped, surrounding spaces
// trimmed, cut to kMaxText bytes at a UTF-8 boundary. False when nothing is
// left. Pure.
bool clean(std::string_view text, std::string& out);

// The 16 channel bytes for the team or everyone, with `target`. Pure.
void channel(bool team, uint64_t target, uint8_t (&out)[16]);

struct Send {
    uintptr_t fn = 0;       // SendChatTextMessage
    uintptr_t gc = 0;       // the global holding the object the target comes from
    int slot = -1;          // its vtable slot for the target
    const char* why = "not searched";
    explicit operator bool() const { return fn != 0; }
};
// Over client.dll as loaded or mapped as data. Reads only.
Send locate_send(mem::Module client);

// Queues a line. False when the send isn't usable, the line is empty after
// cleaning, or kQueue lines are already waiting.
bool post(bool team, std::string_view text);

// Worker: finds the send once client.dll is there.
void find();
bool searched();
bool usable();
// Why not, or what it found and sent, for the Developer page.
const char* status();

} // namespace gk::game::chat
