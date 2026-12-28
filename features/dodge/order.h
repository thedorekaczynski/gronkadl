#pragma once
// features/dodge/order.h - which of your defenses answers an attack first:
// the dash, Counterspell, or the ability of the hero you play (a guard,
// features/combat/guards). The player sets the order on Combat / Dodge.
//
// An attack goes to the first defense that can take it: it is on, set to
// answer that attack, and ready to in time. Each says so for itself
// (provide): the dash once it has a way out planned, Counterspell and the
// guards from their readiness, their picks and the attack's timing. A
// defense lower in the order leaves the attack alone while one above can
// take it, and steps in when none can (out of stamina, cooling down, too
// late for its cover). What one answered the others leave alone anyway
// (ledger.h).
#include "features/combat/threats.h"
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace gk::dodge {

enum class Defense : uint8_t { Dash, Counterspell, Hero };
inline constexpr int kDefenses = 3;

struct Order {
    Defense at[kDefenses] = {Defense::Dash, Defense::Counterspell, Defense::Hero};
    int rank(Defense d) const;   // 0 first
};

// The order from its saved text ("dash,counterspell,hero"): each name once,
// those missing or unknown in the default order after the ones given. Pure.
Order parse_order(std::string_view s);
void format_order(const Order& o, char* out, size_t n);
// Whether a defense ranked above `me` in `o` can take the attack, by what
// each says (`able`, in Defense order). Pure.
bool above(const Order& o, Defense me, const bool (&able)[kDefenses], Defense* who = nullptr);

// The saved order. Any thread.
Order order();
// Moves the defense at place `i` one place up (step -1) or down (+1).
// Menu thread.
void move(int i, int step);
// "Dash", "Counterspell", "Hero ability".
const char* defense_name(Defense d);

// Whether a defense can take `d`, now or in time, said by the defense
// itself. Game thread.
using Able = bool (*)(const combat::threats::Danger& d, double now);
void provide(Defense d, Able able);
// Whether a defense ranked above `me` can take `d`: then `me` leaves it.
// Game thread.
bool above(Defense me, const combat::threats::Danger& d, double now, Defense* who = nullptr);

} // namespace gk::dodge
