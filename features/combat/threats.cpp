#include "features/combat/threats.h"
#include "features/combat/cues.h"
#include "features/combat/fencer.h"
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
#include "game/convars.h"
#include "game/lagcomp.h"
#include "game/net.h"
#include "game/particles.h"
#include "core/mem.h"
#include "core/log.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>

namespace gk::combat::threats {
namespace {
namespace T = game::threats;

constexpr float kPi = 3.14159265f;
constexpr float kStep = 1 / 64.f;
constexpr float kLockAngle = 60;      // degrees: in front of a lock-on caster
constexpr uint32_t kIndexMask = 0x7FFF; // an entity handle's index bits

// Each homing projectile's last headings: degrees off the line to you and to
// the nearest teammate, one sample per world (heading_on), until they name
// you.
struct Heading {
    uint32_t handle = 0;
    uint64_t serial = 0;    // the world the newest sample came from
    int n = 0;              // samples kept, the newest at (n - 1) % kKeep
    bool on = false;        // named you: kept for its flight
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
                      t.prediction == T::Prediction::Daggers ? "ExplosionRadius" :
                      !std::strcmp(t.id, "ability_werewolf_cripplingslash") ? "SlashRadius" : "Radius";
    const auto value = p::formula(pawn, controller, t.token, key);
    return value.source == p::Source::Formula && value.v > 0 ? value.v : 0;
}

namespace {
// A shot can arrive just after the destroy for the same server tick.
// A charge or its expiry alone is never a flight.
bool charged_launch(const T::Threat& t, const game::fired::Shot& s, double now, float tick) {
    if (!accepts_shot(t, s)) return false;
    game::particles::Particle p[16];
    const int n = game::particles::for_ability(t.token, p, 16, now, 12);
    for (int i = 0; i < n; ++i)
        if (p[i].entity == s.shooter && p[i].has_field(t.id, "m_ChargingModifier.m_FullyChargedParticle") &&
            charged_shot(t, s, p[i].time, p[i].ended, tick)) return true;
    return false;
}

// Stake's bullet `age` seconds after it was fired, from its weapon record
// as the game built it (read live: a gravity scale the data leaves out is
// the record's default) with the fire event's overrides. The event's
// position and angles are the launch's, the aim's raise included.
bool stake_flight(const T::Threat& t, const game::fired::Shot& s, float age, Flying& f) {
    f = {};
    game::weapon::Bullet b;
    if (!s.as_bullet || s.removed || !(age >= 0) || !std::isfinite(age) ||
        !game::weapon::bullet_from_data(game::properties::vdata_by_id(t.token), "primary", b)) return false;
    if (s.speed > 0) { b.speed = s.speed; b.speed_random = 0; }
    if (s.gravity > 0) b.gravity_scale = s.gravity;
    if (s.range > 0) b.range = s.range;
    game::ballistics::Flight fl;
    if (!game::weapon::flight(b, fl) || fl.spread != 0 || !(fl.speed > 0) || !(fl.gravity >= 0)) return false;
    game::fired::Shot shot = s;
    shot.speed = fl.speed;
    shot.range = fl.range;
    shot.gravity = 1;   // fl.gravity has the world's gravity in it
    if (!shot_flight(&t, shot, age, fl.gravity, f)) return false;
    if (fl.lifetime > 0) f.life = std::min(f.life, fl.lifetime - age);
    return f.life > 0;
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

// Each blast's arc through the world (Arc), kept so a chord is traced once:
// the trace budget is shared with the dash's own route probe.
struct ArcMemo {
    uint32_t source = 0;
    const T::Threat* threat = nullptr;
    double sample = -10;     // now() at the sample the arc counts from
    V3 at{}, velocity{};
    float gravity = 0;
    Arc arc;
};
ArcMemo g_arcs[16];
constexpr double kArcKept = .5;   // seconds an unused arc is kept
constexpr float kArcSame = 16;    // units a new sample may stray from the kept flight

ArcMemo* arc_memo(uint32_t source, const T::Threat* t, double sample) {
    for (ArcMemo& m : g_arcs)
        if (m.source == source && m.threat == t && std::fabs(sample - m.sample) < kArcKept) return &m;
    return nullptr;
}

// What is known of this flight's arc, moved to `sample`; nothing when the
// flight isn't the one kept (it turned, bounced or is new).
Arc recall_arc(uint32_t source, const T::Threat* t, const Flying& f, double sample) {
    const ArcMemo* m = source ? arc_memo(source, t, sample) : nullptr;
    if (!m) return {};
    const float dt = float(sample - m->sample);
    const V3 then = m->at + m->velocity * dt - V3{0, 0, .5f * m->gravity * dt * dt};
    if (length(then - f.at) > kArcSame) return {};
    Arc a;
    a.clear = std::max(0.f, m->arc.clear - dt);
    a.wall = m->arc.wall >= 0 ? std::max(0.f, m->arc.wall - dt) : -1;
    return a;
}

void keep_arc(uint32_t source, const T::Threat* t, const Flying& f, double sample, const Arc& a) {
    if (!source) return;
    ArcMemo* slot = arc_memo(source, t, sample);
    if (!slot) {
        slot = &g_arcs[0];
        for (ArcMemo& m : g_arcs)
            if (m.sample < slot->sample) slot = &m;
    }
    *slot = {source, t, sample, f.at, f.velocity, f.gravity, a};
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
// within `life` seconds of flight. A straight one falls at `gravity`.
float fly(V3 p, V3 dir, float speed, float radius, float tracking, float start, float life, const Victim& v,
          float gravity = 0) {
    if (!(speed > 0) || !std::isfinite(speed) || !(radius >= 0) || !std::isfinite(radius)) return -1;
    if (!(gravity > 0) || !std::isfinite(gravity) || tracking > 0) gravity = 0;
    life = std::min(life, kAhead - std::max(0.f, start));
    V3 vel = dir * speed;
    if (start < 0) {
        if (-start > life) return -1;
        p = p + vel * -start - V3{0, 0, .5f * gravity * start * start};
        vel.z += gravity * start;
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
            if (len > 1e-3f) vel = to * (speed / len);
        }
        const float dt = std::min(kStep, life - tau);
        const V3 end = p + vel * dt - V3{0, 0, .5f * gravity * dt * dt};
        vel.z -= gravity * dt;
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
    // A circle around the caster as it goes off: leaving it before then
    // escapes it, so the dash can judge it as an impact area.
    if (t.prediction == T::Prediction::Pulse && t.delivery == T::Delivery::Around) {
        out.area = true;
        out.center = c.feet;
        out.radius = t.radius;
    }
    return true;
}

bool lift_from_particle(const game::particles::Particle& p, const game::Hero* heroes, int n, const Victim& v,
                        float since, float seen_age, Danger& out) {
    out = {};
    static const T::Threat* lift = T::by_id("citadel_ability_psychic_lift");
    cues::Cue cue;
    if (!lift || !(lift->delay > 0) || !(since >= 0) || !(seen_age >= 0) || !std::isfinite(since) ||
        v.path.n < 1 || p.ended > 0 || !p.has_field(lift->id, "m_TargetParticle") ||
        !cues::read(p, heroes, n, v.handle, cue) || !cue.you)
        return false;
    const game::Hero* h = nullptr;
    for (int k = 0; k < n; ++k)
        if (heroes[k].handle == cue.caster && heroes[k].enemy && heroes[k].alive) h = &heroes[k];
    if (!h) return false;
    Caster k;
    k.picked = v.handle;
    k.handle = h->handle;
    k.feet = h->origin;
    k.eye = h->origin + V3{0, 0, h->has_head ? std::max(32.f, h->head.z - h->origin.z) : 64.f};
    // A unit cast's aim plays no part: it is on you.
    const V3 to = chest(feet_at(v, 0), v.body) - k.eye;
    k.aim = length(to) > 1 ? to * (1 / length(to)) : V3{1, 0, 0};
    if (!from_cast(*lift, k, {lift->delay - since - seen_age, 0}, v, out)) return false;
    out.source = p.index;
    return true;
}

bool from_spot(const T::Threat& t, V3 at, float radius, float goes_off, const Victim& v, Danger& out) {
    out = {};
    if (!t.spot() || v.path.n < 1 || !(radius > 0) || !std::isfinite(radius) || !std::isfinite(goes_off) ||
        !std::isfinite(at.x + at.y + at.z))
        return false;
    const float land = std::max(0.f, goes_off), until = goes_off + kSpotThink;
    if (until < 0 || land > kAhead) return false;
    // Where the victim will be when it lands: inside the circle, and not a
    // floor away from it.
    const V3 off = feet_at(v, land) - at;
    if (std::hypot(off.x, off.y) > radius + v.body.radius || std::fabs(off.z) > radius) return false;
    fill(out, t, 0, v);
    out.stage = Stage::Impact;
    out.earliest = land;
    out.latest = until;
    out.sure = true;
    out.distance = length(chest(feet_at(v, 0), v.body) - at);
    out.area = true;
    out.center = at;
    out.radius = radius;
    return true;
}

bool from_projectile(const T::Threat* t, const Flying& p, const Victim& v, Danger& out) {
    out = {};
    if (v.path.n < 1 || !(p.life > 0) || !std::isfinite(p.life)) return false;
    if (t && (t->delivery == T::Delivery::Unit || (t->delivery == T::Delivery::None && !t->charged()) ||
              t->placed() || t->timed())) return false;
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
    const float gravity = !homing && p.gravity > 0 && std::isfinite(p.gravity) ? p.gravity : 0;
    float land = fly(p.at, dir, speed, radius, tracking, -age, std::min(p.life, kAhead), v, gravity);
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
    if (!homing && t && (t->sidesteppable() || t->charged())) {
        out.line = true;
        out.from = p.at;
        out.velocity = p.velocity;
        out.gravity = gravity;
        out.launch = -age;
        out.size = radius;
        out.life = std::min(p.life, kAhead);
    }
    return true;
}

int from_blast(const T::Threat& t, const Flying& p, float radius, const Mark* marks, int n_marks,
               Trace trace, const Victim& v, Danger out[2], Arc* arc) {
    if (!out) return 0;
    out[0] = out[1] = {};
    const float speed = length(p.velocity);
    const float age = std::isfinite(p.age) && p.age > 0 ? p.age : 0;
    const float g = p.gravity > 0 && std::isfinite(p.gravity) ? p.gravity : 0;
    if (!t.goes_off() || !trace || v.path.n < 1 || !(p.life > 0) || !std::isfinite(p.life + speed + length(p.at)) ||
        !(speed >= 1) || !(radius > 0) || !std::isfinite(radius) || n_marks < 0 || (n_marks && !marks)) return 0;
    const float size = p.radius > 0 ? p.radius : (t.size > 0 ? t.size : 8);
    // Seconds of flight from the sample: its life, at most as far as we look.
    const float life = std::min(p.life, kAhead + age);
    auto at = [&](float tau) { return p.at + p.velocity * tau - V3{0, 0, .5f * g * tau * tau}; };
    // A body `tau` seconds after the sample, moving straight from now.
    auto touch = [&](V3 a, V3 b, V3 fa, V3 fb, const incoming::Body& body) {
        return Sweep(a - fa, b - fb, body, size).first();
    };
    // Chords short enough that the arc strays under 4 u from them, each
    // traced once from where the world was last known; the bodies are
    // checked a step at a time along it.
    const float chord = g > 0 ? std::min(.25f, std::sqrt(32.f / g)) : .25f;
    constexpr float kEps = 1e-3f;
    Arc local;
    Arc& w = arc ? *arc : local;
    if (!(w.clear >= 0) || !std::isfinite(w.clear + w.wall)) w = {};
    for (int traces = 0; w.wall < 0 && w.clear < life - kEps && traces < kArcTraces; ++traces) {
        const float a = w.clear, b = std::min(life, a + chord);
        float frac = 1;
        if (!trace(at(a), at(b), frac) || !(frac >= 0 && frac <= 1)) break;
        if (frac < 1) w.wall = a + (b - a) * frac;
        else w.clear = b;
    }
    const float wall = w.wall;
    // How far the world is known: to its wall, else as far as traced clear.
    // Past that the rest is still flown for the direct hit.
    const float known_to = wall >= 0 ? wall : w.clear;
    const bool known = wall >= 0 || w.clear >= life - kEps;
    const float stop = wall >= 0 ? std::min(wall, life) : life;
    float hit_me = -1, end = -1;
    V3 where{};
    // Past a body's contact the flight is still swept for you: that body
    // may step aside.
    for (float a = 0; a < stop && (end < 0 || hit_me < 0); a += chord) {
        const float b = std::min(stop, a + chord);
        // Only the marks this chord can reach are stepped through.
        constexpr int kMarks = 64;
        bool near[kMarks]{};
        const float mid = (a + b) * .5f;
        const float half = length(at(b) - at(a)) * .5f + 4;
        for (int k = 0; k < n_marks && k < kMarks && end < 0; ++k) {
            const Mark& m = marks[k];
            const V3 c = m.feet + m.velocity * (mid - age) + V3{0, 0, (m.body.low + m.body.high) * .5f};
            const float reach = half + length(m.velocity) * (b - a) * .5f + (m.body.high - m.body.low) * .5f +
                                m.body.radius + size;
            near[k] = length(c - at(mid)) <= reach;
        }
        for (float s = a; s < b && (end < 0 || hit_me < 0); s += kStep) {
            const float e = std::min(b, s + kStep);
            const V3 pa = at(s), pb = at(e);
            // Before the command's run it is history: only what's ahead counts.
            if (hit_me < 0 && e > age) {
                const float x = touch(pa, pb, feet_at(v, s - age), feet_at(v, e - age), v.body);
                if (x >= 0 && s + x * (e - s) >= age) hit_me = s + x * (e - s);
            }
            for (int k = 0; k < n_marks && k < kMarks && end < 0; ++k) {
                if (!near[k]) continue;
                const Mark& m = marks[k];
                const float x = touch(pa, pb, m.feet + m.velocity * (s - age), m.feet + m.velocity * (e - age), m.body);
                if (x >= 0) {
                    end = s + x * (e - s);
                    where = at(end);
                }
            }
        }
    }
    const bool on_body = end >= 0;
    if (end < 0 && wall >= 0 && wall <= life) {
        end = wall;
        where = at(wall);
    }
    // A removal blast also goes off where its flight runs out in the open.
    if (end < 0 && known && t.has(T::Flag::EndBlast) && p.life <= kAhead + age) {
        end = p.life;
        where = at(end);
    }
    // Its direct hit comes first only when it reaches you before what ends
    // it. A body in front only shields you while it stays there.
    const bool shielded = hit_me >= 0 && on_body && hit_me > end;
    if (hit_me >= 0 && end >= 0 && hit_me > end && !shielded) hit_me = -1;
    // An end on a body past the known world may never be reached.
    const bool end_known = end >= 0 && end <= known_to + kEps;
    int n = 0;
    // A shielded hit's line runs on past the body, as far as the world lets it.
    const float flown = shielded ? (wall >= 0 ? std::min(wall, life) : known ? life : -1)
                                 : end >= 0 ? end : (known ? life : -1);
    if (hit_me >= 0 && hit_me - age <= kAhead) {
        Danger& d = out[n++];
        fill(d, t, 0, v);
        d.stage = Stage::Flying;
        d.earliest = d.latest = hit_me - age;
        d.sure = true;
        d.shielded = shielded;
        d.distance = length(chest(feet_at(v, 0), v.body) - at(age));
        d.line = true;
        d.from = p.at;
        d.velocity = p.velocity;
        d.gravity = g;
        d.launch = -age;
        d.size = size;
        // Past you as far as it is known to fly, so a dash along it is judged.
        d.life = std::min(flown >= 0 ? flown : hit_me, kAhead + age);
    }
    const float when = end - age;
    // A blast: the server centres it where the contact tick's step ends, up
    // to a step of flight past the contact. Stake captures where its bullet's
    // trace stops, every unit whose capsule (radius half its hull's
    // horizontal diagonal) is within the capture radius.
    const float reach = t.blast() ? radius + speed * kStep
                                  : radius + std::hypot(v.body.radius, v.body.half_y) - v.body.radius;
    if (end_known && when > 0 && when <= kAhead && (n || touches(where, reach, feet_at(v, when), v.body))) {
        Danger& d = out[n++];
        fill(d, t, 0, v);
        d.stage = Stage::Impact;
        // A tick either side: the server steps it on its own ticks.
        d.earliest = std::max(0.f, when - kStep);
        d.latest = std::min(kAhead, when + kStep);
        d.sure = true;
        d.distance = length(v.path.p[0] - where);
        d.area = true;
        d.center = where;
        d.radius = reach;
    }
    return n;
}

bool charged_shot(const T::Threat& t, const game::fired::Shot& s,
                  double start, double end, float tick) {
    return t.charged() && accepts_shot(t, s) && start > 0 && start <= s.time &&
           tick > 0 && tick < .1f && (end == 0 || (end >= start && s.time <= end + tick));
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
    if (s.removed || !t.predictable()) return false;
    if (t.charged()) return s.from_gun && s.radius > 0 && s.radius == t.size;
    if (!s.as_bullet) return false;
    if (t.delivery == T::Delivery::Bullet) return true;
    // A projectile row that has a bullet record too: a launch that carries
    // the bullet flag and the ability's own subclass is that bullet, with no
    // projectile entity.
    return t.sidesteppable() && s.subclass && s.subclass == t.token;
}

bool shot_flight(const T::Threat* t, const game::fired::Shot& s, float age, float sv_gravity, Flying& f) {
    f = {};
    if (s.removed || !(age >= 0) || !std::isfinite(age)) return false;
    if (t && t->charged() ? !accepts_shot(*t, s) : !s.as_bullet) return false;
    const float speed = s.speed > 0 ? s.speed : (t ? t->speed : 0);
    if (!(speed > 0) || !std::isfinite(speed)) return false;
    const float range = s.range > 0 ? s.range : (t ? t->range : 0);
    const float life = (range > 0 ? range / speed : kAhead) - age;
    if (life <= 0) return false;
    const float scale = s.gravity > 0 ? s.gravity : (t ? t->gravity : 0);
    const float g = sv_gravity > 0 && scale > 0 && std::isfinite(sv_gravity * scale) ? sv_gravity * scale : 0;
    const V3 dir = game::forward({s.angles.x, s.angles.y});
    // The server steps a bullet in ticks, its speed first: at every step's
    // end the bullet is g dt / 2 per second of flight below the continuous
    // arc, the arc launched that much lower.
    const V3 v0 = dir * speed - V3{0, 0, .5f * g * kStep};
    f.at = s.origin + v0 * age - V3{0, 0, .5f * g * age * age};
    f.velocity = v0 - V3{0, 0, g * age};
    f.gravity = g;
    f.radius = s.radius > 0 ? s.radius : (t ? t->size : 0);
    f.life = life;
    return true;
}

bool fit_launch(V3 launch_at, V3 launch_velocity, float gravity, V3 seen, ArcFit& out) {
    out = {};
    const float across = std::hypot(launch_velocity.x, launch_velocity.y);
    if (!(across >= 50) || !std::isfinite(across) || !(gravity >= 0) || !std::isfinite(gravity) ||
        (launch_at.x == 0 && launch_at.y == 0 && launch_at.z == 0)) return false;
    const V3 d = seen - launch_at;
    const float along = (d.x * launch_velocity.x + d.y * launch_velocity.y) / across;
    // The networked points round, and the server steps the arc a tick at a
    // time: a few units, growing with the flight.
    const float tolerance = 16 + .02f * std::fabs(along);
    if (along < -tolerance) return false;
    const float flown = std::max(0.f, along / across);
    const V3 on = launch_at + launch_velocity * flown - V3{0, 0, .5f * gravity * flown * flown};
    out.flown = flown;
    out.off = length(on - seen);
    out.velocity = launch_velocity - V3{0, 0, gravity * flown};
    return out.off <= tolerance;
}

bool from_shot(const T::Threat* t, const game::fired::Shot& s, float age, const Victim& v, Danger& out,
               float sv_gravity) {
    out = {};
    Flying f;
    return shot_flight(t, s, age, sv_gravity, f) && from_projectile(t, f, v, out);
}

namespace {

// Once per projectile, near you: how its launch arc, the velocity the
// server sends and its own move agree, so a match log shows which one its
// flight follows.
void note_flight(const game::Unit& u, const T::Threat& t, float g, V3 me, bool on_arc, const ArcFit& fit,
                 float clock_flown, const char* used) {
    static uint32_t noted[32];
    static int next = 0, lines = 0;
    if (lines >= 64 || length(u.motion) < 1 || length(u.origin - me) > 3000) return;
    for (uint32_t h : noted)
        if (h == u.handle) return;
    noted[next] = u.handle;
    next = (next + 1) % 32;
    ++lines;
    const auto* kit = game::kit::ability(t.id);
    auto across = [](V3 v) { return std::hypot(v.x, v.y); };
    char arc[64];
    if (length(u.launch_velocity) < 1) snprintf(arc, sizeof arc, "no launch read");
    else snprintf(arc, sizeof arc, "launch arc %s, %.0f u off at %.2f s", on_arc ? "fits" : "off", fit.off, fit.flown);
    GK_INFO("[threats] %s in flight %.2f s by the clock: %s; across/up u/s: sent %.0f/%+.0f, its own move "
            "%.0f/%+.0f, the arc's %.0f/%+.0f; falls at %.0f u/s2; flown on %s",
            kit ? kit->name : t.id, clock_flown, arc, across(u.velocity), u.velocity.z, across(u.motion), u.motion.z,
            across(fit.velocity), fit.velocity.z, g, used);
}

} // namespace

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
    // commands' lead, and the client's interpolation (its lerp, the server's
    // m_fLerpTime for it; at least a tick).
    const game::net::Clock clock = game::net::clock();
    const game::lagcomp::Rules lag = game::lagcomp::rules(command_tick);
    const float interp = lag.lerp > 0 && lag.lerp < .25f ? std::fmax(clock.interval, lag.lerp) : clock.interval;
    const float seen_age = clock.known ? clock.lead_s() + interp : 0;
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
    // Apollo's kit, timed from its cues (combat/fencer).
    fencer::scan(w, me, seen_age, clock.known && clock.interval > 0 ? clock.interval : 1 / 64.f, add);

    // What a blast goes off on before you: your teammates and troopers.
    Mark marks[48];
    int n_marks = 0;
    auto body_of = [](V3 mins, V3 maxs) {
        incoming::Body b;
        b.radius = b.half_y = std::max(8.f, std::max(maxs.x - mins.x, maxs.y - mins.y) * .5f);
        b.low = mins.z;
        b.high = std::max(mins.z + 2 * b.radius, maxs.z);
        return b;
    };
    // Seen seen_age before the command: moved on to the command's time, as
    // you are.
    for (int k = 0; k < w.heroes && n_marks < 48; ++k) {
        const game::Hero& m = w.hero[k];
        if (m.enemy || !m.alive || m.dormant || m.handle == me.handle) continue;
        marks[n_marks++] = {m.origin + m.velocity * seen_age, m.velocity, body_of(m.mins, m.maxs)};
    }
    for (int k = 0; k < w.units && n_marks < 48; ++k) {
        const game::Unit& u = w.unit[k];
        if (u.kind != game::UnitKind::Trooper || u.enemy || !u.alive || u.dormant) continue;
        marks[n_marks++] = {u.origin + u.velocity * seen_age, u.velocity, body_of(u.mins, u.maxs)};
    }
    const double t_now = now();
    const float sv_gravity = game::convars::get_or("sv_gravity", 0);
    // The world alone: a blast passes through the thrower's own side.
    const Trace world = [](V3 a, V3 b, float& frac) { return game::los::world(a, b, frac, game::los::kBudget / 2); };
    auto blast = [&](const T::Threat& t, const Flying& f, uint32_t owner, uint32_t source) {
        const float r = radius_of(owner, t);
        const double sample = t_now - f.age;
        Arc arc = recall_arc(source, &t, f, sample);
        Danger pair[2];
        const int k = from_blast(t, f, r > 0 ? r : t.radius, marks, n_marks, world, me, pair, &arc);
        keep_arc(source, &t, f, sample, arc);
        for (int i = 0; i < k; ++i) {
            pair[i].attacker = owner;
            pair[i].source = source;
            add(pair[i]);
        }
    };

    // Ability bullets the server said enemy heroes fired: the shooter by its
    // entity index, the ability by its entity's index among the shooter's
    // slots.
    game::fired::Shot shots[48];
    const int ns = game::fired::recent(shots, 48, t_now, kAhead, true);
    for (int i = 0; i < ns; ++i) {
        const game::fired::Shot& s = shots[i];
        if (s.removed || s.shooter < 0) continue;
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
        // A normal gun shot names the weapon, not the modifier. Only
        // associate it with a charged ability on this shooter.
        if (!t && s.from_gun && s.radius > 0) {
            for (const auto& sl : h->slot) {
                const auto* a = sl.kit ? T::by_id(sl.kit->id) : nullptr;
                if (a && a->charged() && charged_launch(*a, s, t_now, clock.interval)) {
                    t = a;
                    break;
                }
            }
        }
        if (!t || !accepts_shot(*t, s) || (t->charged() && !clock.known)) continue;
        Danger d;
        const float elapsed = float(t_now - s.time) + seen_age;
        if (t->goes_off()) {
            Flying f;
            if (t->blast() ? shot_flight(t, s, elapsed, sv_gravity, f) : stake_flight(*t, s, elapsed, f))
                blast(*t, f, h->handle, s.shot_id);
            continue;
        }
        if (!from_shot(t, s, elapsed, me, d, sv_gravity)) continue;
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
        if (!t) continue;
        // A hit where the cast was aimed on the ground, `after` seconds after
        // its delay ends (its cast's completion, once the delay is over).
        if (t->spot()) {
            const float ended = c.in_delay ? c.delay_end() : c.completed;
            if (!c.has_target || !(ended > 0)) continue;
            float r = radius_of(c.pawn, *t);
            if (!(r > 0)) r = t->radius;
            Danger d;
            if (!from_spot(*t, c.target, r, ended + t->after - c.now, me, d)) continue;
            d.attacker = c.pawn;
            d.source = c.handle;
            add(d);
            continue;
        }
        const bool pulse = t->prediction == T::Prediction::Pulse;
        if (!pulse && t->prediction != T::Prediction::SelectedLift) continue;
        // A pulse with a channel goes off at the channel's end, or sooner
        // when the caster cuts it: from its start to its end.
        const float channel = pulse && t->channel > 0 ? (c.channel >= 0 ? c.channel : t->channel) : 0;
        Timing tm;
        if (c.in_delay && c.delay_end() > c.now) tm = {c.delay_end() - c.now, channel};
        else if (channel > 0 && c.channelling && c.channel_start > 0 && c.channel_start + channel > c.now)
            tm = {c.channel_start - c.now, channel};
        else continue;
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
        Danger d;
        if (from_cast(*t, k, tm, me, d)) {
            d.source = c.handle;
            // The caster's live radius, upgrades and spirit included, when the
            // client's formula has it; the data's base otherwise.
            if (d.area)
                if (const float r = radius_of(c.pawn, *t); r > 0) d.radius = r;
            add(d);
        }
    }

    // Telekinesis with no server here: its cast particle (m_TargetParticle)
    // is created as the cast starts, on the hero it lifts, so the lift
    // comes the cast delay after it. The particle came seen_age before the
    // command runs, and has waited here since.
    if (const T::Threat* lift = T::by_id("citadel_ability_psychic_lift");
        lift && lift->delay > 0 && !game::server::ready()) {
        game::particles::Particle ps[8];
        const int np = game::particles::for_ability(lift->token, ps, 8, t_now, lift->delay + .25f);
        for (int i = 0; i < np; ++i) {
            Danger d;
            if (ps[i].time > 0 && t_now >= ps[i].time &&
                lift_from_particle(ps[i], w.hero, w.heroes, me, float(t_now - ps[i].time), seen_age, d))
                add(d);
        }
    }

    // A projectile's own times (its creation, so its lifetime and how long
    // it steers) are on the entity clock, which a pause holds back. With
    // that clock unknown they are left unread, as with no creation time.
    const float entity = game::entity_clock(w);
    const bool timed = entity > 0;
    // Seconds of `span` a projectile has left from its creation.
    auto left_of = [&](const game::Unit& u, float span) { return std::max(0.f, u.born + span - entity); };

    // A projectile's velocity now: its launch arc when where it is lies on
    // it (the server sets the launch and gravity does the rest); else, for
    // one that falls, its own move, since the velocity the server sends for
    // it can lag its flight; else that sent velocity.
    auto flight_of = [&](const game::Unit& u, const T::Threat& t, float g) {
        ArcFit fit;
        const bool on_arc = fit_launch(u.launch_at, u.launch_velocity, g, u.origin, fit);
        const bool moved = length(u.motion) >= 1;
        const char* used = on_arc ? "the launch arc" : g > 0 && moved ? "its own move" : "the sent velocity";
        note_flight(u, t, g, lp.origin, on_arc, fit, timed && u.born > 0 ? entity - seen_age - u.born : -1, used);
        return on_arc ? fit.velocity : g > 0 && moved ? u.motion : u.velocity;
    };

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
        if (t->blast()) {
            // Its flight now, falling from here; nothing until it has one.
            if (t->delivery != T::Delivery::Projectile) continue;
            Flying f;
            f.at = u.origin;
            f.age = seen_age;
            f.gravity = sv_gravity * t->gravity;
            f.velocity = flight_of(u, *t, f.gravity);
            if (length(f.velocity) < 1) continue;
            if (timed && u.lifetime > 0 && u.born > 0) f.life = left_of(u, u.lifetime);
            blast(*t, f, u.owner, u.handle);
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
                const bool fresh = hd.serial != w.serial;
                // After the verdict too: the oldest serial is the slot given away.
                hd.serial = w.serial;
                if (fresh && !hd.on) {
                    // Its own move. In the world it first shows in, before a
                    // move is measured, its first step: from where it was
                    // launched (m_vInitialPosition) to where it shows, a tick
                    // sooner. In recorded matches that step already points at
                    // its target; the launch velocity is only the caster's
                    // aim (the projectile's launch code).
                    const float moved = length(u.motion);
                    const V3 step = u.origin - u.launch_at;
                    const float stepped = hd.n == 0 && length(u.launch_at) > 0 ? length(step) : 0.f;
                    const V3 dir = moved >= 1   ? u.motion * (1 / moved)
                                 : stepped >= 1 ? step * (1 / stepped)
                                                : V3{};
                    const bool known = moved >= 1 || stepped >= 1;
                    const float off_you = known ? angle_off(u.origin, dir, chest(lp.origin, me.body)) : -1;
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
                    // A tracked projectile keeps its target, so once its
                    // heading names you it stays yours. Close in, a sidestep
                    // turns its line far off yours while a teammate's stays
                    // steady: judged again there, it would let go of you.
                    hd.on = heading_on(hd.you, hd.mate, std::min(hd.n, Heading::kKeep));
                }
                if (!hd.on) continue;
                inferred = true;
            }
            f.target = me.handle;
        }
        f.at = u.origin;
        f.age = seen_age;
        // A homing one's heading is its own move (Unit::motion); a straight
        // one's sent velocity is its flight.
        const bool homes = t && (t->delivery == T::Delivery::Homing || t->tracking > 0);
        f.launch_speed = u.speed;
        f.gravity = homes ? 0 : sv_gravity * t->gravity;
        f.velocity = homes ? (length(u.motion) >= 1 ? u.motion : u.velocity) : flight_of(u, *t, f.gravity);
        if (timed && u.lifetime > 0 && u.born > 0) f.life = left_of(u, u.lifetime);
        // How long one that steers still steers needs the entity clock:
        // unknown, it isn't flown at all rather than flown straight.
        if (!timed && t && t->tracking > 0) continue;
        if (timed && t && t->tracking > 0 && u.born > 0) f.tracking = left_of(u, t->tracking);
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
