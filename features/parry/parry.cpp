// features/parry/parry.cpp - auto parry: presses parry (the held-ability
// button, IN_ABILITY_HELD) on the game thread as the command is built, when
// a melee or a Puddle Punch will connect (features/combat/incoming).
//
// Every enemy's melee state is the server's (the client is sent only its
// own). With the match's server in this process (a match the game hosts:
// the sandbox, a map loaded from the console) every enemy's melee is read
// from it. In a match hosted elsewhere, a heavy melee is known by its
// sounds instead (heard.h), and Puddle Punch by its portal particles.
// The charge and then the lunge 0.35 s later warn of the heavy, and
// the parry leads predicted contact. A light melee makes no sound
// before it hits. Its swing, the locks lifting on release or the swing
// particle, tells it; its press, shared with a heavy, is only noted
// (light.h).
// Our own parry is read from the client, in the server's time. One press
// per parry: a second press restarts the parry, so after a press no other
// goes out, on any path, until its parry would be over (logic.h, PressGate).
#include "core/clock.h"
#include "core/log.h"
#include "features/combat/cues.h"
#include "features/combat/incoming.h"
#include "features/dodge/dodge.h"
#include "features/dodge/settings.h"
#include "features/parry/heard.h"
#include "features/parry/light.h"
#include "features/parry/lunge.h"
#include "features/parry/logic.h"
#include "features/parry/settings.h"
#include "game/command.h"
#include "game/abilities.h"
#include "game/casting.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/hits.h"
#include "game/items.h"
#include "game/modifiers.h"
#include "game/orders.h"
#include "game/particles.h"
#include "game/properties.h"
#include "game/roster.h"
#include "game/states.h"
#include "game/enums.h"
#include "game/convars.h"
#include "game/lagcomp.h"
#include "game/melee.h"
#include "game/net.h"
#include "game/rules.h"
#include "game/server.h"
#include "game/world.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <cmath>
#include <cstring>
#include <mutex>

namespace gk::parry {
namespace {
namespace inc = combat::incoming;

// The button the game's parry key sends (+in_ability_held).
game::enums::Value held_key{"IN_", "ABILITY_HELD", 1ll << 42};

constexpr float kRetry = .12f;   // the least time a press takes to show
constexpr float kNoStartSlack = .03f;   // past the gate's lag before a press counts as raising no parry
constexpr float kLightLogRange = 400;   // a light unanswered nearer than this gets a log line
constexpr int kMaxDangers = 8;

float g_pressed_at = -1;
PressGate g_gate;   // the last press on any path, Counterspell included
int g_presses = 0, g_parries = 0;
Feedback g_feedback;
double g_manual_until = 0;
bool g_input_free = false;
bool g_echo_next = false;   // the last command pressed the key: its release edge is ours
Probe p_feedback{"Parry", "Press feedback"};
// The last press: what for, and when (core/clock). A rise of our parry's
// m_flParrySuccessEndTime after it says the parry blocked a hit.
char g_last_for[96] = "";
double g_last_sent = 0;
bool g_last_spell = false;   // the last press was Counterspell's
float g_success_end = -1;   // as last read; negative before the first read
// The start of the parry our last press raised (the abilities' clock), until
// it is over; 0 for none (follow_parry).
float g_raised = 0;

Probe p_parry{"Parry", "Auto parry"};
Probe p_seen{"Parry", "Incoming"};
double g_next_probe = 0;

void say(const char* fmt, auto... args) {
    const double t = now();
    if (t < g_next_probe) return;
    g_next_probe = t + .2;
    p_parry.set(fmt, args...);
}

Probe spell_status{"Parry", "Counterspell"};
Probe spell_area_status{"Parry", "Counterspell after the dash"};
Pending g_answered;      // the last Knockdown pressed for: one press each
Pending g_checked_out;   // the last Hotel Guest checkout pressed for
Pending g_slam;          // the last Death Slam pressed for
Pending g_napped;        // the last Naptime pressed for
Pending g_gaze_logged;   // the last Naptime gaze on us written to the log
Pending* g_spell_timer = nullptr;   // which of those the last press answered

// Keep the last actionable observation per attacker, even after its
// prediction expires. The damage callback can run between commands.
struct Observation {
    uint32_t pawn = 0, attacker = 0;
    bool punch = false;
    double at = 0;
    char reason[96]{};
};
Observation g_recent[32]{};
std::mutex g_observations;
game::enums::Value melee_damage{"ECitadelDamageType::", "CITADEL_DAMAGETYPE_MELEE", 3};

void record(uint32_t pawn, uint32_t attacker, bool punch, const char* reason) {
    std::lock_guard lock(g_observations);
    auto* slot = g_recent;
    for (auto& o : g_recent) {
        if (o.attacker == attacker && o.punch == punch) { slot = &o; break; }
        if (o.at < slot->at) slot = &o;
    }
    const double t = now();
    if (slot->attacker == attacker && slot->pawn == pawn && slot->punch == punch && t - slot->at < .6 &&
        !strcmp(slot->reason, "pressed")) return;
    *slot = {pawn, attacker, punch, t};
    snprintf(slot->reason, sizeof slot->reason, "%s", reason);
}

// Several abilities (Grapple Arm among them) also deal melee type damage.
// Only the hero's ordinary melee closes its sound cue: the
// CCitadel_Ability_HoldMelee it holds, by its designer name. Without that
// entity (another player's, in a match hosted elsewhere), the melee block
// the game's VData gives that hero.
bool own_melee(const game::Hero& h, uint32_t ability_id) {
    if (const uintptr_t pawn = game::ents::from_handle(h.handle)) {
        game::abilities::Held held[game::abilities::kMax];
        const int n = game::abilities::list(pawn, held, game::abilities::kMax);
        for (int i = 0; i < n; ++i)
            if (!strcmp(held[i].cls, "CCitadel_Ability_HoldMelee") && held[i].name[0])
                return game::properties::ability_id(held[i].name) == ability_id;
    }
    const auto* hero = game::kit::hero_named(h.name);
    if (!hero) return false;
    return game::particles::melee_of(hero->code, ability_id) ||
           ability_id == game::properties::ability_id("citadel_hold_melee");
}

void landed(const game::hits::Hit& hit) {
    if (!melee_damage.usable() || hit.type != melee_damage) return;
    const auto& w = game::world::for_command();
    if (!w.local.valid || !w.local.pawn || hit.victim != game::hits::index_of(w.local.pawn)) return;
    const game::Hero* h = nullptr;
    for (int i = 0; i < w.heroes; ++i)
        if (game::hits::index_of(w.hero[i].handle) == hit.attacker) h = &w.hero[i];
    const auto* ability = hit.ability_id ? game::threats::by_token(hit.ability_id) : nullptr;
    const auto* kit = ability ? game::kit::ability(ability->id) : nullptr;
    const bool punch = ability && !strcmp(ability->id, "viscous_telepunch");
    const bool melee = h && h->enemy && !kit && hit.ability_id && own_melee(*h, hit.ability_id);
    bool retired = false;
    if (melee && (hit.damage > 0 || hit.absorbed > 0)) {
        retired = finish_swing(h->handle, hit.time);
        light::finish(h->handle, hit.time);
    }
    Observation last{};
    if (h && (punch || !kit)) {
        std::lock_guard lock(g_observations);
        for (const auto& o : g_recent)
            if (o.pawn == w.local.pawn && o.attacker == h->handle && o.punch == punch &&
                hit.time >= o.at && hit.time - o.at < .7) last = o;
    }
    const float separation = h && !h->dormant ? distance(h->origin, w.local.origin) / 39.37f : -1.f;
    // A hit from the hero's own melee that closed no heavy: its light cues,
    // which measure how early the press and the swing came.
    char cues[96] = "";
    light::Light l{};
    if (melee && !retired) {
        const bool known = light::last(h->handle, l) && !l.heavy && l.first() > 0 && hit.time >= l.first() &&
                           hit.time - l.first() < 1;
        if (!known) snprintf(cues, sizeof cues, ", no light cue");
        else if (l.press > 0 && l.swing > 0)
            snprintf(cues, sizeof cues, ", light cue: press %.0f ms before, swing %.0f ms (%ld ticks) before",
                     (hit.time - l.press) * 1000, (hit.time - l.swing) * 1000,
                     game::net::interval() > 0 ? std::lround((hit.time - l.swing) / game::net::interval()) : -1L);
        else
            snprintf(cues, sizeof cues, ", %s %.0f ms before", l.press > 0 ? "melee press" : "light swing",
                     (hit.time - l.first()) * 1000);
    }
    GK_INFO("[melee] on you at clock %.4f by %s, %s (%08x), damage %d, absorbed %.1f, health %d, "
            "snapshot distance %.1f m, last parry observation: %s, age %.0f ms%s%s",
            w.clock, h ? h->name : "unknown", kit ? kit->name : "melee", hit.ability_id, hit.damage,
            hit.absorbed, hit.health_new, separation, last.at ? last.reason : "none",
            last.at ? (hit.time - last.at) * 1000 : -1., retired ? ", swing closed" : "", cues);
}
GK_SUBSCRIBE(game::hits::on_hit, landed, 0);

// The last hit on us reported with nothing taken: what a parry that just
// succeeded stopped, which needn't be what it was pressed for.
struct Stopped {
    double at = 0;
    char what[64]{};
};
Stopped g_stopped;
std::mutex g_stopped_lock;

void stopped(const game::hits::Hit& hit) {
    if (hit.damage != 0 || hit.absorbed > 0 || !(hit.pre > 0)) return;
    const auto& w = game::world::for_command();
    if (!w.local.valid || !w.local.pawn || hit.victim != game::hits::index_of(w.local.pawn)) return;
    const char* who = "unknown";
    for (int i = 0; i < w.heroes; ++i)
        if (game::hits::index_of(w.hero[i].handle) == hit.attacker) who = w.hero[i].name;
    const auto* ability = hit.ability_id ? game::threats::by_token(hit.ability_id) : nullptr;
    const auto* kit = ability ? game::kit::ability(ability->id) : nullptr;
    std::lock_guard lock(g_stopped_lock);
    g_stopped.at = hit.time;
    snprintf(g_stopped.what, sizeof g_stopped.what, "%s's %s (%.0f)", who,
             kit ? kit->name : ability ? ability->id : "hit", hit.pre);
}
GK_SUBSCRIBE(game::hits::on_hit, stopped, 1);

void reset_spell(const char*) {
    g_answered = {};
    g_checked_out = {};
    g_slam = {};
    g_napped = {};
    g_gaze_logged = {};
    {
        std::lock_guard lock(g_observations);
        for (auto& o : g_recent) o = {};
    }
    g_pressed_at = -1;
    g_gate = {};
    g_manual_until = 0;
    g_input_free = false;
    g_echo_next = false;
    g_feedback = {};
    g_presses = g_parries = 0;
    g_last_for[0] = 0;
    g_last_sent = 0;
    g_last_spell = false;
    g_success_end = -1;
    g_raised = 0;
    g_spell_timer = nullptr;
    p_feedback.set("waiting for a press");
}
GK_SUBSCRIBE(ev::session_reset, reset_spell, 0);

// Respect a held key, either edge and subtick taps before either assist
// can write. Leave time for the resulting parry to become visible.
// After our own press the game can send the key's release edge on the next
// command. A player holding the key would have stopped the press, and a new
// tap adds a subtick step, so a bare release then is the press's own.
void follow_parry(const game::Command& c);
void check_input(game::Command& c) {
    g_input_free = false;
    const bool echo = g_echo_next;
    g_echo_next = false;
    if (!(enabled || dodge::counterspell) || !held_key.usable()) {
        g_feedback = {};
        g_raised = 0;
        return;
    }
    follow_parry(c);
    const double t = now();
    const auto key = (uint64_t)held_key.wide();
    const auto input = c.input(key);
    if (input == game::Command::Input::Active && echo && c.released_only(key)) return;
    if (input == game::Command::Input::Active) {
        const auto clk = game::net::clock();
        g_manual_until = t + std::fmax(kRetry, clk.known ? clk.round_trip() + 4 * clk.interval : 0.f);
        if (g_feedback.pawn) p_feedback.set("manual input during observation");
        g_feedback = {};
    }
    g_input_free = input == game::Command::Input::Idle && t >= g_manual_until;
}
GK_SUBSCRIBE(game::on_command, check_input, ev::order::combat + 2);

// The game's own answer whether the parry can be cast now (stunned,
// silenced, disabled). Only a known refusal stops a press: when it can't be
// asked, the timing decides alone.
bool refused(uintptr_t ability, char* why, size_t n) {
    const int code = ability ? game::orders::check(ability) : game::orders::kUnknown;
    if (code == game::orders::kSuccess || code == game::orders::kUnknown) return false;
    game::orders::words(code, why, n);
    return true;
}

// A press went out: the parry it raises should show within the gate's lag
// (follow_parry gives up on it after that, and two ticks more).
void sent(uint32_t pawn, float previous, float server, float expected, const char* what) {
    g_feedback = {pawn, previous, g_gate.at, g_gate.at + g_gate.lag + kNoStartSlack, server, expected};
    g_pressed_at = server;
    g_echo_next = true;
    ++g_presses;
    snprintf(g_last_for, sizeof g_last_for, "%s", what);
    g_last_spell = !strncmp(what, "Counterspell, ", sizeof "Counterspell, " - 1);
    g_last_sent = now();
    g_raised = 0;
    g_spell_timer = nullptr;
    p_feedback.set("waiting for parry start");
}

// Our parry blocked a hit: the server set m_flParrySuccessEndTime anew.
void blocked(const game::World& w, const game::melee::Parry& mine, float rtt) {
    if (!(mine.success_end >= 0) || !std::isfinite(mine.success_end)) return;
    const float was = g_success_end;
    g_success_end = mine.success_end;
    if (was < 0 || !(mine.success_end > was + .001f)) return;
    // The hit reported stopped around now: the report and the success ride
    // the same snapshot, give or take one.
    char what[80] = "";
    {
        std::lock_guard lock(g_stopped_lock);
        if (g_stopped.at > 0 && std::fabs(now() - g_stopped.at) < .25)
            snprintf(what, sizeof what, "; the hit it stopped: %s", g_stopped.what);
    }
    // A blocked melee sends no damage report: close the heavies it could
    // have stopped, or their sounds still read as coming and the parry, its
    // cooldown just reset by the block, is pressed again for nothing.
    const float delay_max = game::convars::get_or("citadel_melee_hit_delay_max_time", .16f);
    uint32_t closed[4]{};
    const int n = close_blocked(now(), kHoldToLunge, kLunge + delay_max + rtt, closed, 4);
    char heavies[96] = "";
    for (int i = 0; i < n && i < 4; ++i) {
        const char* name = "an enemy";
        for (int k = 0; k < w.heroes; ++k)
            if (w.hero[k].handle == closed[i]) name = w.hero[k].name;
        const size_t at = strlen(heavies);
        snprintf(heavies + at, sizeof heavies - at, "%s%s", i ? ", " : "; closes the heavy of ", name);
    }
    GK_INFO("[parry] blocked: the parry stopped a hit (success until %.3f), the last press %.0f ms before, for %s%s%s",
            mine.success_end, g_last_sent > 0 ? (now() - g_last_sent) * 1000 : -1., g_last_for[0] ? g_last_for : "none",
            what, heavies);
}

// Whether `start` is the parry the last press raised.
bool observe(uint32_t pawn, float start) {
    if (!g_feedback.pawn) return false;
    const double t = now();
    if (!g_feedback.observe(pawn, start, t)) {
        if (!g_feedback.pawn) p_feedback.set("no matching start observed");
        return false;
    }
    ++g_parries;
    const double visible = (t - g_feedback.sent) * 1000;
    if (g_feedback.server >= 0 && game::server::ready()) {
        const float delay = start - g_feedback.server;
        const float lead = g_feedback.expected - delay;
        p_feedback.set("visible %.0f ms, start %+.0f ms, predicted lead %+.0f ms", visible, delay * 1000, lead * 1000);
        GK_INFO("[parry] visible %.1f ms, start %+.1f ms, predicted lead %+.1f ms", visible, delay * 1000, lead * 1000);
    } else {
        p_feedback.set("start visible after %.0f ms", visible);
        GK_INFO("[parry] start visible after %.1f ms", visible);
    }
    return true;
}

// A press whose parry never showed: the attack can be pressed for again,
// and Counterspell's answer goes back to the other defenses.
void no_start(double t) {
    GK_INFO("[parry] the press for %s started no parry in %.0f ms; it can be pressed for again",
            g_last_for[0] ? g_last_for : "none", (t - g_feedback.sent) * 1000);
    g_gate.release(true);
    if (g_last_spell) {
        dodge::ledger().take_back(dodge::kBySpell, g_feedback.sent);
        if (g_spell_timer) *g_spell_timer = {};
    }
    g_spell_timer = nullptr;
    g_pressed_at = -1;
    g_feedback = {};
    p_feedback.set("the last press started no parry");
}

// Every command, whichever defense presses or none: our parry as the client
// reads it. A press whose parry never shows is released (no_start); the
// parry a press raised frees the gate once it is over, a blocked one at its
// success end rather than its full length (logic.h, parry_end), so the next
// attack isn't held off by a parry already gone.
void follow_parry(const game::Command& c) {
    const game::World& w = game::world::for_command();
    if (!w.in_match || !w.local.valid || !w.local.entity || !w.local.pawn || w.local.health <= 0 ||
        game::ents::from_handle(w.local.pawn) != w.local.entity || !(now() - w.time <= .1)) return;
    const bool hosted = game::server::ready();
    const auto net = game::net::clock();
    const float tick = hosted ? game::server::interval() : net.interval;
    if (!(tick > 0 && tick < 1)) return;
    // Every enemy's light melee cues, read on every command whoever hosts and
    // whatever answers, so a match the game hosts logs them too.
    if (enabled.get() && light_melee.get() != LightOff)
        light::poll(w, now(), net.known ? std::fmax(net.lead_s(), net.round_trip()) : 0.f, tick, c.tick);
    game::melee::Parry mine;
    if (!game::melee::parry(w.local.entity, mine) || !std::isfinite(mine.start)) return;
    const double t = now();
    if (g_feedback.pawn && t > g_feedback.expires) {
        if (g_feedback.pawn == w.local.pawn && mine.start > g_feedback.previous)
            g_feedback.expires = t;   // it started after all, later than its lag
        else
            no_start(t);
    }
    if (observe(w.local.pawn, mine.start)) g_raised = mine.start;
    blocked(w, mine, net.known ? std::fmax(net.lead_s(), net.round_trip()) : 0.f);
    if (!(g_raised > 0)) return;
    const auto pause = game::rules::pause();
    const bool clocked = hosted || (net.known && net.tick == c.tick && pause.known && !pause.paused);
    const float clock = !clocked ? NAN : hosted ? game::server::time() : (net.runs_at() - pause.total_ticks) * tick;
    switch (raised(g_raised, mine.start, mine.active, mine.success_end, clock, tick)) {
    case Raised::Other:   // a parry since, not ours
        g_raised = 0;
        return;
    case Raised::Up: return;
    case Raised::Over:
        g_gate.release(false);
        g_raised = 0;
        return;
    }
}

void interest(const ev::Tick&) {
    if (dodge::counterspell) game::roster::want(game::roster::Kind::Projectile);
}
GK_SUBSCRIBE(ev::tick, interest, ev::order::world);

// Rem's Naptime on us (logic.h, naptime): whether the gaze holds us, when
// the channel started and how long it runs.
struct Gaze {
    Pending press;
    int modifier = -1;          // the gaze's modifier on our pawn: 1, 0, -1 unknown
    int list = -1;              // our pawn in the server's gaze list: 1, 0, -1 unknown or not hosted
    float length = 0;
    const char* start_from = "";
    const char* length_from = "";
};

// The channel's seconds with Rem's items: the evaluator on the client's
// entity for it, else the game's formula for that hero, else the data's
// base, which items only lengthen.
float nap_length(const game::Hero& h, const game::threats::Threat& t, const char*& from) {
    namespace p = game::properties;
    for (const auto& s : h.slot)
        if (s.entity && s.kit && s.kit->id && !std::strcmp(s.kit->id, t.id))
            if (const auto v = p::get(s.entity, "AbilityChannelTime"); v.source != p::Source::Base && v.v > 0 && v.v < 30) {
                from = p::source_name(v.source);
                return v.v;
            }
    const uintptr_t pawn = game::ents::from_handle(h.handle);
    if (pawn && game::fields::pawn::controller.usable())
        if (const uintptr_t controller = game::ents::from_handle(mem::rv<uint32_t>(pawn + game::fields::pawn::controller)))
            if (const auto v = p::formula(pawn, controller, t.token, "AbilityChannelTime");
                v.source == p::Source::Formula && v.v > 0 && v.v < 30) {
                from = p::source_name(v.source);
                return v.v;
            }
    from = "base";
    return t.channel;
}

// The gaze's modifier on its victims (CCitadel_Modifier_Familiar_Staring)
// is refreshed for 0.12 s on every channel tick that finds them in the
// cone. In a match this process hosts, the channel start is the server's
// and its gaze list is read too; otherwise the start is the arrival of the
// gaze particle the channel's start creates (m_BeamParticle), less the
// command's lead.
Gaze gaze_on_us(const game::World& w, const game::LocalPlayer& me, bool hosted, float clock, float lead, double sample,
                float tick) {
    static const auto* t = game::threats::by_id("ability_familiar_ability01");
    Gaze g;
    if (!t || !t->spell_blockable() || t->through_invulnerable()) return g;
    const game::Hero* rem = nullptr;
    float start = 0;
    // The server's word, once it has one: a channel it has ended is over,
    // whatever particle is still on its way.
    bool server_read = false;
    if (hosted)
        for (int i = 0; i < w.heroes && !rem; ++i) {
            const auto& h = w.hero[i];
            const auto* hero = game::kit::hero_named(h.name);
            if (!h.enemy || !h.alive || (hero && std::strcmp(hero->code, "familiar"))) continue;
            const uint32_t ability = game::server::held_ability(h.handle, 0, t->token);
            game::casting::Cast c;
            if (!ability || !game::casting::read(h.handle, ability, 3, game::kit::ability(t->id), c)) continue;
            server_read = true;
            if (!c.channelling) continue;
            rem = &h;
            start = c.channel_start;
            g.list = game::server::gaze_holds(ability, me.pawn);
            g.start_from = "server";
        }
    if (!rem && !server_read) {
        game::particles::Particle ps[16];
        const int n = game::particles::for_ability(t->token, ps, 16, sample, 10);
        for (int i = 0; i < n && !rem; ++i) {
            const auto& p = ps[i];
            combat::cues::Cue c;
            if (!p.has_field(t->id, "m_BeamParticle") || p.ended > 0 || !(p.time > 0 && sample >= p.time) ||
                !combat::cues::read(p, w.hero, w.heroes, me.pawn, c))
                continue;
            for (int j = 0; j < w.heroes && !rem; ++j)
                if (w.hero[j].handle == c.caster && w.hero[j].enemy && w.hero[j].alive) rem = &w.hero[j];
            if (!rem) continue;
            start = clock - float(sample - p.time) - lead;
            g.start_from = "gaze particle";
        }
    }
    if (!rem) return g;
    g.modifier = game::modifiers::has(me.entity, kGazeModifier);
    g.length = nap_length(*rem, *t, g.length_from);
    g.press = naptime(me.pawn, g.modifier == 1 || g.list == 1, rem->handle, start, g.length, clock, tick, g_napped);
    // Once per channel on us: what saw the gaze, for checking each source.
    if (g.press.serial && !(g_gaze_logged.serial == g.press.serial &&
                            std::fabs(g_gaze_logged.applied - g.press.applied) < g.length)) {
        g_gaze_logged = g.press;
        auto said = [](int v) { return v > 0 ? "yes" : v == 0 ? "no" : "unknown"; };
        GK_INFO("[parry] Naptime gaze on you from %s: modifier %s, server list %s; the channel ends in %.3f s "
                "(%.2f s channel, %s; start from the %s)", rem->name, said(g.modifier), said(g.list), g.press.left,
                g.length, g.length_from, g.start_from);
    }
    return g;
}

// What the last pass found of Counterspell itself, for the defense order
// (features/dodge/order.h): whether a press could go out, and its window.
// Game thread.
struct SpellReady {
    bool usable = false;        // a press can go out
    float tick = 0, duration = 0;
    float up = 0;               // seconds the window already up still runs, at `at`
    double at = -1;
};
SpellReady g_spell_ready;
dodge::Now g_spell_now;

void spell_report(bool in_match, bool applies, bool ready) {
    g_spell_now.in_match = in_match;
    g_spell_now.applies = applies;
    g_spell_now.ready = ready;
    dodge::set_spell_now(g_spell_now);
}

// Whether Counterspell can take `d` (order.h): on, able to press a moment
// ago, set to answer it, and a kind and span its window takes.
bool spell_able(const combat::threats::Danger& d, double t) {
    const SpellReady r = g_spell_ready;
    if (!dodge::counterspell || !(r.at >= 0 && t - r.at <= .1) || !d.threat) return false;
    const auto& list = dodge::spell_list();
    if (!dodge::answers(list, dodge::picks(list), *d.threat)) return false;
    if (r.usable) return spell_takes(d, r.tick, r.duration);
    // No press can go out, but a window already up takes what lands inside it.
    return r.up > 0 && d.latest >= 0 && d.latest + r.tick <= r.up - float(t - r.at);
}
const bool g_spell_provided = (dodge::provide(dodge::Defense::Counterspell, spell_able), true);

// Two passes a command. The first, before the dash, answers what only
// Counterspell can, or what it comes first for: timers, Death Slam, shots,
// tracked items. The second, after the dash and the guards, answers where a
// blast or Stake lands, when neither of those took it. Each attack only
// when Counterspell is set to answer it and no defense above it in the
// order can (features/dodge/order.h).
void spell_pass(game::Command& c, bool areas) {
    namespace F = game::fields;
    namespace st = game::states;
    Probe& say = areas ? spell_area_status : spell_status;
    if (!areas) g_spell_ready = {};
    if (!dodge::counterspell) return say.set("off");
    if (!g_input_free) return say.set("parry input busy or unavailable");
    if (c.defended) return say.set("already defending");
    const auto& w = game::world::for_command();
    const auto& me = w.local;
    if (!w.in_match || !me.valid || !me.entity || me.health <= 0) {
        spell_report(false, false, false);
        return say.set("waiting for your hero");
    }
    if (const double age = now() - w.time; !(age <= .1))
        return say.set("waiting for your hero: the world is %.0f ms old", age * 1000);
    if (!me.pawn || game::ents::from_handle(me.pawn) != me.entity)
        return say.set("waiting for your hero: pawn 0x%X doesn't resolve to it", me.pawn);
    // The command names its pawn as the network does: the index in the low
    // 14 bits and the serial above them. An entity's own handle keeps a
    // 15-bit index, so the same serial sits one bit higher.
    if (c.pawn && ((c.pawn & 0x3FFF) != (me.pawn & 0x7FFF) || c.pawn >> 14 != me.pawn >> 15))
        return say.set("waiting for your hero: the command moves pawn 0x%X, yours is 0x%X", c.pawn, me.pawn);
    static const auto* item = game::items::by_name("upgrade_counterspell");
    if (!item || !F::weapon::subclass.usable() || !F::ability::cooling.usable() || !F::ability::cooldown_end.usable())
        return say.set("item data unavailable");
    uint32_t handles[64];
    const int count = game::abilities::handles(me.entity, handles);
    uintptr_t e = 0;
    for (int i = 0; i < count; ++i) {
        const auto candidate = game::ents::from_handle(handles[i]);
        if (candidate && mem::rv<uint32_t>(candidate + F::weapon::subclass) == item->id) {
            e = candidate;
            break;
        }
    }
    if (!e) {
        if (count > 0) spell_report(true, false, false);
        return say.set(count > 0 ? "not equipped" : "inventory unknown");
    }
    uint8_t cooling = 0;
    float end = 0;
    if (!mem::read(e + F::ability::cooling, &cooling, sizeof cooling) || cooling > 1 ||
        !mem::read(e + F::ability::cooldown_end, &end, sizeof end) || !std::isfinite(end))
        return say.set("cooldown unknown");
    // Modifier application, item cooldown and parry all use the ability
    // clock. The command's predicted tick already includes its network lead.
    const bool hosted = game::server::ready();
    const auto net = game::net::clock();
    const auto pause = game::rules::pause();
    if (pause.paused) return say.set("paused");
    if (!hosted && (!pause.known || !net.known || net.tick != c.tick))
        return say.set("waiting for the command clock");
    const float tick = hosted ? game::server::interval() : net.interval;
    const float clock = hosted ? game::server::time() : (net.runs_at() - pause.total_ticks) * tick;
    if (!(tick > 0 && tick < 1 && clock > 0) || !std::isfinite(clock))
        return say.set("clock unknown");
    const bool cooldown = cooling || end > clock;
    const bool disabled = !me.states.known() || me.states.has(st::items_disabled);
    const bool protected_now = me.states.has(st::invulnerable);
    spell_report(true, true, !cooldown && !disabled);
    if (cooldown) return say.set("item cooling down");
    if (disabled || protected_now) return say.set("items unavailable or already protected");
    game::melee::Parry own;
    if (!held_key.usable() || !game::melee::parry(me.entity, own) || !std::isfinite(own.cooldown_end))
        return say.set("parry unavailable");
    const auto duration = game::properties::get(e, "SpellParryDuration");
    if (!duration || !(duration.v > tick && duration.v < 5)) return say.set("window unknown");
    // A press only with the gate open too: a defense below it in the order
    // mustn't leave an attack to a press that can't go out.
    if (!areas) {
        const float up = own.start > 0 && own.start <= clock
                       ? parry_end(own.start, duration.v, own.success_end) - clock : 0.f;
        g_spell_ready = {own.cooldown_end <= clock && g_gate.open(now(), 0), tick, duration.v, std::fmax(0.f, up),
                         now()};
    }
    const auto& wanted_list = dodge::spell_list();
    const dodge::Picks wanted = dodge::picks(wanted_list);
    // A timer only when Counterspell is set to answer its ability.
    auto wants = [&](const game::threats::Threat* t) { return t && dodge::answers(wanted_list, wanted, *t); };
    static const auto* knockdown_t = game::threats::by_id("upgrade_target_stun");
    static const auto* naptime_t = game::threats::by_id("ability_familiar_ability01");
    // The timers and Death Slam belong to the first pass.
    game::modifiers::DelayedStun timers[16];
    const int n = areas ? 0 : game::modifiers::delayed_stuns(me.entity, timers, 16);
    const auto anvil = areas ? Pending{} : knockdown(me.pawn, timers, n, clock, tick);
    // Hotel Guest's checkout: its timer on us, read from our own modifiers,
    // so it works whoever hosts the match.
    static const auto* hotel_guest = game::threats::by_id("ability_doorman_hotel");
    game::modifiers::Checkout stay;
    const int in_hotel = areas ? 0 : hotel_guest ? game::modifiers::checkout(me.entity, hotel_guest->token, stay) : -1;
    const auto hotel = in_hotel > 0 ? checkout(me.pawn, stay, clock, tick) : Pending{};
    static const auto* lash = game::threats::by_id("citadel_ability_lash_ultimate");
    const double sample = now();
    game::particles::Particle ropes[32];
    // The taut cable lasts until the grab, up to the channel's end.
    const int nr = !areas && lash ? game::particles::for_ability(lash->token, ropes, 32, sample, lash->channel + tick) : 0;
    const float lead = hosted ? 0.f : std::fmax(net.lead_s(), net.round_trip());
    const auto slammed = slam(ropes, nr, w, sample, lead, tick, duration.v, g_slam);
    const Pending& rope = slammed.press;
    const auto gaze = areas ? Gaze{} : gaze_on_us(w, me, hosted, clock, lead, sample, tick);
    const Pending& nap = gaze.press;
    const auto scan = dodge::dangers(c, w);
    const combat::threats::Danger* d = nullptr;
    // Ordered by deadline. A hit already answered by a dash or guard, or one
    // a defense above Counterspell in the order can take, must not hide the
    // next actionable one.
    int left_above = 0;
    for (int i = 0; i < scan.n && !d; ++i) {
        const auto& x = scan.d[i];
        if (!wants(x.threat) || spell_pick(&x, 1, tick, duration.v, areas) < 0 ||
            dodge::ledger().taken(x, dodge::kBySpell, sample))
            continue;
        if (dodge::above(dodge::Defense::Counterspell, x, sample)) {
            ++left_above;
            continue;
        }
        d = &x;
    }
    // A timer's hit, whichever ends first, unless a spell lands sooner.
    const bool anvil_due = wants(knockdown_t) && anvil.due(tick, duration.v, g_answered);
    const bool hotel_due = wants(hotel_guest) && hotel.due(tick, duration.v, g_checked_out);
    const Pending* timer = anvil_due && (!hotel_due || anvil.left <= hotel.left) ? &anvil
                         : hotel_due ? &hotel : nullptr;
    if (wants(lash) && rope.due(tick, duration.v, g_slam) && (!timer || rope.left < timer->left)) timer = &rope;
    if (wants(naptime_t) && nap.due(tick, duration.v, g_napped) && (!timer || nap.left < timer->left)) timer = &nap;
    if (timer && d && d->earliest < timer->left) timer = nullptr;
    if (!timer && !d) {
        if (n < 0) return say.set("modifier list unavailable");
        if (anvil.serial) return say.set("Knockdown in %.2f s", anvil.left);
        if (hotel.serial) return say.set("Hotel Guest checkout in %.2f s", hotel.left);
        if (nap.serial) return say.set("Naptime on you in %.2f s", nap.left);
        if (in_hotel < 0) return say.set("Hotel Guest timer unreadable");
        if (left_above) return say.set("left %d to a defense above it in the order", left_above);
        return say.set(own.cooldown_end > clock ? "parry cooling down" : "equipped, watching");
    }
    const float latest = timer ? timer->left : spell_latest(*d, tick, duration.v);
    const auto state = spell_state(e != 0, cooldown, disabled, protected_now,
                                   game::orders::check(own.entity) == game::orders::kSuccess,
                                   clock, own.start, own.cooldown_end, duration.v, latest, tick, own.success_end);
    if (state == SpellState::Covered) {
        c.defended = true;
        return say.set("inside parry window");
    }
    if (state != SpellState::Ready) return say.set("parry unavailable");
    const double t = now();
    if (!g_gate.open(t, 0)) return say.set("pressed %.2f s ago, its parry not over yet", t - g_gate.at);
    if (!c.press_key((uint64_t)held_key.wide())) return say.set("press failed");
    g_gate.pressed(t, 0, std::fmax(own.active, duration.v),
                   std::fmax(kRetry, (hosted ? 0.f : net.round_trip()) + 4 * tick));
    char what[96];
    snprintf(what, sizeof what, "Counterspell, %s",
             timer == &anvil  ? "Knockdown"
             : timer == &rope ? "Lash's Death Slam"
             : timer == &nap  ? "Rem's Naptime"
             : timer          ? "Hotel Guest's checkout"
             : d->kit         ? d->kit->name
                              : d->threat->id);
    sent(me.pawn, own.start, hosted ? clock : -1, timer ? timer->left : d->earliest, what);
    g_spell_timer = timer == &anvil ? &g_answered
                  : timer == &rope  ? &g_slam
                  : timer == &nap   ? &g_napped
                  : timer           ? &g_checked_out
                                    : nullptr;
    c.defended = true;
    snprintf(g_spell_now.last, sizeof g_spell_now.last, "against %s", what + sizeof "Counterspell, " - 1);
    g_spell_now.last_at = now();
    dodge::set_spell_now(g_spell_now);
    if (timer == &anvil) {
        g_answered = anvil;
        GK_INFO("[parry] Counterspell pressed for Knockdown, %.3f s left, %.3f s window", anvil.left, duration.v);
        say.set("pressed for Knockdown in %.2f s", anvil.left);
    } else if (timer == &rope) {
        g_slam = rope;
        GK_INFO("[parry] Counterspell pressed for Lash's Death Slam from the %s: the window opens %.3f s %s the "
                "lock fills, %.3f s window", slammed.taut ? "taut cable" : "locking rope", std::fabs(slammed.lock_in),
                slammed.lock_in >= 0 ? "before" : "after", duration.v);
        say.set("pressed for Death Slam, lock %s %.2f s", slammed.lock_in >= 0 ? "in" : "filled",
                         std::fabs(slammed.lock_in));
    } else if (timer == &nap) {
        g_napped = nap;
        GK_INFO("[parry] Counterspell pressed for Rem's Naptime: the channel ends in %.3f s (%.2f s channel, %s; "
                "start from the %s), %.3f s window", nap.left, gaze.length, gaze.length_from, gaze.start_from,
                duration.v);
        say.set("pressed for Naptime in %.2f s", nap.left);
    } else if (timer) {
        g_checked_out = hotel;
        GK_INFO("[parry] Counterspell pressed for Hotel Guest's checkout: %.3f s left of %.2f s, %.3f s window",
                hotel.left, stay.duration, duration.v);
        say.set("pressed for Hotel Guest checkout in %.2f s", hotel.left);
    } else {
        dodge::ledger().answer(*d, dodge::kBySpell, t);
        const char* name = d->kit ? d->kit->name : d->threat->id;
        // Under three ticks left, a late snapshot or a lost command misses it.
        namespace th = combat::threats;
        const bool cued = d->threat->cued();
        const bool centred = !cued || d->place == th::Place::Centre;
        GK_INFO("[parry] Counterspell pressed for %s, %.3f s left, %.3f s window, %s%s", name,
                cued && d->place == th::Place::Latest ? d->latest : d->earliest, duration.v,
                cued && d->place == th::Place::Latest     ? "the window ending on the forced release's hit"
                : cued && d->place == th::Place::Earliest ? "the window opening as the earliest release can hit"
                : cued                                    ? "timed from its cue"
                : d->inferred                             ? "tracked heading"
                : d->area                                 ? "where it lands, no dash took it"
                : d->line                                 ? "in flight"
                                                          : "target or timer",
                centred && d->earliest < 3 * tick ? ", late: under three ticks left" : "");
        say.set("pressed for %s in %.2f s", name, d->earliest);
    }
}
void counterspell(game::Command& c) { spell_pass(c, false); }
GK_SUBSCRIBE(game::on_command, counterspell, ev::order::combat + 3);
// After the dash (combat + 4) and the guards (combat + 5).
void counterspell_areas(game::Command& c) { spell_pass(c, true); }
GK_SUBSCRIBE(game::on_command, counterspell_areas, ev::order::combat + 6);

// Other bodies a heavy's dash can touch before us (incoming.h, Other).
constexpr float kOthersRange = 700;
constexpr int kOthers = 24;

// A heavy heard whose dash ends on another of its enemies first, its
// strike from there short of us: one line per heavy.
void stopped_short(const game::World& w, const game::Hero& h, const Heard& sound, const inc::Danger& d) {
    static uint64_t told = 0;
    const uint64_t key = (uint64_t(h.handle) << 32) | uint32_t(uint64_t((sound.hold > 0 ? sound.hold : sound.lunge) * 1000));
    if (told == key) return;
    told = key;
    GK_INFO("[parry] %s heavy left: its dash ends on %s in %.3f s, its strike from there short of you, %.1f m away",
            h.name, inc::body_name(w, d.stopped_by), d.stopped_at, distance(h.origin, w.local.origin) / 39.37f);
}

// A match hosted elsewhere: heavy sounds and paired portal particles.
void heard_path(game::Command& c, const game::World& w) {
    const game::net::Clock clk = game::net::clock();
    if (!clk.known || clk.tick != c.tick) return say("waiting for the command clock");
    const float tick = clk.interval;
    // Our parry's times are on the abilities' clock, which stops while the
    // match is paused (game/rules); the game's time doesn't.
    const game::rules::Pause pause = game::rules::pause();
    if (pause.paused || !pause.known) return say("the match's pause time can't be read");
    // When this command runs on the server, as Counterspell counts: the
    // predicted times are measured from it.
    const float now_s = (clk.runs_at() - pause.total_ticks) * tick;
    if (!(tick > 0) || !(now_s > 0)) return say("the clock doesn't read yet");
    // A predicted acknowledgement can be only one command behind while
    // commands are still running several ticks ahead of enemy snapshots.
    const float rtt = std::fmax(clk.lead_s(), clk.round_trip());
    const float delay_max = game::convars::get_or("citadel_melee_hit_delay_max_time", .16f);
    game::melee::Parry mine;
    Own own;
    if (game::melee::parry(w.local.entity, mine)) own = {true, mine.start, mine.active, mine.cooldown_end, mine.success_end};
    Heard heard_now[16];
    const int n = heard(heard_now, 16);
    const double t = now();
    inc::Danger best{};
    const game::Hero* who = nullptr;
    const auto body = inc::body_of(w.local);
    if (!body.measured) return say("waiting for your collision bounds");
    double cue = 0;
    float travel = 1;
    for (int i = 0; i < n; ++i) {
        const auto& sound = heard_now[i];
        const game::Hero* h = nullptr;
        for (int k = 0; k < w.heroes; ++k)
            if (w.hero[k].handle == sound.handle) h = &w.hero[k];
        if (!h || !h->enemy || !h->alive || h->dormant || !(h->maxs.z > h->mins.z)) continue;
        V3 angles;
        if (!view_angles(h->handle, angles)) {
            if (sound.lunge > 0 && t - sound.lunge < kLunge)
                record(w.local.pawn, h->handle, false, "view angles unavailable");
            continue;
        }
        lunge::Attacker at;
        at.feet = h->origin;
        at.center = (h->mins + h->maxs) * .5f;
        at.velocity = h->velocity;
        at.view_yaw = angles.y;
        at.pitch = angles.x;
        at.travel = lunge::travel_of(*h);
        at.air = !h->ground;
        inc::Other near[kOthers];
        lunge::Target me{w.local.origin, w.local.velocity, body};
        me.others = near;
        me.others_n = inc::others(w, h->handle, h->origin, kOthersRange, near, kOthers);
        const auto hit = lunge::from_sound(sound, at, me, t, rtt, delay_max, tick);
        if (!hit.coming()) {
            if (hit.stopped_by) {
                record(w.local.pawn, h->handle, false, "its dash ends on another body first");
                stopped_short(w, *h, sound, hit);
            } else if (sound.lunge > 0 && t - sound.lunge < kLunge - rtt) {
                record(w.local.pawn, h->handle, false, "no predicted contact before deadline");
            }
            continue;
        }
        if (best.coming() && best.earliest <= hit.earliest) {
            record(w.local.pawn, h->handle, false, "another attack predicted first");
            continue;
        }
        if (!inc::clear_path(h->handle, h->origin + at.center, hit.impact)) {
            record(w.local.pawn, h->handle, false, "path blocked or unknown");
            continue;
        }
        if (best.coming()) record(w.local.pawn, best.attacker, false, "another attack predicted first");
        best = hit;
        who = h;
        travel = at.travel;
        cue = sound.hold > 0 ? sound.hold : sound.lunge;
    }
    // A light from its swing. Its press is shared with heavies and only
    // noted (light.h): a heavy is answered at its own contact.
    light::Light chosen{};
    float facing = -1;
    // The client's lerp, which the server adds to a light's hit delay.
    const auto lag = game::lagcomp::rules(c.tick);
    const float lerp = lag.known && lag.lerp >= 0 && lag.lerp < 1 ? lag.lerp : 0.f;
    if (light_melee.get() != LightOff) {
        light::Light ls[16];
        const int nl = light::lights(ls, 16, t);
        for (int i = 0; i < nl; ++i) {
            const light::Light& l = ls[i];
            const game::Hero* h = nullptr;
            for (int k = 0; k < w.heroes; ++k)
                if (w.hero[k].handle == l.handle) h = &w.hero[k];
            if (!h || !h->enemy || !h->alive || h->dormant || !(h->maxs.z > h->mins.z)) continue;
            const int due = light::due_tick(l, clk.lead, lerp, delay_max, tick);
            // Why a light near us goes unanswered, once per light.
            auto skip = [&](const char* why) {
                char reason[48];
                snprintf(reason, sizeof reason, "light: %s", why);
                record(w.local.pawn, h->handle, false, reason);
                static uint64_t told = 0;
                if (told == l.key() || distance(h->origin, w.local.origin) > kLightLogRange) return;
                told = l.key();
                GK_INFO("[parry] %s light melee not parried, %s: its swing %.0f ms old, seen on tick %d, a press now "
                        "runs on tick %d, the hit due by tick %d, %.1f m", h->name, why, (t - l.swing) * 1000,
                        l.swing_tick, c.tick + clk.lead, due, distance(h->origin, w.local.origin) / 39.37f);
            };
            float early = 0, latest = 0;
            if (!light::window(l, c.tick, clk.lead, lerp, delay_max, tick, early, latest)) {
                if (t - l.swing <= delay_max) skip("its hit is due before a press can run");
                continue;
            }
            V3 angles;
            if (!view_angles(h->handle, angles)) {
                skip("view angles unavailable");
                continue;
            }
            const auto reach = light::reach_for_swing();
            if (!light::gate(h->origin, angles.y, w.local.origin, reach.reach, reach.half_angle, reach.close)) {
                skip("out of reach");
                continue;
            }
            inc::Danger hit;
            hit.from = inc::From::LightSwing;
            hit.attacker = h->handle;
            hit.parryable = true;
            hit.earliest = early;
            hit.latest = latest;
            hit.kind = game::melee::Kind::Light;
            const V3 center = h->origin + (h->mins + h->maxs) * .5f;
            if (!inc::overlaps(center, {angles.x, angles.y, 0}, melee_data::kAttackLength, melee_data::kHalfAngle,
                               melee_data::kLightWidth, w.local.origin, body, &hit.impact)) {
                hit.impact.origin = center;
                hit.impact.target = w.local.origin + body.center();
                hit.impact.reach = melee_data::kAttackLength;
                hit.impact.gap = distance(center, hit.impact.target);
            }
            if (best.coming() && best.earliest <= hit.earliest) {
                record(w.local.pawn, h->handle, false, "another attack predicted first");
                continue;
            }
            if (!inc::clear_path(h->handle, center, hit.impact)) {
                skip("path blocked or unknown");
                continue;
            }
            if (best.coming()) record(w.local.pawn, best.attacker, false, "another attack predicted first");
            best = hit;
            who = h;
            chosen = l;
            cue = l.swing;
            facing = facing_off(h->handle, h->origin, w.local.origin);
        }
    }
    if (puddle_punch.get()) {
        static const auto* ability = game::threats::by_id("viscous_telepunch");
        game::particles::Particle ps[16];
        const int count = ability ? game::particles::for_ability(ability->token, ps, 16, t, 1.) : 0;
        const auto punch = portal(ps, count, w, body, t, rtt, tick);
        if (punch.coming() && (!best.coming() || punch.earliest < best.earliest)) {
            if (best.coming()) record(w.local.pawn, best.attacker, false, "Puddle Punch predicted first");
            best = punch;
        }
    }
    if (!best.coming()) {
        p_seen.set("no predicted hit");
        return say("watching for melee and Puddle Punch; %d pressed, %d parries started", g_presses, g_parries);
    }
    const auto& hit = best.impact;
    const bool punch = best.from == inc::From::Punch;
    const bool lit = best.from == inc::From::LightSwing;
    const char* name = punch ? "Viscous" : who->name;
    const char* action = punch ? "Puddle Punch" : game::melee::kind_name(best.kind);
    p_seen.set("%s %s in %.3f s, hull %.0f of %.0f u, height %+.0f u", name, action, best.earliest,
               hit.gap, hit.reach, hit.target.z - hit.origin.z);
    auto note = [&](const char* reason) {
        record(w.local.pawn, best.attacker, punch, reason);
        say("%s %s: %s", name, action, reason);
    };
    // A light this can't press for gets one line.
    auto missed = [&](const char* reason) {
        static uint64_t told = 0;
        if (lit && told != chosen.key()) {
            told = chosen.key();
            GK_INFO("[parry] %s light melee not parried, %s: its swing %.0f ms old, round trip %.0f ms", name, reason,
                    (t - cue) * 1000, rtt * 1000);
        }
        note(reason);
    };
    // Up a little before the soonest it can catch us (press_lead), so its
    // 0.75 s spans the rest of the lunge and the hit's delay with room either
    // side; no earlier, so a lunge steered off us before then costs nothing.
    const float lead = press_lead(best.earliest, best.latest, own.known ? own.active : .75f, tick);
    if (best.earliest > lead) return note("watching");
    best.earliest = std::fmax(0.f, best.earliest);
    // One press per heavy, known by its attacker and its charge sound, and
    // per light, by its attacker and its first cue: a second press would
    // restart the parry (logic.h, PressGate).
    const uint64_t heavy = punch ? 0
                         : lit   ? chosen.key()
                                 : (uint64_t(best.attacker) << 32) | uint32_t(uint64_t(cue * 1000));
    if (!g_gate.open(t, heavy)) return missed("previous press");
    const Decision d = decide(&best, 1, own, now_s, tick, -1, kRetry);
    if (d.act == Act::Late && lit) return missed("light: its hit lands before a press");
    if (d.act != Act::Press) return note(act_name(d.act));
    char why[48];
    if (refused(mine.entity, why, sizeof why)) return missed(why);
    if (!c.press_key((uint64_t)held_key.wide())) return note("press failed");
    // A parry shows only a round trip after its press.
    g_gate.pressed(t, heavy, own.active, std::fmax(kRetry, rtt + 4 * tick));
    c.defended = true;
    char what[96];
    snprintf(what, sizeof what, "%s %s%s", name, action, lit ? " from its swing" : "");
    sent(w.local.pawn, own.start, -1, best.earliest, what);
    g_next_probe = 0;
    record(w.local.pawn, best.attacker, punch, "pressed");
    if (lit) light::pressed(chosen);
    if (punch)
        GK_INFO("[parry] pressed for Viscous Puddle Punch, in %.3f s, hull %.1f of %.1f u, lead %.0f ms",
                best.earliest, hit.gap, hit.reach, rtt * 1000);
    else if (lit)
        GK_INFO("[parry] pressed for %s light melee from its %s: swing %.0f ms old, seen on tick %d, the press runs "
                "on tick %d, the hit due by tick %d; %.1f m, facing %.0f deg off you, hull %.1f of %.1f u", name,
                chosen.by_particle ? "swing (particle)" : "swing (locks)", (t - cue) * 1000, chosen.swing_tick,
                c.tick + clk.lead, light::due_tick(chosen, clk.lead, lerp, delay_max, tick),
                distance(who->origin, w.local.origin) / 39.37f, facing, hit.gap, hit.reach);
    else
        GK_INFO("[parry] pressed from sounds: %s %s, %s in %.3f s, hull %.1f of %.1f u, height %+.1f u, "
                "travel %.2fx, lead %.0f ms", name, action, hit.contact ? "contact" : "timeout", best.earliest,
                hit.gap, hit.reach, hit.target.z - hit.origin.z, travel, rtt * 1000);
    say("pressed for %s %s, landing by %.3f s", name, action, best.latest);
}

void on_command(game::Command& c) {
    if (c.defended) return;
    if (!enabled.get()) {
        feature.set(Health::Off);
        return;
    }
    const game::World& w = game::world::for_command();
    if (!w.in_match || !w.local.valid || !w.local.entity) {
        feature.set(Health::Waiting, "waiting for a match");
        return;
    }
    if (!held_key.usable()) {
        feature.set(Health::Failed, "the parry button isn't in the game's button list");
        return;
    }
    if (w.local.health <= 0 || !w.local.pawn || game::ents::from_handle(w.local.pawn) != w.local.entity ||
        !(now() - w.time <= .1)) return say("waiting for your hero");
    feature.set(Health::Ok);
    // The light melee cues are read in follow_parry, every command.
    const bool lights = light_melee.get() != LightOff;
    if (!g_input_free) return say("parry input busy or unavailable");
    if (!game::server::ready()) return heard_path(c, w);

    const float now_s = game::server::time(), tick = game::server::interval();
    if (!std::isfinite(now_s) || !(tick > 0)) return say("the server's clock doesn't read");

    game::melee::Parry mine;
    Own own;
    if (game::melee::parry(w.local.entity, mine)) own = {true, mine.start, mine.active, mine.cooldown_end, mine.success_end};

    inc::Danger dangers[kMaxDangers];
    int seen = 0;
    int n = inc::scan(w, dangers, kMaxDangers, &seen);
    if (!puddle_punch.get() || !lights) {
        int k = 0;
        for (int i = 0; i < n; ++i)
            if ((puddle_punch.get() || dangers[i].from != inc::From::Punch) &&
                (lights || dangers[i].kind != game::melee::Kind::Light)) dangers[k++] = dangers[i];
        n = k;
    }
    const Decision d = decide(dangers, n, own, now_s, tick, g_pressed_at, kRetry);
    if (d.danger.coming()) record(w.local.pawn, d.danger.attacker, d.danger.from == inc::From::Punch, act_name(d.act));
    if (d.danger.from == inc::From::Dash) {
        const auto& hit = d.danger.impact;
        p_seen.set("%s %s in %.3f s, hull %.0f of %.0f u, height %+.0f u", game::melee::kind_name(d.danger.kind),
                   hit.contact ? "contact" : "timeout", d.danger.earliest, hit.gap, hit.reach, hit.target.z - hit.origin.z);
    } else if (d.danger.coming())
        p_seen.set("%s %s from 0x%X: in %.3f to %.3f s%s", inc::from_name(d.danger.from), game::melee::kind_name(d.danger.kind),
                   d.danger.attacker, d.danger.earliest, d.danger.latest, d.danger.sure ? ", queued on you" : "");
    else p_seen.set("no predicted hit");

    if (d.act != Act::Press)
        return say("%s; %d melee read, %d coming; %d pressed, %d parries started", act_name(d.act), seen, n, g_presses,
                   g_parries);
    const double t = now();
    if (!g_gate.open(t, 0))
        return say("pressed %.2f s ago, its parry not over yet; %d pressed, %d parries started", t - g_gate.at,
                   g_presses, g_parries);
    char why[48];
    if (refused(mine.entity, why, sizeof why)) return say("parry can't be cast: %s", why);
    if (!c.press_key((uint64_t)held_key.wide())) return say("the press didn't write");
    g_gate.pressed(t, 0, own.active, std::fmax(kRetry, 4 * tick));
    c.defended = true;
    char what[96];
    snprintf(what, sizeof what, "%s %s from 0x%X", inc::from_name(d.danger.from), game::melee::kind_name(d.danger.kind),
             d.danger.attacker);
    sent(w.local.pawn, own.start, now_s, d.danger.earliest, what);
    record(w.local.pawn, d.danger.attacker, d.danger.from == inc::From::Punch, "pressed");
    g_next_probe = 0;
    const auto& hit = d.danger.impact;
    if (d.danger.from == inc::From::Dash)
        GK_INFO("[parry] pressed for %s from 0x%X, %s in %.3f s, hull %.1f of %.1f u, height %+.1f u",
                game::melee::kind_name(d.danger.kind), d.danger.attacker, hit.contact ? "contact" : "timeout",
                d.danger.earliest, hit.gap, hit.reach, hit.target.z - hit.origin.z);
    say("pressed for %s %s, landing in %.3f to %.3f s", inc::from_name(d.danger.from),
        game::melee::kind_name(d.danger.kind), d.danger.earliest, d.danger.latest);
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::late + 12);

} // namespace
} // namespace gk::parry
