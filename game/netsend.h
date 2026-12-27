#pragma once
// game/netsend - sending client messages to the match server, the way the
// game's own code sends them.
//
// A client message is a CNetMessage: the game's class <message>_t
// (client.dll RTTI, "CCitadelClientMsg_MapLine_t") around the protobuf
// message. Its vtable (game/layout, kNetMsgSlot*) gives the protobuf inside
// it, its binding with the network system, its id and a deleting destructor;
// the binding's slot registers the message with a factory that builds a new
// one, which is what the network system makes for a message it receives.
//
// Sending one, on the game's main thread as it builds a command:
//   1. the factory: a new, empty message;
//   2. its protobuf filled from the queued bytes by networksystem.dll's
//      protobuf ParseFromArray, the one CNetworkMessages' unserialize fills
//      every received message with;
//   3. posted the way the game's own MapLine send posts its line: the event
//      system (engine2's GameEventSystemClientV001, read from the global
//      that send loads it from) and the slot it calls, with split-screen
//      slot 0, `true`, no client list, the binding, the message, its size
//      and buffer type 0xFF (the same values that send passes);
//   4. the message destroyed through its vtable.
// The post serializes the message before it returns (the game's send keeps
// its message on the stack).
//
// Each type is found once, by name, on the worker (want()); post() then
// queues bytes from any thread. At most kPerCommand go out a command and a
// message still waiting after kStale seconds is dropped: the queue never
// carries a burst from before a stall. Pacing beyond that is the caller's:
// the server forwards some messages to other players as they come.
#include "core/mem.h"
#include <cstddef>
#include <cstdint>

namespace gk::game::netsend {

inline constexpr int kQueue = 64;            // messages waiting at most
inline constexpr int kPerCommand = 16;       // sent per command at most (a group always fits)
inline constexpr double kStale = 1.0;        // seconds a message may wait
inline constexpr size_t kMaxBytes = 256;     // one message's protobuf bytes at most
inline constexpr int kTypes = 16;            // message types found at most

// One client message type in client.dll.
struct Type {
    uintptr_t vtable = 0;    // <message>_t's
    uintptr_t factory = 0;   // builds a new one
    int id = -1;             // its message id
    uint32_t size = 0;       // the object's size, as the factory allocates it
    char why[160]{};
    explicit operator bool() const { return factory != 0; }
};
// `message` is the protobuf message's name ("CCitadelClientMsg_MapLine").
// Over client.dll as loaded or mapped as data. Reads only.
Type locate_type(mem::Module client, const char* message);

// networksystem.dll's protobuf ParseFromArray(MessageLite*, const void*, int).
struct Parse {
    uintptr_t fn = 0;
    char why[160]{};
    explicit operator bool() const { return fn != 0; }
};
Parse locate_parse(mem::Module networksystem);

// The post: each global the game's MapLine send loads that is followed by a
// slot read off its vtable. Which global holds the event system is only
// known at runtime (find() compares each with the interface).
struct Post {
    static constexpr int kMax = 8;
    uintptr_t global[kMax]{};
    int slot[kMax]{};
    int n = 0;
    char why[160]{};
    explicit operator bool() const { return n > 0; }
};
Post locate_post(mem::Module client);

// ---- use ----
// Worker: finds the parse and the post once networksystem.dll and client.dll
// are there.
void find();
bool searched();
bool usable();
// Worker: finds the message type now (a scan of client.dll, once per type,
// the answer kept). False when it isn't found or the table is full.
bool want(const char* message);
// Any thread: queues the message's protobuf bytes. False when the sender
// isn't usable, the type wasn't found by want(), the bytes are more than
// kMaxBytes or kQueue messages are already waiting.
bool post(const char* message, const uint8_t* bytes, size_t size);
// The same for `n` messages of one type that go out together, in order and
// in the same command (1..kPerCommand of them): all are queued or none.
bool post_group(const char* message, const uint8_t* const* bytes, const size_t* sizes, int n);

struct Counts {
    long queued = 0, sent = 0, failed = 0, stale = 0, refused = 0;
};
Counts counts();
// What was found and sent, for the Developer page.
const char* status();

} // namespace gk::game::netsend
