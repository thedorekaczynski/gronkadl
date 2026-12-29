// game/world.h - the world snapshot: what the worker read this tick, as one
// plain value the other threads can hold.
//
// The worker builds a World every tick (game/world.cpp) and publishes it with
// a triple buffer per reading thread (platform/snapshot.h): the render thread
// and the game's command thread each get the newest complete one, without a
// lock and without tearing. Globals shared across threads ad hoc are where
// "wrong for a frame" bugs come from.
//
// Everything in it is a copy. Pointers into the game are not in it: a reader
// that needs fresh memory looks the handle up again (game/entities.h), which
// also proves the entity is still the same one.
#pragma once
#include <cmath>
#include <string_view>
#include "core/base.h"
#include "game/abilities.h"
#include "game/modifiers.h"
#include "game/souls.h"
#include "game/weapon.h"
#include <cstdint>

namespace gk::game {

constexpr int kMaxHeroes = 32;
constexpr int kMaxUnits = 256;
constexpr int kMaxSegments = 96;   // Baba and her bench: 86

struct Segment { V3 a, b; };
struct Hero;
// A shrunk or tiny hero (game/states: Mo & Krill burrowed): the server cuts
// its hull to a fraction of its height (40 u), but the pose the client shows
// doesn't match it: sometimes the standing one (bones 3 to 83 u over the
// feet), sometimes the burrowed one with the bones under the ground (157 u
// down to 5 u up). Which parts a shot can reach isn't sent; the hull is the
// box the server gives him. A pose outside the hull is fitted into it, each
// bone, the head and the body points keeping their share of the pose's
// height. Nothing for anyone else, or a pose already inside. Pure.
void fit_to_hull(Hero& h);

struct Hero {
    uint32_t handle = 0;               // the pawn
    int team = 0;
    int health = 0, max_health = 0;    // max from the player's data, the real one
    int level = 0;
    bool alive = false;
    bool dormant = false;              // not networked right now: origin is where it was last seen
    // Alive by the player's data (m_bAlive), which the game sends for every
    // player even while the pawn is dormant: 1 alive, 0 dead, -1 unread.
    int8_t living = -1;
    bool enemy = false;
    bool form = false;                 // hexed into another model (rabbit, pigeon)
    bool known = false;                // the hero table knew the model
    V3 origin{};                       // feet
    V3 velocity{};                     // units/s, as the server sent it (velocity_of); 0 when unreadable
    bool ground = false;               // standing on something (m_fFlags FL_ONGROUND)
    float floor = 0;                   // in the air: the height it last stood at (has_floor)
    bool has_floor = false;
    float gravity_scale = 1;           // m_flActualGravityScale
    V3 mins{}, maxs{};                 // collision bounds, relative to origin
    // The head hitbox's centre (game/hitboxes.h), else the head bone, else
    // origin + maxs.z when no rig.
    V3 head{};
    bool has_head = false;
    // Aim's body points (rig::body_of): the top of the spine and the pelvis,
    // on any anatomy. Without a rig, fractions of the hull's height.
    V3 chest{}, pelvis{};
    bool has_body = false;
    char name[24]{};                   // "Abrams"
    int unspent = -1;                  // spendable souls, unknown until read
    // What a kill on the hero drops in its soul bag, its unsecured souls
    // (game/souls.h): Exact, AtLeast when it holds 2000 or more and has more
    // to spend, unknown when the server isn't saying. Exact 0 when a kill
    // drops no bag.
    souls::Pile drop;
    char player[32]{};                 // the player's name
    bool takes_damage = true;          // m_bTakesDamage: false while nothing can hurt them
    modifiers::States states;          // silenced, invulnerable, scoped...: unknown when not read
    // Its four signature slots: what sits there and the cooldown, re-read ten
    // times a second (game/abilities). Cooldowns are in World::ability_clock's time.
    abilities::Slot slot[4]{};
    // Every shop item it holds (game/items), by the token of its name (the
    // items table's id), read with the slots: the client's entity for each,
    // else the match server's, and the player data's list. -1 when unread.
    // `items_listed`: the player data's list was read, so an item missing
    // here isn't held, in any match.
    static constexpr int kMaxItems = 16;
    uint32_t item[kMaxItems]{};
    int8_t items = -1;
    bool items_listed = false;
    int segments = 0;                  // the stick figure, world space; 0 when the rig didn't check out
    Segment segment[kMaxSegments]{};
};

// Crates and Sinner's Sacrifices are read only while something asks for them
// (roster::want): the scripts' game.world.
// game/roster's kinds: Orb is the air orb, GroundOrb the ground orb, Owl
// Grey Talon's Guided Owl in flight, Projectile any other ability's entity
// projectile in flight (read while something asks: roster::want). Deadhead
// and Ghoul are Graves' skulls and zombies; like troopers, they are dropped
// when dormant or dead. A Deadhead's box is empty when its collision box
// doesn't read (its point is its origin).
enum class UnitKind : uint8_t {
    Trooper, Orb, Crate, Sinner, GroundOrb, Owl, Projectile, SoulDrop, MidBoss, Deadhead, Ghoul
};

struct Unit {
    uint32_t handle = 0;
    UnitKind kind = UnitKind::Trooper;
    uint8_t variant = 0;               // roster::Entry::variant: which crate, or a hideout Sinner's Sacrifice
    int team = 0;
    int health = 0, max_health = 0;
    bool enemy = false;
    // Crates, Sinner's Sacrifices and the Mid-Boss only (troopers and orbs
    // are dropped when dormant or dead): alive is m_lifeState alive with
    // health left; dormant means out of the network's view, so the rest is
    // as last seen.
    bool alive = true, dormant = false;
    // A Sinner's Sacrifice's m_iVaultState (values not named by the client);
    // the Mid-Boss's m_bHasPlayedLowHealthSound (1 once it has roared); -1
    // otherwise or unreadable.
    int state = -1;
    int drop_value = -1;               // confirmed pickup value only, independent of player balances
    float drop_radius = 0;             // a soul bag's punch sphere (souls::bag_radius at its scale); 0 unread
    int souls_per_hit = 0;             // a Sinner's Sacrifice's m_nGoldToGiveOnDamage
    V3 origin{}, mins{}, maxs{};
    bool has_bottle = false;           // hyperline trooper with a readable carrier pose
    V3 bottle{};
    V3 velocity{};                     // a trooper's, as the server sent it; a projectile's, from its motion; 0 for the rest
    // A projectile's own move over at least a tick, units/s: where it is
    // heading now. A homing one's sent velocity can point well off its path
    // while it turns toward its target, so its heading is this. 0 until it
    // has moved for a tick.
    V3 motion{};
    // A soul orb's window, on the entity clock (entity_clock): a shot
    // takes it from `from` until `until` (fields::xp_orb). 0 when it
    // couldn't be read.
    float from = 0, until = 0;
    // A projectile (and the owl): who launched it, from which ability (the
    // engine's token of its name, as properties::ability_id gives it), its
    // speed and lifetime as the server set them, and when it was made
    // (m_flCreateTime, on the entity clock: entity_clock).
    uint32_t owner = 0;                // the owner's handle (a hero pawn, or what it spawned)
    uint32_t ability = 0;
    float speed = 0, lifetime = 0, born = 0;
    // A projectile's launch as the server set it: where it started and its
    // velocity then (m_vInitialPosition, m_vInitialVelocity). 0 unread.
    V3 launch_at{}, launch_velocity{};
};

// A soul orb still rising out of the body: its window hasn't opened, so a
// shot at it does nothing. False when the window or the clock is unknown.
inline bool rising(const Unit& u, float clock) { return clock > 0 && u.from > 0 && clock < u.from; }

struct LocalPlayer {
    bool valid = false;
    uint32_t pawn = 0;
    int team = 0;
    int health = 0, max_health = 0;
    V3 origin{}, eye{};
    V3 velocity{};                     // units/s
    uintptr_t entity = 0;              // the pawn, for the game's thread to read live (abilities)
    float pitch = 0, yaw = 0;
    // The hero you are ("Haze"), kept through a hex: hexed you are still
    // Haze, wearing the rabbit (`form`). Empty until the model is known.
    char hero[24]{};
    weapon::Clip clip = weapon::Clip::Normal;
    bool form = false;
    modifiers::States states;

    bool is_nurse() const { return std::string_view(hero) == "Nurse Harrow"; }
    bool needles_loaded() const {
        return valid && health > 0 && !form && is_nurse() && clip == weapon::Clip::Needles;
    }
};

inline bool available_soul_drop(const Unit& u) {
    return u.kind == UnitKind::SoulDrop && u.alive && !u.dormant && u.drop_value > 0;
}

inline bool own_ground_orb(const Unit& u, const LocalPlayer& local) {
    return u.kind == UnitKind::GroundOrb && local.valid && local.team > 0 && local.team == u.team;
}

struct World {
    uint64_t serial = 0;               // grows by one per build; 0 = nothing yet
    double time = 0;                   // gk::now() when it was built
    float clock = 0;                   // the game's time then (the local pawn's m_flSimulationTime)
    // `clock` on the abilities' own clock, every paused tick taken off
    // (game/rules): what an ability's cooldown, charge or cast delay is
    // compared with. Held while the match is paused (that clock stands
    // still); `clock` itself when the pause count can't be read. 0: unknown.
    float ability_clock = 0;
    bool in_match = false;             // a stable local pawn
    LocalPlayer local;
    int heroes = 0;                    // others; the local player is `local`
    Hero hero[kMaxHeroes];
    int units = 0;
    Unit unit[kMaxUnits];
};

// The clock an entity's own times are on (a projectile's creation, a soul
// orb's window): the server's game time, which stands still while the match
// is paused, so it runs behind `clock` by every paused tick. That is
// `ability_clock`, which is already `clock` when the pause count can't be
// read. 0, unknown, while paused with no reading held yet (loaded during a
// pause): `clock` then runs ahead by every earlier pause, so it is never
// used in its place. Pure.
inline float entity_clock(const World& w) { return w.ability_clock; }

// A pawn's velocity in units/s, read now (any thread that may read the
// game). The local pawn's is the predicted one, what it does this tick;
// anyone else's is what the server sent, since the predicted field is 0 on
// every pawn but your own. {} when unreadable.
V3 velocity_of(uintptr_t pawn, bool local);

namespace world {
// Worker: builds this tick's world and publishes it to every reader.
void build(double time, bool in_match);
// Publishes an empty world (no match): readers stop drawing the last one.
void clear(double time);
// Render thread only: the newest world.
const World& for_render();
// The game's command thread only.
const World& for_command();
// The script thread only. Published at most 30 times a second, and only
// while scripts ask (want_scripts within the last second).
const World& for_scripts();
void want_scripts();
// The worker only: the world it built this tick (no copy; ev::tick runs
// after the build).
const World& for_worker();
// Tests and the harness: publish a world built elsewhere.
void publish(const World& w);
// When `n` units won't fit a snapshot: reorders `u` so its first kMaxUnits
// are the ones kept: the Mid-Boss always, troopers and orbs before crates
// and Sinner's Sacrifices, and those nearest to `me` first. Pure.
void keep_nearest(Unit* u, int n, V3 me);
} // namespace world

} // namespace gk::game
