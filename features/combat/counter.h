#pragma once
// features/combat/counter - when to press an ability that protects you for a
// while (Stone Form's invulnerability) against the enemy abilities and items
// coming at you (features/combat/threats).
//
// A counter covers you from `starts` seconds after the press for `lasts`
// seconds. Against one danger it is pressed when:
//   - invulnerability stops it (Danger::stoppable) and the caller wants it
//     (Wants: what counts by default, then each ability or item the user
//     set apart from that);
//   - it can't land before the cover starts (earliest >= starts);
//   - it lands within `early` seconds after the cover would start, so the
//     cover isn't spent long before the hit;
//   - the cover holds until it can't land any more (latest), less a lock-on's
//     grace (no fresh lock can fill in what's left).
// The soonest such danger is the one answered. Pure.
#include "features/combat/threats.h"

namespace gk::combat::counter {

// What a cover makes you, by the server's own checks:
//   - INVULNERABLE: damage is zeroed (the damage gate), every new enemy
//     debuff is refused (the modifier's prevent check), the unit filter
//     drops you, and a homing projectile reaching you is spent with no
//     effect; not against an ability with PENETRATE_INVULNERABLE or a
//     modifier with IGNORE_INVULNERABLE (stoppable).
//   - UNSTOPPABLE: refuses a new debuff modifier that stuns, roots
//     (IMMOBILIZED), puts to sleep, restricts commands, chains, or locks
//     movement input or movement abilities, or that moves you (a lift or a
//     pull: a check on the modifier's motion, read as such). The whole
//     modifier is refused, whatever else it carries (Telekinesis' lift has
//     its silence too). A modifier that only silences, disarms, hexes,
//     slows or locks the dash still lands (Cursed Relic, the rabbit hex),
//     and so does the damage.
//   - OUT_OF_GAME: the unit filter drops you before any other test, so not
//     even an ability that goes through invulnerability can pick or touch
//     you. Bullets don't go through the unit filter: only with
//     INVULNERABLE beside it is it a full cover.
namespace Grant {
enum : uint8_t {
    Invulnerable = 1,
    Unstoppable = 2,
    OutOfGame = 4,
};
}

struct Cover {
    float starts = 0;    // seconds after the press the protection is on
    float lasts = 0;     // seconds it stays on from then
    uint8_t grants = Grant::Invulnerable;
};

// Which dangers count by default, beyond being stoppable: bits.
namespace Against {
enum : uint8_t {
    Ultimates = 1,       // enemy ultimates
    Disables = 2,        // anything that stuns, sleeps, silences, lifts, pulls, roots, hexes or locks on
    TrackedItems = 8,    // items that follow a target
    Everything = 4,      // any ability or item invulnerability stops
    Delayed = 16,        // a bomb on a timer, a blast or Stake where it lands, or a hit timed from its cue
};
}

// The default, then each one set apart from it by the token of its name
// (game::threats::Threat::token): `on` counts whatever the default says,
// `off` never does.
struct Wants {
    uint8_t rule = Against::Ultimates | Against::Disables;
    const uint32_t* on = nullptr;
    int n_on = 0;
    const uint32_t* off = nullptr;
    int n_off = 0;
};

// Whether invulnerability can stop `t` at all: it reaches enemy heroes and
// nothing of it goes through (PENETRATE_INVULNERABLE, IGNORE_INVULNERABLE).
bool stoppable(const game::threats::Threat& t);
// Whether a cover granting `grants` (Grant bits) stops `t`: invulnerability
// whatever is stoppable; unstoppable the stoppable ones whose disable it
// refuses (unstoppable_stops), the damage still landing.
bool stops(const game::threats::Threat& t, uint8_t grants);
// Whether UNSTOPPABLE refuses what `t` applies: it applies a state on that
// list (a stun, sleep, root, command lock, lift or pull). The table joins
// an ability's modifiers, so a silence on a modifier of its own beside the
// stun isn't told apart. Pure.
bool unstoppable_stops(const game::threats::Threat& t);
// Whether the default alone counts `t`.
bool by_rule(const game::threats::Threat& t, uint8_t rule);
// Whether `w` counts `t` against a cover granting `grants`: stopped by it,
// then its pick, else the rule.
bool wanted(const game::threats::Threat& t, const Wants& w, uint8_t grants = Grant::Invulnerable);
bool wanted(const threats::Danger& d, const Wants& w, uint8_t grants = Grant::Invulnerable);

// Whether pressing in time answers `x`: every condition above but the last
// (how soon it lands), so a press can still wait for it.
bool covers(const threats::Danger& x, const Cover& c, const Wants& w);
// The danger to answer by pressing now, or -1.
int decide(const threats::Danger* d, int n, const Cover& c, float early, const Wants& w);
inline int decide(const threats::Danger* d, int n, const Cover& c, float early, uint8_t rule) {
    return decide(d, n, c, early, Wants{rule});
}

} // namespace gk::combat::counter
