// features/abilities/stone.cpp - Ivy's Stone Form: while its switch is on and
// she's airborne in Stone Form, the command's movement takes her over the
// target so she lands on them. It moves your hero, never the camera.
//
// The flow: press 3, the game casts Stone Form; hold 3 and
// the assist moves you over the closest enemy. That's a Hold bind on 3 on
// this switch: binds never consume their key, so the game still gets the 3.
// Without a bind, the switch on means every Stone Form is steered.
//
// Per command (the game's thread): the Stone Form you hold (game/abilities,
// by class), airborne and not yet landed (its own m_bInStoneForm and
// m_bLanded); the target (Closest or Crosshair); the move (stone_motion.h),
// written with Command::set_move. Positions are read live from both pawns on
// this thread, not from the worker's snapshot, which is a frame old.
//
// The live test (tools/live.ps1 stonetest): walks you to a standoff from the
// closest enemy, presses Stone Form, steers the flight as if the switch were
// on, and logs where you landed. "[stonetest]" lines in the log.
#include "core/clock.h"
#include "core/log.h"
#include "core/mem.h"
#include "features/abilities/settings.h"
#include "features/abilities/stone_motion.h"
#include "game/abilities.h"
#include "game/angles.h"
#include "game/command.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/kit.h"
#include "game/properties.h"
#include "game/world.h"
#include "platform/binds.h"
#include "platform/config.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace gk::abilities {
namespace {

namespace f = game::fields;
constexpr const char* kClass = "CCitadel_Ability_Tengu_StoneForm";
constexpr const char* kId = "citadel_ability_tengu_stone_form";

Probe p_stone{"Abilities", "Stone Form"};
Probe p_flight{"Abilities", "Stone Form flight"};
Probe p_held{"Abilities", "Held"};

// ---- live positions, on this thread ----

bool origin_of(uintptr_t e, V3& out) {
    const uintptr_t node = e ? mem::rv<uintptr_t>(e + f::entity::scene_node) : 0;
    if (node < 0x10000) return false;
    out = mem::rv<V3>(node + f::node::abs_origin);
    return std::isfinite(out.x) && std::isfinite(out.y) && std::isfinite(out.z);
}
float flat(V3 a, V3 b) { return std::hypot(a.x - b.x, a.y - b.y); }

// ---- the flight, summed up once she's down ----

struct Flight {
    int commands = 0;
    double last_air = 0;   // the last command she was airborne
    float start = 0;
    uint32_t target = 0;
    char name[24]{};
    StoneTrack track;      // her measured response to the stick, this flight
    float damping = 0;
    // The distance to the target every 6th command (about 10 a second), for
    // the landing's log line: a hunt shows as a falling, rising series.
    uint16_t trace[48]{};
    int traced = 0;
} g_flight;

void trace_line(char* out, size_t n) {
    size_t at = 0;
    out[0] = 0;
    for (int i = 0; i < g_flight.traced && at + 8 < n; ++i)
        at += (size_t)snprintf(out + at, n - at, "%s%u", i ? " " : "", g_flight.trace[i]);
}

// When the last flight landed. Just after a landing the server's state, a
// round trip behind, reads "in Stone Form, not landed" once more, which
// would start a one-command flight from where she landed.
double g_landed_at = -1;

// True when a steered flight just ended (and was reported).
bool land(V3 me) {
    if (!g_flight.commands) return false;
    V3 them;
    const uintptr_t e = game::ents::from_handle(g_flight.target);
    char trace[256];
    trace_line(trace, sizeof trace);
    if (e && origin_of(e, them)) {
        p_flight.set("landed %.0f u from %s (from %.0f u), %d commands steered; response %.2f, damping %.2f",
                     flat(me, them), g_flight.name, g_flight.start, g_flight.commands, g_flight.track.response,
                     g_flight.damping);
        GK_INFO("[stone] landed %.0f u from %s (from %.0f u), %d commands steered; her response to the stick %.2f "
                "per command (%d samples), damping %.2f; distance every 6 commands: %s",
                flat(me, them), g_flight.name, g_flight.start, g_flight.commands, g_flight.track.response,
                g_flight.track.samples, g_flight.damping, trace);
    } else {
        p_flight.set("landed; %s is gone (from %.0f u), %d commands steered", g_flight.name, g_flight.start,
                     g_flight.commands);
    }
    g_flight = {};
    g_landed_at = gk::now();
    return true;
}

const cfg::Bool* stone_switch() {
    static const game::kit::Ability* a = game::kit::ability(kId);
    const Assist* s = a ? assist_of(*a) : nullptr;
    return s ? s->on : nullptr;
}

// What the local pawn holds, twice a second: how Stone Form (and every later
// assist) is found, shown so a renamed ability is seen at once.
void publish_held(uintptr_t pawn, double now) {
    static double next = 0;
    if (now < next) return;
    next = now + .5;
    game::abilities::Held held[game::abilities::kMax];
    const int n = game::abilities::list(pawn, held, game::abilities::kMax);
    char text[512] = {};
    size_t at = 0;
    // The designer names: game/kit's ids, what the settings are keyed by.
    for (int i = 0; i < n && at < sizeof text; ++i)
        at += (size_t)snprintf(text + at, sizeof text - at, "%s%s", i ? ", " : "", held[i].name[0] ? held[i].name : "?");
    p_held.set("%d: %s", n, n ? text : "-");
}

// The target: the closest enemy hero to you, or the one nearest the
// crosshair, of those within `range` along the ground.
const game::Hero* target_of(const game::World& w, const game::Command& c, V3 me, bool closest, float range) {
    const game::Hero* best = nullptr;
    float best_score = 1e30f;
    for (int i = 0; i < w.heroes; ++i) {
        const game::Hero& h = w.hero[i];
        if (!h.enemy || !h.alive || h.dormant || flat(h.origin, me) > range) continue;
        float score;
        if (!closest) {
            game::Angles a;
            if (!c.has_eye || !game::angles_to(c.eye, h.has_body ? h.chest : h.origin, a)) continue;
            const game::Angles d = game::delta({c.pitch, c.yaw}, a);
            score = std::hypot(d.pitch, d.yaw);
        } else {
            score = flat(h.origin, me);
        }
        if (score < best_score) { best_score = score; best = &h; }
    }
    return best;
}

// ---- the live test ----

// Two ways to end the approach: Cast presses Stone Form and forces the
// steering (the maths alone); with "key" in the request, Watch takes its hands
// off and waits for the real thing: the user's key (or tools/live_key.ps1's)
// held, the game casting on it, the switch on through its Hold bind.
enum class Phase { Idle, Approach, Cast, Flying, Watch };
struct Test {
    Phase phase = Phase::Idle;
    double started = 0, cast_at = 0;
    int slot = -1;
    float standoff = 350;
    bool flew = false;
    bool by_key = false;
    int switch_seen = -1;   // Watch: the switch's last logged state
} g_test;
double g_test_check = 0;

void test_end(const char* fmt, ...) {
    char text[256];
    va_list va;
    va_start(va, fmt);
    vsnprintf(text, sizeof text, fmt, va);
    va_end(va);
    GK_INFO("[stonetest] done: %s", text);
    g_test = {};
}

void test_poll(const game::World& w, double now) {
    if (g_test.phase != Phase::Idle || now < g_test_check) return;
    g_test_check = now + .5;
    const std::string path = std::string(config::folder()) + "\\stonetest.request";
    HANDLE h = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    char buf[16] = {};
    DWORD n = 0;
    ReadFile(h, buf, sizeof buf - 1, &n, nullptr);
    CloseHandle(h);
    DeleteFileA(path.c_str());
    g_test = {};
    g_test.standoff = atoi(buf) > 0 ? (float)atoi(buf) : 350;
    g_test.by_key = strstr(buf, "key") != nullptr;
    const game::kit::Hero* hero = game::kit::hero_named(w.local.hero);
    for (int s = 0; hero && s < 4; ++s)
        if (const game::kit::Ability* a = game::kit::signature(*hero, s); a && !strcmp(a->id, kId)) g_test.slot = s;
    if (g_test.slot < 0) return test_end("you aren't Ivy (%s)", w.local.hero[0] ? w.local.hero : "?");
    g_test.phase = Phase::Approach;
    g_test.started = now;
    GK_INFO("[stonetest] start: standoff %.0f u, Stone Form in slot %d", g_test.standoff, g_test.slot + 1);
}

// Drives the command for the test's walk and press. True when it took the
// command; Flying leaves it to the steering, which treats the switch as on.
bool test_step(game::Command& c, const game::World& w, V3 me, double now) {
    switch (g_test.phase) {
    case Phase::Idle: return false;
    case Phase::Approach: {
        if (now - g_test.started > 12) { test_end("couldn't reach a standoff in 12 s"); return false; }
        const game::Hero* t = target_of(w, c, me, true, 1e30f);
        V3 them;
        if (!t || !origin_of(game::ents::from_handle(t->handle), them)) { test_end("no enemy hero"); return false; }
        const float d = flat(me, them);
        const V3 v = game::velocity_of(w.local.entity, true);
        if (std::fabs(d - g_test.standoff) < 60 && std::hypot(v.x, v.y) < 40) {
            c.set_move(0, 0);
            if (g_test.by_key) {
                g_test.phase = Phase::Watch;
                g_test.cast_at = now;
                GK_INFO("[stonetest] at %.0f u from %s, still: hands off, ready for the key", d, t->name);
            } else {
                g_test.phase = Phase::Cast;
                GK_INFO("[stonetest] at %.0f u from %s, still: casting", d, t->name);
            }
            return true;
        }
        // On top of them (the last flight landed there) "away" has no
        // direction: back straight out first.
        if (d < 40) { c.set_move(-1, 0); return true; }
        // The standoff point on the line from them to you.
        const float k = g_test.standoff / d;
        const V3 goal{them.x + (me.x - them.x) * k, them.y + (me.y - them.y) * k, me.z};
        StoneMove m;
        StoneTrack walk;   // walking, not flying: nothing measured
        if (stone_move(me, game::velocity_of(w.local.entity, true), goal, {}, c.yaw, kStoneSpeedBase, .25f, 1, walk, m))
            c.set_move(m.forward, m.left);
        return true;
    }
    case Phase::Cast:
        if (!c.press_ability(g_test.slot)) { test_end("the press didn't write"); return false; }
        g_test.phase = Phase::Flying;
        g_test.cast_at = now;
        GK_INFO("[stonetest] pressed Stone Form");
        return true;
    case Phase::Flying:
        if (!g_test.flew && now - g_test.cast_at > 2) test_end("Stone Form didn't come out in 2 s (cooldown?)");
        else if (now - g_test.cast_at > 8) test_end("still flying after 8 s");
        return false;
    case Phase::Watch:
        // Nothing written: the key, the game and the bind do it all.
        if (now - g_test.cast_at > 15) test_end(g_test.flew ? "still flying after 15 s" : "no flight in 15 s: was the key held?");
        return false;
    }
    return false;
}

void on_command(game::Command& c) {
    const double now = gk::now();
    const game::World& w = game::world::for_command();
    if (!w.in_match || !w.local.valid || !w.local.entity) return p_stone.set("not in a match");
    publish_held(w.local.entity, now);
    V3 me;
    if (!origin_of(w.local.entity, me)) return p_stone.set("your position is unreadable");
    test_poll(w, now);
    if (test_step(c, w, me, now)) return;
    const bool testing = g_test.phase == Phase::Flying;
    const bool watching = g_test.phase == Phase::Watch;

    const cfg::Bool* on = stone_switch();
    if (watching && on && (int)on->get() != g_test.switch_seen) {
        g_test.switch_seen = on->get();
        const binds::Bind* b = binds::find(on);
        GK_INFO("[stonetest] the Stone Form switch is %s (%s)", on->get() ? "ON" : "off",
                b ? (GetAsyncKeyState(b->vk) & 0x8000 ? "its bind's key is down" : "its bind's key is up") : "no bind");
    }
    const bool engaged = testing || (on && *on);
    // A flight in progress is followed to its landing even once the key is up.
    if (!engaged && !g_flight.commands) return p_stone.set("off");
    const uintptr_t ab = game::abilities::find(w.local.entity, kClass);
    if (!ab) return p_stone.set("on; you don't hold Stone Form");
    const uint8_t in_stone = mem::rv<uint8_t>(ab + f::stone_form::in_stone);
    const uint8_t landed = mem::rv<uint8_t>(ab + f::stone_form::landed);
    if (in_stone > 1 || landed > 1) return p_stone.set("its state reads %u/%u: not a bool, so not steering", in_stone, landed);
    if (!in_stone || landed) {
        // A flight ends on a real landing (still in Stone Form, landed), or
        // once she's been out of Stone Form a while. Not on the first flicker:
        // the cast is predicted at once, then the server's state, which hasn't
        // cast yet, overwrites it for a round trip, with the last flight's
        // m_bLanded still set; ending there would steer one command of the
        // flight.
        if (g_flight.commands && (in_stone || now - g_flight.last_air > .3) && land(me) && (testing || watching))
            test_end("landed (see the [stone] line above)");
        return p_stone.set("on; waiting for Stone Form (%s)", landed ? "landed" : "not in it");
    }
    if (!g_flight.commands && now - g_landed_at < .5) return p_stone.set("just landed");
    g_flight.last_air = now;
    if (watching && !g_test.flew) {
        g_test.flew = true;
        GK_INFO("[stonetest] in Stone Form %.2f s after hands off: the game cast it", now - g_test.cast_at);
    }
    if (!engaged) return p_stone.set("in Stone Form; the switch is off (key up): not steering");
    if (testing && !g_test.flew) {
        g_test.flew = true;
        GK_INFO("[stonetest] airborne after %.2f s", now - g_test.cast_at);
    }
    // The live test sets up its own standoff, so it isn't held to the range.
    const game::Hero* t = target_of(w, c, me, testing || stone_target.get() == StoneClosest,
                                    testing ? 1e30f : stone_range.get());
    V3 them;
    const uintptr_t te = t ? game::ents::from_handle(t->handle) : 0;
    if (!t || !origin_of(te, them)) return p_stone.set("in Stone Form; no enemy hero within %.0f u", stone_range.get());
    StoneMove m;
    const float speed_share = testing ? 1 : stone_strength.get() / 100;
    // Her MoveSpeedMax now, from the game's evaluator; the VData's 8 m when
    // it can't answer.
    const game::properties::Value top = game::properties::get(ab, "MoveSpeedMax");
    const float top_speed = top && top.v > 1 && top.v < 5000 ? top.v : kStoneSpeedBase;
    // Their velocity as sent: the predicted field is 0 on every pawn but yours.
    if (!stone_move(me, game::velocity_of(w.local.entity, true), them, game::velocity_of(te, false), c.yaw, top_speed,
                    stone_lead.get(), speed_share, g_flight.track, m))
        return p_stone.set("in Stone Form; the move didn't compute");
    if (!c.set_move(m.forward, m.left)) return p_stone.set("in Stone Form; the move write failed");
    if (!g_flight.commands) {
        g_flight.start = m.distance;
        GK_INFO("[stone] steering onto %s from %.0f u (%s)", t->name, m.distance,
                testing ? "the test forces it" : "the switch is on: its bind is held, or it has none");
    }
    g_flight.damping = m.damping;
    if (g_flight.commands % 6 == 0 && g_flight.traced < (int)std::size(g_flight.trace))
        g_flight.trace[g_flight.traced++] = (uint16_t)std::min(m.distance, 65535.f);
    ++g_flight.commands;
    g_flight.target = t->handle;
    snprintf(g_flight.name, sizeof g_flight.name, "%s", t->name);
    p_stone.set("steering onto %s: %.0f u away, move %.2f forward %.2f left", t->name, m.distance, m.forward, m.left);
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::combat);

} // namespace
} // namespace gk::abilities
