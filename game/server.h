// game/server.h - the match's server, when it runs in this process.
//
// A match this game hosts (the sandbox, or a map loaded from the console,
// whoever plays in it) is a listen server: the game's server.dll runs beside the
// client, and its entities hold what the client is only partly sent. An
// enemy's melee (CCitadel_Ability_HoldMelee: its state, attack and times)
// reaches only its owner and observers: the client registers each of those
// fields under the network group LocalPlayerOwnerAndObserversExclusive. So
// it is read here, from the server's own entity.
//
// Found by shape, as the client's parts are (game/layout.h, "the match's
// server"): the entity system by the same signature as the client's, the
// ability clock and its globals from the clock function, the melee timeout
// field from the timeout test, and the pending-hit vector from the function
// that fills it. The server's offsets resolve from its own schema scope
// (schema::resolve_module). Before anything is read, the entity table is
// checked against the client: the server's identity at the local pawn's
// index must carry the client's handle for it, serial and all.
//
// Reads only. A match hosted elsewhere has no server.dll here: status()
// says so, and what needs the server stays off.
#pragma once
#include "core/base.h"
#include "core/mem.h"
#include <cstdint>

namespace gk::game::server {

// What an image holds, found by shape. Pure over memory: the running
// server, or the installed one mapped as data (the tests).
struct Shapes {
    uintptr_t entities = 0;     // &CGameEntitySystem*
    uintptr_t rules = 0;        // &CGameRules*
    uintptr_t globals = 0;      // &CGlobalVars*
    int now = -1;               // CGlobalVars: the current time
    int interval = -1;          // CGlobalVars: seconds a tick
    int timeout = -1;           // AttackData_t: when a dash triggers its attack by
    int timeout_state = -1;     // the m_flStateStartTime the timeout test reads
    int pending = -1;           // CCitadel_Ability_HoldMelee: the pending hits' vector
    int melee_view = -1;        // pawn: the command's view angles the melee aims by; -1 not found (optional)
    int cast_point = -1;        // ability: the point its cast was aimed at (layout.h kCastInfoSig); -1 not found (optional)
    uint32_t serial_mask = 0;   // the serial bits a handle keeps on the wire (every encoder agreeing)
    // Seconds a command's client tick may lie from the server's tick less
    // latency and still be what the rewind uses; -1 when its test isn't
    // found (the rest still works, the rewind's rules are unknown).
    float rewind_window = -1;
    const char* why = "";       // the first one not found
    bool ok() const {
        return entities && rules && globals && now >= 0 && interval >= 0 && timeout >= 0 && timeout_state >= 0 &&
               pending >= 0 && serial_mask;
    }
};
Shapes find(mem::Module image);

// A server handle against a client one: the same 15-bit index, and the
// server's serial cut to `serial_mask` equal to the client's. The server
// keeps a wider serial than it sends: its handle for an entity differs from
// the client's in the bits above the mask.
inline uint32_t network_handle(uint32_t handle, uint32_t serial_mask) {
    if (!serial_mask || handle == UINT32_MAX) return 0;
    return handle & (0x7FFFu | (serial_mask << 15));
}
inline bool same_handle(uint32_t server_handle, uint32_t client_handle, uint32_t serial_mask) {
    return serial_mask && (server_handle & 0x7FFF) == (client_handle & 0x7FFF) &&
           ((server_handle >> 15) & serial_mask) == (client_handle >> 15);
}

// Worker: server.dll, its shapes and offsets, and the entity table checked
// against `local_pawn` (the client's handle of the local pawn; 0 before
// there is one). Cheap once found; found again when server.dll goes or
// moves.
void refresh(uint32_t local_pawn);
bool ready();                // everything found and checked
// The rewind window (Shapes::rewind_window) read from server.dll's own code
// while it is loaded, whether or not this process hosts the match: the
// code is the same build's as the match server's. -1 when unknown. Any
// thread.
float rewind_window();
const char* status();        // what it's waiting for, or what failed
const Shapes& shapes();      // valid while ready()

// The server's entity for a client handle: the same index, and its serial
// cut to the bits the network carries (Shapes::serial_mask) the same; 0
// when not ready or the slot holds another. Any thread (guarded reads).
uintptr_t from_handle(uint32_t handle);
// Match the selected victim by index and serial. Missing information never confirms a target.
bool lift_targets(uint32_t ability, uint32_t victim);
bool projectile_targets(uint32_t projectile, uint32_t victim);
// Whether Rem's Naptime (`ability`, a client handle) holds `victim` in its
// gaze: the enemies its last channel tick found in the cone
// (m_vecTargetsInCone), the ones the channel's end puts to sleep. 1 yes, 0
// no, -1 unknown.
int gaze_holds(uint32_t ability, uint32_t victim);
// One of Apollo's abilities (`ability`, a client handle) on the match
// server: its state machine's state and when it began, on the ability
// clock (game/fields.h, riposte_state, lunge_state, ult_state). For Riposte
// also whether its dash target is `victim` and when its first deflection
// came (0: none). False when unknown, or the ability is none of the three.
struct Fencer {
    int state = -1;
    float start = 0;
    bool targets = false;
    float success = 0;
};
bool fencer(uint32_t ability, uint32_t victim, Fencer& out);
// The point an ability's cast was aimed at on the ground (`ability`, a
// client handle): set before its cast delay starts and kept until the next
// cast. False when unknown, unset, or not found in this build.
bool cast_point(uint32_t ability, V3& out);
// Check the slot against the owner and subclass. A missing client slot
// can still have one unique match on the server pawn.
uint32_t held_ability(uint32_t pawn, uint32_t slot, uint32_t token);
// Whether the item `token` that `pawn` (a client handle) holds is off
// cooldown on the server: 1 ready, 0 cooling or paused, -1 unknown (no
// server in this process, the item not found once, a time unreadable).
// The client isn't sent most of an enemy's item entities: this is where
// their cooldowns are. Any thread (guarded reads).
int item_ready(uint32_t pawn, uint32_t token);
bool combustion(uint32_t ability, uint32_t token, float& start, float& end);
struct Explosions {
    static constexpr int kMax = 16;
    float time[kMax]{};
    V3 point[kMax]{};
    int count = 0;
};
// Pair each pending explosion with the ground point at the same index.
bool daggers(uint32_t ability, uint32_t token, Explosions& out);
// The entity's RTTI class name ("CCitadel_Ability_HoldMelee"), or null.
const char* class_name(uintptr_t entity);
// A server entity's VData, checked by RTTI; 0 when none.
uintptr_t vdata(uintptr_t entity);
// An ability VData's property by name, its text parsed ("5m" in units): the
// base, before items and upgrades. False when it has none.
bool property(uintptr_t vdata, const char* name, float& out);
// Where a server entity is (its scene node's absolute origin).
bool origin(uintptr_t entity, V3& out);

// The server's ability clock: what its abilities compare their own times
// against. The globals' current time less the paused ticks, as the game
// rules' time function does (pinned at the pause's start while paused).
// NaN when not ready.
float time();
float interval();            // seconds a tick; 0 when not ready
// The server's tick now (its globals' current time over the tick interval,
// pauses included, as the rewind counts); -1 when not ready.
int tick();

} // namespace gk::game::server
