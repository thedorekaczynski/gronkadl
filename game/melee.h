// game/melee.h - heroes' melee and Puddle Punch, read from the match's server
// (game/server), and our own parry, read from the client.
//
// Every hero's melee is a CCitadel_Ability_HoldMelee; the hero's VData sets
// its attacks. The server runs it as a state machine (EMeleeHold_AttackState):
//   Charging       the button is held. Released by
//                  m_flLightAttackMaxHoldTime (0.2 s, the code's default): a
//                  light attack, triggered on the release's own tick with no
//                  dash. Held to m_flHeavyAttackRequiredHoldTime (over the
//                  charge-speed modifier): a heavy one, in the air a heavy
//                  air one, while sliding a slide one.
//   *Dashing       the heavy's dash. It triggers once the ability's time less
//                  m_flStateStartTime is past the attack's timeout (its
//                  movement curve's domain end, 0.4 s), or earlier on
//                  contact: past m_flMinDashTime since m_flDashStartTime with
//                  an enemy within m_flCollisionDistance.
//   Attacking      triggered: each victim it chose is queued as a pending
//                  hit, dealt at its deadline.
// A pending hit's deadline is the trigger plus a delay the server sets per
// victim, from the victim's own connection: its latency, a tick, its queued
// commands and its interpolation, at most citadel_melee_hit_delay_max_time
// (0.16 s); none for a bot. Each tick the server tries a pending victim's
// parry before dealing any damage: a parry active at any tick before the
// deadline blocks it.
//
// The client is sent none of the melee ability's state for another player
// (it is owner-only); the attacker's position, velocity and predicted
// modifier states it does have (features/parry/light reads a press there).
//
// Game thread (reads only, guarded).
#pragma once
#include "core/base.h"
#include "game/enums.h"
#include <cstdint>

namespace gk::game::melee {

// The game's enumerators, by name.
namespace state {
inline enums::Value charging{"EAttackState_", "Charging", 1};
inline enums::Value ground_dash{"EAttackState_", "GroundDashing", 2};
inline enums::Value air_dash{"EAttackState_", "AirDashing", 3};
inline enums::Value attacking{"EAttackState_", "Attacking", 4};
inline enums::Value slide_dash{"EAttackState_", "SlideDashing", 5};
} // namespace state
namespace type {
inline enums::Value light{"EAttackType_", "Light", 1};
inline enums::Value heavy{"EAttackType_", "Heavy", 2};
inline enums::Value heavy_air{"EAttackType_", "HeavyAir", 3};
inline enums::Value slide{"EAttackType_", "Slide", 4};
} // namespace type
namespace punch_state {
inline enums::Value enemy_telegraph{"ETelepunchState_", "EnemyPortalTelegraph", 1};
inline enums::Value self_telegraph{"ETelepunchState_", "SelfPortalTelegraph", 2};
inline enums::Value windup{"ETelepunchState_", "Windup", 3};
inline enums::Value attack{"ETelepunchState_", "Attack", 4};
} // namespace punch_state

enum class Phase : uint8_t { None, Charging, Dashing, Attacking };
enum class Kind : uint8_t { None, Light, Heavy, HeavyAir, Slide };
const char* phase_name(Phase p);
const char* kind_name(Kind k);

// The AttackData_t of the attack under way (its hero's VData).
struct Attack {
    bool known = false;
    bool heavy = false;
    bool parryable = false;       // m_bCanBeParried
    bool only_parrier = false;    // m_bParryOnlyBlocksParrier
    bool stuns = false;           // m_bParryStunsAttacker
    bool wait_ground = false;     // m_bWaitForGroundToTrigger: the timeout waits for landing
    float timeout = 0;            // seconds after the state's start it triggers by
    float cone = 0;               // m_flTraceConeHalfWidth
};

// A hit the server chose and hasn't dealt.
struct Pending {
    uint32_t victim = 0;          // the victim's handle
    float deadline = 0;           // server time
    bool parryable = false;
};

struct Swing {
    bool known = false;           // read from the server
    uint32_t pawn = 0;            // the attacker's handle
    Phase phase = Phase::None;
    Kind kind = Kind::None;
    float now = 0;                // the server's ability clock when read
    float state_start = 0, dash_start = 0;
    Attack attack;
    float min_dash = 0;           // m_flMinDashTime
    float collision = 0;          // m_flCollisionDistance
    float heavy_hold = 0;         // m_flHeavyAttackRequiredHoldTime, before the charge-speed modifier
    float light_max_hold = 0;     // m_flLightAttackMaxHoldTime
    float reach = 0;              // MeleeAttackLength, units (the VData's base)
    float half_angle = 0;         // MeleeHalfAngle, degrees (the VData's base)
    V3 facing{};                  // the server pawn's eye angles (pitch, yaw, roll)
    V3 dash_dir{};                // air launch or ground goal, independent of strike facing
    int pending = 0;              // hits queued now (the first kMaxPending kept)
    static constexpr int kMaxPending = 8;
    Pending hits[kMaxPending];
};

// The melee of hero pawn `pawn` (the client's entity; its ability handles
// come from the client, the ability itself from the server). False when
// there is no server, the pawn has no melee, or a field didn't read.
bool swing(uintptr_t pawn, Swing& out);

// Puddle Punch: Viscous's punch through a portal, from its state machine
// (ETelepunchState: the portal telegraphs, windup, attack).
struct Punch {
    bool known = false;
    uint32_t pawn = 0;
    int state = 0;                // ETelepunchState_ value; 0 none
    float now = 0;                // server time when read
    float next = 0;               // m_flNextStateTime
    V3 at{};                      // m_vecTeleportPosition: where the punch comes out
    V3 normal{0, 0, 1};           // the surface normal pointing out of the portal
    float telegraph = 0, self_telegraph = 0, windup = 0, attack = 0;   // the VData's phase lengths
    float radius = 0, half_height = 0;             // Radius, PunchHalfHeight (the VData's base), units
    // Telegraphing, winding up or attacking.
    bool coming() const { return known && state > 0 && state <= punch_state::attack; }
    // The hit and parry check run once, on entry into Attack.
    bool winding_up() const { return known && state == punch_state::windup && next > now; }
};
bool punch(uintptr_t pawn, Punch& out);

// Our own parry, from the client (its fields go to every client).
struct Parry {
    bool known = false;
    uintptr_t entity = 0;
    float start = 0;              // m_flParryStartTime (game time)
    float active = 0;             // the ability's active time or the VData default
    float cooldown_end = 0;       // m_flCooldownEnd
    float success_end = 0;        // m_flParrySuccessEndTime: a block's time plus 0.3 s; 0 unread
};
bool parry(uintptr_t local_pawn, Parry& out);

} // namespace gk::game::melee
