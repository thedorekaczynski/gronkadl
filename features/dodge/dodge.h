#pragma once
// features/dodge/dodge.h - getting out of an enemy ability's way before it
// lands, on the Combat / Dodge page:
//   - the dash (dash.cpp): any hero dashes out of an ability or item flying
//     straight at them, the way that keeps it farthest off
//     (features/combat/sidestep), when gate.h says a dash can go;
//   - the guards (guard.cpp): an ability of yours that protects you for a
//     while (features/combat/guards: Ivy's Stone Form, Mirage's Dust Devil)
//     cast just before something it stops lands (features/combat/counter).
// What each answers is set by clicking icons (grid.h). A guard's hero page
// has a small card beside the ability's: the switch and a way to this page.
#include "features/dodge/gate.h"
#include "features/dodge/grid.h"

namespace gk::dodge {

// What the dash answers: straight flights (a projectile or bullet that
// doesn't home), ultimates and disables by default.
const List& dash_list();
// What guard `i` (settings.h kGuardSets order) answers: whatever what it
// grants stops, ultimates and disables by default.
const List& guard_list(int i);

// What a dodge is doing, for its card: written by its runtime each command,
// read by the menu. Any thread.
struct Now {
    bool in_match = false;
    bool applies = true;          // a guard: you hold its ability
    gate::Why why = gate::Why::Unknown;   // the dash: whether one can go
    float stamina = -1;           // the dash: yours, -1 unread
    bool ready = false;           // a guard: off cooldown
    char last[112] = "";          // the last press, "left out of Bebop's Grapple Arm"
    double last_at = -1;          // now() of it
};
Now dash_now();
Now guard_now(int i);
void set_dash_now(const Now& n);
void set_guard_now(int i, const Now& n);

// The cards. Menu thread. A guard's card in full has its line and what it
// is doing now; short, the switch and what it answers.
void dash_card();
void guard_card(int i, bool full);
// A hero's page, beside the guard's ability `id`: the switch, what it's set
// to, and the way to the page. Nothing when `id` isn't a guard.
void guard_link_card(const char* id);

} // namespace gk::dodge
