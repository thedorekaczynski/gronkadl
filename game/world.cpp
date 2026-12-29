#include "game/world.h"
#include "game/convars.h"
#include "game/entities.h"
#include "game/fall.h"
#include "game/fields.h"
#include "game/heroes.h"
#include "game/hitboxes.h"
#include "game/items.h"
#include "game/kit.h"
#include "game/local.h"
#include "game/melee.h"
#include "game/net.h"
#include "game/properties.h"
#include "game/roster.h"
#include "game/rules.h"
#include "game/server.h"
#include "game/skeleton.h"
#include "game/souls.h"
#include "game/states.h"
#include "core/clock.h"
#include "core/mem.h"
#include "platform/probe.h"
#include "platform/snapshot.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <utility>
#include <cstdio>
#include <cstring>

namespace gk::game::world {
namespace f = fields;
namespace {
Triple<World> g_render, g_command, g_scripts;
World g_build;            // the worker's staging copy
std::atomic<double> g_scripts_wanted{-10.0};
double g_scripts_next = 0;   // worker: when the scripts' copy is next due
uint64_t g_serial = 0;
Probe p_world{"Game", "World"};

bool finite(V3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

double g_time = 0;   // this build's time (worker)
int g_dropped = 0, g_props = 0;   // the last build: units left out, crates and Sacrifices read

constexpr int kMaxPool = 2048;

// A projectile's place a tick or more ago, by handle, and its move since:
// its velocity when the server sends none, and its heading (Unit::motion).
// The worker builds several times a tick, and the drawn position moves
// within a tick, so the move is measured over at least one. Worker only.
struct Last { uint32_t handle; V3 at; double time; V3 v; };
Last g_last[64];
int g_last_next = 0;
constexpr double kTick = 1 / 64.;

V3 moved_since(uint32_t handle, V3 at, double time) {
    for (Last& l : g_last)
        if (l.handle == handle) {
            const double dt = time - l.time;
            if (dt >= kTick && dt < .25) {
                l.v = (at - l.at) * (float)(1 / dt);
                l.at = at;
                l.time = time;
            } else if (dt >= .25) {
                l = {handle, at, time, {}};
            }
            return l.v;
        }
    g_last[g_last_next] = {handle, at, time, {}};
    g_last_next = (g_last_next + 1) % 64;
    return {};
}

} // namespace

void keep_nearest(Unit* u, int n, V3 me) {
    auto key = [&](const Unit& x) {
        const bool prop = x.kind == UnitKind::Crate || x.kind == UnitKind::Sinner;
        const float dx = x.origin.x - me.x, dy = x.origin.y - me.y, dz = x.origin.z - me.z;
        // The Mid-Boss is one unit watched from anywhere on the map: always kept.
        const int band = x.kind == UnitKind::MidBoss ? -1 : prop ? 1 : 0;
        return std::pair<int, float>{band, dx * dx + dy * dy + dz * dz};
    };
    if (n <= kMaxUnits) return;
    std::nth_element(u, u + kMaxUnits, u + n, [&](const Unit& a, const Unit& b) { return key(a) < key(b); });
}

namespace {

// A hero's signature slots, re-read ten times a second: a cooldown shown to
// the tenth needs no more, and the worker builds far more often than that.
// What the client has of its ability entities first, then the ultimate from
// the player data, then the kit's own four for what nothing else said.
// The active items in `e`'s abilities that game/threats has: an item's
// entity is a generic one whose subclass id is the token of its name. The
// client may have no entity for an enemy's; the match's server has every one.
// Every shop item the hero holds: each ability handle's subclass, the token
// of its name, looked up in the items table. The client's entity first; the
// client isn't sent every enemy's item entities, so else the match server's.
// Then the player data's list (m_vecUpgrades), which the server sends for
// every player: with it read, `listed` is set and the list is whole in any
// match, hosted here or not.
int8_t read_items(uintptr_t e, uintptr_t controller, uint32_t (&out)[Hero::kMaxItems], bool& listed) {
    listed = false;
    int8_t n = 0;
    const auto add = [&](const items::Item* it) {
        if (!it || n >= Hero::kMaxItems) return;
        for (int j = 0; j < n; ++j)
            if (out[j] == it->id) return;
        out[n++] = it->id;
    };
    uint32_t all[64];
    const int k = abilities::handles(e, all);
    for (int i = 0; i < k; ++i) {
        const items::Item* it = nullptr;
        if (fields::weapon::subclass.usable())
            if (const uintptr_t c = ents::from_handle(all[i]))
                it = items::by_id(mem::rv<uint32_t>(c + fields::weapon::subclass));
        if (!it && server::ready() && fields::server::subclass.usable())
            if (const uintptr_t s = server::from_handle(all[i]))
                it = items::by_id(mem::rv<uint32_t>(s + fields::server::subclass));
        add(it);
    }
    namespace pd = fields::player_data;
    if (controller && pd::upgrades.usable()) {
        const uintptr_t vec = controller + fields::controller::player_data + pd::upgrades;
        int count = 0;
        uintptr_t data = 0;
        uint32_t token[64];
        if (mem::read(vec, &count, sizeof count) && count >= 0 && count <= 64 &&
            (count == 0 || (mem::read(vec + 8, &data, sizeof data) && data >= 0x10000 &&
                            mem::read(data, token, sizeof(uint32_t) * (size_t)count)))) {
            listed = true;
            for (int i = 0; i < count; ++i) add(items::by_id(token[i]));
        }
    }
    return k <= 0 && !listed ? int8_t(-1) : n;
}

void read_slots(uint32_t handle, uintptr_t e, uintptr_t controller, Hero& h) {
    struct Cached { uint32_t handle; double at; abilities::Slot slot[4]; uint32_t item[Hero::kMaxItems]; int8_t items; bool listed; };
    static Cached cache[kMaxHeroes];   // the worker only
    Cached* c = nullptr;
    for (Cached& k : cache)
        if (k.handle == handle) { c = &k; break; }
    if (!c) {   // the stalest entry goes
        c = &cache[0];
        for (Cached& k : cache) if (k.at < c->at) c = &k;
        *c = {handle, -1, {}, {}, -1, false};
    }
    if (g_time - c->at >= .1 || g_time < c->at) {
        abilities::signature(e, c->slot);
        abilities::ultimate(controller, c->slot[3]);
        if (const kit::Hero* k = h.known ? kit::hero_named(h.name) : nullptr)
            for (int i = 0; i < 4; ++i)
                if (!c->slot[i].kit) c->slot[i].kit = kit::signature(*k, i);
        // The tiers bought, from the player data the server sends for everyone.
        for (abilities::Slot& s : c->slot)
            s.tiers = s.kit ? (int8_t)properties::upgrade_tiers(controller, properties::ability_id(s.kit->id)) : int8_t(-1);
        c->items = read_items(e, controller, c->item, c->listed);
        c->at = g_time;
    }
    for (int i = 0; i < 4; ++i) h.slot[i] = c->slot[i];
    h.items = c->items;
    h.items_listed = c->listed;
    for (int i = 0; i < Hero::kMaxItems; ++i) h.item[i] = c->item[i];
}

bool bounds_sane(V3 mins, V3 maxs) {
    return finite(mins) && finite(maxs) && maxs.z - mins.z >= 1 && maxs.z - mins.z <= 1000;
}

// The entity's collision box. One that doesn't read is a standing hero's
// for something that stands about that tall (a hero, a trooper, a Ghoul),
// until the real bounds read, and empty for anything else (an orb, a
// pickup, a projectile, a prop): drawn and aimed at around its origin, never
// taken for a hero's size.
void read_bounds(uintptr_t e, V3& mins, V3& maxs, bool stands) {
    const uintptr_t coll = e + f::entity::collision;
    mins = mem::rv<V3>(coll + f::collision::mins);
    maxs = mem::rv<V3>(coll + f::collision::maxs);
    if (bounds_sane(mins, maxs)) return;
    if (stands) {
        mins = {-16, -16, 0};
        maxs = {16, 16, 72};
    } else {
        mins = maxs = {};
    }
}

uintptr_t controller_of(uintptr_t pawn) {
    return ents::from_handle(mem::rv<uint32_t>(pawn + f::pawn::controller));
}

// The hero a player plays, from the server (m_nHeroID); null when unknown.
const kit::Hero* played(uintptr_t controller) {
    if (!controller) return nullptr;
    return kit::hero_by_id(mem::rv<int>(controller + f::controller::player_data + f::player_data::hero_id));
}

// The hero each pawn was last seen as outside a hex, for when the server's
// hero id can't be read. Worker only.
struct Seen { uint32_t handle = 0; char name[sizeof Hero::name]{}; };
Seen g_seen[kMaxHeroes];

void remember(const Hero& h) {
    Seen* slot = nullptr;
    for (Seen& s : g_seen) if (s.handle == h.handle) { slot = &s; break; }
    if (!slot) for (Seen& s : g_seen) if (!s.handle) { slot = &s; break; }
    if (!slot) slot = &g_seen[h.handle % kMaxHeroes];
    slot->handle = h.handle;
    memcpy(slot->name, h.name, sizeof slot->name);
}

// A hexed hero (Sinclair's rabbit, Baba's pigeon) is still the hero inside:
// named as that hero, never as the form, and nameless rather than wrong.
void name_wearer(uintptr_t controller, Hero& h) {
    const char* name = nullptr;
    if (const kit::Hero* k = played(controller)) name = k->name;
    else for (const Seen& s : g_seen) if (s.handle == h.handle && s.name[0]) { name = s.name; break; }
    snprintf(h.name, sizeof h.name, "%s", name ? name : "");
    h.known = name != nullptr;
}

void read_player(uintptr_t controller, Hero& h) {
    if (!controller) return;
    const uintptr_t pd = controller + f::controller::player_data;
    const int max = mem::rv<int>(pd + f::player_data::health_max);
    if (max > 0 && max < 100000) h.max_health = max;
    uint8_t alive = 2;
    if (f::player_data::alive.usable() && mem::read(pd + f::player_data::alive, &alive, 1) && alive <= 1)
        h.living = (int8_t)alive;
    h.level = mem::rv<int>(pd + f::player_data::level);
    int balance = -1;
    if (f::player_data::unspent.usable() && mem::read(pd + f::player_data::unspent, &balance, sizeof balance) && balance >= 0)
        h.unspent = balance;
    char name[32]{};
    if (mem::read(controller + f::controller::player_name, name, sizeof name)) {
        name[sizeof name - 1] = 0;
        memcpy(h.player, name, sizeof h.player);
    }
}

void read_skeleton(uintptr_t node, Hero& h) {
    const skeleton::Rig* rig = skeleton::rig_of(node);
    if (!rig) return;
    static thread_local V3 pos[rig::Drawing::kMaxBones];
    static thread_local bool ok[rig::Drawing::kMaxBones];
    if (!skeleton::pose(node, *rig, h.origin, pos, ok)) return;
    const rig::Drawing& d = rig->draw;
    for (int i = 0; i < d.lines && h.segments < kMaxSegments; ++i) {
        const int a = d.from[i], b = d.to[i];
        if (ok[a] && ok[b]) h.segment[h.segments++] = {pos[a], pos[b]};
    }
    if (d.head >= 0 && ok[d.head]) { h.head = pos[d.head]; h.has_head = true; }
    // The head hitbox's centre where the model's table entry and its bone
    // read (game/hitboxes.h); the joint is the bottom of the skull.
    hitboxes::Bone bone;
    V3 centre;
    if (skeleton::head_bone(node, *rig, h.origin, bone) && hitboxes::place(bone, *rig->head_box, centre) &&
        distance(centre, h.origin) < 400) {
        h.head = centre;
        h.has_head = true;
    }
    if (d.chest >= 0 && d.pelvis >= 0 && ok[d.chest] && ok[d.pelvis]) {
        h.chest = pos[d.chest];
        h.pelvis = pos[d.pelvis];
        h.has_body = true;
    }
}

// Without a rig: fractions of the hull's height, centred on the origin.
void hull_points(Hero& h) {
    const float lo = h.origin.z + h.mins.z, hi = h.origin.z + h.maxs.z;
    if (!h.has_head) h.head = {h.origin.x, h.origin.y, hi};
    if (!h.has_body) {
        h.chest = {h.origin.x, h.origin.y, lo + (hi - lo) * .72f};
        h.pelvis = {h.origin.x, h.origin.y, lo + (hi - lo) * .5f};
    }
}

// The height each hero last stood at, for the floor under it in the air
// (the worker only).
void floor_of(Hero& h) {
    struct Stood { uint32_t handle; float z; };
    static Stood stood[kMaxHeroes * 2];
    Stood* s = nullptr;
    for (Stood& k : stood)
        if (k.handle == h.handle) { s = &k; break; }
    if (h.ground) {
        if (!s)
            for (Stood& k : stood)
                if (!k.handle || !ents::from_handle(k.handle)) { s = &k; break; }
        if (s) *s = {h.handle, h.origin.z};
        return;
    }
    if (s) {
        h.floor = s->z;
        h.has_floor = true;
    }
}

// The gravity each hero falls by in the air, from its networked vertical
// speed (game/fall.h). The worker only.
void fall_of(Hero& h, float sim_time) {
    struct Seen { uint32_t handle; fall::Watch watch; };
    static Seen seen[kMaxHeroes * 2];
    Seen* s = nullptr;
    for (Seen& k : seen)
        if (k.handle == h.handle) { s = &k; break; }
    if (!s)
        for (Seen& k : seen)
            if (!k.handle || !ents::from_handle(k.handle)) { s = &k; *s = {h.handle, {}}; break; }
    if (!s) return;
    h.gravity_scale = fall::observe(s->watch, h.ground, h.velocity.z, sim_time,
                                    convars::get_or("sv_gravity", 800.f), h.gravity_scale);
}

bool read_hero(uint32_t handle, int local_team, Hero& h) {
    const uintptr_t e = ents::from_handle(handle);
    if (!e) return false;
    const uintptr_t node = mem::rv<uintptr_t>(e + f::entity::scene_node);
    if (node < 0x10000) return false;
    h = {};
    h.handle = handle;
    h.origin = mem::rv<V3>(node + f::node::abs_origin);
    if (!finite(h.origin)) return false;
    h.velocity = velocity_of(e, false);
    h.ground = (mem::rv<uint32_t>(e + f::entity::flags) & 1) != 0;
    h.gravity_scale = mem::rv<float>(e + f::entity::gravity_scale);
    if (!std::isfinite(h.gravity_scale) || h.gravity_scale < 0 || h.gravity_scale > 10) h.gravity_scale = 1;
    floor_of(h);
    fall_of(h, mem::rv<float>(e + f::entity::sim_time));
    h.team = mem::rv<uint8_t>(e + f::entity::team);
    h.enemy = local_team && h.team != local_team;
    h.health = mem::rv<int>(e + f::entity::health);
    h.max_health = mem::rv<int>(e + f::entity::max_health);
    h.alive = mem::rv<uint8_t>(e + f::entity::life_state) == 0 && h.health > 0;
    h.dormant = mem::rv<uint8_t>(node + f::node::dormant) != 0;
    h.takes_damage = mem::rv<uint8_t>(e + f::entity::takes_damage) != 0;
    if (!h.dormant) modifiers::read(e, h.states);   // a dormant hero's states are as stale as its position
    read_bounds(e, h.mins, h.maxs, true);
    const uintptr_t controller = controller_of(e);
    read_player(controller, h);
    // Who it is: the server's hero id (m_nHeroID), else the model. The model
    // also says whether a hex form is worn, which names the hero inside.
    char path[160];
    if (skeleton::model_path(node, path, sizeof path))
        heroes::name_of(path, h.name, sizeof h.name, &h.known, &h.form);
    if (h.form) name_wearer(controller, h);
    else {
        if (const kit::Hero* k = played(controller)) {
            snprintf(h.name, sizeof h.name, "%s", k->name);
            h.known = true;
        }
        if (h.known) remember(h);
    }
    if (!h.dormant && h.alive) read_skeleton(node, h);
    fit_to_hull(h);
    hull_points(h);
    if (!h.dormant) read_slots(handle, e, controller, h);
    return true;
}

// A soul orb's window; false once it has closed (the orb is spent, though its
// entity can stay in the list a while).
bool read_window(uintptr_t e, float clock, Unit& u) {
    const float from = mem::rv<float>(e + f::xp_orb::attackable);
    const float until = mem::rv<float>(e + f::xp_orb::attackable_end);
    if (!std::isfinite(from) || !std::isfinite(until) || from <= 0 || until < from) return true;   // unknown
    u.from = from;
    u.until = until;
    return !(clock > 0 && clock > until);
}

// A pickup (a ground orb, a soul bag) still there for someone to take. The
// server clears m_bActive when one is collected or runs out, then hides or
// removes it a moment later; until then the client keeps drawing it. One
// being taken flies to its m_hVacuumTarget: a handle there means taken,
// whether or not that entity reached this client.
bool pickup_open(uintptr_t e) {
    namespace pickup = f::pickup;
    uint8_t active = 0;
    uint32_t target = 0;
    if (!pickup::active.usable() || !pickup::vacuum_target.usable() ||
        !mem::read(e + pickup::active, &active, sizeof active) || active != 1 ||
        !mem::read(e + pickup::vacuum_target, &target, sizeof target)) return false;
    return target == 0 || (target & 0x7FFF) == 0x7FFF;
}

// The vault states seen this session, for the probe: the client names none.
uint32_t g_vault_seen = 0;   // bit n: state n seen (0..31)
int g_vault_odd = -1;        // a value outside 0..31, if any

// A crate, Sinner's Sacrifice or the Mid-Boss. Kept while dormant (where it
// stands doesn't change), so a map of them stays whole; `dormant` says the
// rest is as last seen. Gone only when its entity is.
bool read_prop(const roster::Entry& r, uintptr_t e, uintptr_t node, int local_team, Unit& u) {
    u = {};
    u.handle = r.handle;
    u.kind = r.kind == roster::Kind::Crate ? UnitKind::Crate
           : r.kind == roster::Kind::MidBoss ? UnitKind::MidBoss : UnitKind::Sinner;
    u.variant = r.variant;
    u.dormant = mem::rv<uint8_t>(node + f::node::dormant) != 0;
    u.origin = mem::rv<V3>(node + f::node::abs_origin);
    if (!finite(u.origin)) return false;
    u.team = mem::rv<uint8_t>(e + f::entity::team);
    u.enemy = local_team && u.team && u.team != local_team;
    u.health = mem::rv<int>(e + f::entity::health);
    u.max_health = mem::rv<int>(e + f::entity::max_health);
    u.alive = mem::rv<uint8_t>(e + f::entity::life_state) == 0 && u.health > 0;
    if (u.kind == UnitKind::Sinner) {
        u.state = mem::rv<int>(e + f::sinner::vault_state);
        u.souls_per_hit = mem::rv<int>(e + f::sinner::gold_on_damage);
        if (u.state >= 0 && u.state < 32) g_vault_seen |= 1u << u.state;
        else g_vault_odd = u.state;
    } else if (u.kind == UnitKind::MidBoss && f::midboss::roared.usable()) {
        u.state = mem::rv<uint8_t>(e + f::midboss::roared) != 0;
    }
    read_bounds(e, u.mins, u.maxs, false);
    return true;
}

bool read_unit(const roster::Entry& r, int local_team, float clock, Unit& u) {
    const uintptr_t e = ents::from_handle(r.handle);
    if (!e) return false;
    const uintptr_t node = mem::rv<uintptr_t>(e + f::entity::scene_node);
    if (node < 0x10000) return false;
    if (r.kind == roster::Kind::Crate || r.kind == roster::Kind::Sinner || r.kind == roster::Kind::MidBoss)
        return read_prop(r, e, node, local_team, u);
    if (mem::rv<uint8_t>(node + f::node::dormant)) return false;
    u = {};
    u.handle = r.handle;
    switch (r.kind) {
    case roster::Kind::Orb: u.kind = UnitKind::Orb; break;
    case roster::Kind::SoulDrop: {
        namespace pickup = f::pickup;
        if (!pickup_open(e) || !pickup::reward.usable() ||
            !mem::read(e + pickup::reward, &u.drop_value, sizeof u.drop_value) || u.drop_value <= 0) return false;
        u.kind = UnitKind::SoulDrop;
        float scale = 0;
        if (f::node::scale.usable() && mem::read(node + f::node::scale, &scale, sizeof scale) && std::isfinite(scale) &&
            scale > .1f && scale < 50)
            u.drop_radius = souls::bag_radius(scale);
        break;
    }
    case roster::Kind::GroundOrb: u.kind = UnitKind::GroundOrb; break;
    case roster::Kind::Owl: u.kind = UnitKind::Owl; break;
    case roster::Kind::Projectile: u.kind = UnitKind::Projectile; break;
    case roster::Kind::Deadhead: u.kind = UnitKind::Deadhead; break;
    case roster::Kind::Ghoul: u.kind = UnitKind::Ghoul; break;
    case roster::Kind::Trooper: u.kind = UnitKind::Trooper; break;
    default: return false;   // a kind this read doesn't know is left out, not taken for a trooper
    }
    if (u.kind == UnitKind::Orb && !read_window(e, clock, u)) return false;
    if (u.kind == UnitKind::GroundOrb && !pickup_open(e)) return false;
    u.origin = mem::rv<V3>(node + f::node::abs_origin);
    if (!finite(u.origin)) return false;
    u.team = mem::rv<uint8_t>(e + f::entity::team);
    u.enemy = local_team && u.team != local_team;
    u.health = mem::rv<int>(e + f::entity::health);
    u.max_health = mem::rv<int>(e + f::entity::max_health);
    const bool summon = u.kind == UnitKind::Deadhead || u.kind == UnitKind::Ghoul;
    if ((u.kind == UnitKind::Trooper || summon) && u.health <= 0) return false;
    if (summon && mem::rv<uint8_t>(e + f::entity::life_state) != 0) return false;
    if (u.kind == UnitKind::Trooper || u.kind == UnitKind::Ghoul) u.velocity = velocity_of(e, false);
    if (u.kind == UnitKind::Trooper) u.has_bottle = skeleton::carrier_bottle(node, u.origin, u.bottle);
    if (u.kind == UnitKind::Deadhead) {
        // A skull flies, curls and dashes: as the server sent it, else its
        // own move since the last build.
        u.velocity = velocity_of(e, false);
        const V3 moved = moved_since(r.handle, u.origin, g_time);
        u.motion = finite(moved) ? moved : V3{};
        if (!finite(u.velocity) || length(u.velocity) < 1) u.velocity = u.motion;
    }
    if (u.kind == UnitKind::Projectile || u.kind == UnitKind::Owl) {
        namespace p = f::projectile;
        u.owner = mem::rv<uint32_t>(e + f::entity::owner);
        u.ability = mem::rv<uint32_t>(e + p::ability);
        u.speed = mem::rv<float>(e + p::speed);
        u.lifetime = mem::rv<float>(e + p::lifetime);
        u.born = mem::rv<float>(e + f::entity::create_time);
        if (!std::isfinite(u.speed) || u.speed < 0) u.speed = 0;
        if (!std::isfinite(u.lifetime) || u.lifetime < 0) u.lifetime = 0;
        if (!std::isfinite(u.born)) u.born = 0;
        if (p::initial_position.usable() && p::initial_velocity.usable()) {
            u.launch_at = mem::rv<V3>(e + p::initial_position);
            u.launch_velocity = mem::rv<V3>(e + p::initial_velocity);
            if (!finite(u.launch_at) || !finite(u.launch_velocity)) u.launch_at = u.launch_velocity = {};
        }
        // As the server sent it, else its own move since the last build.
        u.velocity = velocity_of(e, false);
        const V3 moved = moved_since(r.handle, u.origin, g_time);
        u.motion = finite(moved) ? moved : V3{};
        if (!finite(u.velocity) || length(u.velocity) < 1) u.velocity = moved;
    }
    // A skull's model has no physics, so its box often doesn't read: its
    // point is its origin (its one hitbox is a sphere there).
    read_bounds(e, u.mins, u.maxs, u.kind == UnitKind::Trooper || u.kind == UnitKind::Ghoul);
    return true;
}

void read_local(uintptr_t pawn, LocalPlayer& l) {
    l = {};
    if (!pawn) return;
    l.entity = pawn;
    const uintptr_t node = mem::rv<uintptr_t>(pawn + f::entity::scene_node);
    l.origin = node > 0x10000 ? mem::rv<V3>(node + f::node::abs_origin) : V3{};
    l.velocity = velocity_of(pawn, true);
    l.eye = l.origin + mem::rv<V3>(pawn + f::pawn::view_offset);
    const V3 ang = mem::rv<V3>(pawn + f::pawn::eye_angles);
    l.pitch = ang.x; l.yaw = ang.y;
    l.team = mem::rv<uint8_t>(pawn + f::entity::team);
    l.health = mem::rv<int>(pawn + f::entity::health);
    l.max_health = mem::rv<int>(pawn + f::entity::max_health);
    l.pawn = ents::handle_of(pawn);
    l.valid = finite(l.origin) && finite(l.eye);
    modifiers::read(pawn, l.states);
    // Which hero: the server's hero id, else the model, remembered per pawn
    // so a hex (the model is the rabbit's for a while) doesn't change who
    // you are. The model also says whether you wear a form.
    static uint32_t s_pawn = 0;
    static char s_hero[sizeof l.hero]{};
    if (l.pawn != s_pawn) { s_pawn = l.pawn; s_hero[0] = 0; }
    char path[160], name[sizeof l.hero];
    bool known = false;
    const bool model = node > 0x10000 && skeleton::model_path(node, path, sizeof path) &&
                       heroes::name_of(path, name, sizeof name, &known, &l.form);
    if (const kit::Hero* k = played(controller_of(pawn))) snprintf(s_hero, sizeof s_hero, "%s", k->name);
    else if (model && known && !l.form) memcpy(s_hero, name, sizeof s_hero);
    memcpy(l.hero, s_hero, sizeof l.hero);
    if (l.is_nurse())
        l.clip = l.valid && l.health > 0 && !l.form ? weapon::nurse_clip(pawn) : weapon::Clip::Unknown;
}

// The states that are on: yours, then each hero's that has any.
Probe p_states{"Game", "States"};
Probe p_vault{"Game", "Sinner's Sacrifice states"};
void probe_states(const World& w) {
    char buf[120], one[96];
    modifiers::describe(w.local.states, one, sizeof one);
    int used = snprintf(buf, sizeof buf, "you: %s", one);
    for (int i = 0; i < w.heroes && used > 0 && used < (int)sizeof buf; ++i) {
        const Hero& h = w.hero[i];
        modifiers::describe(h.states, one, sizeof one);
        if (!strcmp(one, "-")) continue;
        used += snprintf(buf + used, sizeof buf - used, "; %s: %s", h.name[0] ? h.name : "?", one);
    }
    p_states.set("%s", buf);
}

// Where each hero stands, feet, and how far from you: a place to setpos to.
Probe p_where{"Game", "Where heroes are"};
void probe_where(const World& w) {
    char buf[120];
    int used = 0;
    buf[0] = 0;
    for (int i = 0; i < w.heroes && used >= 0 && used < (int)sizeof buf; ++i) {
        const Hero& h = w.hero[i];
        const V3 d = h.origin - w.local.origin;
        used += snprintf(buf + used, sizeof buf - used, "%s%s %.0f %.0f %.0f (%.0f m)", used ? "; " : "",
                         h.name[0] ? h.name : "?", h.origin.x, h.origin.y, h.origin.z,
                         std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z) * .0254f);
    }
    p_where.set("%s", buf[0] ? buf : "none");
}

// Your states that came or went in the last 10 s, each update watched: one
// that lasts a moment (a cast's, a dash's) still shows after it is gone.
// "NAME 0.9 s, 2 s ago" when it ended, "NAME on" while it holds.
Probe p_changed{"Game", "Your state changes, last 10 s"};
struct Span { double since = 0, until = 0; bool on = false; };
Span g_spans[modifiers::kMaxWords * 32];
void track_states(const World& w, double time) {
    const modifiers::States& s = w.local.states;
    if (!s.known()) return;
    for (int bit = 0; bit < s.words * 32; ++bit) {
        Span& e = g_spans[bit];
        const bool on = s.has(bit);
        if (on && !e.on) e.since = time;
        if (!on && e.on) e.until = time;
        e.on = on;
    }
}
void probe_changed(double time) {
    char buf[120];
    int used = 0;
    buf[0] = 0;
    for (int bit = 0; bit < modifiers::kMaxWords * 32 && used >= 0 && used < (int)sizeof buf; ++bit) {
        const Span& e = g_spans[bit];
        if (e.since <= 0) continue;
        const char* name = enums::name(states::kPrefix, bit);   // without the prefix
        char tag[24];
        if (!name) { snprintf(tag, sizeof tag, "#%d", bit); name = tag; }
        if (e.on && time - e.since <= 10)
            used += snprintf(buf + used, sizeof buf - used, "%s%s on", used ? ", " : "", name);
        else if (!e.on && e.until >= e.since && time - e.until <= 10)
            used += snprintf(buf + used, sizeof buf - used, "%s%s %.2f s, %.0f s ago", used ? ", " : "", name,
                             e.until - e.since, time - e.until);
    }
    p_changed.set("%s", buf[0] ? buf : "none");
}

// Your own four slots, as the ESP reads anyone's: your ability entities are
// all here, so this is where the cooldown reads can be watched.
Probe p_cooldowns{"Abilities", "Your cooldowns"};
void probe_cooldowns(const World& w) {
    if (!w.local.entity) { p_cooldowns.set("-"); return; }
    abilities::Slot s[4];
    abilities::signature(w.local.entity, s);
    abilities::ultimate(controller_of(w.local.entity), s[3]);
    char buf[200];
    int used = snprintf(buf, sizeof buf, "clock %.1f, abilities %.1f", w.clock, w.ability_clock);
    for (int i = 0; i < 4 && used > 0 && used < (int)sizeof buf; ++i) {
        const char* name = s[i].kit ? s[i].kit->name : "?";
        if (!s[i].known) used += snprintf(buf + used, sizeof buf - used, "; %.10s ?", name);
        else if (s[i].locked) used += snprintf(buf + used, sizeof buf - used, "; %.10s locked", name);
        else used += snprintf(buf + used, sizeof buf - used, "; %.10s %.1fs [%.1f..%.1f%s] c%d", name, s[i].remaining(w.ability_clock),
                              s[i].cooldown_start, s[i].cooldown_end, s[i].cooling ? " cooling" : "", s[i].charges);
    }
    p_cooldowns.set("%s", buf);
}

// Your upgrade tiers per slot, as the ESP's pips read anyone's: against the
// game's own ability upgrade display.
Probe p_tiers{"Abilities", "Your upgrade tiers"};
void probe_tiers(const World& w) {
    if (!w.local.entity) { p_tiers.set("-"); return; }
    const uintptr_t controller = controller_of(w.local.entity);
    abilities::Slot s[4];
    abilities::signature(w.local.entity, s);
    char buf[160];
    int used = 0;
    buf[0] = 0;
    for (int i = 0; i < 4 && used >= 0 && used < (int)sizeof buf; ++i) {
        const char* name = s[i].kit ? s[i].kit->name : "?";
        const int t = s[i].kit ? properties::upgrade_tiers(controller, properties::ability_id(s[i].kit->id)) : -1;
        if (t < 0) used += snprintf(buf + used, sizeof buf - used, "%s%.12s ?", i ? "; " : "", name);
        else used += snprintf(buf + used, sizeof buf - used, "%s%.12s %d", i ? "; " : "", name, t);
    }
    p_tiers.set("%s", buf);
}

void send(World& w, bool force_scripts = false) {
    w.serial = ++g_serial;
    g_render.back() = w;
    g_render.publish();
    g_command.back() = w;
    g_command.publish();
    // The scripts' copy: 30 a second at most (their on_draw's rate), and only while they ask.
    if (force_scripts || (w.time - g_scripts_wanted.load(std::memory_order_relaxed) < 1 && w.time >= g_scripts_next)) {
        g_scripts_next = w.time + 1.0 / 30;
        g_scripts.back() = w;
        g_scripts.publish();
    }
}
} // namespace

void build(double time, bool in_match) {
    World& w = g_build;
    w.time = time;
    g_time = time;
    w.in_match = in_match;
    read_local(local::get().pawn, w.local);
    w.clock = 0;
    if (w.local.entity) {
        const float clock = mem::rv<float>(w.local.entity + f::entity::sim_time);
        if (std::isfinite(clock) && clock > 0) w.clock = clock;
    }
    const rules::Pause pause = rules::pause();
    w.ability_clock = pause.clock(w.clock, pause.total_ticks ? net::interval() : 0, w.ability_clock);
    const int team = w.local.valid ? w.local.team : 0;
    w.heroes = w.units = 0;
    // Units are read into a pool first: a map holds more crates than a
    // snapshot (dl_midtown places 681). When they don't all fit, troopers
    // and orbs go in first, then the crates and Sinner's Sacrifices nearest
    // to you, so "the nearest crate" is never one left out.
    static Unit pool[kMaxPool];
    int pooled = 0, props = 0;
    for (const roster::Entry& r : roster::entries()) {
        if (r.kind == roster::Kind::Hero) {
            if (w.heroes < kMaxHeroes && read_hero(r.handle, team, w.hero[w.heroes])) ++w.heroes;
        } else if (pooled < kMaxPool && read_unit(r, team, entity_clock(w), pool[pooled])) {
            props += pool[pooled].kind == UnitKind::Crate || pool[pooled].kind == UnitKind::Sinner;
            ++pooled;
        }
    }
    // What a kill on each drops: your own pile from your pawn, everyone
    // else's from the particle they carry it in (game/souls.h).
    const int minutes = rules::minutes(w.ability_clock);
    for (int i = 0; i < w.heroes; ++i) {
        Hero& h = w.hero[i];
        const souls::Pile pile = w.local.valid && h.handle == w.local.pawn ? souls::own(w.local.entity)
                                                                           : souls::carried((int)(h.handle & 0x3FFF));
        h.drop = souls::drop(pile, h.unspent, minutes);
    }
    if (pooled > kMaxUnits) keep_nearest(pool, pooled, w.local.valid ? w.local.origin : V3{});
    w.units = pooled < kMaxUnits ? pooled : kMaxUnits;
    std::copy(pool, pool + w.units, w.unit);
    g_dropped = pooled - w.units;
    g_props = props;
    send(w);
    track_states(w, time);
    static double next_probe = 0;
    if (time >= next_probe) {
        next_probe = time + .25;
        if (g_dropped)
            p_world.set("#%llu: %d heroes, %d units (%d crates and Sacrifices read, the %d farthest left out)%s",
                        (unsigned long long)w.serial, w.heroes, w.units, g_props, g_dropped, in_match ? "" : ", no match");
        else
            p_world.set("#%llu: %d heroes, %d units%s", (unsigned long long)w.serial, w.heroes, w.units,
                        in_match ? "" : ", no match");
        probe_states(w);
        probe_changed(time);
        probe_where(w);
        probe_cooldowns(w);
        probe_tiers(w);
        if (g_vault_seen || g_vault_odd != -1) {
            char buf[160];
            int used = snprintf(buf, sizeof buf, "m_iVaultState seen:");
            for (int i = 0; i < 32 && used > 0 && used < (int)sizeof buf; ++i)
                if (g_vault_seen >> i & 1) used += snprintf(buf + used, sizeof buf - used, " %d", i);
            if (g_vault_odd != -1 && used > 0 && used < (int)sizeof buf) snprintf(buf + used, sizeof buf - used, " (and %d)", g_vault_odd);
            p_vault.set("%s", buf);
        }
    }
}

void clear(double time) {
    World& w = g_build;
    w.time = time;
    w.in_match = false;
    w.local = {};
    w.heroes = w.units = 0;
    send(w, true);
}

void publish(const World& w) {
    g_build = w;
    send(g_build, true);
}

const World& for_render() { return g_render.acquire(); }
const World& for_command() { return g_command.acquire(); }
const World& for_scripts() { return g_scripts.acquire(); }
void want_scripts() { g_scripts_wanted.store(now(), std::memory_order_relaxed); }
const World& for_worker() { return g_build; }

} // namespace gk::game::world

namespace gk::game {

V3 velocity_of(uintptr_t pawn, bool local) {
    namespace f = fields;
    if (pawn < 0x10000) return {};
    V3 v;
    if (local) {
        v = mem::rv<V3>(pawn + f::entity::abs_velocity);
    } else {
        const uintptr_t n = pawn + f::entity::net_velocity;
        v = {mem::rv<float>(n + f::net_velocity::x), mem::rv<float>(n + f::net_velocity::y),
             mem::rv<float>(n + f::net_velocity::z)};
    }
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) ? v : V3{};
}

void fit_to_hull(Hero& h) {
    if (!h.states.known() || !(h.states.has(states::shrunk) || h.states.has(states::tiny))) return;
    const float base = h.origin.z + h.mins.z, room = h.maxs.z - h.mins.z;
    if (!(room > 1)) return;
    float lo = 1e9f, hi = -1e9f;
    auto span = [&](float z) { lo = std::fmin(lo, z); hi = std::fmax(hi, z); };
    for (int i = 0; i < h.segments; ++i) {
        span(h.segment[i].a.z);
        span(h.segment[i].b.z);
    }
    if (h.has_head) span(h.head.z);
    if (h.has_body) {
        span(h.chest.z);
        span(h.pelvis.z);
    }
    if (!(hi > lo + 1) || (lo >= base - 2 && hi <= base + room + 2)) return;
    const float k = room / (hi - lo);
    auto press = [&](V3& p) { p.z = base + (p.z - lo) * k; };
    for (int i = 0; i < h.segments; ++i) {
        press(h.segment[i].a);
        press(h.segment[i].b);
    }
    if (h.has_head) press(h.head);
    if (h.has_body) {
        press(h.chest);
        press(h.pelvis);
    }
}

} // namespace gk::game
