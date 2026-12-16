#pragma once
// features/combat/counter - when to press an ability that protects you for a
// while (Stone Form's invulnerability) against the enemy abilities and items
// coming at you (features/combat/threats).
//
// A counter covers you from `starts` seconds after the press for `lasts`
// seconds. Against one danger it is pressed when:
//   - invulnerability stops it (Danger::stoppable) and the caller wants it
//     (Wants: a rule, then each ability or item set apart from the rule);
//   - it can't land before the cover starts (earliest >= starts - one tick);
//   - it lands within `early` seconds after the cover would start, so the
//     cover isn't spent long before the hit;
//   - the cover holds until it can't land any more (latest), less a lock-on's
//     grace (no fresh lock can fill in what's left).
// The soonest such danger is the one answered. Pure.
#include "features/combat/threats.h"

namespace gk::combat::counter {

struct Cover {
    float starts = 0;    // seconds after the press the protection is on
    float lasts = 0;     // seconds it stays on from then
};

// Which dangers count, beyond being stoppable.
enum class Against : uint8_t {
    Ultimates,           // enemy ultimates
    Disables,            // anything that stuns, sleeps, lifts, pulls, roots, hexes or restricts you
    Everything,          // any ability or item invulnerability stops
};

// The rule, then each one set apart from it by the token of its name
// (game::threats::Threat::token): `on` counts whatever the rule says, `off`
// never does.
struct Wants {
    Against rule = Against::Disables;
    const uint32_t* on = nullptr;
    int n_on = 0;
    const uint32_t* off = nullptr;
    int n_off = 0;
};

// Whether invulnerability can stop `t` at all: it reaches enemy heroes and
// nothing of it goes through (PENETRATE_INVULNERABLE, IGNORE_INVULNERABLE).
bool stoppable(const game::threats::Threat& t);
// Whether the rule alone counts `t`.
bool by_rule(const game::threats::Threat& t, Against a);
// Whether `w` counts `t`: stoppable, then its pick, else the rule.
bool wanted(const game::threats::Threat& t, const Wants& w);
bool wanted(const threats::Danger& d, const Wants& w);

// The danger to answer by pressing now, or -1.
int decide(const threats::Danger* d, int n, const Cover& c, float early, const Wants& w);
inline int decide(const threats::Danger* d, int n, const Cover& c, float early, Against a) {
    return decide(d, n, c, early, Wants{a});
}

} // namespace gk::combat::counter
