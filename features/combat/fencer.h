#pragma once
// features/combat/fencer - Apollo's kit (hero code fencer) against the local
// player: when each hit lands, read from the cue the server sends every
// player (a particle) or, in a match this process hosts, from the ability's
// own state on the server. The models rest on the server's code
// (docs/dodge.md, Apollo) and their numbers on the data (game/threats.h,
// Fencer). Each is Prediction::Cued, and Counterspell answers it.
//
//   Disengaging Sigil  the mark the cast delay's start makes (hosted: the
//                      delay itself); the explosion the first tick past the
//                      delay, a sphere of SigilRadius placed along his view
//                      on that tick, so about kSigilAhead along his aim, or
//                      on the mark when he keeps it there.
//   Riposte            the dash particle as the counter-attack starts, aimed
//                      at you (hosted: the server's dash target, which names
//                      you before the dash); the hit when the dash, homing on
//                      your centre, closes to DashRadius.
//   Flawless Advance   the sword charge as the dash starts (hosted: the hold
//                      and the release); the stab along his aim at the
//                      release. The hold is his: the window ends on the
//                      forced release's stab (Place::Latest).
//   Itani Lo Sahn      the windup on him; the release can come the tick after
//                      the cast delay and then whenever he likes, so the
//                      window opens just before the earliest hit
//                      (Place::Earliest), while you stand in the dash's path.
#include "features/combat/threats.h"
#include <functional>

namespace gk::combat::fencer {

// Apollo as the command will find him.
struct Apollo {
    uint32_t handle = 0;
    V3 feet{}, eye{}, centre{};
    V3 aim{};          // unit, pitch included; zero when his angles don't read
};

// Ticks from a start to the first tick its test passes: `start + seconds <
// now` (strict: a cast delay, a settle) or `start + seconds <= now` (a hold's
// limits). Pure.
int ticks_past(float seconds, float tick, bool strict);

// Seconds to the hit from each phase's start, at `tick` seconds a tick, from
// the data's numbers. Pure.
float sigil_hit(float tick);                       // the cast delay's start
float lunge_dash(float tick);                      // the dash's start to the hold's
float lunge_release_hit(float tick, bool latest);  // the release: the shortest attack dash, or the upgraded one
float lunge_hold_hit(float tick, bool latest);     // the hold's start: the shortest hold, or the forced release
float ult_release(float tick);                     // the windup's start to the earliest release

// How far along his aim the sigil's centre sits from his eye: the server
// places it 300 units from his camera, which isn't sent; recorded matches put
// it a median 192 units ahead of his feet. kSigilSlack covers the spread
// (p10 108, p90 204) and his aim moving in the ticks left; kSigilDrift how far
// the centre goes from the mark (median 160 units).
constexpr float kSigilAhead = 200, kSigilSlack = 60, kSigilDrift = 100;
// Degrees off Riposte's dash direction a target may be: the direction is
// the server's line to the target's centre, which the client sees a little
// later and from a little elsewhere.
constexpr float kRiposteAim = 12;

// The models, each against one victim; times in seconds from the command's
// run. Pure.
//
// The sigil exploding `left` seconds from now; `mark` where the delay's
// start placed it (null when not seen).
bool sigil(const Apollo& a, const V3* mark, float left, float tick, const threats::Victim& v, threats::Danger& out);
// Riposte's dash starting `start` seconds from now (negative: started), on
// the victim when `targeted` (the server's target), else when `dir` (the
// dash's direction from the particle) points at the victim's centre closer
// than at any of `mates` (teammates' centres).
bool riposte(const Apollo& a, const V3* dir, float start, float tick, bool targeted, const V3* mates, int n_mates,
             const threats::Victim& v, threats::Danger& out);
// A stab landing from `earliest` to `latest`, the window placed by `place`;
// on the victim when the stab's sweep along his aim reaches them.
bool lunge(const Apollo& a, float earliest, float latest, threats::Place place, const threats::Victim& v,
           threats::Danger& out);
// Itani Lo Sahn released at the earliest `release` seconds from now: on the
// victim in front of him within DashRange and DashRadius of the dash's line,
// in sight of it (`trace`, null: taken as clear).
bool ultimate(const Apollo& a, float release, float tick, threats::Trace trace, const threats::Victim& v,
              threats::Danger& out);

// Game thread: the attacks of every enemy Apollo in `w` on `me`. `seen_age`:
// how much older than the command's run what the client sees is.
void scan(const game::World& w, const threats::Victim& me, float seen_age, float tick,
          const std::function<void(const threats::Danger&)>& add);

} // namespace gk::combat::fencer
