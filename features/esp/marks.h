// features/esp/marks.h - the shapes ESP draws over the world: boxes, bars,
// labels, orb markers, stick figures. Pure drawing on the world renderer
// (pixels, ui fonts); no settings and no game state, so other features
// (aim's target marker, the trigger) can draw the same way.
#pragma once
#include "core/base.h"
#include "gfx/renderer.h"
#include "game/world.h"
#include <string_view>

namespace gk::game { struct Frame; }

namespace gk::esp::mark {

enum BoxStyle { Corners, Full, Rounded };
enum OrbStyle { OrbBox, OrbCorners, OrbCross, OrbDot };

// A box with a dark rim under it, so it reads on any background.
void box(gfx::Renderer& r, Rect b, Color c, int style);

// A vertical bar along the box's left side, filled from the bottom.
// Returns the bar's rect.
Rect health(gfx::Renderer& r, Rect b, float fraction, float width);
// A health bar in `bar`: standing, filled from the bottom; lying, from the left.
void health_bar(gfx::Renderer& r, Rect bar, float fraction, bool vertical);
// Green at full, amber at half, red near empty.
Color health_color(float fraction);

// Text with a shadow, centred on x, its top at y. Returns its height.
float label(gfx::Renderer& r, float x, float y, std::string_view s, Color c, int font);

void orb(gfx::Renderer& r, Rect b, Color c, int style);

// A ring with a dark rim under it, at least 4 px across.
void ring(gfx::Renderer& r, Point center, float radius, Color c);
// The circle a sphere of `radius` world units at `center` covers on screen;
// false when it is behind the camera.
bool sphere(const game::Frame& f, V3 center, float radius, Point& at, float& pixels);

// The hero's stick figure; false if any line was behind the camera.
bool figure(gfx::Renderer& r, const game::Frame& f, const game::Hero& h, Color c, float thickness);

// A hero's portrait (game/kit's art) in a dark rim, framed in `frame`. The
// hero's initial on a tile when the art isn't there, so the lane never looks
// like a layout bug.
void portrait(gfx::Renderer& r, Rect at, const game::Hero& h, Color frame);

// A hero's four signature slots as tiles from `at` (left to right, or top to
// bottom when `vertical`), `size` each: the ability's icon (its slot number
// when unknown), dimmed with the seconds left while it cools down, and a bar
// under it for how far along. A slot whose cooldown the server doesn't send
// has its icon half-bright and no bar; an untrained ultimate is dim. With
// `pips`, three marks under each bar for its upgrades, lit once bought.
// Returns the row's length.
float abilities(gfx::Renderer& r, Point at, float size, const game::Hero& h, float clock, bool vertical = false,
                bool pips = false);
// The row's (or column's) width and height.
Point abilities_size(float size, bool vertical, bool pips = false);

} // namespace gk::esp::mark
