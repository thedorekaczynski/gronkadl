// features/esp/elements.h - a hero's ESP elements (health bar, names,
// portrait, abilities, distance) laid out where the user put them (features/esp/layout)
// and drawn. The world's ESP and the menu's preview call the same code, so the
// preview is what a match shows.
#pragma once
#include "features/esp/layout.h"
#include "game/world.h"
#include "gfx/renderer.h"

namespace gk::esp {

using Items = layout::Item[layout::kElements];

// The items as the settings and this hero have them: which are on, their
// sizes at this box, and the saved side and order of each. `metres`: how
// far the hero is from you; negative when unknown (no distance shown).
void items_for(gfx::Renderer& r, const game::Hero& h, Rect box, float metres, float clock, Items& out);

// Lays `items` out around `box` and draws them (`frame`: the portrait's frame,
// the box's colour). `placed`, when given, gets where each went.
void draw_elements(gfx::Renderer& r, const game::Hero& h, Rect box, Color frame, float metres, float clock, const Items& items,
                   layout::Placed* placed = nullptr);

// The saved sides and orders, into items and back (esp.layout.*).
void read_spots(Items& items);
void save_spots(const Items& items);

constexpr float kElementGap = 3;   // pixels, between the box and an element and between elements

} // namespace gk::esp
