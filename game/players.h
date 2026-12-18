// game/players.h - everyone in the match, from their player controllers: who
// they play, their match stats, and what their camera is on.
//
// A controller is one entity per player slot (indices 1..64), the relay
// included. The worker reads them four times a second and publishes one
// snapshot; the render thread reads it (the spectator list, the scoreboard).
//
// Watching you: a spectator camera on you. That is a dead player or a
// spectator whose current pawn (m_hPawn: the observer pawn while dead or
// spectating) observes your pawn, first person or third (CPlayer_ObserverServices:
// m_iObserverMode OBS_MODE_IN_EYE or OBS_MODE_CHASE, m_hObserverTarget), or
// the relay (GOTV) doing the same. A living player's own camera is
// OBS_MODE_NONE, so someone who merely sees you is never counted; free
// roaming watches no one; you are never counted.
#pragma once
#include "game/rules.h"
#include <cstddef>
#include <cstdint>

namespace gk::game::kit { struct Hero; }

namespace gk::game::players {

constexpr int kMax = 64;
// The controllers' class (RTTI); gk_tests checks it is in the installed client.
inline constexpr const char* kControllerClass = "CCitadelPlayerController";

// What a player's camera is doing (its OBS_MODE_, resolved by name).
enum class Camera : uint8_t { Unknown, Own, InEye, Chase, Other };

struct Player {
    uint32_t controller = 0;     // its handle
    uint64_t steam_id = 0;       // m_steamID; 0 for a bot
    char name[64]{};             // UTF-8, cut at a character boundary
    const kit::Hero* hero = nullptr;   // m_nHeroID's; null before a pick or for one we don't know
    int team = 0;
    bool local = false;          // you
    bool relay = false;          // the match relay (m_bIsHLTV): a name and nothing else
    bool connected = false;      // m_iConnected is PlayerConnectedState::Connected
    bool playing = false;        // has a hero, or a level or souls: not only watching
    bool alive = false;
    int level = 0, souls = 0;
    int kills = 0, deaths = 0, assists = 0, last_hits = 0, denies = 0;
    int hero_damage = 0, objective_damage = 0, healing = 0;
    Camera camera = Camera::Unknown;   // Own: OBS_MODE_NONE, their own view
    bool watching_you = false;
};

struct Snapshot {
    uint64_t serial = 0;         // grows by one per read; 0 = never read
    double time = 0;             // gk::now() of the read
    int count = 0;
    Player player[kMax];         // slot order
    rules::Match match;
    int watchers = 0;            // how many are watching_you
};

// Worker. Re-reads every controller when a read is due; `local_pawn` is you.
void tick(double now, uintptr_t local_pawn);
// Worker. No match: publishes an empty snapshot.
void clear(double now);

// Render thread: the newest snapshot.
const Snapshot& acquire();
// The script thread's own handoff of the same snapshots (one reader each).
const Snapshot& acquire_for_scripts();
// A stand-in's players (the harness, tests), returned by both acquires in
// place of the game's while set; null goes back to the game's.
void fake(const Snapshot* s);

// A name cut to `n` bytes without splitting a UTF-8 character. Pure.
void copy_name(char* out, size_t n, const char* in, size_t in_size);

} // namespace gk::game::players
