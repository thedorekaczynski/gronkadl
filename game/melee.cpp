#include "game/melee.h"
#include "core/mem.h"
#include "game/abilities.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/layout.h"
#include "game/properties.h"
#include "game/server.h"
#include "game/vdata.h"
#include <cmath>
#include <cstring>

namespace gk::game::melee {
namespace {
namespace F = fields::server;
namespace L = layout;

constexpr const char* kMeleeClass = "CCitadel_Ability_HoldMelee";
constexpr const char* kPunchClass = "CCitadel_Ability_Viscous_Telepunch";
constexpr const char* kParryClass = "CCitadel_Ability_MeleeParry";

// The ordered map's layout (game/vdata.h): allocation count at +0xC (top bit
// a flag), the nodes at +0x10; a node's key at +0x10, its value at +0x18.
constexpr int kMapAlloc = 0xC, kMapNodes = 0x10, kNodeKey = 0x10, kNodeValue = 0x18;
constexpr unsigned kMaxNodes = 64;

// The AttackData_t under `type` in the melee VData's m_mapAttacks.
uintptr_t attack_data(uintptr_t vd, int type) {
    if (!vd || !F::attacks.usable() || !F::attack_data.usable()) return 0;
    const uintptr_t map = vd + F::attacks;
    const uint32_t alloc = mem::rv<uint32_t>(map + kMapAlloc) & 0x7FFFFFFF;
    const uintptr_t nodes = mem::rv<uintptr_t>(map + kMapNodes);
    if (!alloc || alloc > kMaxNodes || nodes < 0x10000) return 0;
    const size_t stride = kNodeValue + (size_t)F::attack_data.get();
    for (uint32_t i = 0; i < alloc; ++i) {
        const uintptr_t node = nodes + i * stride;
        if (mem::rv<int32_t>(node + kNodeKey) == type) return node + kNodeValue;
    }
    return 0;
}

using server::property;

Phase phase_of(int v) {
    if (v == state::charging) return Phase::Charging;
    if (v == state::ground_dash || v == state::air_dash || v == state::slide_dash) return Phase::Dashing;
    if (v == state::attacking) return Phase::Attacking;
    return Phase::None;
}

Kind kind_of(int v) {
    if (v == type::light) return Kind::Light;
    if (v == type::heavy) return Kind::Heavy;
    if (v == type::heavy_air) return Kind::HeavyAir;
    if (v == type::slide) return Kind::Slide;
    return Kind::None;
}

// The server's ability of class `cls` that client pawn `pawn` holds, by its
// handles; a small cache keeps each pawn's answer while its handle checks.
uintptr_t server_ability(uintptr_t pawn, const char* cls) {
    struct Cached { uintptr_t pawn; const char* cls; uint32_t handle; };
    static Cached cache[48];
    static int next = 0;
    for (const Cached& c : cache)
        if (c.pawn == pawn && c.cls == cls) {
            const uintptr_t e = c.handle ? server::from_handle(c.handle) : 0;
            const char* n = e ? server::class_name(e) : nullptr;
            if (n && !std::strcmp(n, cls)) return e;
        }
    uint32_t handles[64];
    const int count = abilities::handles(pawn, handles);
    for (int i = 0; i < count; ++i) {
        const uintptr_t e = server::from_handle(handles[i]);
        const char* n = e ? server::class_name(e) : nullptr;
        if (!n || std::strcmp(n, cls)) continue;
        cache[next] = {pawn, cls, handles[i]};
        next = (next + 1) % (int)(sizeof cache / sizeof cache[0]);
        return e;
    }
    return 0;
}
} // namespace

const char* phase_name(Phase p) {
    switch (p) {
    case Phase::Charging: return "charging";
    case Phase::Dashing: return "dashing";
    case Phase::Attacking: return "attacking";
    default: return "idle";
    }
}

const char* kind_name(Kind k) {
    switch (k) {
    case Kind::Light: return "light";
    case Kind::Heavy: return "heavy";
    case Kind::HeavyAir: return "heavy air";
    case Kind::Slide: return "slide";
    default: return "none";
    }
}

bool swing(uintptr_t pawn, Swing& out) {
    out = {};
    if (!pawn || !server::ready()) return false;
    for (const schema::Offset* o : {&F::state_start, &F::dash_start, &F::attack_state, &F::attack_type})
        if (!o->usable()) return false;
    const uintptr_t ability = server_ability(pawn, kMeleeClass);
    if (!ability) return false;
    const float now = server::time();
    if (!std::isfinite(now)) return false;

    out.now = now;
    out.state_start = mem::rv<float>(ability + F::state_start);
    out.dash_start = mem::rv<float>(ability + F::dash_start);
    const int raw_state = mem::rv<int32_t>(ability + F::attack_state);
    const int raw_type = mem::rv<int32_t>(ability + F::attack_type);
    out.phase = phase_of(raw_state);
    out.kind = kind_of(raw_type);
    out.pawn = ents::handle_of(pawn);

    const uintptr_t vd = server::vdata(ability);
    if (vd) {
        if (F::min_dash.usable()) out.min_dash = mem::rv<float>(vd + F::min_dash);
        if (F::collision_distance.usable()) out.collision = mem::rv<float>(vd + F::collision_distance);
        if (F::heavy_hold.usable()) out.heavy_hold = mem::rv<float>(vd + F::heavy_hold);
        if (F::light_max_hold.usable()) out.light_max_hold = mem::rv<float>(vd + F::light_max_hold);
        property(vd, "MeleeAttackLength", out.reach);
        property(vd, "MeleeHalfAngle", out.half_angle);
        const uintptr_t ad = out.kind != Kind::None ? attack_data(vd, raw_type) : 0;
        const int timeout = server::shapes().timeout;
        if (ad && timeout >= 0) {
            Attack& a = out.attack;
            a.heavy = mem::rv<uint8_t>(ad + F::heavy) != 0;
            a.parryable = mem::rv<uint8_t>(ad + F::can_parry) != 0;
            a.only_parrier = mem::rv<uint8_t>(ad + F::only_parrier) != 0;
            a.stuns = mem::rv<uint8_t>(ad + F::parry_stuns) != 0;
            a.wait_ground = mem::rv<uint8_t>(ad + F::wait_ground) != 0;
            a.timeout = mem::rv<float>(ad + timeout);
            a.known = std::isfinite(a.timeout) && a.timeout > 0 && a.timeout < 5 &&
                      F::cone_half_width.usable() && mem::read(ad + F::cone_half_width, &a.cone, sizeof a.cone);
        }
    }

    // The attacker's facing, from its server pawn: the view angles the
    // strike is aimed by (pitch and yaw; game/layout kMeleeViewSig). The
    // eye angles differ from those by the third-person camera's parallax,
    // so they stand in only when that field isn't found.
    if (out.phase == Phase::Dashing) {
        const uintptr_t sp = server::from_handle(out.pawn);
        const int view = server::shapes().melee_view;
        float pitch_yaw[2];
        if (sp && view >= 0 && mem::read(sp + view, pitch_yaw, sizeof pitch_yaw) && std::isfinite(pitch_yaw[0]) &&
            std::isfinite(pitch_yaw[1]) && std::fabs(pitch_yaw[0]) <= 90)
            out.facing = {pitch_yaw[0], pitch_yaw[1], 0};
        else if (!sp || !F::eye_angles.usable() || !mem::read(sp + F::eye_angles, &out.facing, sizeof out.facing))
            out.attack.known = false;
        if (out.kind == Kind::HeavyAir || out.kind == Kind::Heavy) {
            const auto& dir = out.kind == Kind::HeavyAir ? F::air_dir : F::goal_dir;
            if (!dir.usable() || !mem::read(ability + dir, &out.dash_dir, sizeof out.dash_dir))
                out.attack.known = false;
        }
    }

    // The hits it has queued.
    const int pend = server::shapes().pending;
    const int count = mem::rv<int32_t>(ability + pend);
    const uintptr_t data = mem::rv<uintptr_t>(ability + pend + 8);
    if (count > 0 && count <= L::kPendingMax && data >= 0x10000) {
        out.pending = count;
        for (int i = 0; i < count && i < Swing::kMaxPending; ++i) {
            const uintptr_t r = data + (uintptr_t)i * L::kPendingSize;
            Pending& p = out.hits[i];
            p.deadline = mem::rv<float>(r + L::kPendingDeadline);
            p.victim = mem::rv<uint32_t>(r + L::kPendingVictim);
            const uintptr_t ad = mem::rv<uintptr_t>(r + L::kPendingAttack);
            p.parryable = ad >= 0x10000 && mem::rv<uint8_t>(ad + F::can_parry) != 0;
        }
    }
    out.known = std::isfinite(out.state_start) && std::isfinite(out.dash_start);
    return out.known;
}

bool Punch::attack_window(float& from, float& until) const {
    if (!known || !state) return false;
    // m_flNextStateTime ends the current state. Only the windup and the
    // attack are used: the windup leads into the attack (by their names and
    // the VData's lengths); the order of the portal telegraphs before them
    // isn't read from the code, so they open no window.
    if (state == punch_state::windup) {
        from = next;
        until = next + attack;
        return true;
    }
    if (state == punch_state::attack) {
        from = now;
        until = next;
        return until > now;
    }
    return false;
}

bool punch(uintptr_t pawn, Punch& out) {
    out = {};
    if (!pawn || !server::ready()) return false;
    for (const schema::Offset* o : {&F::punch_at, &F::punch_state, &F::punch_next})
        if (!o->usable()) return false;
    const uintptr_t ability = server_ability(pawn, kPunchClass);
    if (!ability) return false;
    const float now = server::time();
    if (!std::isfinite(now)) return false;
    out.now = now;
    out.pawn = ents::handle_of(pawn);
    out.state = mem::rv<int32_t>(ability + F::punch_state);
    out.next = mem::rv<float>(ability + F::punch_next);
    out.at = mem::rv<V3>(ability + F::punch_at);
    if (const uintptr_t vd = server::vdata(ability)) {
        if (F::punch_telegraph.usable()) out.telegraph = mem::rv<float>(vd + F::punch_telegraph);
        if (F::punch_self.usable()) out.self_telegraph = mem::rv<float>(vd + F::punch_self);
        if (F::punch_windup.usable()) out.windup = mem::rv<float>(vd + F::punch_windup);
        if (F::punch_attack.usable()) out.attack = mem::rv<float>(vd + F::punch_attack);
        property(vd, "Radius", out.radius);
        property(vd, "PunchHalfHeight", out.half_height);
    }
    out.known = std::isfinite(out.next) && out.windup >= 0 && out.attack > 0;
    return out.known;
}

float observed_cooldown(float clock, float start, float end, float parry_start, bool cooling) {
    if (!(clock > 0 && end > clock) || !std::isfinite(end)) return 0;
    // The internal flag may be absent on another hero. A current cooldown
    // interval is sufficient. Never fabricate an end from a parry animation.
    if (start > 0 && start <= clock) return end;
    return start == 0 && cooling && parry_start > 0 && parry_start <= clock ? end : 0;
}

float parry_deadline(uintptr_t pawn, float clock) {
    namespace a = fields::ability;
    if (!pawn || !a::cooldown_end.usable() || !fields::entity::owner.usable()) return 0;
    const auto e = abilities::find(pawn, kParryClass);
    if (!e || ents::from_handle(mem::rv<uint32_t>(e + fields::entity::owner)) != pawn) return 0;
    const float end = mem::rv<float>(e + a::cooldown_end);
    if (!(end > clock)) return 0;
    const float start = a::cooldown_start.usable() ? mem::rv<float>(e + a::cooldown_start) : 0;
    const float parry_start = fields::parry::start.usable() ? mem::rv<float>(e + fields::parry::start) : 0;
    return observed_cooldown(clock, start, end, parry_start,
                             a::cooling.usable() && mem::rv<uint8_t>(e + a::cooling) == 1);
}

bool parry(uintptr_t local_pawn, Parry& out) {
    out = {};
    if (!local_pawn || !fields::parry::start.usable()) return false;
    const uintptr_t e = abilities::find(local_pawn, kParryClass);
    if (!e) return false;
    out.entity = e;
    out.start = mem::rv<float>(e + fields::parry::start);
    out.cooldown_end = mem::rv<float>(e + fields::ability::cooldown_end);
    if (fields::parry::active.usable())
        out.active = mem::rv<float>(e + fields::parry::active);
    if (!(out.active > 0 && out.active < 5)) {
        const uintptr_t vd = vdata::of(e);
        out.active = vd && fields::parry::active_time.usable() ? mem::rv<float>(vd + fields::parry::active_time) : 0;
    }
    out.known = std::isfinite(out.start) && out.active > 0 && out.active < 5;
    return out.known;
}

} // namespace gk::game::melee
