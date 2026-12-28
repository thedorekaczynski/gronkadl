#pragma once
// features/dodge/dodge.h - getting out of an enemy ability's way before it
// lands, on the Combat / Dodge page:
//   - the dash (dash.cpp): any hero dashes out of an ability or item flying
//     straight at them, the way that keeps it farthest off
//     (features/combat/sidestep), when gate.h says a dash can go;
//   - the guards (guard.cpp): an ability of yours that protects you for a
//     while (features/combat/guards: Ivy's Stone Form, Mirage's Dust Devil)
//     cast just before something it stops lands (features/combat/counter).
//   - Counterspell (features/parry, since it presses the parry): its window
//     timed over an ability or item while you hold the item.
// What each answers is set by clicking icons (grid.h), and which goes first
// by the order set on the page (order.h). Each command they run from one
// shared scan; what one answered the others leave alone (ledger.h), and so
// do they what the dash means to leave but is waiting to. Every press is
// followed to a logged result (outcome.h).
#include "features/dodge/gate.h"
#include "features/dodge/grid.h"
#include "features/dodge/ledger.h"
#include "features/dodge/order.h"

namespace gk::game { struct Command; struct World; }

namespace gk::dodge {

// This command's dangers (features/combat/threats), scanned once and shared
// by the dash and every guard, so they judge the same list. Game thread;
// valid until the next command.
struct Scan {
    const combat::threats::Danger* d = nullptr;
    int n = 0;
    int casts = 0;   // enemy casts under way
};
Scan dangers(const game::Command& c, const game::World& w);
// Who answered what (ledger.h). Game thread.
Ledger& ledger();
// Follows a press against `d` to its result (outcome.h): `by` names the
// press, `hold` is how long its own effect lasts. Dash travel is measured
// against the player's view at the press. Game thread.
void follow(const combat::threats::Danger& d, const char* by, float hold, bool is_dash = false, float yaw = 0);

// What the dash answers: straight flights (a projectile or bullet that
// doesn't home), ultimates and disables by default.
const List& dash_list();
// What guard `i` (settings.h kGuardSets order) answers: whatever what it
// grants stops, ultimates and disables by default.
const List& guard_list(int i);
// What Counterspell answers (features/parry/logic.h, spell_can): ultimates,
// disables, tracked items, and bombs and blasts by default.
const List& spell_list();

// What a dodge is doing, for its row: written by its runtime each command,
// read by the menu. Any thread.
struct Now {
    bool in_match = false;
    bool applies = true;          // a guard: you hold its ability; Counterspell: you hold the item
    gate::Why why = gate::Why::Unknown;   // the dash: whether one can go
    float stamina = -1;           // the dash: yours, -1 unread
    bool ready = false;           // a guard or Counterspell: off cooldown and usable
    char last[112] = "";          // the last press, "left against Bebop's Grapple Arm"
    double last_at = -1;          // now() of it
};
Now dash_now();
Now guard_now(int i);
Now spell_now();
void set_dash_now(const Now& n);
void set_guard_now(int i, const Now& n);
void set_spell_now(const Now& n);

} // namespace gk::dodge
