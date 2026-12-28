#pragma once
// features/dodge/grid.h - what a dodger answers, and the icons that set it.
//
// A dodger (the dash, Ivy's Stone Form) answers by default what its rule
// says (combat::counter::Against: ultimates, disables), and each ability or
// item clicked on its card is set apart from that: stored as the tokens of
// their names in two text settings, one for "answered though the rule says
// no", one for "never answered".
//
// Show current enemies or one hero chosen in advance, then eligible shop
// items. Each row contains only attacks this defense can answer. A green
// border marks a selected attack. Choices persist independently per defense.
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
};

// The picks as they are in the settings now, less any that change nothing:
// one set apart that the rule already says the same of, one this dodger
// can't answer at all, one no longer in the threats table (an update that
// reclassified it). Any thread.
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
// Writes the picks back without the ones that change nothing (picks()).
// Menu thread.
void tidy(const List& l);
// What it answers, for its card: `brief` fits the Answers line ("Ults,
// disables, items"; "Default, +2 -1" with picks), `names` says which were
// set apart ("Added: Sand Blast, Ground Strike. Left out: Silence Wave."),
// "" when none.
void summary(const List& l, char* brief, size_t nb, char* names, size_t nn);

// The Hero list (shared by every dodger's card) and the icons, in the open
// card. `on`: the dodger's switch, which dims them when off, and `where`
// says where that switch is. `chain`, when given, writes who answers an
// attack for its tooltip ("Dash, then Counterspell"; "" for nobody).
using Chain = void (*)(const game::threats::Threat& t, char* out, size_t n);
void grid(const List& l, bool on, Chain chain = nullptr, const char* where = nullptr);

} // namespace gk::dodge
