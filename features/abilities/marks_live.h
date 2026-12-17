// features/abilities/marks_live.h - the marks the hero cards draw over
// enemies, handed from the game's thread (marks.cpp, the only writer) to the
// render thread through a Triple.
#pragma once
#include "core/base.h"
#include "game/kit.h"
#include "game/world.h"
#include "gfx/renderer.h"
#include "platform/snapshot.h"

namespace gk::game { struct Frame; }

namespace gk::abilities {

// One mark: the ability's own icon in the mark's colour, and a value under
// it when there is a number ("62%"); none for a plain "kills" or "in reach".
struct Tag {
    const game::kit::Ability* kit = nullptr;   // whose icon; null draws "?"
    char value[8]{};
    Color color{};
};

struct HeroMarks {
    uint32_t handle = 0;    // the enemy's pawn
    int n = 0;
    Tag tag[6];
};

struct MarksLive {
    double time = 0;        // gk::now() when built
    int n = 0;
    HeroMarks hero[game::kMaxHeroes];
};

inline Triple<MarksLive> marks_live;

// The icon and notification share the same distance option.
void owl_status(HeroMarks& m, const game::kit::Ability* kit, const char* name, int level, int gap,
                float metres, bool distance, bool icon, bool alert);

// Drawn above each hero the frame's world has, by handle. Shared by the
// overlay and the harness.
void draw_marks(gfx::Renderer& r, const game::Frame& f, const MarksLive& L);

} // namespace gk::abilities
