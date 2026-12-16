#pragma once
// features/abilities/dodge.h - Ivy's Stone Form dodge: which enemy abilities
// and items it answers, and its card on her page, beside Stone Form's.
//
// What it answers is the Against rule, then each ability or item set apart
// from it on the card (a click on its icon): stored as the tokens of their
// names in two settings, ivy.dodge.on (dodged whatever the rule) and
// ivy.dodge.off (never dodged).
#include "features/combat/counter.h"
#include <cstdint>

namespace gk::abilities::dodge {

// The picks as they are in the settings now. Any thread.
struct Picks {
    static constexpr int kMax = 16;
    uint32_t on[kMax]{}, off[kMax]{};
    int n_on = 0, n_off = 0;
    // The counter's filter: the Against setting, then these. Valid while
    // this Picks lives.
    combat::counter::Wants wants() const;
};
Picks picks();

// Sets `t` apart from the rule, or back to it: dodged when it isn't now, not
// when it is. False when the list is full (nothing changed). Menu thread.
bool flip(const game::threats::Threat& t);

// The card. Its page calls it in the column beside Stone Form's card.
void card();

} // namespace gk::abilities::dodge
