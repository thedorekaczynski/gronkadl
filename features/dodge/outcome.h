#pragma once
// features/dodge/outcome - whether a dodge worked. Every press (the dash, an
// ability of yours) is followed until what it answered can no longer land,
// then one "[dodge] result" line is logged:
//   - hit: a damage report (k_EUserMsg_Damage) on you from that attacker and
//     that ability, or a state it applies (stunned, silenced, rooted...)
//     turning on in its landing window, or the hex form;
//   - clear: no hit observed and the requested defense was seen in time;
//   - unconfirmed: no hit observed but the defense was not established;
// with what the press did: the dash seen going, or the cover (invulnerable,
// out of game) seen on you, how long after the press and for how long.
// Times are the local clock (World::clock); a report arrives the client's
// lead after the server sent it, so the window is that much longer.
#include "features/combat/threats.h"
#include <cstdint>

namespace gk::dodge::outcome {

struct Watch {
    bool used = false;
    bool dash = false;
    int attacker = -1;                 // the attacker's entity index
    uint32_t token = 0;                // the ability's (Threat::token); 0 for an unknown projectile
    uint16_t effects = 0;              // what it applies (game::threats::Effect)
    float pressed = 0;                 // clock at the press
    float lands = 0;                   // clock it was to land at
    float until = 0;                   // clock it could still land by, and the reports' delay
    char by[48] = "";                  // "Dash right", "Quantum Entanglement"
    char what[96] = "";                // "Billy's Chain Gang"
    // What was seen.
    int damage = 0, hits = 0;
    float hit_at = -1;                 // clock of the first report or state
    char state[40] = "";               // the state that showed, when one did
    bool went = false;                 // the dash: a dash showed
    float went_at = -1;
    float cover_on = -1, cover_off = -1;   // the cover seen on you
};

// A watch for `d`, pressed at `clock`: `delay` is how late reports come,
// `hold` how long the press's own effect lasts (a dash, a cover), so the
// watch sees it end.
Watch start(const combat::threats::Danger& d, int attacker_index, float clock, float delay, float hold, const char* by,
            const char* what, bool dash = false);
// A damage report on you. True when it belongs to the watch.
bool damage(Watch& w, int attacker_index, uint32_t ability, int amount, float clock);
// Your states now: `effects` are the Effect bits they show (a stun, a
// silence...), `cover` whether you are invulnerable or out of game, `dashing`
// whether a dash is under way.
void states(Watch& w, uint16_t effects, const char* first_name, bool cover, bool dashing, float clock);
// Whether the watch is over at `clock`.
inline bool over(const Watch& w, float clock) { return w.used && clock > w.until; }
// The result line, without the "[dodge] result: " prefix.
void verdict(const Watch& w, char* out, size_t n);

} // namespace gk::dodge::outcome
