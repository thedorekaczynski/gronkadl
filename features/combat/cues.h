#pragma once
// features/combat/cues - enemy abilities aimed at a hero, read from the
// particles the server creates (game/particles).
//
// A cast on one hero shows a particle that carries both heroes: the caster
// on one slot, the hero it is used on on another (the particle's entity,
// its modifier owner, or a control point attached to an entity just after
// it is created). In recorded matches the slots are fixed per particle:
// Warden's Lockdown cast has the caster on its entity and the target on
// control points 2 and 3, Sticky Bomb's and Static Charge's the target on
// control point 1, Psychic Lift's the target as its entity. So one rule
// covers them all, with no table of slots: a particle the game's data names
// as an ability's, involving an enemy hero who holds that ability and one
// other hero, is that ability aimed at the other hero.
//
// It says who and when the particle came, not when the ability lands: that
// stays with each ability's own model (combat/threats). A particle that
// involves only its caster (Death Slam's cast shown to the enemy team) is
// a cue with no target.
#include "game/particles.h"
#include "game/world.h"
#include <cstdint>

namespace gk::combat::cues {

struct Cue {
    double time = 0;                          // when the particle was created (core/clock)
    uint64_t name = 0;
    const game::particles::Named* row = nullptr;   // the row naming it for the caster's ability
    uint32_t caster = 0;                      // the enemy hero's pawn handle
    uint32_t target = 0;                      // the other hero it involves; 0 for none
    bool you = false;                         // the target is the local player
    bool ended = false;                       // destroyed or released since
};

// One particle against the heroes: the enemy hero holding the ability a row
// names and involved in the particle, and the one other hero it involves
// (the local player `me`, or one in `heroes`). False when no row's ability
// is held by an involved enemy hero, or when it involves two others. Pure.
bool read(const game::particles::Particle& p, const game::Hero* heroes, int n, uint32_t me, Cue& out);

// Recorded Death Slam phases for diagnostics. A lock is no guarantee of a grab.
const char* slam_phase(const game::particles::Particle& p, const Cue& c);

// The cues from particles created in the last `within` seconds before
// `now`, newest first. Any thread with its own world.
int recent(const game::World& w, Cue* out, int max, double now, double within);

// The newest active cue in the last `within` seconds of enemy `caster`'s ability
// `token` aimed at the local player; false when none.
bool aimed_at_you(const game::World& w, uint32_t caster, uint32_t token, double now, double within, Cue& out);

} // namespace gk::combat::cues
