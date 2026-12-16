#pragma once
// features/abilities/dodge.h - Ivy's Stone Form dodge: which enemy abilities
// and items it answers, and its card on her page, beside Stone Form's.
//
// What it answers by default: enemy ultimates, and anything that disables
// (combat::counter::Against). Each ability or item clicked on the card is set
// apart from that: stored as the tokens of their names in two settings,
// ivy.dodge.on (dodged though the default says no) and ivy.dodge.off (never
// dodged).
#include "features/combat/counter.h"
#include <cstdint>

namespace gk::abilities::dodge {

// The picks as they are in the settings now. Any thread.
struct Picks {
    static constexpr int kMax = 16;
    uint32_t on[kMax]{}, off[kMax]{};
    int n_on = 0, n_off = 0;
    // The counter's filter: the default, then these. Valid while this
    // Picks lives.
    combat::counter::Wants wants() const;
};
Picks picks();
// What it dodges with nothing clicked: ultimates and disables.
constexpr uint8_t kDefault = combat::counter::Against::Ultimates | combat::counter::Against::Disables;
// Back to the default: nothing set apart. Menu thread.
void reset();

// Sets `t` apart from the rule, or back to it: dodged when it isn't now, not
// when it is. False when the list is full (nothing changed). Menu thread.
bool flip(const game::threats::Threat& t);

// The card. Its page calls it in the column beside Stone Form's card.
void card();

} // namespace gk::abilities::dodge
