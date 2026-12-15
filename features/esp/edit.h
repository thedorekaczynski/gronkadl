// features/esp/edit.h - "Edit on the hero": while the menu is open, drag an
// ESP element on a real hero in the match to move it, as on the Layout card.
//
// The world pass (pixels) notes each hero it drew; the HUD pass after it (UI
// units) hit-tests those notes against the pointer, runs the drag and draws
// the outlines; the next world pass draws every hero with the layout the drag
// would make, so the change shows while you move. The drop is saved
// (esp.layout.*) like a drop on the preview. Render thread.
#pragma once
#include "features/esp/elements.h"

namespace gk::esp::edit {

// Whether editing is on this frame: the menu open and taking the input, and
// "Edit on the hero" on.
bool live();
// World pass: a hero drawn, its box and its saved items (before adjust()).
void seen(uint32_t handle, Rect b, const Items& items);
// The items as a drag in progress would make them; unchanged otherwise.
void adjust(Items& items);

// For the harness: the i-th hero noted this frame, its box and where its
// saved layout puts `element` (pixels); empty when there's none.
Rect noted_box(int i);
Rect noted_element(int i, int element);

} // namespace gk::esp::edit
