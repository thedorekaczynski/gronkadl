#include "features/combat/threats.h"
#include "features/combat/landing.h"
#include "features/combat/timed.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/los.h"
#include "game/properties.h"
#include "game/weapon.h"
#include "features/combat/sweep.h"
#include "core/clock.h"
#include "game/angles.h"
#include "game/states.h"
#include "game/server.h"
#include <cstring>
#include "game/casting.h"
#include "game/net.h"
#include <algorithm>
#include <cmath>
#include <iterator>

namespace gk::combat::threats {
namespace {
namespace T = game::threats;

constexpr float kPi = 3.14159265f;
constexpr float kStep = 1 / 64.f;
constexpr float kLockAngle = 60;      // degrees: in front of a lock-on caster
constexpr uint32_t kIndexMask = 0x7FFF; // an entity handle's index bits

// Each homing projectile's last headings: degrees off the line to you and to
// the nearest teammate, one sample per world (heading_on).
struct Heading {
    uint32_t handle = 0;
    uint64_t serial = 0;    // the world the newest sample came from
    int n = 0;              // samples kept, the newest at (n - 1) % kKeep
    static constexpr int kKeep = 8;
    float you[kKeep]{}, mate[kKeep]{};
};
Heading g_heading[16];
landing::Bomb g_bombs[16];

landing::Bomb& bomb_of(uint32_t handle) {
    auto* oldest = &g_bombs[0];
    for (auto& b : g_bombs) {
        if (b.handle == handle) return b;
        if (b.last < oldest->last) oldest = &b;
    }
    return *oldest;
}

} // namespace

float radius_of(uint32_t owner, const T::Threat& t) {
    namespace p = game::properties;
    const auto pawn = game::ents::from_handle(owner);
    if (!pawn || !game::fields::pawn::controller.usable()) return 0;
    const auto controller = game::ents::from_handle(mem::rv<uint32_t>(pawn + game::fields::pawn::controller));
    if (!controller || p::upgrade_tiers(controller, t.token) < 0) return 0;
    const char* key = t.prediction == T::Prediction::Stake ? "CaptureRadius" :
                      t.prediction == T::Prediction::Escape ? "EscapeRange" :
                      t.prediction == T::Prediction::Daggers ? "ExplosionRadius" : "Radius";
    const auto value = p::formula(pawn, controller, t.token, key);
    return value.source == p::Source::Formula && value.v > 0 ? value.v : 0;
}

namespace {
bool stake_landing(const T::Threat& t, const game::fired::Shot& s, float age, float tick, landing::Contact& out) {
    game::weapon::Bullet b;
    if (!game::weapon::bullet_from_data(game::properties::vdata_by_id(t.token), "primary", b)) return false;
    if (s.speed > 0) { b.speed = s.speed; b.speed_random = 0; }
    if (s.gravity > 0) b.gravity_scale = s.gravity;
    if (s.range > 0) b.range = s.range;
    game::ballistics::Flight f;
    if (!game::weapon::flight(b, f)) return false;
    f.tick = tick;
    f.ahead = 0;  // the fire event already supplies the launch position
    return landing::stake(s, f, age, [](V3 a, V3 end, float& frac) {
        return game::los::fraction(a, end, frac, game::los::kBudget / 2);
    }, out);
}

Heading& heading_of(uint32_t handle) {
    Heading* oldest = &g_heading[0];
    for (Heading& h : g_heading) {
        if (h.handle == handle) return h;
        if (h.serial < oldest->serial) oldest = &h;
    }
    *oldest = {};
    oldest->handle = handle;
    return *oldest;
}

V3 chest(V3 feet, const incoming::Body& b) { return feet + V3{0, 0, (b.low + b.high) * .5f}; }

// The victim's feet `t` seconds from now (clamped to the path; now before it).
V3 feet_at(const Victim& v, float t) { return v.path.n ? v.path.at(std::max(0.f, t)) : V3{}; }

float angle_off(V3 from, V3 dir, V3 to) {
    const V3 d = to - from;
    const float len = length(d);
    if (len < 1) return 0;
    return std::acos(std::clamp(dot(d, dir) / len, -1.f, 1.f)) * 180 / kPi;
}

// Distance from `p` to the line through `from` along unit `dir`, and how far along it.
float off_line(V3 from, V3 dir, V3 p, float& along) {
    const V3 d = p - from;
    along = dot(d, dir);
    return length(d - dir * along);
}

void fill(Danger& d, const T::Threat& t, uint32_t attacker, const Victim& v) {
    d.attacker = attacker;
    d.victim = v.handle;
    d.threat = &t;
    d.kit = game::kit::ability(t.id);
    d.stoppable = !t.through_invulnerable();
}

// A projectile flying from `p` at `speed`, starting `start` seconds from now:
// homing (steering at the victim's chest) or straight along `dir`. The
// first time it touches the victim, seconds from now; -1 when it doesn't
// within `life` seconds of flight.
float fly(V3 p, V3 dir, float speed, float radius, float tracking, float start, float life, const Victim& v) {
    if (!(speed > 0) || !std::isfinite(speed) || !(radius >= 0) || !std::isfinite(radius)) return -1;
    life = std::min(life, kAhead - std::max(0.f, start));
    if (start < 0) {
        if (-start > life) return -1;
        p = p + dir * (-start * speed);
        life += start;
        tracking += start;
        start = 0;
    }
    V3 feet = feet_at(v, start);
    if (life >= 0 && touches(p, radius, feet, v.body)) return start;
    for (float tau = 0; tau < life; tau += kStep) {
        const float t = start + tau;
        if (tau < tracking) {
            const V3 to = chest(feet, v.body) - p;
            const float len = length(to);
            if (len > 1e-3f) dir = to * (1 / len);
        }
        const float dt = std::min(kStep, life - tau);
        const V3 end = p + dir * (speed * dt);
        const V3 next = feet_at(v, t + dt);
        const float hit = Sweep(p - feet, end - next, v.body, radius).first();
        if (hit >= 0) return t + hit * dt;
        p = end;
        feet = next;
    }
    return -1;
}
} // namespace

const char* stage_name(Stage s) {
    switch (s) {
    case Stage::Casting: return "casting";
    case Stage::Channelling: return "channelling";
    case Stage::Flying: return "flying";
    case Stage::Impact: return "impact area";
    }
    return "?";
}

bool touches(V3 p, float radius, V3 feet, const incoming::Body& b) {
    // The capsule's axis from foot to head, the radius rounded on both ends.
    const float lo = feet.z + b.low + b.radius, hi = feet.z + std::max(b.low + b.radius, b.high - b.radius);
    const V3 axis{feet.x, feet.y, std::clamp(p.z, lo, hi)};
    return length(p - axis) <= radius + b.radius;
}

bool from_cast(const T::Threat& t, const Caster& c, const Timing& tm, const Victim& v, Danger& out) {
    out = {};
    if (t.delivery == T::Delivery::None || t.delivery == T::Delivery::Ground || t.placed() || t.timed() || v.path.n < 1) return false;
    if (t.delivery == T::Delivery::Unit && t.has(T::Flag::Movement)) return false;
    // Tracked items require an observed projectile. The reworked lift
    // only exists as a pending cast with a selected victim.
    if (t.delivery == T::Delivery::Homing && t.has(T::Flag::Item)) return false;
    const float t0 = tm.goes_off;
    if (!std::isfinite(t0) || !std::isfinite(tm.channel)) return false;
    if (!std::strcmp(t.id, "citadel_ability_psychic_lift") &&
        (!c.picked || c.picked != v.handle || t0 <= 0)) return false;
    const V3 feet0 = feet_at(v, t0);
    const V3 body0 = chest(feet0, v.body);
    const float dist = length(body0 - c.eye);
    const float reach = t.range > 0 ? t.range : 0;
    out.distance = dist;
    // A unit-targeted or homing cast picks its target as the cast starts and
    // keeps it: judged on where the victim is now, the nearest to that we
    // have, not where they run to during the delay.
    auto picked = [&] {
        if (c.picked) return c.picked == v.handle;
        const V3 at = chest(feet_at(v, 0), v.body);
        return reach > 0 && length(at - c.eye) <= reach + v.body.radius && angle_off(c.eye, c.aim, at) <= kPickAngle;
    };
    float land = -1, until = -1;
    bool line = false;
    float life = 0;
    switch (t.delivery) {
    case T::Delivery::Unit:
        // Lands once, as it goes off (Telekinesis: the lift as its channel
        // starts); its channel after that changes nothing.
        if (!picked() || t0 < 0) return false;
        land = until = t0;
        break;
    case T::Delivery::Homing:
        if (!picked()) return false;
        land = fly(c.eye, c.aim, t.speed, t.size, t.tracking > 0 ? t.tracking : kAhead,
                   t0, std::max(t.tracking, 1.f) + 1, v);
        until = land;
        break;
    case T::Delivery::Projectile:
    case T::Delivery::Bullet: {
        life = t.speed > 0 && reach > 0 ? reach / t.speed : kAhead;
        land = fly(c.eye, c.aim, t.speed, t.size, 0, t0, life, v);
        until = land;
        line = t.sidesteppable();
        break;
    }
    case T::Delivery::Aimed: {
        float along = 0;
        const float off = off_line(c.eye, c.aim, body0, along);
        if (along < -v.body.radius || along > reach + t.radius + v.body.radius) return false;
        if (off > std::max(t.radius, v.body.radius) + v.body.radius) return false;
        land = std::max(0.f, t0);
        until = t0 + tm.channel;
        break;
    }
    case T::Delivery::Around: {
        if (t.radius <= 0) return false;
        const V3 d = feet0 - c.feet;
        if (std::hypot(d.x, d.y) > t.radius + v.body.radius) return false;
        land = std::max(0.f, t0);
        until = t0 + tm.channel;
        break;
    }
    case T::Delivery::LockOn: {
        const float cone = t.cone > 0 ? t.cone : kLockAngle;
        if (reach <= 0 || dist > reach + v.body.radius || angle_off(c.eye, c.aim, body0) > cone) return false;
        // Locked once it has seen us for its lock time from when it goes off.
        land = std::max(0.f, t0) + t.lock;
        until = std::max(land, t0 + tm.channel);
        out.grace = t.lock;
        break;
    }
    default: return false;
    }
    if (land < 0) return false;
    // Some land a while after going off or hitting (Knockdown's stun 2 s on).
    land += t.after;
    until += t.after;
    if (land > kAhead) return false;
    const float grace = out.grace;
    fill(out, t, c.handle, v);
    out.selected = c.picked && c.picked == v.handle;
    out.grace = grace;
    out.stage = t0 > 0 ? Stage::Casting : Stage::Channelling;
    out.earliest = land;
    out.latest = std::max(land, until);
    if (line) {
        out.line = true;
        out.from = c.eye;
        out.velocity = c.aim * t.speed;
        out.launch = t0;
        out.size = t.size;
        out.life = life;
    }
    return true;
}

bool from_projectile(const T::Threat* t, const Flying& p, const Victim& v, Danger& out) {
    out = {};
    if (v.path.n < 1 || !(p.life > 0) || !std::isfinite(p.life)) return false;
    if (t && (t->delivery == T::Delivery::Unit || t->delivery == T::Delivery::None || t->placed() || t->timed())) return false;
    const bool item = t && t->delivery == T::Delivery::Homing && t->has(T::Flag::Item);
    if (item && !p.target) return false;
    float speed = length(p.velocity);
    V3 dir{};
    if (!std::isfinite(speed)) return false;
    if (speed >= 1) dir = p.velocity * (1 / speed);
    else if (item && p.launch_speed > 0 && std::isfinite(p.launch_speed)) {
        // A confirmed lock can precede the first velocity sample.
        speed = p.launch_speed;
        const V3 to = chest(feet_at(v, 0), v.body) - p.at;
        if (length(to) > 0) dir = to * (1 / length(to));
    } else return false;
    // An observed lock takes precedence over the instantaneous heading.
    if (p.target && p.target != v.handle) return false;
    const float tracking = t && t->delivery == T::Delivery::Homing && t->tracking <= 0 ? p.life : p.tracking;
    const bool homing = tracking > 0;
    if (homing && !p.target && angle_off(p.at, dir, chest(feet_at(v, 0), v.body)) > 35) return false;
    const float radius = p.radius > 0 ? p.radius : (t && t->size > 0 ? t->size : 8);
    const float age = std::isfinite(p.age) && p.age > 0 ? p.age : 0;
    float land = fly(p.at, dir, speed, radius, tracking, -age, std::min(p.life, kAhead), v);
    if (land < 0) return false;
    if (t) land += t->after;
    if (land > kAhead) return false;
    static const T::Threat kUnknown{"", 0, T::Delivery::Projectile, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    fill(out, t ? *t : kUnknown, 0, v);
    if (!t) out.threat = nullptr, out.kit = nullptr;
    out.stage = Stage::Flying;
    out.earliest = out.latest = land;
    out.selected = p.target && p.target == v.handle;
    out.sure = !homing;
    out.distance = length(chest(feet_at(v, 0), v.body) - p.at);
    if (!homing && t && t->sidesteppable()) {
        out.line = true;
        out.from = p.at;
        out.velocity = p.velocity;
        out.launch = -age;
        out.size = radius;
        out.life = std::min(p.life, kAhead);
    }
    return true;
}

bool heading_on(const float* off_you, const float* off_mate, int n) {
    if (!off_you || !off_mate || n < kHeadingSamples) return false;
    float you[32], mate[32];
    int a = 0, b = 0;
    for (int i = 0; i < n && i < 32; ++i) {
        if (off_you[i] >= 0) you[a++] = off_you[i];
        if (off_mate[i] >= 0) mate[b++] = off_mate[i];
    }
    if (a < kHeadingSamples) return false;
    std::sort(you, you + a);
    const float mid = you[a / 2];
    if (mid > kHeadingOn) return false;
    if (!b) return true;
    std::sort(mate, mate + b);
    return mate[b / 2] >= mid + kHeadingApart;
}

bool accepts_shot(const T::Threat& t, const game::fired::Shot& s) {
    if (!s.as_bullet || s.removed || !t.predictable()) return false;
    if (t.delivery == T::Delivery::Bullet) return true;
    // Grapple Arm has both records. Its actual launch carries the bullet
    // flag and the hook subclass even when no projectile entity appears.
    return t.sidesteppable() && s.subclass && s.subclass == t.token;
}

bool from_shot(const T::Threat* t, const game::fired::Shot& s, float age, const Victim& v, Danger& out) {
    out = {};
    if (!s.as_bullet || s.removed || !(age >= 0) || !std::isfinite(age)) return false;
    const float speed = s.speed > 0 ? s.speed : (t ? t->speed : 0);
    if (speed <= 0) return false;
    const float range = s.range > 0 ? s.range : (t ? t->range : 0);
    const float life = (range > 0 ? range / speed : kAhead) - age;
    if (life <= 0) return false;
    const V3 dir = game::forward({s.angles.x, s.angles.y});
    Flying f;
    f.at = s.origin + dir * (speed * age);
    f.velocity = dir * speed;
    f.radius = s.radius > 0 ? s.radius : (t ? t->size : 0);
    f.life = life;
    return from_projectile(t, f, v, out);
}

int scan(const game::World& w, Danger* out, int max, int* casts, int command_tick) {
    if (casts) *casts = 0;
    const double age = now() - w.time;
    if (!w.in_match || !w.local.valid || !w.local.pawn || !out || max <= 0 ||
        !(age >= 0 && age <= .1)) return 0;
    const game::LocalPlayer& lp = w.local;
    Victim me;
    me.handle = lp.pawn;
    me.body = incoming::body_of(lp);
    // Preserve climb and descent. The dash planner uses the same velocity.
    me.path.n = std::min(Track::kMax, (int)(kAhead / me.path.dt) + 1);
    for (int i = 0; i < me.path.n; ++i) {
        const float t = i * me.path.dt;
        me.path.p[i] = lp.origin + lp.velocity * t;
    }
    // How much older than the command's run what the client sees is: the
    // commands' lead, and a tick of interpolation.
    const game::net::Clock clock = game::net::clock();
    const float seen_age = clock.known ? clock.lead_s() + clock.interval : 0;
    int n = 0;
    // Full invulnerability only. Damage immunity alone need not block a disable.
    const bool protected_now = lp.states.known() && lp.states.has(game::states::invulnerable);
    auto add = [&](const Danger& d) {
        if (!d.threat || !d.threat->predictable() || (protected_now && d.stoppable)) return;
        if (n < max) out[n++] = d;
        else {
            auto* last = std::max_element(out, out + n, [](const Danger& a, const Danger& b) {
                return a.earliest < b.earliest;
            });
            if (d.earliest < last->earliest) *last = d;
        }
    };

    timed::scan(w, me, command_tick, add);

    // Ability bullets the server said enemy heroes fired: the shooter by its
    // entity index, the ability by its entity's index among the shooter's
    // slots.
    game::fired::Shot shots[48];
    const double t_now = now();
    const int ns = game::fired::recent(shots, 48, t_now, kAhead, true);
    for (int i = 0; i < ns; ++i) {
        const game::fired::Shot& s = shots[i];
        if (!s.as_bullet || s.removed || s.shooter < 0) continue;
        const game::Hero* h = nullptr;
        for (int k = 0; k < w.heroes; ++k)
            if ((int)(w.hero[k].handle & kIndexMask) == s.shooter) h = &w.hero[k];
        if (!h || !h->enemy) continue;
        const T::Threat* t = nullptr;
        for (const auto& sl : h->slot)
            if (sl.handle && sl.kit && s.ability >= 0 && (int)(sl.handle & kIndexMask) == s.ability)
                t = T::by_id(sl.kit->id);
        // A hero may have a known kit but no client entity for the slot.
        // Accept a matching subclass only for an ability the shooter holds.
        if (!t && s.subclass) {
            const auto* sub = T::by_token(s.subclass);
            if (sub) {
                for (const auto& sl : h->slot)
                    if (sl.kit && !std::strcmp(sl.kit->id, sub->id)) t = sub;
                for (int k = 0; k < h->items && k < game::Hero::kMaxItems; ++k)
                    if (h->item[k] == s.subclass) t = sub;
            }
        }
        if (!t || !accepts_shot(*t, s)) continue;
        Danger d;
        const float elapsed = float(t_now - s.time) + seen_age;
        if (t->prediction == T::Prediction::Stake) {
            landing::Contact hit;
            if (!clock.known || !stake_landing(*t, s, elapsed, clock.interval, hit) ||
                !landing::predict(*t, hit, radius_of(h->handle, *t), me, d)) continue;
        } else if (!from_shot(t, s, elapsed, me, d)) continue;
        d.attacker = h->handle;
        d.source = s.shot_id;
        add(d);
    }

    // Casts under way, from the server.
    game::casting::Cast cs[24];
    const int nc = game::casting::scan(w, cs, 24);
    for (int i = 0; i < nc; ++i) {
        const game::casting::Cast& c = cs[i];
        if (!c.enemy || !c.kit) continue;
        if (casts) ++*casts;
        const T::Threat* t = T::by_id(c.kit->id);
        if (!t || !c.in_delay || !(c.delay_end() > c.now) ||
            (t->prediction != T::Prediction::Pulse && t->prediction != T::Prediction::SelectedLift)) continue;
        const game::Hero* h = nullptr;
        for (int k = 0; k < w.heroes; ++k)
            if (w.hero[k].handle == c.pawn) h = &w.hero[k];
        if (!h) continue;
        Caster k;
        if (t->prediction == T::Prediction::SelectedLift) {
            if (!game::server::lift_targets(c.handle, me.handle)) continue;
            k.picked = me.handle;
        }
        k.handle = c.pawn;
        k.feet = c.has_place ? c.origin : h->origin;
        const float eye = h->has_head ? std::max(32.f, h->head.z - h->origin.z) : 64.f;
        k.eye = k.feet + V3{0, 0, eye};
        k.aim = game::forward({c.facing.x, c.facing.y});
        const Timing tm{c.delay_end() - c.now, 0};
        Danger d;
        if (from_cast(*t, k, tm, me, d)) {
            d.source = c.handle;
            add(d);
        }
    }

    // Projectiles in flight (the owl is one).
    for (int i = 0; i < w.units; ++i) {
        const game::Unit& u = w.unit[i];
        if ((u.kind != game::UnitKind::Projectile && u.kind != game::UnitKind::Owl) || !u.enemy) continue;
        const T::Threat* t = T::by_token(u.ability);
        if (!t || !t->predictable() || t->timed() || u.dormant) continue;
        if (t->prediction == T::Prediction::ArmedBlast) {
            landing::Contact hit;
            Danger d;
            if (!clock.known || !bomb_of(u.handle).observe(u, w.clock, clock.interval, seen_age, hit) ||
                hit.first + t->after <= 0 || !landing::predict(*t, hit, radius_of(u.owner, *t), me, d)) continue;
            d.attacker = u.owner;
            d.source = u.handle;
            add(d);
            continue;
        }
        if (t->delivery != T::Delivery::Projectile && t->delivery != T::Delivery::Homing) continue;
        if (t->sidesteppable() && std::any_of(out, out + n, [&](const Danger& x) {
                return x.line && x.attacker == u.owner && x.threat == t;
            })) continue;
        Flying f;
        bool inferred = false;
        if (t && t->delivery == T::Delivery::Homing && t->has(T::Flag::Item)) {
            if (game::server::ready()) {
                if (!game::server::projectile_targets(u.handle, me.handle)) continue;
            } else {
                // Its heading against you and your teammates, once per world.
                Heading& hd = heading_of(u.handle);
                if (hd.serial != w.serial) {
                    hd.serial = w.serial;
                    // Its own move: the sent velocity can point off its path while it turns.
                    const float speed = length(u.motion);
                    const V3 dir = speed >= 1 ? u.motion * (1 / speed) : V3{};
                    const float off_you = speed >= 1 ? angle_off(u.origin, dir, chest(lp.origin, me.body)) : -1;
                    float off_mate = -1;
                    for (int k = 0; k < w.heroes && off_you >= 0; ++k) {
                        const game::Hero& m = w.hero[k];
                        if (m.enemy || !m.alive || m.dormant) continue;
                        const V3 at = m.has_body ? m.chest : m.origin + V3{0, 0, (m.mins.z + m.maxs.z) * .5f};
                        const float off = angle_off(u.origin, dir, at);
                        if (off_mate < 0 || off < off_mate) off_mate = off;
                    }
                    hd.you[hd.n % Heading::kKeep] = off_you;
                    hd.mate[hd.n % Heading::kKeep] = off_mate;
                    ++hd.n;
                }
                if (!heading_on(hd.you, hd.mate, std::min(hd.n, Heading::kKeep))) continue;
                inferred = true;
            }
            f.target = me.handle;
        }
        f.at = u.origin;
        f.age = seen_age;
        // A homing one's heading is its own move (Unit::motion); a straight
        // one's sent velocity is its flight.
        const bool homes = t && (t->delivery == T::Delivery::Homing || t->tracking > 0);
        f.velocity = homes && length(u.motion) >= 1 ? u.motion : u.velocity;
        f.launch_speed = u.speed;
        if (u.lifetime > 0 && u.born > 0) f.life = std::max(0.f, u.born + u.lifetime - w.clock);
        if (t && t->tracking > 0 && u.born > 0) f.tracking = std::max(0.f, u.born + t->tracking - w.clock);
        Danger d;
        if (from_projectile(t, f, me, d)) {
            d.attacker = u.owner;
            d.source = u.handle;
            d.inferred = inferred;
            if (inferred) d.selected = false;
            add(d);
        }
    }
    std::sort(out, out + n, [](const Danger& a, const Danger& b) { return a.earliest < b.earliest; });
    return n;
}

} // namespace gk::combat::threats
