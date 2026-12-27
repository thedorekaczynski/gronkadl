// tools/tests/fake_los.h - a made-up world for line of sight tests: a floor at
// z 0, an optional ceiling, walls and targets as boxes, and an engine trace
// over them with the real trace's contract (game/trace.h). game/los.h attaches
// to it exactly as it attaches to the engine.
#pragma once
#include "game/los.h"
#include <vector>

namespace gk::test::fake {

constexpr uintptr_t kWorld = 0x1000;   // what walls and the floor report as hit
struct Box { uintptr_t entity; V3 lo, hi; };
// A veil: the plane x = `x` between y0..y1 and z 0..z_top, its face looking
// toward +x when `face` is 1, -x when -1. Only a Veils trace hits it, and
// only through its face (from that side), unless `both`.
struct Veil { float x, y0, y1, z_top; int face; bool both; };

struct World {
    float ceiling = 0;                 // > 0: a ceiling at that height
    bool fault = false, nonsense = false;
    std::vector<Box> boxes;
    std::vector<Veil> veils;
    int calls = 0, veil_calls = 0;
};
extern World world;

uintptr_t entity(uint32_t handle);     // 0x10000 + handle
// Solid: walls, the floor and targets. Sight: those and veils. World: walls
// and the floor alone, through targets. Veils: veils alone.
game::trace::Hit trace(V3 from, V3 to, uintptr_t skip, game::los::Layer layer = game::los::Layer::Solid);

// A fresh world: a wall at x 500..520 covering y < 0, up to 400 high.
void reset();
void wall(V3 lo, V3 hi);
// A 32 x 32 x 80 target standing at `feet`.
void target(uint32_t handle, V3 feet);
// Attached and self-tested from `eye`: line of sight is ready.
void attach_ready(V3 eye);

} // namespace gk::test::fake
