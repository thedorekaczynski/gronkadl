// features/abilities/marks_live.h - the marks the hero cards draw over
// enemies, handed from the game's thread (marks.cpp, the only writer) to the
// render thread through a Triple.
#pragma once
#include "core/base.h"
#include "game/world.h"
#include "gfx/renderer.h"
#include "platform/snapshot.h"

namespace gk::game { struct Frame; }

namespace gk::abilities {

struct Tag {
    char text[24]{};
    Color color{};
};

struct HeroMarks {
    uint32_t handle = 0;    // the enemy's pawn
    int n = 0;
    Tag tag[4];
};

struct MarksLive {
    double time = 0;        // gk::now() when built
    int n = 0;
    HeroMarks hero[game::kMaxHeroes];
};

inline Triple<MarksLive> marks_live;

// Drawn above each hero the frame's world has, by handle. Shared by the
// overlay and the harness.
void draw_marks(gfx::Renderer& r, const game::Frame& f, const MarksLive& L);

} // namespace gk::abilities
