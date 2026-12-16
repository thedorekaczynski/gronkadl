#pragma once
// features/dodge/dodge.h - getting out of an enemy ability's way before it
// lands, two ways, on the Combat / Dodge page:
//   - the dash (dash.cpp): any hero dashes out of an ability or item flying
//     straight at them, the way that keeps it farthest off
//     (features/combat/sidestep), when gate.h says a dash can go;
//   - Ivy's Stone Form (stone.cpp): cast just before something its
//     invulnerability stops lands (features/combat/counter).
// What each answers is set by clicking icons (grid.h). Ivy's hero page has
// a small card beside Stone Form's: the switch and a way to this page.
#include "features/dodge/gate.h"
#include "features/dodge/grid.h"

namespace gk::dodge {

// What the dash answers: straight flights (a projectile or bullet that
// doesn't home), ultimates and disables by default.
const List& dash_list();
// What Stone Form answers: whatever its invulnerability stops, ultimates and
// disables by default.
const List& stone_list();

// What a dodge is doing, for its card: written by its runtime each command,
// read by the menu. Any thread.
struct Now {
    bool in_match = false;
    bool applies = true;          // Stone Form: you hold it
    gate::Why why = gate::Why::Unknown;   // the dash: whether one can go
    float stamina = -1;           // the dash: yours, -1 unread
    bool ready = false;           // Stone Form: off cooldown
    char last[112] = "";          // the last press, "left out of Bebop's Grapple Arm"
    double last_at = -1;          // now() of it
};
Now dash_now();
Now stone_now();
void set_dash_now(const Now& n);
void set_stone_now(const Now& n);

// The cards. Menu thread.
void dash_card();
void stone_card();
// Ivy's hero page: the switch, what it's set to, and the way to the page.
void stone_link_card();

} // namespace gk::dodge
