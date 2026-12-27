#pragma once
// game/mapline - drawing on the game's map the way a player does: lines
// your team sees on its minimap and map.
//
// Holding the map's draw input and moving the cursor, the game sends
// CCitadelClientMsg_MapLine { CMsgMapLine mapline { int32 x, y; bool
// initial } } (client message CITADEL_CM_MapLine): x and y are world units,
// `initial` starts a new stroke. What the game does with it (client.dll and
// server.dll):
//   - the server checks nothing and limits nothing: each point goes on as
//     CCitadelUserMsg_MapLine, with the sender's player slot, to every player
//     on the sender's team except those who muted the sender;
//   - each client keeps a point with the game time it arrived and joins a
//     point that doesn't start a stroke to the sender's previous point
//     (a 6 px dark outline, 2 px in the sender's colour), placed over the
//     map's box (C_CitadelGameRules' minimap mins and maxs, made square);
//   - a point is drawn fully for kFull seconds, fades out by kLife and is
//     dropped then, so the start of a long stroke disappears while it is
//     still being drawn;
//   - the game's own drawing sends at most one point per kPointGap seconds,
//     and only once the cursor has moved 2 px (15 px to start a stroke).
//
// Field numbers come from client.dll's own .proto files (game/protobuf), and
// the message goes out through game/netsend.
#include "core/base.h"
#include <cstddef>
#include <cstdint>

namespace gk::game::mapline {

inline constexpr float kFull = 5.f;        // seconds a point is drawn fully
inline constexpr float kLife = 8.f;        // seconds until it is gone
inline constexpr float kPointGap = .04f;   // the game's own drawing: seconds between two points at least
inline constexpr int kMaxStroke = 16;      // points in one stroke at most

struct Fields {
    uint32_t mapline = 0;                  // CCitadelClientMsg_MapLine.mapline
    uint32_t x = 0, y = 0, initial = 0;    // CMsgMapLine
    bool ok() const { return mapline && x && y && initial; }
};
// One point's message bytes. False when they don't fit. Pure.
bool encode(const Fields& f, int32_t x, int32_t y, bool initial, uint8_t* out, size_t cap, size_t& size);

// Worker: the field numbers and the message type, once client.dll is there.
void find();
bool usable();
const char* status();
// Any thread: queues one stroke, its first point starting it (world x and y,
// rounded; z isn't sent). False when the sender isn't usable, `n` is outside
// 2..kMaxStroke or the queue can't take all of it (then none of it goes).
bool stroke(const V3* points, int n);

// A point the server passed on (CCitadelUserMsg_MapLine, game/netmsg's
// MapLine): who drew it, by player slot (the controller's entity index - 1),
// and where.
struct Point {
    int slot = -1;
    int32_t x = 0, y = 0;
    bool initial = false;
};
// Any thread, once found. False when the bytes don't read as one.
bool received(const uint8_t* data, size_t size, Point& out);

} // namespace gk::game::mapline
