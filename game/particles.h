#pragma once
// game/particles - the particles the server creates on this client
// (UM_ParticleManager, in usermessages.proto), named by the ability that
// owns them.
//
// A CUserMsg_ParticleManager carries the particle's slot (`index`) and one
// sub-message: create_particle (which particle, the entity it is attached
// to, the entity whose modifiers own it), update_particle_ent (a control
// point attached to an entity), update_particle_transform and
// update_particle_fallback (a control point moved to a position),
// destroy_particle, release_particle_index (the server lets it play out on
// its own), destroy_particle_involving (every particle with a control point
// on an entity), destroy_particle_named (every particle of one name created on
// an entity). Field numbers are read by name from the client's descriptor.
//
// The two destroys that name an entity end what the client's particle
// manager ends (client.dll, its CUserMsg_ParticleManager handler):
//   - named: each particle created on that entity whose name is the hash;
//   - involving: each particle with a control point attached to that entity.
//     Control point 0 is the entity the particle was created on, unless it
//     was created at the world origin, until an update attaches it to
//     another entity. A flag in the compiled particle can also leave control
//     point 0 without an entity; the message doesn't carry it, so such a
//     particle counts as on its entity here.
//
// A particle is sent as the 64-bit hash of its path: MurmurHash64B with the
// seed 0xEDABCDEF over "particles/.../name.vpcf", the id a compiled
// resource gives its references. tools/particles.py writes
// game/particles.generated.h from the game's VData: every particle an
// ability, a hero, an item the shop sells or a unit points at, with the
// field that holds it, so a hash names its ability and what the field is
// for. Its --check says when an update changed it.
//
// An entity handle in these messages is the entity's index in its low 14
// bits; 0xFFFFFF is none.
#include "core/base.h"
#include "game/protobuf.h"
#include "platform/event.h"
#include <cstddef>
#include <cstdint>

namespace gk::game::particles {

// The hash a particle's path is sent as. Pure; the path is lowercased and
// backslashes read as slashes.
uint64_t hash(const char* path);
// The entity index in a message's handle; -1 for none.
constexpr int index_of(uint32_t handle) { return handle == 0xFFFFFFu ? -1 : (int)(handle & 0x3FFF); }
// ParticleAttachment_t's PATTACH_WORLDORIGIN: created at the world origin,
// control point 0 on no entity.
constexpr int kWorldOrigin = 8;

// ---- the names, from the game's data ----

// What a field is for, from the words in its key and in the particle's
// file name (tools/particles.py lists them).
namespace Role {
enum : uint8_t {
    Enemy = 1 << 0,      // the copy for the other team ("enemy")
    Ally = 1 << 1,       // the caster's side ("ally", "owner", "self", "team")
    Warning = 1 << 2,    // "warning", "indicator", "preview"
    Cast = 1 << 3,       // "cast", "charge", "channel", "lock_on"
    Target = 1 << 4,     // on the unit it is used on ("target", "victim", "locked")
    Impact = 1 << 5,     // "impact", "explo", "hit", "detonat", "burst", "land"
    Modifier = 1 << 6,   // held by a modifier: plays while it is on a unit
};
}

struct Named {
    uint64_t hash;
    const char* path;      // "particles/abilities/lash/lash_final_strike_cast_enemy.vpcf"
    const char* ability;   // the VData block: an ability, "hero_<code>" or a unit
    uint32_t token;        // properties::ability_id(ability); 0 for a hero's or a unit's block
    const char* owner;     // the hero's code, "shared", "item" or "unit"
    const char* field;     // its key path in the block ("m_TargetModifier.m_WarningParticle")
    uint8_t roles;         // Role
};
// The rows naming `hash` (a particle several blocks use has one each), or
// null with `count` 0.
const Named* named(uint64_t hash, int& count);
// Every row, sorted by hash.
const Named* table(int& count);
// Whether `token` is hero `hero`'s (its code) own melee ability: the block
// whose m_mapAttacks name that hero's swing particles. The names don't
// follow the hero's code ("citadel_ability_melee_bull" is Abrams').
bool melee_of(const char* hero, uint32_t token);

// ---- one message (pure; the tests feed them) ----

// The field numbers, by name.
struct Numbers {
    uint32_t index, create, destroy, involving, release, ent, transform, fallback, named;
    uint32_t c_name, c_attach, c_entity, c_modifiers, c_team;   // CreateParticle
    uint32_t e_point, e_entity, e_attach, e_attachment;         // UpdateParticleEnt
    uint32_t t_point, t_position, t_orientation;                // UpdateParticleTransform
    uint32_t f_point, f_position;                               // UpdateParticleFallback
    uint32_t i_entity;                                          // DestroyParticleInvolving
    uint32_t d_now;                                             // DestroyParticle.destroy_immediately
    uint32_t n_name, n_entity, n_now;                           // DestroyParticleNamed
    bool ok() const { return index && create && c_name; }
};
Numbers numbers(const pb::File& usermessages);

enum class Kind : uint8_t { Create, Entity, Position, Destroy, Release, Involving, Named, Other };

struct Update {
    Kind kind = Kind::Other;
    uint32_t index = 0;    // the particle's slot
    // Create
    uint64_t name = 0;     // (Named: the name whose particles end)
    int attach = 0;        // ParticleAttachment_t
    int entity = -1;       // the entity it is attached to (Involving, Named: the entity whose particles end)
    int modifiers = -1;    // the entity whose modifiers own it
    int team = 0;          // team_behavior
    // Entity, Position
    int point = -1;        // the control point
    int attachment = 0;    // Entity: the model attachment
    V3 position{};         // Position
    bool now = false;      // Destroy, Named: destroy_immediately
    V3 forward{};          // transform's rotated X axis, zero if not sent
};
// One message. False for a malformed one or one with no slot; a
// sub-message this doesn't read is Kind::Other.
bool decode(const uint8_t* data, size_t size, const Numbers& k, Update& out);

// ---- the ones created lately (the game's main thread writes) ----

constexpr int kPoints = 6;
struct Point {
    int point = -1;        // the control point; -1 for an unused one
    int entity = -1;       // attached to this entity, or -1
    bool positioned = false;
    V3 position{};         // set to this position (the last one sent)
    V3 forward{};
};

struct Particle {
    uint32_t index = 0;
    uint64_t name = 0;
    double time = 0;       // when it was created (core/clock)
    int attach = 0;
    int entity = -1;
    int modifiers = -1;
    int team = 0;
    Point point[kPoints];  // control points set after it was created, first come
    int points = 0;
    bool destroyed = false;
    bool released = false;
    double ended = 0;      // when it was destroyed or released; 0 before
    // The rows naming it, null when the game's data doesn't.
    const Named* first = nullptr;
    int named = 0;
    // Match the data field even if an update renames its particle asset.
    bool has_field(const char* ability, const char* field) const;
    // The entity a control point is attached to; -1 when none is.
    int point_entity(int cp) const;
    // Whether `entity` is the particle's, its owner's or a control point's.
    bool involves(int entity) const;
    // Whether a destroy_particle_involving for `entity` ends it: a control
    // point on `entity`, control point 0 being the entity it was created on
    // (see the top of this file).
    bool ends_with(int entity) const;
};

// The game's main thread, as each one is created, and as a control point
// of one created lately is attached or moved.
inline Event<const Particle&> on_create{"particle created"};
inline Event<const Particle&> on_point{"particle control point"};
// Every decoded message, after the list below has it: for what follows a
// particle longer than the list keeps one (game/souls). The game's main
// thread.
inline Event<const Update&> on_update{"particle message"};

// Kept as they arrive: the last 512 created. Any thread: those created in
// the last `within` seconds before `now`, newest first.
int recent(Particle* out, int max, double now, double within);
// Only the named ability, including released effects still playing out.
int for_ability(uint32_t token, Particle* out, int max, double now, double within);
void clear();

// One decoded message applied to the list, at `now`: a create adds one (and
// ends one still in its slot), an involving or named destroy ends every one
// it matches, the rest change the newest one in their slot not yet ended.
// Raises the events. The game's main thread; the tests call it directly.
void apply(const Update& u, double now);

struct Counts { long received, decoded, created, named, updates, ended; };
Counts counts();

} // namespace gk::game::particles
