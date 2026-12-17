// game/abilities.h - the abilities a pawn holds right now, read live from
// its ability component (C_CitadelPlayerPawn::m_CCitadelAbilityComponent ->
// m_vecAbilities, a networked vector of handles).
//
// What sits in a slot is read, never assumed from the kit: Silver's werewolf
// abilities while Lycan Curse lasts, the ultimate Sinclair copied. Each is
// identified by its class ("CCitadel_Ability_Tengu_StoneForm"), which the
// game names itself.
//
// Reads only, any thread; the entities can go between calls, so callers on
// the game's thread read what they need in the same call.
#pragma once
#include <cstdint>

namespace gk::game::kit { struct Ability; }

namespace gk::game::abilities {

constexpr int kMax = 32;

struct Held {
    uint32_t handle = 0;
    uintptr_t entity = 0;
    char cls[64]{};         // the entity's class name (game/entities), "" when unknown
    char name[64]{};        // its designer name, the ability's own ("ability_sleep_dagger"): game/kit's id
};

// The abilities `pawn` holds, up to `max`; 0 when the vector can't be read.
// Only those the client has an entity for.
int list(uintptr_t pawn, Held* out, int max);
// Every handle in the vector, entity or not (another player's: the server
// has them, game/server); 0 when the vector can't be read.
int handles(uintptr_t pawn, uint32_t (&out)[64]);

// The ability of class `cls` (exact) that `pawn` holds, or 0.
uintptr_t find(uintptr_t pawn, const char* cls);

// A signature slot (ESlot_Signature_1..4) as the game has it now: what sits
// there (Silver's werewolf kit, a copied ultimate) and its cooldown.
//
// The server sends a player's ability entities to that player (and a few,
// like the slide, to everyone): another player's are mostly handles with
// nothing behind them. So for most heroes only the ultimate's cooldown is
// known, from the controller's player data (the game's top bar shows it the
// same way); the world fills `kit` from the hero's kit where no entity is.
struct Slot {
    bool known = false;                         // the cooldown below was read
    bool locked = false;                        // the ultimate isn't trained yet
    const kit::Ability* kit = nullptr;          // what sits there; null when nothing says
    uintptr_t entity = 0;                       // the ability entity, when the client has it
    uint32_t handle = 0;
    float cooldown_start = 0, cooldown_end = 0; // game time (m_flSimulationTime's clock)
    bool cooling = false;
    int charges = -1;                           // m_iRemainingCharges, 0 too for an ability without charges; -1 unread
    int8_t tiers = -1;                          // upgrade tiers bought, 0-3 (properties::upgrade_tiers); -1 unread
    // Seconds left at game time `clock`; 0 when ready.
    float remaining(float clock) const { return cooling && cooldown_end > clock ? cooldown_end - clock : 0; }
    // 0 just cast .. 1 ready.
    float progress(float clock) const {
        const float span = cooldown_end - cooldown_start;
        return !cooling || span <= 0 ? 1 : clock <= cooldown_start ? 0 : clock >= cooldown_end ? 1 : (clock - cooldown_start) / span;
    }
};
// The pawn's four signature slots, from the ability entities the client has.
// A slot two abilities claim is left unknown rather than guessed.
// False when the vector is unreadable. Each designer name is read once per
// ability (a per-thread cache).
bool signature(uintptr_t pawn, Slot out[4]);

// The ultimate from the controller's PlayerDataGlobal_t, which the server
// sends for every player: fills `ult` unless it's known already.
void ultimate(uintptr_t controller, Slot& ult);

} // namespace gk::game::abilities
