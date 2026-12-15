// platform/events.h - every event the program raises, and who raises it.
//
//   thread    event            raised by           for
//   worker    startup          app, once           resolving signatures, hooks
//   worker    session_reset    game layer          forgetting a dead world
//   worker    tick             app, ~250 Hz        deciding (game::tick has already run)
//   render    frame            app, each Present   per-frame upkeep before drawing
//   render    draw_world       app                 ESP and markers, screen pixels
//   render    draw_hud         app                 panels in UI units, under the menu
//   game      createmove       app's hook          editing the outgoing command
//   any       key              input               binds, menu toggles (consumable)
//   worker    shutdown         app                 unhooking
//
// Order bands for tick: a subscriber picks the band its work belongs to, so the
// worker runs input-critical work first and consumers after their producers.
#pragma once
#include "platform/event.h"

namespace gk::gfx { class Renderer; }

namespace gk::ev {

namespace order {
constexpr int first = -1000;   // timing-critical reactions (parry, reload taps)
constexpr int world = -500;    // entity discovery, projection, line of sight
constexpr int weapon = -300;   // the local weapon and its ballistics
constexpr int combat = 0;      // targeting, aim, assists
constexpr int late = 500;      // consumers of combat (trigger), telemetry
constexpr int last = 1000;
} // namespace order

struct Tick {
    double time;     // gk::now()
    float dt;        // since the previous tick
    long long n;     // tick count
    bool in_match;   // a stable local pawn exists
};

struct Frame {
    float width, height;   // the back buffer, pixels
    double time;           // gk::now()
};

inline constinit Event<> startup{"startup"};
inline constinit Event<const char*> session_reset{"session_reset"};
inline constinit Event<const Tick&> tick{"tick"};
inline constinit Event<const Frame&> frame{"frame"};
inline constinit Event<gfx::Renderer&> draw_world{"draw_world"};
inline constinit Event<gfx::Renderer&> draw_hud{"draw_hud"};
inline constinit Event<> shutdown{"shutdown"};

// A key went down (down=true) or up. Return true to consume it.
inline constinit Gate<int, bool> key{"key"};

} // namespace gk::ev
