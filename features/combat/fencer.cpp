#include "features/combat/fencer.h"
#include "core/clock.h"
#include "core/log.h"
#include "game/angles.h"
#include "game/casting.h"
#include "game/kit.h"
#include "game/los.h"
#include "game/particles.h"
#include "game/server.h"
#include "game/view.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace gk::combat::fencer {
namespace {
namespace T = game::threats;
namespace th = combat::threats;
namespace pt = game::particles;

enum Which { kSigil, kRiposte, kLunge, kUlt, kWhich };
constexpr const char* kIds[kWhich] = {"ability_fencer_throwblade", "ability_fencer_riposte", "ability_fencer_lunge",
                                      "ability_fencer_ultimate"};
// Itani Lo Sahn's query takes whoever is closer to the dash's start than
// DashRange plus this (a constant in its code).
constexpr float kUltExtra = 100;
// How far from an Apollo's feet a sigil's mark can be: 300 units from his
// camera, along his view.
constexpr float kMarkOwner = 700;

const T::Threat* threat(int which) {
    static const T::Threat* rows[kWhich] = {T::by_id(kIds[0]), T::by_id(kIds[1]), T::by_id(kIds[2]),
                                            T::by_id(kIds[3])};
    return rows[which];
}

bool sane_tick(float tick) { return tick > 0 && tick < .1f && std::isfinite(tick); }

V3 chest(V3 feet, const incoming::Body& b) { return feet + V3{0, 0, (b.low + b.high) * .5f}; }
V3 feet_at(const th::Victim& v, float t) { return v.path.n ? v.path.at(std::max(0.f, t)) : V3{}; }

// The victim's capsule axis: the hull's radius rounded on both ends.
void axis(V3 feet, const incoming::Body& b, V3& lo, V3& hi) {
    lo = feet + V3{0, 0, b.low + b.radius};
    hi = feet + V3{0, 0, std::max(b.low + b.radius, b.high - b.radius)};
}

// The closest two points of segments p0-p1 and q0-q1 are this far apart.
float segments(V3 p0, V3 p1, V3 q0, V3 q1) {
    const V3 d1 = p1 - p0, d2 = q1 - q0, r = p0 - q0;
    const float a = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r);
    constexpr float eps = 1e-6f;
    float s = 0, t = 0;
    if (a <= eps && e <= eps) return length(r);
    if (a <= eps) {
        t = std::clamp(f / e, 0.f, 1.f);
    } else {
        const float c = dot(d1, r);
        if (e <= eps) {
            s = std::clamp(-c / a, 0.f, 1.f);
        } else {
            const float b = dot(d1, d2), denom = a * e - b * b;
            s = denom > eps ? std::clamp((b * f - c * e) / denom, 0.f, 1.f) : 0.f;
            t = (b * s + f) / e;
            if (t < 0) {
                t = 0;
                s = std::clamp(-c / a, 0.f, 1.f);
            } else if (t > 1) {
                t = 1;
                s = std::clamp((b - c) / a, 0.f, 1.f);
            }
        }
    }
    return length((p0 + d1 * s) - (q0 + d2 * t));
}

float degrees(V3 a, V3 b) {
    const float la = length(a), lb = length(b);
    if (la < 1e-3f || lb < 1e-3f) return 180;
    return std::acos(std::clamp(dot(a, b) / (la * lb), -1.f, 1.f)) * 57.29578f;
}

void fill(th::Danger& d, const T::Threat& t, const Apollo& a, const th::Victim& v) {
    d.attacker = a.handle;
    d.victim = v.handle;
    d.threat = &t;
    d.kit = game::kit::ability(t.id);
    d.stoppable = !t.through_invulnerable();
    d.sure = true;
}

const pt::Point* position(const pt::Particle& p, int cp) {
    for (int i = 0; i < p.points; ++i)
        if (p.point[i].point == cp && p.point[i].positioned) return &p.point[i];
    return nullptr;
}

} // namespace

int ticks_past(float seconds, float tick, bool strict) {
    if (!sane_tick(tick) || !(seconds >= 0) || !std::isfinite(seconds)) return 0;
    const float n = seconds / tick;
    return strict ? (int)std::floor(n + 1e-3f) + 1 : std::max(0, (int)std::ceil(n - 1e-3f));
}

float sigil_hit(float tick) { return ticks_past(T::fencer().sigil_delay, tick, true) * tick; }

float lunge_dash(float tick) {
    const auto& f = T::fencer();
    if (!sane_tick(tick) || !(f.lunge_dash_speed > 0)) return 0;
    // From rest its speed rises by at most 4 x DashSpeed a second (its
    // movement code), full after kRise; it ends at DashRange from its start.
    constexpr float kRise = .25f;
    const float speed = f.lunge_dash_speed, range = f.lunge_dash_range, rise = speed * kRise * .5f;
    const float t = range <= rise ? std::sqrt(range / (2 * speed)) : kRise + (range - rise) / speed;
    return std::ceil(t / tick - 1e-3f) * tick;
}

float lunge_release_hit(float tick, bool latest) {
    const auto& f = T::fencer();
    if (!sane_tick(tick) || !(f.lunge_attack_speed > 0)) return 0;
    // The attack dash ends at AttackDashRange; the stab comes after the
    // settle, on Apollo's command: a tick sooner when the move runs first.
    const float range = latest ? f.lunge_attack_range : f.lunge_attack_base;
    const int dash = (int)std::ceil(range / (f.lunge_attack_speed * tick) - 1e-3f);
    return (dash + ticks_past(f.lunge_settle, tick, true) - (latest ? 0 : 1)) * tick;
}

float lunge_hold_hit(float tick, bool latest) {
    const auto& f = T::fencer();
    return ticks_past(latest ? f.lunge_hold_max : f.lunge_hold_min, tick, false) * tick +
           lunge_release_hit(tick, latest);
}

float ult_release(float tick) { return ticks_past(T::fencer().ult_delay, tick, true) * tick; }

bool sigil(const Apollo& a, const V3* mark, float left, float tick, const th::Victim& v, th::Danger& out) {
    out = {};
    const T::Threat* t = threat(kSigil);
    const auto& f = T::fencer();
    if (!t || !sane_tick(tick) || v.path.n < 1 || !std::isfinite(left) || left < 0 || left > th::kAhead) return false;
    const V3 feet = feet_at(v, left), body = chest(feet, v.body);
    bool on = false;
    float dist = -1;
    // Where his view puts it on the hit tick.
    if (length(a.aim) > .5f) {
        const V3 c = a.eye + a.aim * kSigilAhead;
        on = th::touches(c, f.sigil_radius + kSigilSlack, feet, v.body);
        dist = length(body - c);
    }
    // Where the delay's start marked it.
    if (mark && th::touches(*mark, f.sigil_radius + kSigilDrift, feet, v.body)) {
        on = true;
        dist = dist < 0 ? length(body - *mark) : std::min(dist, length(body - *mark));
    }
    if (!on) return false;
    fill(out, *t, a, v);
    out.stage = th::Stage::Casting;
    out.earliest = left;
    out.latest = left + tick;
    out.distance = dist;
    return true;
}

bool riposte(const Apollo& a, const V3* dir, float start, float tick, bool targeted, const V3* mates, int n_mates,
             const th::Victim& v, th::Danger& out) {
    out = {};
    const T::Threat* t = threat(kRiposte);
    const auto& f = T::fencer();
    if (!t || !sane_tick(tick) || v.path.n < 1 || !std::isfinite(start) || !(f.riposte_speed > 0)) return false;
    const float begin = std::max(0.f, start);
    const V3 to = chest(feet_at(v, begin), v.body) - a.centre;
    const float d = length(to);
    if (!targeted) {
        // The dash sets out along the line to its target's centre.
        if (!dir) return false;
        const float off = degrees(*dir, to);
        if (off > kRiposteAim) return false;
        for (int i = 0; i < n_mates && mates; ++i)
            if (degrees(*dir, mates[i] - a.centre) < off) return false;
    }
    // It homes on the centre at DashSpeed and hits within DashRadius of it,
    // giving up past its range.
    const float gap = std::max(0.f, d - f.riposte_radius);
    if (gap > f.riposte_range) return false;
    const float hit = begin + gap / f.riposte_speed;
    if (hit > th::kAhead) return false;
    fill(out, *t, a, v);
    out.stage = start > 0 ? th::Stage::Casting : th::Stage::Flying;
    out.selected = targeted;
    out.earliest = hit;
    out.latest = hit + 2 * tick;
    out.distance = d;
    return true;
}

bool lunge(const Apollo& a, float earliest, float latest, th::Place place, const th::Victim& v, th::Danger& out) {
    out = {};
    const T::Threat* t = threat(kLunge);
    const auto& f = T::fencer();
    if (!t || v.path.n < 1 || !std::isfinite(earliest) || !std::isfinite(latest) || latest < earliest || latest < 0 ||
        earliest > th::kAhead || length(a.aim) < .5f)
        return false;
    // The stab sweeps a sphere of SlashRadius from his eye along his aim at
    // the release, past the attack dash (the most an upgrade makes it) by
    // SlashLength.
    const float reach = f.lunge_attack_range + f.lunge_length;
    const V3 feet = feet_at(v, std::max(0.f, earliest));
    V3 lo, hi;
    axis(feet, v.body, lo, hi);
    if (segments(a.eye, a.eye + a.aim * reach, lo, hi) > f.lunge_radius + v.body.radius) return false;
    fill(out, *t, a, v);
    out.stage = th::Stage::Casting;
    out.earliest = earliest;
    out.latest = latest;
    out.place = place;
    out.distance = length(chest(feet, v.body) - a.eye);
    return true;
}

bool ultimate(const Apollo& a, float release, float tick, th::Trace trace, const th::Victim& v, th::Danger& out) {
    out = {};
    const T::Threat* t = threat(kUlt);
    const auto& f = T::fencer();
    if (!t || !sane_tick(tick) || v.path.n < 1 || !std::isfinite(release) || release > th::kAhead ||
        length(a.aim) < .5f || !(f.ult_speed > 0) || !(f.ult_range > 0))
        return false;
    // The dash runs from his feet toward the point DashRange along his aim
    // from his eye.
    V3 dir = a.eye + a.aim * f.ult_range - a.feet;
    const float len = length(dir);
    if (len < 1) return false;
    dir = dir * (1 / len);
    const V3 feet = feet_at(v, std::max(0.f, release));
    // Its query: in front of where it starts and closer than DashRange + 100.
    const V3 rel = feet - a.feet;
    const float dist = length(rel);
    if (dist >= f.ult_range + kUltExtra || (dist > 1 && dot(rel, dir) <= 0)) return false;
    // A sphere of DashRadius around his centre, all along the dash.
    V3 lo, hi;
    axis(feet, v.body, lo, hi);
    if (segments(a.centre, a.centre + dir * f.ult_range, lo, hi) > f.ult_radius + v.body.radius) return false;
    // It touches you the first think its sphere reaches you.
    const V3 me = chest(feet, v.body);
    const float along = std::clamp(dot(me - a.centre, dir), 0.f, f.ult_range);
    const float reach = std::max(0.f, along - f.ult_radius);
    const int extra = (int)std::ceil(reach / (f.ult_speed * tick) - 1e-3f);
    // Seen from his centre there: a wall between stops it.
    if (trace) {
        float frac = 1;
        if (trace(a.centre + dir * reach, me, frac) && frac < .99f) return false;
    }
    fill(out, *t, a, v);
    out.stage = release > 0 ? th::Stage::Casting : th::Stage::Channelling;
    out.earliest = release + (1 + extra) * tick;
    // The hold is his: no latest.
    out.latest = out.earliest + th::kAhead;
    out.place = th::Place::Earliest;
    out.distance = length(me - a.centre);
    return true;
}

namespace {

int which_of(const game::abilities::Slot& s) {
    for (int k = 0; k < kWhich; ++k)
        if (s.kit && s.kit->id && !std::strcmp(s.kit->id, kIds[k])) return k;
    return -1;
}

bool holds(const game::Hero& h, int which) {
    for (const auto& s : h.slot)
        if (which_of(s) == which) return true;
    return false;
}

Apollo apollo_of(const game::Hero& h, float seen_age) {
    Apollo a;
    a.handle = h.handle;
    a.feet = h.origin + h.velocity * seen_age;
    a.eye = a.feet + V3{0, 0, h.has_head ? std::max(32.f, h.head.z - h.origin.z) : 64.f};
    a.centre = a.feet + V3{0, 0, h.maxs.z > h.mins.z ? (h.mins.z + h.maxs.z) * .5f : 36.f};
    float pitch = 0, yaw = 0;
    if (game::view::look(h.handle, pitch, yaw)) a.aim = game::forward({pitch, yaw});
    return a;
}

// Particles name their entity by its index.
bool on(const pt::Particle& p, const game::Hero& h) {
    const int index = (int)(h.handle & 0x3FFF);
    return p.entity == index || p.point_entity(0) == index;
}

// Each danger's first sighting, logged once.
uint32_t g_logged[32];
int g_next_log = 0;

void note(const th::Danger& d, const char* cue) {
    const uint32_t key = d.source ^ (d.threat ? d.threat->token : 0);
    for (uint32_t k : g_logged)
        if (k == key) return;
    g_logged[g_next_log++ % 32] = key;
    const char* name = d.kit ? d.kit->name : d.threat ? d.threat->id : "?";
    GK_INFO("[threats] Apollo's %s on you from %s: the hit in %.3f s%s, %.0f units off", name, cue, d.earliest,
            d.place == th::Place::Latest     ? ", at the latest when his hold is forced to end"
            : d.place == th::Place::Earliest ? " at the soonest, the release his"
                                             : "",
            d.distance);
}

} // namespace

void scan(const game::World& w, const th::Victim& me, float seen_age, float tick,
          const std::function<void(const th::Danger&)>& add) {
    if (!sane_tick(tick) || !(seen_age >= 0) || me.path.n < 1 || !me.handle) return;
    for (int k = 0; k < kWhich; ++k)
        if (!threat(k)) return;
    const auto& f = T::fencer();
    // Every Apollo against us, and our teammates' centres (Riposte's aim).
    const game::Hero* apollos[4];
    int n_apollos = 0;
    V3 mates[12];
    int n_mates = 0;
    for (int k = 0; k < w.heroes; ++k) {
        const game::Hero& h = w.hero[k];
        if (!h.alive || h.handle == me.handle) continue;
        if (h.enemy && n_apollos < 4 && (holds(h, kSigil) || holds(h, kRiposte) || holds(h, kLunge) || holds(h, kUlt)))
            apollos[n_apollos++] = &h;
        if (!h.enemy && !h.dormant && n_mates < 12)
            mates[n_mates++] = h.has_body ? h.chest : h.origin + V3{0, 0, (h.mins.z + h.maxs.z) * .5f};
    }
    if (!n_apollos) return;
    const th::Trace world = [](V3 a, V3 b, float& frac) {
        return game::los::world(a, b, frac, game::los::kBudget / 2);
    };
    auto emit = [&](th::Danger& d, uint32_t source, const char* cue) {
        d.source = source;
        note(d, cue);
        add(d);
    };

    // A match this process hosts: each ability's own state on the server.
    // What it doesn't read is left to the particles.
    const bool hosted = game::server::ready();
    const float now_s = hosted ? game::server::time() : 0.f;
    const float tick_s = hosted && game::server::interval() > 0 ? game::server::interval() : tick;
    bool read[4][kWhich] = {};
    for (int i = 0; i < n_apollos && hosted && std::isfinite(now_s); ++i) {
        const game::Hero& h = *apollos[i];
        const Apollo a = apollo_of(h, 0);
        for (int s = 0; s < 4; ++s) {
            const int which = which_of(h.slot[s]);
            if (which < 0) continue;
            const uint32_t ability = game::server::held_ability(h.handle, h.slot[s].handle, threat(which)->token);
            if (!ability) continue;
            th::Danger d;
            if (which == kSigil) {
                game::casting::Cast c;
                if (!game::casting::read(h.handle, ability, s, h.slot[s].kit, c)) continue;
                read[i][which] = true;
                if (!c.in_delay || !(c.delay_start > 0)) continue;
                // The server's own angles: what the hit tick uses.
                Apollo b = a;
                if (std::isfinite(c.facing.x) && std::isfinite(c.facing.y))
                    b.aim = game::forward({c.facing.x, c.facing.y});
                if (sigil(b, nullptr, c.delay_start + sigil_hit(tick_s) - c.now, tick_s, me, d))
                    emit(d, ability, "its cast delay on the server");
                continue;
            }
            game::server::Fencer st;
            if (!game::server::fencer(ability, me.handle, st)) continue;
            read[i][which] = true;
            if (which == kRiposte) {
                // Its target is named at the recast, before the dash: the
                // dash starts the first think the parry window allows.
                if (!st.targets) continue;
                float start = 0;
                if (st.state == 4) start = st.start - now_s;
                else if (st.state == 3) start = 0;
                else if (st.state == 1 && st.success > 0) start = std::max(0.f, st.success + f.riposte_window - now_s);
                else continue;
                if (riposte(a, nullptr, start, tick_s, true, nullptr, 0, me, d))
                    emit(d, ability, "its target on the server");
            } else if (which == kLunge) {
                float earliest = 0, latest = 0;
                th::Place place = th::Place::Latest;
                if (st.state == 1) {
                    const float hold = st.start + lunge_dash(tick_s) - now_s;
                    earliest = hold + lunge_hold_hit(tick_s, false);
                    latest = hold + lunge_hold_hit(tick_s, true);
                } else if (st.state == 2) {
                    earliest = st.start + lunge_hold_hit(tick_s, false) - now_s;
                    latest = st.start + lunge_hold_hit(tick_s, true) - now_s;
                } else if (st.state == 3) {
                    earliest = st.start + lunge_release_hit(tick_s, false) - now_s;
                    latest = st.start + lunge_release_hit(tick_s, true) - now_s;
                    place = th::Place::Centre;
                } else {
                    continue;
                }
                if (lunge(a, earliest, latest, place, me, d))
                    emit(d, ability, st.state == 3 ? "its release on the server" : "its hold on the server");
            } else if (which == kUlt) {
                float release = 0;
                if (st.state == 1) release = st.start + ult_release(tick_s) - now_s;
                else if (st.state == 2) release = st.start - now_s;
                else continue;
                if (ultimate(a, release, tick_s, world, me, d)) emit(d, ability, "its windup on the server");
            }
        }
    }

    // The particles every player is sent, with their times on this client:
    // `since` from the cue to the command's run.
    const double t_now = now();
    pt::Particle ps[32];
    auto since = [&](const pt::Particle& p) { return float(t_now - p.time) + seen_age; };
    auto unread = [&](int which) {
        for (int i = 0; i < n_apollos; ++i)
            if (!read[i][which]) return true;
        return false;
    };
    auto apollo_on = [&](const pt::Particle& p, int which) -> int {
        for (int i = 0; i < n_apollos; ++i)
            if (!read[i][which] && on(p, *apollos[i])) return i;
        return -1;
    };

    // Disengaging Sigil: the mark has no owner; the Apollo whose sigil it is
    // stands within reach of it, nearer than any other hero holding one.
    if (unread(kSigil)) {
        const int n = pt::for_ability(threat(kSigil)->token, ps, 32, t_now, sigil_hit(tick) + .25f);
        for (int j = 0; j < n; ++j) {
            const pt::Particle& p = ps[j];
            const pt::Point* mark = position(p, 0);
            if (p.destroyed || !(p.time > 0 && t_now >= p.time) || !mark || !p.has_field(kIds[kSigil], "m_MarkParticle"))
                continue;
            const game::Hero* nearest = nullptr;
            float best = kMarkOwner;
            for (int k = 0; k < w.heroes; ++k) {
                const game::Hero& h = w.hero[k];
                const V3 off = mark->position - h.origin;
                if (h.alive && holds(h, kSigil) && std::hypot(off.x, off.y) < best) {
                    best = std::hypot(off.x, off.y);
                    nearest = &h;
                }
            }
            int i = -1;
            for (int k = 0; k < n_apollos; ++k)
                if (apollos[k] == nearest && !read[k][kSigil]) i = k;
            th::Danger d;
            if (i >= 0 && sigil(apollo_of(*apollos[i], seen_age), &mark->position, sigil_hit(tick) - since(p), tick, me, d))
                emit(d, p.index, "its mark");
        }
    }

    // Riposte: the dash particle on him as the dash starts; its control
    // point 1 holds the dash's direction.
    if (unread(kRiposte)) {
        const float flight = f.riposte_range / f.riposte_speed + 4 * tick;
        const int n = pt::for_ability(threat(kRiposte)->token, ps, 32, t_now, flight + .25f);
        for (int j = 0; j < n; ++j) {
            const pt::Particle& p = ps[j];
            if (p.destroyed || !(p.time > 0 && t_now >= p.time) || !p.has_field(kIds[kRiposte], "m_RiposteDashParticle"))
                continue;
            const int i = apollo_on(p, kRiposte);
            if (i < 0 || since(p) > flight) continue;
            const Apollo a = apollo_of(*apollos[i], seen_age);
            V3 dir{};
            if (const pt::Point* cp = position(p, 1)) {
                const float len = length(cp->position);
                if (len > .5f && len < 1.5f) dir = cp->position * (1 / len);              // a direction
                else if (length(cp->forward) > .5f) dir = cp->forward * (1 / length(cp->forward));
                else if (length(cp->position - a.centre) > 1)                             // a point along it
                    dir = (cp->position - a.centre) * (1 / length(cp->position - a.centre));
            }
            th::Danger d;
            if (length(dir) > .5f && riposte(a, &dir, -since(p), tick, false, mates, n_mates, me, d))
                emit(d, p.index, "its dash");
        }
    }

    // Flawless Advance: the sword charge as the dash starts, then the hold.
    if (unread(kLunge)) {
        const float to_hold = lunge_dash(tick), last = to_hold + lunge_hold_hit(tick, true);
        const int n = pt::for_ability(threat(kLunge)->token, ps, 32, t_now, last + .25f);
        for (int j = 0; j < n; ++j) {
            const pt::Particle& p = ps[j];
            if (!(p.time > 0 && t_now >= p.time) || !p.has_field(kIds[kLunge], "m_SwordChargeEffect")) continue;
            const int i = apollo_on(p, kLunge);
            if (i < 0) continue;
            const float s = since(p);
            th::Danger d;
            if (lunge(apollo_of(*apollos[i], seen_age), to_hold + lunge_hold_hit(tick, false) - s,
                      to_hold + lunge_hold_hit(tick, true) - s, th::Place::Latest, me, d))
                emit(d, p.index, "its dash");
        }
    }

    // Itani Lo Sahn: the windup on him from the cast until the release ends
    // it; the oldest is the cast's.
    if (unread(kUlt)) {
        constexpr float kLongestHold = 20;
        const int n = pt::for_ability(threat(kUlt)->token, ps, 32, t_now, kLongestHold);
        for (int i = 0; i < n_apollos; ++i) {
            if (read[i][kUlt]) continue;
            const pt::Particle* windup = nullptr;
            for (int j = 0; j < n; ++j) {
                const pt::Particle& p = ps[j];
                if (p.ended > 0 || !(p.time > 0 && t_now >= p.time) || !on(p, *apollos[i]) ||
                    !p.has_field(kIds[kUlt], "m_UltHoldEffect"))
                    continue;
                if (!windup || p.time < windup->time) windup = &p;
            }
            th::Danger d;
            if (windup && ultimate(apollo_of(*apollos[i], seen_age), ult_release(tick) - since(*windup), tick, world,
                                   me, d))
                emit(d, windup->index, "its windup");
        }
    }
}

} // namespace gk::combat::fencer
