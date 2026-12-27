#pragma once
// game/souls - each hero's unsecured souls (the game's "Haunted Souls") and
// what a kill on them drops in a soul bag.
//
// Souls from jungle troopers and their orbs, breakables, world pickups and
// soul bags come in unsecured: they count in the hero's balance (m_iGold),
// and the pawn's currency slot EDeathPenaltyGold says how many of them are
// still unsecured. A part of them secures every second. A death drops
// min(balance, unsecured) and clears them; a soul bag spawns only when that
// is more than the bag minimum (kDropMin + kDropPerMinute x whole match
// minutes) and holds exactly that.
//
// Who is sent the amount:
//   - the pawn's m_nCurrencies goes only to its own player and those
//     watching them: the local hero's is read there, and another hero's,
//     which reads 0 on this client, never is;
//   - every hero holding any wears the carry particle (kCarryParticle), which
//     the server sends to every player with no visibility test; it sets the
//     particle's control point 1 to the pile remapped from kPileLo..kPileHi
//     to kPointLo..kPointHi, clamped, each time the pile changes. Exact below
//     kPileHi, "at least" there.
// The server destroys the particle when the pile runs out, and while the
// hero is obscured or invisible to enemies; after a destroy the pile is
// unknown until the particle is made again. A particle made before this
// loaded can't be tied to its hero: unknown until its next one.
//
// tools/souls.py writes the game's numbers (game/souls.generated.h); its
// --check says when an update changed them.
#include <cstdint>

namespace gk::game::particles { struct Update; }

namespace gk::game::souls {

enum class Known : uint8_t { No, Exact, AtLeast };
struct Pile {
    Known known = Known::No;
    int souls = 0;
    bool operator==(const Pile&) const = default;
};

// ---- pure ----

// The pile the carry particle's control point 1 stands for at `x`; unknown
// outside the server's range.
Pile from_point(float x);
// The souls a kill must drop more than for a soul bag to spawn, at `minutes`
// whole match minutes.
int bag_minimum(int minutes);
// What a kill drops in a soul bag: min(balance, pile), or Exact 0 when that
// is no more than the bag minimum (the souls are lost, no bag spawns).
// Unknown when the pile is, or the balance (below 0) or the minutes (below 0)
// aren't known. An AtLeast pile above the balance drops the balance.
Pile drop(Pile pile, int balance, int minutes);
// The sphere a soul bag is punched by, for the bag's scale.
float bag_radius(float scale);

// ---- read ----

// The pile the carry particle last showed for the pawn at entity index
// `entity` (the low 14 bits of its handle). Any thread.
Pile carried(int entity);
// The local hero's own pile, from its pawn (an entity's address). Unknown
// when the field or the currency doesn't resolve.
Pile own(uintptr_t pawn);

// One particle message (game/particles' on_update); the tests call it.
void apply(const particles::Update& u);
void clear();

struct Counts { int carried, known, made; };
Counts counts();

} // namespace gk::game::souls
