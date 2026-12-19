// features/esp/layout.h - where each ESP element goes around a hero's box.
//
// Every element sits on a side of the box (left, right, top, bottom) at an
// order, 0 nearest the box; the user moves them
// by dragging, never through a dropdown. Pure: sizes in, rects out, so the
// world, the menu's preview and the tests lay out the same way.
//
//   Top, Bottom   each element its own row, centred on the box, stacked
//                 outwards.
//   Left, Right   a bar (the health bar: as tall as the box) takes its own
//                 lane; the others in a run share a lane, stacked downwards
//                 from the box's top, aligned to the box. Lanes go outwards.
//
// Nothing lands inside the box, whatever the saved sides and orders say.
#pragma once
#include "core/base.h"

namespace gk::esp::layout {

// New elements go last: the saved spots (esp.layout.*) are by element.
enum Element : int { Health, HeroName, PlayerName, Portrait, Abilities, HealthNumber, Distance, Status, Parry, Unspent, kElements };
enum Side : int { Left, Right, Top, Bottom };

const char* name(int element);   // "Health bar"

struct Size { float w = 0, h = 0; };
struct Item {
    bool on = false;
    int side = Top;
    int order = 0;
    Size across;   // its size on the top or bottom: a bar lies flat
    Size along;    // on the left or right: a bar stands up
    bool bar = false;   // gets its own lane on the left or right
};

struct Placed {
    Rect rect[kElements]{};
    bool shown[kElements]{};
    bool vertical[kElements]{};   // on the left or right
};

// `gap`: pixels between the box and the first element, and between elements.
Placed place(Rect box, const Item (&items)[kElements], float gap);

// Dragging. The side the pointer is past: inside the box, `previous` (a drag
// through the middle doesn't flip sides).
int side_at(Rect box, Point p, int previous);
// The order the element being dragged takes on `side` when dropped at `p`,
// among the others already there (their rects from the last place()).
int order_at(const Placed& placed, const Item (&items)[kElements], int dragged, int side, Point p);
// Moves `element` to `side` at `order` and renumbers that side 0, 1, 2...
// (and the side it left), so orders stay dense.
void move(Item (&items)[kElements], int element, int side, int order);

} // namespace gk::esp::layout
