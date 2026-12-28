// game/casting.h - every hero's abilities as the match's server runs them:
// which one is in its cast delay or channelling, since when and for how
// long, and which went off a moment ago.
//
// The client is sent another hero's ability entity, but whether it is in its
// cast delay arrives late or not at all; the server's own entity has it the
// tick it starts (CCitadelBaseAbility: m_bInCastDelay,
// m_flCastDelayStartTime, m_bChanneling, m_flChannelStartTime,
// m_flCastCompletedTime). Read from the match's server in this process
// (game/server): a match the game hosts. Each ability is found by the
// handle the client holds for it in the hero's slot (game/abilities); the
// server's entity has the same index and serial.
//
// The lengths are the ability's VData base (AbilityCastDelay,
// AbilityChannelTime), the server's own text; the delay is scaled by the
// ability's m_flCastDelaySpeedScale when that reads as a scale (0 < s).
// Items that change them aren't counted: `base` says so.
//
// Game thread (reads only, guarded).
#pragma once
#include "core/base.h"
#include "game/kit.h"
#include "game/world.h"
#include <cstdint>

namespace gk::game::casting {

struct Cast {
    uint32_t pawn = 0;            // the caster's handle (the client's; the server's is the same)
    uint32_t handle = 0;          // the ability's
    int slot = -1;                // 0-3: the signature slot it sits in; -1 an item
    const kit::Ability* kit = nullptr;   // an item's is kit::items()'
    uint32_t id = 0;              // the engine's token of its name (properties::ability_id)
    bool enemy = false;           // the caster is on the other team from us
    float now = 0;                // the server's ability clock when read
    bool in_delay = false;        // m_bInCastDelay
    bool channelling = false;     // m_bChanneling
    float delay_start = 0;        // m_flCastDelayStartTime
    float delay = -1;             // seconds the delay lasts; -1 when unknown
    float channel_start = 0;      // m_flChannelStartTime
    float channel = -1;           // seconds the channel lasts; -1 when unknown (9999: until stopped)
    float completed = 0;          // m_flCastCompletedTime: when the last cast went off
    bool base = true;             // the lengths are the VData's, before items
    V3 origin{};                  // the caster's feet on the server
    V3 facing{};                  // the caster's eye angles on the server (pitch, yaw, roll)
    bool has_place = false;
    V3 target{};                  // where on the ground it was cast at (server::cast_point)
    bool has_target = false;      // read for a cast whose hit lands there (threats::Threat::spot)
    // Seconds after going off it still counts as under way: longer for one
    // whose hit lands a while later (its threat's `after`).
    float recent = .75f;
    // In its delay, channelling, or gone off within `recent` seconds.
    bool under_way() const {
        return in_delay || channelling || (completed > 0 && now - completed >= 0 && now - completed < recent);
    }
    // When the delay ends, in server time; -1 when unknown.
    float delay_end() const { return in_delay && delay >= 0 ? delay_start + delay : -1; }
};

// The abilities and active items (those in game/threats) of the heroes in `w`
// (not the local player's) that are under way (Cast::under_way), the soonest
// to go off first. 0 when there is no server. Game thread.
int scan(const World& w, Cast* out, int max);

// One ability, by the client's handle for it; `pawn` its owner's handle.
// False when there is no server or the entity didn't read. Its delay and
// channel are read only when it is under way.
bool read(uint32_t pawn, uint32_t ability, int slot, const kit::Ability* kit, Cast& out);

} // namespace gk::game::casting
