// features/mapdraw/logic.h - an enemy's arrow on the game's map: its shape,
// when it is drawn again, and a heading from map positions. Pure: no game
// memory, no settings.
//
// An arrow is one stroke of five points (game/mapline): tail, tip, one
// wing, back to the tip, then the other wing. Each point
// stays kLife seconds on every teammate's map, drawn fully for kFull of
// them, so an enemy that moves leaves a trail of arrows. One goes out at
// most every kArrowGap seconds: its five points at the game's own drawing
// pace (one every kPointGap), so the sends never outrun what holding the
// draw input sends.
#pragma once
#include "core/base.h"
#include "game/mapline.h"

namespace gk::mapdraw {

inline constexpr int kPoints = 5;
inline constexpr float kArrowGap = kPoints * game::mapline::kPointGap;
inline constexpr float kTurned = 30.f;       // degrees of turn that draw a new arrow
inline constexpr float kTrackShort = .25f;   // a heading from map positions: seconds apart at least
inline constexpr float kTrackLong = 1.5f;    //   and at most (older is a different move)

// A shaft centred on `at`, pointing along `yaw` (degrees, the game's:
// 0 is +x, 90 is +y), `length` units from tail to tip.
void arrow(V3 at, float yaw, float length, V3 (&out)[kPoints]);
// A diamond on the map's axes, for an enemy whose facing isn't known.
void diamond(V3 at, float length, V3 (&out)[kPoints]);

// A hero's original row on the team's map, before local icon edits.
struct Row {
    int index = 0;
    bool visible = false;
    uint8_t health = 0, x = 0, y = 0;
};
enum class Source { None, Pawn, Map };
// A caller that needs the team's visibility waits for a current row.
Source source(bool dormant, const Row* row, bool skip_shown);

// Where an enemy is and which way it faces now.
struct Target {
    int index = 0;          // its pawn's entity index
    V3 at{};
    bool facing = false;    // `yaw` is known
    float yaw = 0;
};
// The last arrow drawn for one enemy.
struct Drawn {
    int index = 0;
    double at = -1e9;       // when it went out (core clock)
    V3 where{};
    bool facing = false;
    float yaw = 0;
};
// Whether this enemy gets a new arrow now: never drawn; its last one is
// about to fade (kFull); or `every` seconds have passed and it moved half
// an arrow, turned kTurned degrees, or gained or lost its facing.
bool due(const Drawn* last, const Target& t, double now, float every, float length);

// A heading from an enemy's map positions, for one whose facing isn't
// networked: where it went between two positions kTrackShort..kTrackLong
// seconds apart, at least `min_move` units. A heading lasts kTrackLong.
struct Track {
    V3 base{};
    double since = -1;
    float yaw = 0;
    double yaw_at = -1;
};
bool heading(Track& tr, V3 at, double now, float min_move, float& yaw);

// The smallest angle between two headings, degrees.
float turn(float a, float b);

} // namespace gk::mapdraw
