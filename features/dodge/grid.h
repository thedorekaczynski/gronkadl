#pragma once
// features/dodge/grid.h - what a dodger answers, and the icons that set it.
//
// A dodger (the dash, Ivy's Stone Form) answers by default what its rule
// says (combat::counter::Against: ultimates, disables), and each ability or
// item clicked on its card is set apart from that: stored as the tokens of
// their names in two text settings, one for "answered though the rule says
// no", one for "never answered".
//
// The grid: in a match, a line per enemy hero (their portrait, then each
// ability of theirs the dodger can answer); then the hero picked in the
// card's Hero list, any hero, so they can be set before they are met (the
// pick isn't saved, what is answered is); then every active item the shop
// sells that can reach you, with the shop's icon. Framed in green:
// answered. Dim: not. Crossed out: the dodger can't answer it (a dodger can
// also leave those out). A click flips one; its tooltip is its name.
#include "features/combat/counter.h"
#include "game/threats.h"
#include "platform/settings.h"
#include <cstdint>

namespace gk::dodge {

struct List {
    const char* id;                                      // the card's ui id
    cfg::Text* on;                                       // answered though the rule says no
    cfg::Text* off;                                      // never answered
    uint8_t rule;                                        // counter::Against: with nothing clicked
    bool (*can)(const game::threats::Threat&);           // whether it can answer one at all
    bool only_can;                                       // leave out what it can't answer
    const char* framed;                                  // the caption: "Framed: dashed out of."
};

// The picks as they are in the settings now. Any thread.
struct Picks {
    static constexpr int kMax = 16;
    uint32_t on[kMax]{}, off[kMax]{};
    int n_on = 0, n_off = 0;
    uint8_t rule = 0;
    // The counter's filter: the rule, then these. Valid while this Picks lives.
    combat::counter::Wants wants() const;
};
Picks picks(const List& l);

// Whether `l` answers `t` with picks `p`: it can, then the picks, then the rule.
bool answers(const List& l, const Picks& p, const game::threats::Threat& t);

// Sets `t` apart from the rule, or back to it. False when the list is full
// (nothing changed). Menu thread.
bool flip(const List& l, const game::threats::Threat& t);
// Back to the rule: nothing set apart. Menu thread.
void reset(const List& l);

// The Hero list (shared by every dodger's card) and the icons, in the open
// card. `on`: the dodger's switch, which dims them when off.
void grid(const List& l, bool on);

} // namespace gk::dodge
