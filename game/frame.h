// game/frame.h - the game as the render thread sees it this frame: the
// newest world snapshot plus the view matrix read now.
//
// The world comes from the worker (a few milliseconds old at most); the
// matrix is read at the frame, so the picture follows the camera exactly.
// Updated once per frame on ev::frame, before anything draws; draw_world and
// draw_hud subscribers read it.
//
//   const game::Frame& f = game::frame();
//   Point p;
//   if (f.view && game::to_screen(f, hero.head, p)) ...
#pragma once
#include "game/projection.h"
#include "game/world.h"

namespace gk::game {

struct Frame {
    const World* world = nullptr;   // never null after the first frame
    Matrix matrix{};
    bool view = false;              // the matrix is good this frame
    Screen screen{};                // pixels
    double time = 0;
};

// Render thread only.
const Frame& frame();

inline bool to_screen(const Frame& f, V3 p, Point& out) { return f.view && project(f.matrix, p, f.screen, out); }
inline bool box_to_screen(const Frame& f, V3 lo, V3 hi, Rect& out) {
    return f.view && project_box(f.matrix, lo, hi, f.screen, out);
}

// The harness: draw from this world and matrix instead of the game's.
// Null puts the game back.
void fake_frame(const World* world, const Matrix* matrix);

} // namespace gk::game
