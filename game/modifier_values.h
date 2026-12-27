#pragma once
// game/modifier_values - two modifier values a hit depends on, each summed
// by the game's own code over every modifier that provides it (items,
// abilities, auras and upgrades alike):
//   - the attacker's MODIFIER_VALUE_ALL_DAMAGE_MULTIPLIER, and
//   - the target's MODIFIER_VALUE_ALL_DAMAGE_TAKEN_REDUCTION.
//
// The server's damage code (server.dll, the target's OnTakeDamage) asks
// both on a stat context of its own: a header, then a modifier part that
// the sums get. It fills that part from the hit's CTakeDamageInfo with the
// same filler the client has (layout.h, kFillStart): the attacker's handle
// at +0, the handle of the ability that hit (m_hAbility) at +4, the target's
// handle at +8, the damage as it stands (m_flDamage) at +0x10, the damage
// info itself at +0x28; then it writes its attacker's handle to +0 again.
//   - Unless the hit's outgoing scale was applied already
//     (m_bOutgoingDamageScaleApplied), it has no damage, or it is pure
//     damage that skips amplification, the ability's id goes to +0xC and the
//     damage is multiplied by GetAllDamageMultiplier over the attacker's
//     modifiers. Spirit damage is amplified next.
//   - A second context is filled the same way, the damage now multiplied and
//     amplified, +0xC left 0. The target's damage taken increases, the
//     resist and the barrier follow. Damage left past the barrier is
//     multiplied by 2 minus the sum of the target's
//     ALL_DAMAGE_TAKEN_REDUCTION on that context: with nothing providing it,
//     the sum is 1 and the hit stays whole.
// Both sums hand the modifier part to every provider's getter, and hash +0,
// +4, +8, +0xC and +0x14 into their cache's key: a provider may answer per
// ability or per target. Drifter's innate, for one, provides
// ALL_DAMAGE_MULTIPLIER (AmpDamagePercent) next to a low-health threshold
// (LowHealthThreshold) in its VData.
//
// The client holds the same code: the modifier values are registered by the
// shared modifier code (each modifier's VData names the properties it
// provides, read for the modifier's own ability), summed by the same
// functions, and its GetAllDamageMultiplier is the server's: it hands the
// sum the context's modifier part, the server's twin hands it the part
// directly, the same call. The client reads ALL_DAMAGE_TAKEN_REDUCTION in
// one place, through the sum the server uses for it and the same 2 - x, on a
// part its filler fills from a damage info. Both are found by shape
// (game/layout.h) and called here on the context the client's stat code
// builds for the attacker (properties::context: the attacker's handle, the
// ability's id for the multiplier, 0 for the reduction as the server leaves
// it), with the ability's handle, the target's handle and the damage written
// where the filler writes them, each slot read from the filler's code. What
// the server's part has and these don't: the damage info at +0x28, null
// here. A getter that reads the hit's own details gets none. The sums
// consider their cache only with +0x28 null, and serve it only when the key
// hashes to one fixed value.
//
// How the sums combine, from that code, each percent p taken as p / 100:
//   ALL_DAMAGE_MULTIPLIER       penalties multiply (-30 alone is 0.70, -30
//                               and -25 0.525); a bonus adds to that (+20
//                               with -30 is 0.90), bonuses under 100
//                               combining as 1 - (1 - a)(1 - b).
//   ALL_DAMAGE_TAKEN_REDUCTION  what is left multiplies: 65 leaves 0.35, 15
//                               0.85, both 0.2975.
// The client counts the modifiers it holds for a unit: for another hero,
// what it is sent of theirs. For a predicted owner (your own pawn's
// modifier property, m_bPredictedOwner, not networked), both sums count a
// modifier only when a virtual of it agrees, for the value numbers whose
// bit is set in a table the client fills from a fixed list in its code.
// That list holds neither value's number, so the check refuses nothing; it
// stays so that a list that does makes the value unknown, not a guess. The
// server's sums hold the same test; whether the server answers it the same
// way isn't established.
#include "core/mem.h"
#include "game/enums.h"
#include <cstdint>

namespace gk::game::modifier_values {

inline enums::Value all_damage_multiplier{"MODIFIER_VALUE_", "ALL_DAMAGE_MULTIPLIER", 25};
inline enums::Value all_damage_taken_reduction{"MODIFIER_VALUE_", "ALL_DAMAGE_TAKEN_REDUCTION", 44};

// The schema's offsets the found code is checked against.
struct Offsets {
    int predicted_owner = 0;   // CModifierProperty::m_bPredictedOwner
    int attacker = 0;          // CTakeDamageInfo::m_hAttacker
    int ability = 0;           // CTakeDamageInfo::m_hAbility
    int damage = 0;            // CTakeDamageInfo::m_flDamage
    int identity = 0;          // CEntityInstance::m_pEntity
};

// The search itself, over any image (the tests run it on the installed
// client.dll mapped as data), given the two values' numbers in the enum.
// Every read the calls rely on is checked in the found code: the arguments,
// the 100 each value is divided by, the answer's layout and size, 1.0 for no
// answer, the 2 - x, the predicted owner's filter in both sums, and where
// the filler puts each part of a hit.
struct Found {
    uintptr_t multiplier = 0;   // GetAllDamageMultiplier: float (modifier property, stat context)
    uintptr_t sum = 0;          // the sum the client reads ALL_DAMAGE_TAKEN_REDUCTION with
    uintptr_t filler = 0;       // what fills a modifier part from a damage info
    int params = 0;             // the modifier part of a stat context, from its start
    int ability = 0, target = 0, damage = 0;   // their slots in the modifier part
    float divisor = 0;          // each provider's value / this (100: percents)
    uintptr_t holder = 0;       // the global holding the filter's table
    int table = 0;              // the table's bits, from what the holder points to
    char why[320] = "";
    explicit operator bool() const { return multiplier && sum && filler && holder; }
};
Found locate(mem::Module image, int multiplier_value, int reduction_value, const Offsets& offsets);

// Worker, once client.dll and the enums are in: locate, then use it.
void find(mem::Module client);
bool searched();
bool ready();
// Where they were found, or why not. Stable text.
const char* status();

// What an ALL_DAMAGE_TAKEN_REDUCTION sum leaves of a hit: 2 - the sum, 1
// when the sum gave no answer (its type 0), never below 0; -1 (unknown) for
// an answer that isn't a float. Pure.
float left_after(int type, float sum);

// A hit, as the server's damage code describes it to both sums.
struct Hit {
    uintptr_t attacker = 0;   // pawn: its handle; its modifiers for the multiplier
    uintptr_t ability = 0;    // the ability entity that deals it (0: none): its handle
    uint32_t id = 0;          // its id (properties::ability_id; 0: none), for the multiplier
    uintptr_t target = 0;     // pawn hit (0: none): its handle; its modifiers for the reduction
};
// How a read went.
enum class Read : uint8_t {
    Ok,           // `out` holds the value
    NotFound,     // the game's code for it wasn't found (status() says why)
    Unreadable,   // an entity, its modifiers, the prediction flag or the game's answer
    Filtered,     // the client's sum may pass over a provider for your pawn's prediction
};

// Whether the client's sums may pass over providers of value `value` on the
// modifier property `mods`: Filtered for a predicted owner (m_bPredictedOwner
// at `owner`) whose bit for the value is set in the filter's table (`table`
// bytes into what `holder` points to), Ok when every provider counts,
// Unreadable when the flag or the table can't be read. Any thread.
Read filter_of(uintptr_t mods, int value, int owner, uintptr_t holder, int table);

// The attacker's ALL_DAMAGE_MULTIPLIER for `hit`: what the server multiplies
// it by first. `damage`: the hit's damage at that point, the part's +0x10.
// Game thread: the game's own code runs on it.
Read damage_multiplier(const Hit& hit, float damage, float& out);
// What the target's ALL_DAMAGE_TAKEN_REDUCTION leaves of `hit` past the
// barrier: 1 with none, less with reductions. `damage`: the hit after the
// multiplier and the spirit amplification, the part's +0x10. Game thread.
Read damage_left(const Hit& hit, float damage, float& out);

} // namespace gk::game::modifier_values
