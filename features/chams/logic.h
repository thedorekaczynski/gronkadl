#pragma once
// features/chams/logic - how a hero is outlined, from what chams wants and
// what is known of the hero. Pure.
#include "core/base.h"
#include "game/outline.h"

namespace gk::chams {

struct Wants {
    bool enemies = false;
    bool teammates = false;
    bool to_health = false;
    Color enemy{}, team{};
};

struct Seen {
    bool found = false;     // the pawn is a hero the worker read this tick
    bool enemy = false;
    bool alive = false;
    bool dormant = false;   // not networked: where it is isn't known
};

// Changes `look` (the game's own answer) when chams covers the hero; false
// when it leaves the game's answer as it is.
bool choose(const Wants& w, const Seen& s, game::outline::Look& look);

} // namespace gk::chams
