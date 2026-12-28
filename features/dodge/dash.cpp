// features/dodge/dash.cpp - dash clear of selected shots and impact areas.
//
// Every command:
//   - whether a dash can go out (gate.h: the states that stop it, stamina,
//     the one air dash), and the dash's numbers from the stat calculator
//     (EGroundDash* or EAirDash*: each hero's, with items);
//   - the enemy abilities and items coming at you (the command's shared
//     scan, dodge.h), kept to those with a path or area the card answers and
//     not already answered by an ability of yours (ledger.h);
//   - when waiting would lose the exit (sidestep::commit), the way that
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
#include "game/los.h"
#include "game/modifiers.h"
#include "game/net.h"
#include "game/properties.h"
#include "game/roster.h"
#include "game/states.h"
#include "game/stats.h"
#include "game/threats.h"
#include "game/world.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <cmath>
#include <cstdio>

namespace gk::dodge {
namespace {

namespace f = game::fields;
namespace th = combat::threats;
namespace ss = combat::sidestep;
namespace st = game::states;
using ss::way_name;

// The dash's button: what the game's dash key sends (+in_innate1).
game::enums::Value dash_key{"IN_", "INNATE_1", 1ll << 44};

constexpr float kMetre = 39.37f;
constexpr double kRetry = .12;         // a press that started none may go again after this
constexpr double kRest = .4;           // after a dash, before the next can be pressed
constexpr int kMax = 16;

Probe p_dash{"Abilities", "Dash dodge"};

struct Press {
    double at = -10;         // now() of the last press
    ss::Way way;
    float yaw = 0;           // the view the direction was chosen against
    int way_index = -1;
    bool seen = false;       // a dash showed in your states since
    bool released = false;   // ledger answers taken back
    bool chain = false;      // planned for a second leg, reassess after the first
    float tick = 0;          // command interval when the press was sent
    char what[160] = "";
};
Press g_press;
uint32_t g_pawn = 0;
bool g_air_dashed = false;   // since you last left the ground
int g_presses = 0, g_dashes = 0;

const char* hero_name(const game::World& w, uint32_t handle) {
    for (int i = 0; i < w.heroes; ++i)
        if (w.hero[i].handle == handle && w.hero[i].name[0]) return w.hero[i].name;
    return "an enemy";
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
ss::Dash dash_now(uintptr_t pawn, uint32_t handle, bool on_ground, bool& live) {
    ss::Dash d;
    float dist = 0, dur = 0;
    if (on_ground) {
        live = distance_stat(pawn, game::stats::ground_dash_distance, dist) &&
               duration_stat(pawn, game::stats::ground_dash_duration, dur);
        d.distance = live ? dist : 10 * kMetre;
        d.duration = live ? dur : .68f;
        d.cut = game::modifiers::ground_dash_cut(pawn, handle) / 100.f;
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

bool on_ground(uintptr_t pawn, bool& ground) {
    uint32_t flags = 0;
    if (!f::entity::flags.usable() || !mem::read(pawn + f::entity::flags, &flags, sizeof flags)) return false;
    ground = (flags & 1u) != 0;   // FL_ONGROUND
    return true;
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

// The dash can take `d` once it has a way out planned or pressed (order.h).
bool dash_able(const th::Danger& d, double t) { return dash && ledger().holds(d, kByDash, t); }
const bool g_dash_provided = (provide(Defense::Dash, dash_able), true);

void on_command(game::Command& c) {
    if (!dash) return p_dash.set("off");
    const game::World& w = game::world::for_command();
    const uint32_t current = w.in_match && w.local.valid && w.local.entity && w.local.health > 0 ? w.local.pawn : 0;
    if (current != g_pawn) {
        g_pawn = current;
        g_press = {};
        g_air_dashed = false;
    }
    if (!current) {
        report(false, gate::Why::Unknown, -1);
        return p_dash.set("not in a match");
    }
    const uintptr_t pawn = w.local.entity;
    const double t = now();
    bool ground = false;
    if (!on_ground(pawn, ground)) return p_dash.set("ground state unknown");
    const auto& states = w.local.states;
    const bool dashing = states.has(st::ground_dashing) || states.has(st::air_dashing);
    if (ground) g_air_dashed = false;
    else if (states.has(st::air_dashing)) g_air_dashed = true;

    // The last press: keep its keys while the dash takes its direction, and
    // see whether it went. The client predicts its own dash: its state shows
    // a tick after the press, so one not seen in four didn't start.
    const double confirm = 4 * g_press.tick;
    if (t - g_press.at < confirm && dashing && !g_press.seen) {
        g_press.seen = true;
        ++g_dashes;
        GK_INFO("[dash] started against %s, requested %s", g_press.what, way_name(g_press.way_index));
    }
    // A missed press or the end of a planned first leg leaves the danger
    // available for a fresh decision, including a guard if the exit closed.
    if (!g_press.released && ((!g_press.seen && t - g_press.at >= confirm) ||
        (g_press.chain && g_press.seen && states.known() && !dashing))) {
        g_press.released = true;
        ledger().take_back(kByDash, g_press.at);
    }
    // Leave a manual dash and its direction to the player.
    if (!dash_key.usable()) return p_dash.set("the dash's button isn't known in this build");
    const auto key = (uint64_t)dash_key.wide();
    if (c.input(key) != game::Command::Input::Idle && !c.released_only(key))
        return p_dash.set("dash input left to you");
    // Hold the same world direction through a turn or a change of aim.
    if (t - g_press.at < 6 * g_press.tick) {
        if (!c.set_move_at(g_press.yaw, g_press.way.forward, g_press.way.left))
            return p_dash.set("couldn't hold the dash direction");
        return p_dash.set("requested %s against %s%s", way_name(g_press.way_index), g_press.what,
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
    int n_lines = 0, taken = 0, held = 0;
    for (int i = 0; i < n && n_lines < kMax; ++i) {
        if (!d[i].spatial() || !d[i].threat || !answers(dash_list(), picks, *d[i].threat)) continue;
        // An ability of yours has it, or one above the dash in the order can.
        if (ledger().taken(d[i], kByDash, t) || above(Defense::Dash, d[i], t)) { ++taken; continue; }
        // A fired Carbine can appear in several command snapshots.
        if (d[i].threat->charged() && ledger().held(d[i], kByDash, t)) { ++held; continue; }
        lines[n_lines++] = &d[i];
    }

    if (why != gate::Why::Ready)
        return p_dash.set("can't dash: %s; %d enemy casts, %d at you, %d selected; stamina %.2f",
                          gate::why_name(why), casts, n, n_lines, gs.stamina);
    if (!n_lines)
        return p_dash.set("watching: %d enemy casts, %d at you, none selected%s%s; stamina %.2f", casts, n,
                          taken ? " (or left to an ability)" : "", held ? " (already dashed for this shot)" : "",
                          gs.stamina);

    bool live = false;
    ss::Dash dash_v = dash_now(pawn, w.local.pawn, ground, live);
    const float tick = game::net::interval();
    if (!(tick > 0 && tick < .1f)) return p_dash.set("dash timing unknown");
    dash_v.start = 2 * tick;
    ss::Me me;
    me.feet = w.local.origin;
    me.velocity = w.local.velocity;
    me.yaw = c.bound_yaw;
    me.body = combat::incoming::body_of(w.local);
    if (!me.body.measured) return p_dash.set("waiting for your collision bounds");
    const float spare = ss::margin(me, dash_v, tick);
    // The dash can use the previous move. Test that exact direction
    // against this command's dangers, even if the view turned since.
    const auto& prev = c.previous;
    const V3 prior = prev.precedes(c) ? ss::movement(prev.yaw, prev.forward, prev.left) : V3{};
    if (prior.x || prior.y) me.yaw = std::atan2(prior.y, prior.x) * (180.f / 3.14159265f);
    // Keep a timer that two legal dashes can solve. Never spend a second
    // bar for an exit a single dash already covers.
    auto budget = dash_v;
    budget.twice = gate::can_chain(gs);
    n_lines = ss::reachable(lines, n_lines, me, budget, spare);
    if (!n_lines) return p_dash.set("no dash exit from the timed area");
    if (budget.twice && !ss::best(lines, n_lines, me, dash_v, spare).clears) dash_v = budget;
    const th::Danger& named = *lines[0];
    char what[160];
    snprintf(what, sizeof what, "%s's %s", hero_name(w, named.attacker), named.kit ? named.kit->name : "projectile");
    ss::Pick pick;
    bool press = ss::commit(lines, n_lines, me, dash_v, spare, tick, pick);
    if (!press && !pick.prepare) {
        // A way out still in time: the guards and Counterspell leave these
        // to the dash while it waits for its moment.
        if (pick.clears && !(pick.standing > 0))
            for (int i = 0; i < n_lines; ++i) ledger().plan(*lines[i], kByDash, t, 3 * tick);
        return p_dash.set("%s in %.2f s: %s, best clearance %.0f u", what, named.earliest,
                          !pick.clears ? "no exit" : pick.standing > 0 ? "already clear" : "can wait", pick.room);
    }
    if (t - g_press.at < (g_press.seen ? kRest : kRetry))
        return p_dash.set("waiting to press again against %s", what);

    ss::Way ways[8];
    ss::ways(me.yaw, ways);
    // If this move already clears every danger, keep it. Another
    // direction needs a command of its own before a press.
    if (press && (prior.x || prior.y)) {
        const auto ready = ss::best(lines, n_lines, me, dash_v, spare, 1);
        if (ready.clears) pick = ready;
    }
    // Probe the center and both sides of the path. Unknown geometry
    // leaves the attack available to a guard. Keep a visibility budget.
    unsigned allowed = 255;
    const V3 start = me.feet + me.velocity * dash_v.start + me.body.center();
    while (pick.clears) {
        const V3 dir = ways[pick.way].dir;
        const V3 side{-dir.y, dir.x, 0};
        bool blocked = false;
        const float width = std::fabs(side.x) * me.body.radius + std::fabs(side.y) * me.body.half_y;
        for (float offset : {0.f, width, -width}) {
            float fraction = 0;
            const V3 from = start + side * offset;
            const float travel = dash_v.distance * (dash_v.twice ? 2.f : 1.f);
            if (!game::los::fraction(from, from + dir * travel, fraction, 4))
                return p_dash.set("dash path unknown against %s", what);
            if (fraction < 1) { blocked = true; break; }
        }
        if (!blocked) break;
        allowed &= ~(1u << pick.way);
        pick = ss::best(lines, n_lines, me, dash_v, spare, allowed);
    }
    if (!pick.clears) return p_dash.set("dash path blocked against %s", what);
    const ss::Way& way = ways[pick.way];
    const int requested = ss::travel_way(c.bound_yaw, way.dir);
    press = press && dot(way.dir, prior) > .9999f;
    if (!press) {
        auto next = dash_v;
        next.start += tick;
        if (!ss::best(lines, n_lines, me, next, spare, 1u << pick.way).clears)
            return p_dash.set("no time to set a safe direction against %s", what);
    }
    if (!c.set_move_at(me.yaw, way.forward, way.left))
        return p_dash.set("couldn't set the dash direction against %s", what);
    if (!press) {
        for (int i = 0; i < n_lines; ++i) ledger().plan(*lines[i], kByDash, t, 3 * tick);
        return p_dash.set("preparing %s against %s", way_name(requested), what);
    }
    if (!c.press_key(key))
        return p_dash.set("the press didn't write against %s", what);
    c.defended = true;
    g_press.at = t;
    g_press.tick = tick;
    g_press.chain = dash_v.twice;
    g_press.way = way;
    g_press.yaw = me.yaw;
    g_press.way_index = requested;
    g_press.seen = false;
    g_press.released = false;
    // Every line the way was picked against is the dash's now.
    for (int i = 0; i < n_lines; ++i) ledger().answer(*lines[i], kByDash, t);
    for (int i = 0; i < n_lines; ++i) follow(*lines[i], "Dash", dash_v.start + dash_v.duration, true, c.bound_yaw);
    snprintf(g_press.what, sizeof g_press.what, "%s", what);
    ++g_presses;
    GK_INFO("[dash] attempt %s against %s: lands in %.2f s, %.0f u of room; %.0f u over %.2f s%s, stamina %.2f, "
            "%s, vertical speed %+.0f u/s%s",
            way_name(requested), what, named.earliest, pick.room, dash_v.distance, dash_v.duration,
            live ? "" : " (VData's)", gs.stamina, ground ? "ground" : states.has(st::flying) ? "flight" : "air",
            me.velocity.z, dash_v.twice ? ", first of two planned" : "");
    p_dash.set("requested %s against %s (%d presses, %d dashes)", way_name(requested), what, g_presses, g_dashes);
    snprintf(g_now.last, sizeof g_now.last, "%s against %s", way_name(requested), what);
    g_now.last_at = t;
    set_dash_now(g_now);
}
// Before the guards: a dash that clears a danger costs only stamina.
GK_SUBSCRIBE(game::on_command, on_command, ev::order::combat + 4);

} // namespace
} // namespace gk::dodge
