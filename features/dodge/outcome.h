#pragma once
// features/dodge/outcome - whether a dodge worked. Every press (the dash, an
// ability of yours) is followed until what it answered can no longer land,
// then one "[dodge] result" line is logged:
//   - failed: health or barrier damage reported on you from the same
//     attacker and ability;
//   - clear: no hit observed and the requested defense was seen in time;
//   - unconfirmed: an unattributed disable, unknown shot or unseen defense;
// with what the press did: the dash seen going, or the cover (invulnerable,
// out of game) seen on you, how long after the press and for how long.
// Times are monotonic client seconds. A report arrives the client's
// lead after the server sent it, so the window is that much longer.
#include "features/combat/threats.h"
#include <cstdint>

namespace gk::dodge::outcome {

struct Watch {
    bool used = false;
    bool dash = false;
    int attacker = -1;                 // the attacker's entity index
    uint32_t token = 0;                // the ability's (Threat::token); 0 for an unknown projectile
    uint32_t source = 0;
    uint16_t effects = 0;              // what it applies (game::threats::Effect)
    float pressed = 0;                 // clock at the press
    float lands = 0;                   // clock it was to land at
    // The round trip at the press: a report of the landing reaches us that
    // much after `lands` (the press goes up to the server, the report down).
    float trip = 0;
    float until = 0;                   // clock it could still land by, and the reports' delay
    char by[48] = "";                  // "Dash right", "Quantum Entanglement"
    char what[96] = "";                // "Billy's Chain Gang"
    // What was seen.
    int damage = 0, hits = 0;
    float absorbed = 0;
    float hit_at = -1;                 // clock of the first matched report
    char state[40] = "";               // the state that showed, when one did
    bool went = false;                 // the dash: a dash showed
    float went_at = -1;
    float yaw = 0;                     // camera at the press
    V3 first{};                        // feet on the first dashing sample
    bool have_first = false;
    int way = -1;                      // measured travel, never the requested keys
    float cover_on = -1, cover_off = -1;   // the cover seen on you
};

// A watch for `d`, pressed at `clock`: `delay` is how late reports come,
// `hold` how long the press's own effect lasts (a dash, a cover), so the
// watch sees it end.
Watch start(const combat::threats::Danger& d, int attacker_index, float clock, float delay, float hold, const char* by,
            const char* what, bool dash = false, float yaw = 0);
// A damage report on you. True when it belongs to the watch.
bool damage(Watch& w, int attacker_index, uint32_t ability, int amount, float clock, float absorbed = 0);
// Your states now: `effects` are the Effect bits they show (a stun, a
// silence...), `cover` whether you are invulnerable or out of game, `dashing`
// whether a dash is under way.
void states(Watch& w, uint16_t effects, const char* first_name, bool cover, bool dashing, float clock);
// Sample only while a dash is observed. Short or missing motion stays unnamed.
void motion(Watch& w, V3 feet, float clock);
// Whether the watch is over at `clock`.
inline bool over(const Watch& w, float clock) { return w.used && clock > w.until; }
enum class Result { Failed, Clear, Unconfirmed };
Result result(const Watch& w);
// The result line, without the "[dodge] result: " prefix.
void verdict(const Watch& w, char* out, size_t n);

} // namespace gk::dodge::outcome
