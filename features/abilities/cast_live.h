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
    float cone = 0;               // degrees around the crosshair
    bool circle = false;
    Color color{};
};

inline Triple<CastLive> cast_live;

} // namespace gk::abilities
