// features/abilities/cast_live.h - what the cast assist is doing, handed from
// the game's thread (cast.cpp, the only writer) to the render thread (the
// overlay) through a Triple: no lock, no torn reads.
#pragma once
#include "core/base.h"
#include "platform/snapshot.h"

namespace gk::abilities {

struct CastLive {
    double time = 0;              // gk::now() of the last command
    const char* state = "";       // string literals only
    const char* feedback = "";
    bool open = false;            // a request waits or is going out
    char ability[32]{};
    float cone = 0;               // degrees around the crosshair
    bool circle = false;
    Color color{};
    bool prediction = false;      // draw the marker
    bool has_point = false;       // a target
    bool led = false;             // `meet` is where its projectile meets them
    V3 point{};                   // aimed straight at
    V3 meet{};
    V3 target_point{};            // the target's point now
    // Sure hits only: whether this one is, and the first way out when not.
    bool sure_on = false;
    bool sure = false;
    int ways = 0, hits = 0;
    const char* miss = "";        // string literals only
};

inline Triple<CastLive> cast_live;

} // namespace gk::abilities
