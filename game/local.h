// game/local.h - the local player: our controller and the pawn it plays.
//
// Found by walking every entity once: the class
// first (a PlayerController), then the flags (m_bIsLocalPlayerController set,
// not the SourceTV relay), then a pawn that looks alive. The controller's
// handle is kept and re-checked every tick; a stale one starts a new search.
//
// The pawn is m_hHeroPawn first: on a Deadlock hero controller m_hPawn is
// often null (measured in a real match; the sandbox happened to fill it).
//
// A pawn counts as stable after a few ticks of being the same pawn: a pawn
// can look plausible before its scene node has settled.
#pragma once
#include "core/base.h"
#include <cstdint>

namespace gk::game::local {

struct State {
    uintptr_t controller = 0, pawn = 0;
    uint32_t controller_handle = 0, pawn_handle = 0;
    bool stable = false;    // the same pawn for kStableTicks ticks
};
constexpr int kStableTicks = 3;

// Worker. Returns true when the pawn changed (spawn, respawn, hero swap, lost).
bool tick();
const State& get();
void forget();

// Diagnostics for the Developer page: what the last search saw.
struct Search { int slots, controllers, local, rejected; };
Search last_search();

// A pawn with a vtable and either sane health or a settled scene node.
bool plausible_pawn(uintptr_t pawn);
// A controller's pawn: m_hHeroPawn, else m_hPawn.
uintptr_t pawn_of(uintptr_t controller);

} // namespace gk::game::local
