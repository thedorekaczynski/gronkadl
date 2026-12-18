// features/dodge/dash.cpp - any hero dashes out of an enemy ability or item
// flying straight at them (its card, page.cpp: Dash out of the way, Dash
// before it lands, Keep stamina, and the icons of what it answers).
//
// Every command:
//   - whether a dash can go out (gate.h: the states that stop it, stamina,
//     the one air dash), and the dash's numbers from the stat calculator
//     (EGroundDash* or EAirDash*: each hero's, with items);
//   - the enemy abilities and items coming at you (the command's shared
//     scan, dodge.h), kept to those on a straight line the card answers and
//     not already answered by an ability of yours (ledger.h);
//   - when the first of them calls for a dash (sidestep::calls: it touches
//     you standing, within `early` of the dash moving you), the way that
//     keeps the most room from all of them at once (sidestep::best), counted
//     also at the shortest a slow can make a ground dash.
// The press is the dash's own button (IN_INNATE_1, what the game's dash key
// sends) with the movement keys of that way, held a few ticks more so the
// dash takes its direction from them. Whether it went is read back from
// your states (GROUND_DASHING, AIR_DASHING); a press that started none may
// go again a little later.
//
// Developer / Probes / Abilities / Dash dodge says what it sees and did;
// each press is logged with "[dash]".
#include "core/clock.h"
#include "core/log.h"
#include "core/mem.h"
#include "features/combat/incoming.h"
#include "features/combat/sidestep.h"
#include "features/combat/threats.h"
#include "features/dodge/dodge.h"
#include "features/dodge/gate.h"
#include "features/dodge/settings.h"
#include "game/command.h"
#include "game/enums.h"
#include "game/fields.h"
#include "game/properties.h"
#include "game/roster.h"
#include "game/states.h"
#include "game/stats.h"
#include "game/threats.h"
#include "game/world.h"
#include "platform/events.h"
#include "platform/notice.h"
#include "platform/probe.h"
#include <cmath>
#include <cstdio>

namespace gk::dodge {
namespace {

namespace f = game::fields;
namespace th = combat::threats;
namespace ss = combat::sidestep;
namespace st = game::states;

// The dash's button: what the game's dash key sends (+in_innate1).
game::enums::Value dash_key{"IN_", "INNATE_1", 1ll << 44};

constexpr float kMetre = 39.37f;
constexpr float kSpare = 8;            // units of room kept past touching
constexpr float kStart = 2 / 64.f;     // the press to the dash moving you: the server's next tick or two
constexpr double kHold = 6 / 64.;      // the way's keys held after the press
constexpr double kConfirm = 8 / 64.;   // how long a press has to show a dash
constexpr double kRetry = .12;         // a press that started none may go again after this
constexpr double kRest = .4;           // after a dash, before the next can be pressed
constexpr int kMax = 16;

Probe p_dash{"Abilities", "Dash dodge"};

struct Press {
    double at = -10;         // now() of the last press
    ss::Way way;
    int way_index = -1;
    bool seen = false;       // a dash showed in your states since
    bool released = false;   // not seen in time: its ledger answers taken back
    char what[160] = "";
};
Press g_press;
bool g_air_dashed = false;   // since you last left the ground
int g_presses = 0, g_dashes = 0;

const char* hero_name(const game::World& w, uint32_t handle) {
    for (int i = 0; i < w.heroes; ++i)
        if (w.hero[i].handle == handle && w.hero[i].name[0]) return w.hero[i].name;
    return "an enemy";
}

const char* way_name(int i) {
    static constexpr const char* kNames[8] = {"forward", "forward left", "left", "back left",
                                              "back", "back right", "right", "forward right"};
    return i >= 0 && i < 8 ? kNames[i] : "?";
}

// A stat in units: the calculator gives metres for some and units for
// others, so a value that reads as metres (under 40) is taken as metres.
// False when unread or out of any sane range.
bool distance_stat(uintptr_t pawn, const game::enums::Value& id, float& out) {
    float v = 0;
    if (!id.usable() || !game::properties::stat(pawn, id.get(), v) || !std::isfinite(v) || v <= 0) return false;
    out = v < 40 ? v * kMetre : v;
    return out >= 40 && out <= 2000;
}
bool duration_stat(uintptr_t pawn, const game::enums::Value& id, float& out) {
    float v = 0;
    if (!id.usable() || !game::properties::stat(pawn, id.get(), v) || !std::isfinite(v)) return false;
    out = v;
    return v >= .1f && v <= 3;
}

// The dash you'd do now: the stat calculator's numbers, else the VData's
// (10 m over 0.68 s on the ground, 8 m over 0.47 s in the air).
ss::Dash dash_now(uintptr_t pawn, bool on_ground, bool& live) {
    ss::Dash d;
    d.start = kStart;
    float dist = 0, dur = 0;
    if (on_ground) {
        live = distance_stat(pawn, game::stats::ground_dash_distance, dist) &&
               duration_stat(pawn, game::stats::ground_dash_duration, dur);
        d.distance = live ? dist : 10 * kMetre;
        d.duration = live ? dur : .68f;
        d.cut = game::threats::most_dash_cut() / 100.f;
    } else {
        live = distance_stat(pawn, game::stats::air_dash_distance, dist) &&
               duration_stat(pawn, game::stats::air_dash_duration, dur);
        d.distance = live ? dist : 8 * kMetre;
        d.duration = live ? dur : .47f;
        d.cut = 0;
    }
    return d;
}

float stamina_of(uintptr_t pawn) {
    if (!f::pawn::ability_component.usable() || !f::ability_component::stamina.usable() ||
        !f::resource::current.usable())
        return -1;
    const uintptr_t at = pawn + f::pawn::ability_component + f::ability_component::stamina + f::resource::current;
    float v = -1;
    if (!mem::read(at, &v, sizeof v) || !std::isfinite(v) || v < 0 || v > 20) return -1;
    return v;
}

bool on_ground(uintptr_t pawn) {
    uint32_t flags = 0;
    if (!f::entity::flags.usable() || !mem::read(pawn + f::entity::flags, &flags, sizeof flags)) return true;
    return (flags & 1u) != 0;   // FL_ONGROUND
}

void interest(const ev::Tick&) {
    if (dash) game::roster::want(game::roster::Kind::Projectile);
}
GK_SUBSCRIBE(ev::tick, interest, ev::order::world);

// What the card shows: kept from command to command, the last press with it.
Now g_now;

void report(bool in_match, gate::Why why, float stamina) {
    g_now.in_match = in_match;
    g_now.why = why;
    g_now.stamina = stamina;
    set_dash_now(g_now);
}

void on_command(game::Command& c) {
    if (!dash) return p_dash.set("off");
    const game::World& w = game::world::for_command();
    if (!w.in_match || !w.local.valid || !w.local.entity) {
        report(false, gate::Why::Unknown, -1);
        return p_dash.set("not in a match");
    }
    const uintptr_t pawn = w.local.entity;
    const double t = now();
    const bool ground = on_ground(pawn);
    const auto& states = w.local.states;
    const bool dashing = states.has(st::ground_dashing) || states.has(st::air_dashing);
    if (ground) g_air_dashed = false;
    else if (states.has(st::air_dashing)) g_air_dashed = true;

    // The last press: keep its keys while the dash takes its direction, and
    // see whether it went.
    if (t - g_press.at < kConfirm && dashing && !g_press.seen) {
        g_press.seen = true;
        ++g_dashes;
        GK_INFO("[dash] went %s, against %s", way_name(g_press.way_index), g_press.what);
    }
    // A press that started no dash in time answered nothing: what it was for
    // is anyone's again.
    if (!g_press.seen && !g_press.released && t - g_press.at >= kConfirm) {
        g_press.released = true;
        ledger().take_back(kByDash, g_press.at);
    }
    // Held even when another dodge pressed this command: the dash takes its
    // direction from these keys.
    if (t - g_press.at < kHold) {
        c.set_move(g_press.way.forward, g_press.way.left);
        return p_dash.set("dashing %s against %s%s", way_name(g_press.way_index), g_press.what,
                          g_press.seen ? "" : " (not seen yet)");
    }
    if (c.defended) return p_dash.set("another dodge pressed this command");

    gate::Status gs;
    gs.states = states;
    gs.stamina = stamina_of(pawn);
    gs.keep = dash_keep.get();
    gs.on_ground = ground;
    gs.air_dashed = g_air_dashed;
    const gate::Why why = gate::check(gs);
    report(true, why, gs.stamina);

    const Scan scan = dangers(c, w);
    const th::Danger* d = scan.d;
    const int n = scan.n, casts = scan.casts;
    const Picks picks = dodge::picks(dash_list());
    const th::Danger* lines[kMax];
    int n_lines = 0, taken = 0;
    for (int i = 0; i < n && n_lines < kMax; ++i) {
        if (!d[i].line || !d[i].threat || !answers(dash_list(), picks, *d[i].threat)) continue;
        if (ledger().taken(d[i], kByDash, t)) { ++taken; continue; }   // an ability of yours has it
        lines[n_lines++] = &d[i];
    }

    if (why != gate::Why::Ready)
        return p_dash.set("can't dash: %s; %d enemy casts, %d at you, %d on a line it answers; stamina %.2f",
                          gate::why_name(why), casts, n, n_lines, gs.stamina);
    if (!n_lines)
        return p_dash.set("watching: %d enemy casts, %d at you, none on a line it answers%s; stamina %.2f", casts, n,
                          taken ? " (or left to an ability)" : "", gs.stamina);

    bool live = false;
    const ss::Dash dash_v = dash_now(pawn, ground, live);
    ss::Me me;
    me.feet = w.local.origin;
    me.velocity = {w.local.velocity.x, w.local.velocity.y, 0};
    me.yaw = c.yaw;
    me.body = combat::incoming::body_of(w.local);
    const float early = dash_early.get() / 1000.f;

    // The first that calls for a dash now, then the way out of all of them.
    int first = -1;
    for (int i = 0; i < n_lines && first < 0; ++i)
        if (ss::calls(*lines[i], me, dash_v, early)) first = i;
    const th::Danger& lead = *lines[0];
    const th::Danger& named = first >= 0 ? *lines[first] : lead;
    char what[160];
    snprintf(what, sizeof what, "%s's %s", hero_name(w, named.attacker), named.kit ? named.kit->name : "projectile");
    if (first < 0)
        return p_dash.set("watching %s: lands in %.2f s, %s; a %s dash of %.0f u over %.2f s%s", what, lead.earliest,
                          ss::room(lead, me, dash_v, {}) > 0 ? "misses you standing" : "not yet",
                          ground ? "ground" : "air", dash_v.distance, dash_v.duration, live ? "" : " (VData's)");
    const ss::Pick pick = ss::best(lines, n_lines, me, dash_v, kSpare);
    if (!pick.clears)
        return p_dash.set("no way clears %s: the best, %s, keeps %.0f u", what, way_name(pick.way), pick.room);
    if (t - g_press.at < (g_press.seen ? kRest : kRetry))
        return p_dash.set("waiting to press again against %s", what);
    if (!dash_key.usable()) return p_dash.set("the dash's button isn't known in this build");

    ss::Way ways[8];
    ss::ways(me.yaw, ways);
    const ss::Way& way = ways[pick.way];
    if (!c.set_move(way.forward, way.left) || !c.press_key((uint64_t)dash_key.wide()))
        return p_dash.set("the press didn't write against %s", what);
    c.defended = true;
    g_press.at = t;
    g_press.way = way;
    g_press.way_index = pick.way;
    g_press.seen = false;
    g_press.released = false;
    // Every line the way was picked against is the dash's now.
    for (int i = 0; i < n_lines; ++i) ledger().answer(*lines[i], kByDash, t);
    char by[48];
    snprintf(by, sizeof by, "Dash %s", way_name(pick.way));
    follow(*lines[first], by, dash_v.start + dash_v.duration);
    snprintf(g_press.what, sizeof g_press.what, "%s", what);
    ++g_presses;
    GK_INFO("[dash] %s against %s: lands in %.2f s, %.0f u of room; %.0f u over %.2f s%s, stamina %.2f",
            way_name(pick.way), what, lines[first]->earliest, pick.room, dash_v.distance, dash_v.duration,
            live ? "" : " (VData's)", gs.stamina);
    p_dash.set("pressed %s against %s (%d presses, %d dashes)", way_name(pick.way), what, g_presses, g_dashes);
    snprintf(g_now.last, sizeof g_now.last, "%s out of %s", way_name(pick.way), what);
    g_now.last_at = t;
    set_dash_now(g_now);
    notice::post(notice::Kind::Good, "Dashed %s out of %s", way_name(pick.way), what);
}
// Before the guards: a dash that clears a danger costs only stamina.
GK_SUBSCRIBE(game::on_command, on_command, ev::order::combat + 4);

} // namespace
} // namespace gk::dodge
