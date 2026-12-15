// game/screen.h - where the world's things are on screen this frame.
//
// One definition of a hero's box, for every feature that draws on heroes or
// picks among them (ESP boxes, aim's field of view, the trigger's hit test),
// so they never disagree about where a hero is.
//
//   Rect box;
//   if (game::hero_rect(f, hero, game::Fit::Body, box)) ...
#pragma once
#include "game/frame.h"
#include <cstdint>

namespace gk::game {

enum class Fit : uint8_t {
    Body,     // feet to the top of the skull, as wide as the hull: follows crouching, never breathes
    Bounds,   // the collision bounds
};

// The hero's box in pixels. Body is built only from parts that don't swing
// (the feet, the head bone, the hull), so it stays still while limbs move;
// it falls back to the bounds when the hero has no head bone or it is
// behind the camera. False when the hull is not in front of the camera.
bool hero_rect(const Frame& f, const Hero& h, Fit fit, Rect& out);
// A unit's box. Orbs have no bounds of their own, so they get a small cube.
bool unit_rect(const Frame& f, const Unit& u, Rect& out);

// What the local player knows of a hero's position.
enum class Sight : uint8_t {
    Seen,     // in line of sight
    Hidden,   // sent by the server, but behind cover
    Lost,     // not sent (dormant): the position is where it was last seen
};
// From line of sight (game/los.h) when it can say; when it can't (not ready,
// no fresh answer, a teammate), a hero the server sends counts as Seen.
Sight sight(const Hero& h);

// Game units from the local player to p; 0 when there is no local player.
float range_to(const World& w, V3 p);

} // namespace gk::game
