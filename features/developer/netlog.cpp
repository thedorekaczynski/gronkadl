// features/developer/netlog.cpp - what the network tells this client, written
// to the log while Developer / Combat's Network log is on. Each line starts
// "[netlog]" and says one of:
//   - clock, each time the timing changes: the command's number and client
//     tick, the tick base the client
//     predicts it runs on, the newest command number the server says it ran
//     (the time between sending a command and seeing it ran is the round
//     trip), and with the match's server in this process, its tick, its
//     tick base for you and its lerp, to check the client's numbers against;
//   - cast: an enemy ability's cast fields as the client holds them, each
//     time they change: in its cast delay or channelling, and the server
//     times they carry, against the local clock when the change arrived;
//   - projectile: an enemy projectile from the first sample to the last,
//     how far its heading was off the line to you and to the nearest
//     teammate, sample by sample;
//   - you: your own states turning on and off (invulnerable, unstoppable,
//     out of game, stunned, silenced...), with the last press of an ability
//     or the dash before it;
//   - hit: a damage report naming you as the victim;
//   - particle: a particle an enemy hero's ability made, named by the
//     game's data, its entities and control points, and who it is aimed at.
#include "core/clock.h"
#include "features/combat/cues.h"
#include "core/log.h"
#include "core/mem.h"
#include "game/command.h"
#include "game/entities.h"
#include "game/enums.h"
#include "game/fields.h"
#include "game/hits.h"
#include "game/kit.h"
#include "game/lagcomp.h"
#include "game/layout.h"
#include "game/local.h"
#include "game/netmsg.h"
#include "game/particles.h"
#include "game/roster.h"
#include "game/server.h"
#include "game/states.h"
#include "game/threats.h"
#include "game/world.h"
#include "platform/events.h"
#include "platform/probe.h"
#include "platform/settings.h"
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace gk::developer {

cfg::Bool netlog{"developer.netlog", "Network log", false,
                 "Writes what the network tells this client to the log, as [netlog] lines.",
                 cfg::NoBind};

namespace {

namespace F = game::fields;
namespace st = game::states;
using game::enums::Value;

Value dash_key{"IN_", "INNATE_1", 1ll << 44};

Probe p_clock{"Net", "Clock"};

// ---- clock ----

constexpr int kSent = 256;
struct Sent { uint32_t number = 0; double at = 0; };
Sent g_sent[kSent];
uint32_t g_acked = 0;
double g_next_clock = 0;
float g_rtt_min = 1e9f, g_rtt_max = 0, g_rtt_sum = 0;
int g_rtt_n = 0;

uint32_t last_processed(uintptr_t pawn) {
    if (!pawn || !F::pawn::movement_services.usable() || !F::movement::last_command.usable()) return 0;
    const uintptr_t ms = mem::rv<uintptr_t>(pawn + F::pawn::movement_services);
    return ms ? mem::rv<uint32_t>(ms + F::movement::last_command) : 0;
}

void clock(const game::Command& c, const game::World& w) {
    const double t = now();
    g_sent[c.number % kSent] = {c.number, t};
    const game::local::State& me = game::local::get();
    const uint32_t acked = last_processed(me.pawn);
    if (acked && acked != g_acked) {
        g_acked = acked;
        const Sent& s = g_sent[acked % kSent];
        if (s.number == acked) {
            const float rtt = (float)(t - s.at);
            g_rtt_min = std::fmin(g_rtt_min, rtt);
            g_rtt_max = std::fmax(g_rtt_max, rtt);
            g_rtt_sum += rtt;
            ++g_rtt_n;
        }
    }
    if (t < g_next_clock) return;
    g_next_clock = t + 1;
    const int tick_base =
        me.controller && F::controller::tick_base.usable() ? mem::rv<int>(me.controller + F::controller::tick_base) : 0;
    char rtt[64] = "no acks";
    if (g_rtt_n)
        snprintf(rtt, sizeof rtt, "%d acks, %.0f..%.0f ms, mean %.0f", g_rtt_n, g_rtt_min * 1000, g_rtt_max * 1000,
                 g_rtt_sum / g_rtt_n * 1000);
    char server[128] = "no server here";
    if (game::server::ready()) {
        const uintptr_t sc = game::server::from_handle(me.controller_handle);
        const float lerp = sc ? mem::rv<float>(sc + F::server::lerp_time) : NAN;
        const int stb = sc && F::server::tick_base.usable() ? mem::rv<int>(sc + F::server::tick_base) : 0;
        snprintf(server, sizeof server, "server tick %d, its tick base for you %d, lerp %.4f s, tick %.4f s",
                 game::server::tick(), stb, lerp, game::server::interval());
    }
    const float sim = w.clock;
    // Logged when the timing changes: the tick base's lead, how far behind
    // the acks are, or the mean round trip by 30 ms or more. Every other
    // line carries the clock itself; the probe shows it each second.
    static int last_lead = INT32_MIN;
    static uint32_t last_behind = UINT32_MAX;
    static float last_rtt = -1;
    const int lead = tick_base - c.tick;
    const uint32_t behind = c.number - acked;
    const float mean = g_rtt_n ? g_rtt_sum / g_rtt_n : -1;
    if (lead != last_lead || behind != last_behind || (mean >= 0) != (last_rtt >= 0) ||
        std::fabs(mean - last_rtt) >= .03f) {
        last_lead = lead;
        last_behind = behind;
        last_rtt = mean;
        const game::lagcomp::Rules lag = game::lagcomp::rules(c.tick);
        GK_INFO("[netlog] clock: command #%u client tick %d, tick base %d (%+d), sim time %.4f (/tick base %.6f), "
                "acked #%u (%u behind); round trip %s; lerp %.4f s; %s",
                c.number, c.tick, tick_base, lead, sim, tick_base > 0 ? sim / tick_base : 0.f, acked, behind, rtt,
                lag.lerp, server);
    }
    p_clock.set("tick base %+d of client tick; acked %u behind; rtt %s", lead, behind, rtt);
    g_rtt_min = 1e9f;
    g_rtt_max = g_rtt_sum = 0;
    g_rtt_n = 0;
}

// ---- enemy cast fields ----

struct CastFields {
    uint32_t ability = 0;
    uint8_t in_delay = 0, channelling = 0;
    float delay_start = 0, channel_start = 0, completed = 0, cooldown_start = 0;
    bool operator==(const CastFields& o) const {
        return ability == o.ability && in_delay == o.in_delay && channelling == o.channelling &&
               delay_start == o.delay_start && channel_start == o.channel_start && completed == o.completed &&
               cooldown_start == o.cooldown_start;
    }
};
struct Watched {
    uint32_t hero = 0;
    CastFields slot[4];
};
Watched g_watched[game::kMaxHeroes];

bool fields_usable() {
    return F::ability::in_cast_delay.usable() && F::ability::channeling.usable() &&
           F::ability::cast_delay_start.usable() && F::ability::channel_start.usable() &&
           F::ability::cast_completed.usable() && F::ability::cooldown_start.usable();
}

CastFields read_fields(const game::abilities::Slot& s) {
    CastFields f;
    if (!s.entity || !s.handle) return f;
    // The slot's entity pointer is the world's; check it is still that handle's.
    if (game::ents::from_handle(s.handle) != s.entity) return f;
    f.ability = s.handle;
    f.in_delay = mem::rv<uint8_t>(s.entity + F::ability::in_cast_delay);
    f.channelling = mem::rv<uint8_t>(s.entity + F::ability::channeling);
    f.delay_start = mem::rv<float>(s.entity + F::ability::cast_delay_start);
    f.channel_start = mem::rv<float>(s.entity + F::ability::channel_start);
    f.completed = mem::rv<float>(s.entity + F::ability::cast_completed);
    f.cooldown_start = mem::rv<float>(s.entity + F::ability::cooldown_start);
    return f;
}

void casts(const game::World& w) {
    if (!fields_usable()) return;
    for (int i = 0; i < w.heroes && i < game::kMaxHeroes; ++i) {
        const game::Hero& h = w.hero[i];
        Watched& k = g_watched[i];
        if (k.hero != h.handle) k = {h.handle, {}};
        if (!h.enemy) continue;
        for (int s = 0; s < 4; ++s) {
            const CastFields now_f = read_fields(h.slot[s]);
            CastFields& was = k.slot[s];
            if (!now_f.ability) continue;
            if (was.ability != now_f.ability) { was = now_f; continue; }   // first sight: no change to report
            if (now_f == was) continue;
            const char* name = h.slot[s].kit ? h.slot[s].kit->name : "?";
            GK_INFO("[netlog] cast: %s's %s at clock %.4f: in delay %d>%d (start %.4f>%.4f), channelling %d>%d "
                    "(start %.4f>%.4f), completed %.4f>%.4f, cooldown start %.4f>%.4f",
                    h.name, name, w.clock, was.in_delay, now_f.in_delay, was.delay_start, now_f.delay_start,
                    was.channelling, now_f.channelling, was.channel_start, now_f.channel_start, was.completed,
                    now_f.completed, was.cooldown_start, now_f.cooldown_start);
            was = now_f;
        }
    }
}

// ---- enemy projectiles ----

constexpr int kSamples = 24;
struct Flight {
    uint32_t handle = 0, owner = 0, ability = 0;
    float first = 0, last = 0;
    int n = 0;
    float to_you[kSamples]{}, to_mate[kSamples]{}, launch_off[kSamples]{};
    // Its launch velocity (m_vInitialVelocity) and its first step (from
    // m_vInitialPosition to where it first shows) off you and the nearest
    // teammate, in the world it first shows in; -1 unread.
    float launch_you = -1, launch_mate = -1, step_you = -1, step_mate = -1;
    char mate[24]{};
    bool seen = false;   // in this command's world
};
constexpr int kFlights = 16;
Flight g_flight[kFlights];

float off_deg(V3 from, V3 dir, V3 to) {
    const V3 d = to - from;
    const float a = length(d), b = length(dir);
    if (a < 1 || b < 1e-3f) return -1;
    return std::acos(std::fmax(-1.f, std::fmin(1.f, dot(d, dir) / (a * b)))) * 57.29578f;
}

const char* hero_name(const game::World& w, uint32_t handle) {
    for (int i = 0; i < w.heroes; ++i)
        if (w.hero[i].handle == handle) return w.hero[i].name;
    return "?";
}

void report(const game::World& w, const Flight& f) {
    const game::threats::Threat* t = game::threats::by_token(f.ability);
    const game::kit::Ability* k = t ? game::kit::ability(t->id) : nullptr;
    char you[kSamples * 7 + 1] = "", mate[kSamples * 7 + 1] = "", launch[kSamples * 7 + 1] = "";
    size_t a = 0, b = 0, c = 0;
    for (int i = 0; i < f.n; ++i) {
        a += snprintf(you + a, sizeof you - a, "%s%.1f", i ? "," : "", f.to_you[i]);
        b += snprintf(mate + b, sizeof mate - b, "%s%.1f", i ? "," : "", f.to_mate[i]);
        c += snprintf(launch + c, sizeof launch - c, "%s%.1f", i ? "," : "", f.launch_off[i]);
    }
    GK_INFO("[netlog] projectile: %s's %s (%s), %d samples over %.3f s from clock %.4f; at first sight its first "
            "step is %.1f degrees off you, %.1f off the nearest teammate, its launch velocity %.1f off you, %.1f off "
            "the nearest teammate; its move, degrees off you: %s; off the nearest teammate (%s): %s; the launch "
            "velocity off its move: %s",
            hero_name(w, f.owner), k ? k->name : t ? t->id : "unknown", t ? game::threats::delivery_name(t->delivery) : "?",
            f.n, f.last - f.first, f.first, f.step_you, f.step_mate, f.launch_you, f.launch_mate, you,
            f.mate[0] ? f.mate : "none", mate, launch);
}

void projectiles(const game::World& w) {
    for (Flight& f : g_flight) f.seen = false;
    const V3 you = w.local.origin + (w.local.eye - w.local.origin) * .65f;
    for (int i = 0; i < w.units; ++i) {
        const game::Unit& u = w.unit[i];
        if ((u.kind != game::UnitKind::Projectile && u.kind != game::UnitKind::Owl) || !u.enemy) continue;
        Flight* f = nullptr;
        for (Flight& k : g_flight)
            if (k.handle == u.handle) f = &k;
        if (!f)
            for (Flight& k : g_flight)
                if (!k.handle) { f = &k; break; }
        if (!f) continue;
        if (!f->handle) {
            *f = {};
            f->handle = u.handle;
            f->owner = u.owner;
            f->ability = u.ability;
            f->first = w.clock;
        }
        f->seen = true;
        if (f->n >= kSamples || f->last == w.clock) continue;
        f->last = w.clock;
        f->to_you[f->n] = off_deg(u.origin, u.motion, you);
        // Unit::velocity falls back to the move when none reads (game/world),
        // so the launch velocity is the one worth comparing.
        const bool launched = length(u.launch_velocity) >= 1;
        f->launch_off[f->n] = launched && length(u.motion) >= 1 ? off_deg({}, u.launch_velocity, u.motion) : -1;
        if (f->n == 0 && launched) f->launch_you = off_deg(u.origin, u.launch_velocity, you);
        const V3 step = u.origin - u.launch_at;
        const bool stepped = f->n == 0 && length(u.launch_at) > 0 && length(step) >= 1;
        if (stepped) f->step_you = off_deg(u.origin, step, you);
        // The teammate whose line is closest to the heading.
        float best = 1e9f, best_launch = 1e9f, best_step = 1e9f;
        const char* who = "";
        for (int h = 0; h < w.heroes; ++h) {
            const game::Hero& m = w.hero[h];
            if (m.enemy || !m.alive || m.dormant) continue;
            const V3 chest = m.has_body ? m.chest : m.origin + V3{0, 0, 50};
            const float d = off_deg(u.origin, u.motion, chest);
            if (d >= 0 && d < best) { best = d; who = m.name; }
            const float l = f->n == 0 && launched ? off_deg(u.origin, u.launch_velocity, chest) : -1;
            if (l >= 0 && l < best_launch) best_launch = l;
            const float s = stepped ? off_deg(u.origin, step, chest) : -1;
            if (s >= 0 && s < best_step) best_step = s;
        }
        if (f->n == 0 && best_launch < 1e8f) f->launch_mate = best_launch;
        if (best_step < 1e8f) f->step_mate = best_step;
        f->to_mate[f->n] = best < 1e8f ? best : -1;
        if (who[0]) snprintf(f->mate, sizeof f->mate, "%s", who);
        ++f->n;
    }
    for (Flight& f : g_flight)
        if (f.handle && !f.seen) {
            if (f.n) report(w, f);
            f = {};
        }
}

// ---- your states ----

struct Watch { const Value* state; const char* name; };
const Watch kWatch[] = {
    {&st::invulnerable, "INVULNERABLE"},
    {&st::tech_invulnerable, "TECH_INVULNERABLE"},
    {&st::untargetable, "TECH_UNTARGETABLE_BY_ENEMIES"},
    {&st::status_immune, "STATUS_IMMUNE"},
    {&st::out_of_game, "OUT_OF_GAME"},
    {&st::stunned, "STUNNED"},
    {&st::silenced, "SILENCED"},
    {&st::disarmed, "DISARMED"},
    {&st::immobilized, "IMMOBILIZED"},
    {&st::asleep, "IS_ASLEEP"},
    {&st::chained, "CHAINED"},
    {&st::combat_abilities_disabled, "COMBAT_ABILITIES_DISABLED"},
    {&st::movement_abilities_restricted, "MOVEMENT_ABILITY_ACTIVATION_RESTRICTED"},
    {&st::dash_disabled, "DASH_DISABLED"},
    {&st::dash_disabled_debuff, "DASH_DISABLED_DEBUFF"},
    {&st::ground_dashing, "GROUND_DASHING"},
    {&st::air_dashing, "AIR_DASHING"},
    {&st::aim_forward, "AIM_FORWARD"},
    {&st::aim_forward_pitch, "AIM_FORWARD_WITH_PITCH"},
    {&st::locked_aim, "LOCKED_AIM_ANGLES"},
    {&st::flying, "FLYING"},
    {&st::no_gravity, "DISABLE_GRAVITY"},
};
Value unstoppable{st::kPrefix, "UNSTOPPABLE", 28};
constexpr int kWatchCount = int(sizeof kWatch / sizeof kWatch[0]);
bool g_had[kWatchCount + 1]{};
bool g_states_known = false;
uint64_t g_held = 0;
double g_press_at = -1;
char g_press[32] = "";

void presses(const game::Command& c) {
    const uint64_t held = c.buttons;
    const uint64_t down = held & ~g_held;
    g_held = held;
    for (int s = 0; s < 4; ++s)
        if (down & game::layout::kAbilityKey[s]) {
            g_press_at = now();
            snprintf(g_press, sizeof g_press, "ability %d", s + 1);
        }
    if (dash_key.usable() && (down & (uint64_t)dash_key.wide())) {
        g_press_at = now();
        snprintf(g_press, sizeof g_press, "the dash");
    }
}

void states(const game::World& w) {
    const auto& s = w.local.states;
    if (!s.known()) { g_states_known = false; return; }
    for (int i = 0; i <= kWatchCount; ++i) {
        const bool on = i < kWatchCount ? s.has(*kWatch[i].state) : s.has(unstoppable);
        const char* name = i < kWatchCount ? kWatch[i].name : "UNSTOPPABLE";
        if (g_states_known && on != g_had[i]) {
            char press[64] = "";
            if (g_press_at > 0) snprintf(press, sizeof press, "; %s pressed %.0f ms before", g_press, (now() - g_press_at) * 1000);
            GK_INFO("[netlog] you: %s %s at clock %.4f%s", on ? "+" : "-", name, w.clock, press);
        }
        g_had[i] = on;
    }
    g_states_known = true;
}

// ---- hits on you ----

void message(const game::hits::Hit& h) {
    if (!netlog) return;
    const game::World& w = game::world::for_command();
    if (!w.local.valid || h.victim != game::hits::index_of(w.local.pawn)) return;
    const char* attacker = "?";
    for (int i = 0; i < w.heroes; ++i)
        if (game::hits::index_of(w.hero[i].handle) == h.attacker) attacker = w.hero[i].name;
    const game::threats::Threat* t = h.ability_id ? game::threats::by_token(h.ability_id) : nullptr;
    const game::kit::Ability* k = t ? game::kit::ability(t->id) : nullptr;
    GK_INFO("[netlog] hit: on you at clock %.4f by %s (#%d), %s (%08x), type %d, damage %d of %.1f, absorbed %.1f, "
            "health %d", w.clock, attacker, h.attacker, k ? k->name : t ? t->id : "no ability", h.ability_id, h.type,
            h.damage, h.pre, h.absorbed, h.health_new);
}
GK_SUBSCRIBE(game::hits::on_hit, message, 0);

void interest(const ev::Tick&) {
    if (netlog) game::roster::want(game::roster::Kind::Projectile);
}
GK_SUBSCRIBE(ev::tick, interest, ev::order::world);

// ---- a hero shrunk or underground (Mo & Krill's Burrow) ----
// Where its bones and hull are, against its feet, while the game says it is
// burrowing, spinning, shrunk or tiny: to see what a shot can reach.
Value burrow{st::kPrefix, "DIGGER_BURROW_CHANNEL", 178}, spin{st::kPrefix, "DIGGER_SPIN", 179},
    &shrunk = st::shrunk, &tiny = st::tiny;

void small_heroes(const game::World& w) {
    static double next = 0;
    if (now() < next) return;
    next = now() + .5;
    for (int i = 0; i < w.heroes; ++i) {
        const game::Hero& h = w.hero[i];
        if (!h.alive || h.dormant || !h.states.known()) continue;
        const bool b = h.states.has(burrow), sp = h.states.has(spin), sh = h.states.has(shrunk), ti = h.states.has(tiny);
        if (!b && !sp && !sh && !ti) continue;
        float lo = 1e9f, hi = -1e9f;
        for (int k = 0; k < h.segments; ++k) {
            lo = std::fmin(lo, std::fmin(h.segment[k].a.z, h.segment[k].b.z) - h.origin.z);
            hi = std::fmax(hi, std::fmax(h.segment[k].a.z, h.segment[k].b.z) - h.origin.z);
        }
        GK_INFO("[netlog] small: %s%s%s%s%s at %.0f %.0f %.0f%s; hull z %.0f to %.0f; head %+.0f%s, chest %+.0f, pelvis "
                "%+.0f%s; %d bone lines z %+.0f to %+.0f", h.name, b ? " BURROW" : "", sp ? " SPIN" : "",
                sh ? " SHRUNK" : "", ti ? " TINY" : "", h.origin.x, h.origin.y, h.origin.z, h.ground ? " (ground)" : "",
                h.mins.z, h.maxs.z, h.head.z - h.origin.z, h.has_head ? "" : " (no rig)", h.chest.z - h.origin.z,
                h.pelvis.z - h.origin.z, h.has_body ? "" : " (hull)", h.segments, h.segments ? lo : 0,
                h.segments ? hi : 0);
    }
}

// ---- particles ----
// Each particle an enemy hero's ability makes, once it is 50 ms old (its
// control points are attached by then): what the game's data names it, the
// entity, owner and control points, and who it is aimed at (combat/cues).
// Logged: those a cue reads (a held ability on an involved enemy hero), and
// named ones of an enemy hero's own blocks that warn, cast or target.
constexpr int kLogged = 256;
struct Logged { uint32_t index; double time; };
Logged g_logged[kLogged]{};
int g_logged_at = 0;

const char* hero_name(const game::World& w, int index) {
    if (index < 0) return nullptr;
    if (w.local.valid && (int)(w.local.pawn & 0x3FFF) == index) return "you";
    for (int i = 0; i < w.heroes; ++i)
        if ((int)(w.hero[i].handle & 0x3FFF) == index) return w.hero[i].name;
    return nullptr;
}

bool enemy_code(const game::World& w, const char* code) {
    for (int i = 0; i < w.heroes; ++i) {
        const game::kit::Hero* k = w.hero[i].enemy ? game::kit::hero_named(w.hero[i].name) : nullptr;
        if (k && !std::strcmp(k->code, code)) return true;
    }
    return false;
}

void particles(const game::World& w) {
    namespace P = game::particles;
    static P::Particle ps[64];
    const double t = now();
    const int n = P::recent(ps, 64, t, .5);
    for (int i = n - 1; i >= 0; --i) {
        const P::Particle& p = ps[i];
        if (t - p.time < .05) continue;
        bool done = false;
        for (const Logged& l : g_logged) done = done || (l.index == p.index && l.time == p.time);
        if (done) continue;
        combat::cues::Cue cue;
        const bool read = combat::cues::read(p, w.hero, w.heroes, w.local.pawn, cue);
        const P::Named* row = read ? cue.row : p.first;
        constexpr uint8_t kTold = P::Role::Enemy | P::Role::Warning | P::Role::Cast | P::Role::Target;
        if (!read && !(row && (row->roles & kTold) && enemy_code(w, row->owner))) continue;
        g_logged[g_logged_at++ % kLogged] = {p.index, p.time};
        if (const char* phase = combat::cues::slam_phase(p, cue))
            GK_INFO("[netlog] Death Slam %s at %.6f, caster 0x%X, target 0x%X%s, particle %u",
                    phase, p.time, cue.caster, cue.target, cue.you ? " (you)" : "", p.index);
        char points[160] = "";
        for (int k = 0; k < p.points; ++k) {
            const P::Point& q = p.point[k];
            const size_t l = strlen(points);
            const char* who = hero_name(w, q.entity);
            if (q.entity >= 0)
                snprintf(points + l, sizeof points - l, " cp%d=%s(#%d)", q.point, who ? who : "?", q.entity);
            if (q.positioned) {
                const size_t m = strlen(points);
                snprintf(points + m, sizeof points - m, " cp%d@%.0f,%.0f,%.0f", q.point, q.position.x, q.position.y,
                         q.position.z);
            }
        }
        const char* on = hero_name(w, p.entity);
        const char* owner = hero_name(w, p.modifiers);
        char aimed[48] = "";
        if (read) {
            const char* target = cue.you ? "you" : nullptr;
            for (int k = 0; !target && cue.target && k < w.heroes; ++k)
                if (w.hero[k].handle == cue.target) target = w.hero[k].name;
            snprintf(aimed, sizeof aimed, "; aimed at %s", target ? target : "no one");
        }
        GK_INFO("[netlog] particle: %s (%016llX) %.0f ms ago, %s %s, roles %02X; on %s(#%d), owner %s(#%d), team %d,%s%s%s",
                row->path, (unsigned long long)p.name, (t - p.time) * 1000, row->ability, row->field, row->roles,
                on ? on : "?", p.entity, owner ? owner : "?", p.modifiers, p.team, points, aimed,
                p.ended > 0 ? (p.destroyed ? "; destroyed" : "; released") : "");
    }
}

void on_command(game::Command& c) {
    if (!netlog) {
        p_clock.clear();
        return;
    }
    const game::World& w = game::world::for_command();
    if (!w.in_match || !w.local.valid) return;
    presses(c);
    clock(c, w);
    casts(w);
    projectiles(w);
    states(w);
    small_heroes(w);
    particles(w);
}
// Last: after every assist has written its presses.
GK_SUBSCRIBE(game::on_command, on_command, ev::order::last);

} // namespace
} // namespace gk::developer
