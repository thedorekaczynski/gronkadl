// features/parry/parry.cpp - auto parry: presses parry (the held-ability
// button, IN_ABILITY_HELD) on the game thread as the command is built, when
// a melee or a Puddle Punch will connect (features/combat/incoming).
//
// Every enemy's melee state is the server's (the client is sent only its
// own). With the match's server in this process (a match the game hosts:
// the sandbox, a map loaded from the console) every enemy's melee is read
// from it. In a match hosted elsewhere, a heavy melee is known by its
// sounds instead (heard.h): the charge, then the lunge 0.35 s later, and
// the parry goes up just before the lunge. A light melee makes no sound
// before it hits, so it isn't parried there.
// Our own parry is read from the client, in the server's time. One press
// per parry: a second press restarts the parry, so after a press no other
// goes out, on any path, until its parry would be over (logic.h, PressGate).
#include "core/clock.h"
#include "core/log.h"
#include "features/combat/incoming.h"
#include "features/dodge/dodge.h"
#include "features/parry/heard.h"
#include "features/parry/lunge.h"
#include "features/parry/logic.h"
#include "features/parry/settings.h"
#include "game/command.h"
#include "game/abilities.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/items.h"
#include "game/modifiers.h"
#include "game/orders.h"
#include "game/properties.h"
#include "game/roster.h"
#include "game/states.h"
#include "game/enums.h"
#include "game/convars.h"
#include "game/hits.h"
#include "game/melee.h"
#include "game/net.h"
#include "game/rules.h"
#include "game/server.h"
#include "game/world.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <cmath>

namespace gk::parry {
namespace {
namespace inc = combat::incoming;

// The button the game's parry key sends (+in_ability_held).
game::enums::Value held_key{"IN_", "ABILITY_HELD", 1ll << 42};

constexpr float kRetry = .12f;   // the least time a press takes to show
constexpr int kMaxDangers = 8;

float g_pressed_at = -1;
PressGate g_gate;   // the last press on any path, Counterspell included
int g_presses = 0, g_parries = 0;
float g_last_start = 0;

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
Knockdown g_answered;

void reset_spell(const char*) {
    g_answered = {};
    g_pressed_at = -1;
    g_gate = {};
}
GK_SUBSCRIBE(ev::session_reset, reset_spell, 0);

void interest(const ev::Tick&) {
    if (enabled && spells) game::roster::want(game::roster::Kind::Projectile);
}
GK_SUBSCRIBE(ev::tick, interest, ev::order::world);

void counterspell(game::Command& c) {
    namespace F = game::fields;
    namespace st = game::states;
    if (!enabled || !spells) return spell_status.set("off");
    if (c.defended) return spell_status.set("already defending");
    const auto& w = game::world::for_command();
    const auto& me = w.local;
    if (!w.in_match || !me.valid || !me.entity || me.health <= 0)
        return spell_status.set("waiting for your hero");
    if (const double age = now() - w.time; !(age <= .1))
        return spell_status.set("waiting for your hero: the world is %.0f ms old", age * 1000);
    if (!me.pawn || game::ents::from_handle(me.pawn) != me.entity)
        return spell_status.set("waiting for your hero: pawn 0x%X doesn't resolve to it", me.pawn);
    // The command names its pawn as the network does: the index in the low
    // 14 bits and the serial above them. An entity's own handle keeps a
    // 15-bit index, so the same serial sits one bit higher.
    if (c.pawn && ((c.pawn & 0x3FFF) != (me.pawn & 0x7FFF) || c.pawn >> 14 != me.pawn >> 15))
        return spell_status.set("waiting for your hero: the command moves pawn 0x%X, yours is 0x%X", c.pawn, me.pawn);
    static const auto* item = game::items::by_name("upgrade_counterspell");
    if (!item || !F::weapon::subclass.usable() || !F::ability::cooling.usable() || !F::ability::cooldown_end.usable())
        return spell_status.set("item data unavailable");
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
    if (!e) return spell_status.set(count > 0 ? "not equipped" : "inventory unknown");
    uint8_t cooling = 0;
    float end = 0;
    if (!mem::read(e + F::ability::cooling, &cooling, sizeof cooling) || cooling > 1 ||
        !mem::read(e + F::ability::cooldown_end, &end, sizeof end) || !std::isfinite(end))
        return spell_status.set("cooldown unknown");
    // Modifier application, item cooldown and parry all use the ability
    // clock. The command's predicted tick already includes its network lead.
    const bool hosted = game::server::ready();
    const auto net = game::net::clock();
    const auto pause = game::rules::pause();
    if (pause.paused) return spell_status.set("paused");
    if (!hosted && (!pause.known || !net.known || net.tick != c.tick))
        return spell_status.set("waiting for the command clock");
    const float tick = hosted ? game::server::interval() : net.interval;
    const float clock = hosted ? game::server::time() : (net.runs_at() - pause.total_ticks) * tick;
    if (!(tick > 0 && tick < 1 && clock > 0) || !std::isfinite(clock))
        return spell_status.set("clock unknown");
    const bool cooldown = cooling || end > clock;
    const bool disabled = !me.states.known() || me.states.has(st::items_disabled);
    const bool protected_now = me.states.has(st::invulnerable);
    if (cooldown) return spell_status.set("item cooling down");
    if (disabled || protected_now) return spell_status.set("items unavailable or already protected");
    game::melee::Parry own;
    if (!held_key.usable() || !game::melee::parry(me.entity, own) || !std::isfinite(own.cooldown_end))
        return spell_status.set("parry unavailable");
    const auto duration = game::properties::get(e, "SpellParryDuration");
    if (!duration || !(duration.v > tick && duration.v < 5)) return spell_status.set("window unknown");
    game::modifiers::DelayedStun timers[16];
    const int n = game::modifiers::delayed_stuns(me.entity, timers, 16);
    const auto anvil = knockdown(me.pawn, timers, n, clock, tick);
    const auto scan = dodge::dangers(c, w);
    const combat::threats::Danger* d = nullptr;
    // Ordered by deadline. A hit already answered by a dash or guard
    // must not hide the next actionable one.
    for (int i = 0; i < scan.n; ++i) {
        const auto& x = scan.d[i];
        if (!hosted && (!x.threat || !x.threat->timed())) continue;
        if (spell_pick(&x, 1, tick, duration.v) < 0 || dodge::ledger().taken(x, dodge::kBySpell, now())) continue;
        d = &x;
        break;
    }
    const bool use_anvil = anvil.due(tick, duration.v, g_answered) && (!d || anvil.left <= d->earliest);
    if (!use_anvil && !d) {
        if (n < 0) return spell_status.set("modifier list unavailable");
        if (anvil.serial) return spell_status.set("Knockdown in %.2f s", anvil.left);
        return spell_status.set(own.cooldown_end > clock ? "parry cooling down" : "equipped, watching");
    }
    const float latest = use_anvil ? anvil.left : d->latest;
    const auto state = spell_state(e != 0, cooldown, disabled, protected_now,
                                   game::orders::check(own.entity) == game::orders::kSuccess,
                                   clock, own.start, own.cooldown_end, duration.v, latest, tick);
    if (state == SpellState::Covered) {
        c.defended = true;
        return spell_status.set("inside parry window");
    }
    if (state != SpellState::Ready) return spell_status.set("parry unavailable");
    const double t = now();
    if (!g_gate.open(t, 0)) return spell_status.set("pressed %.2f s ago, its parry not over yet", t - g_gate.at);
    if (!c.press_key((uint64_t)held_key.wide())) return spell_status.set("press failed");
    g_gate.pressed(t, 0, std::fmax(own.active, duration.v),
                   std::fmax(kRetry, (hosted ? 0.f : net.round_trip()) + 4 * tick));
    g_pressed_at = clock;
    c.defended = true;
    ++g_presses;
    if (use_anvil) {
        g_answered = anvil;
        GK_INFO("[parry] Counterspell pressed for Knockdown, %.3f s left, %.3f s window", anvil.left, duration.v);
        spell_status.set("pressed for Knockdown in %.2f s", anvil.left);
    } else {
        dodge::ledger().answer(*d, dodge::kBySpell, now());
        spell_status.set("pressed for %s in %.2f s", d->kit ? d->kit->name : d->threat->id, d->earliest);
    }
}
GK_SUBSCRIBE(game::on_command, counterspell, ev::order::combat + 3);

// The attacker's melee travel scale from the items it holds: 1 plus each
// one's MeleeDistanceScale percentage (Melee Charge, Crushing Fists, Runed
// Gauntlets), from the items table.
float travel_of(const game::Hero& h) {
    float pct = 0;
    for (int k = 0; k < h.items && k < game::Hero::kMaxItems; ++k) {
        const game::items::Item* it = game::items::by_id(h.item[k]);
        float v = 0;
        if (it && game::items::property(*it, "MeleeDistanceScale", v) && std::isfinite(v)) pct += v;
    }
    return 1 + pct / 100;
}

// A match hosted elsewhere: heavy melees by their sounds.
void heard_path(game::Command& c, const game::World& w) {
    const game::net::Clock clk = game::net::clock();
    const float tick = clk.interval > 0 ? clk.interval : game::net::interval();
    // Our parry's times are on the abilities' clock, which stops while the
    // match is paused (game/rules); the game's time doesn't.
    const game::rules::Pause pause = game::rules::pause();
    if (!pause.known) return say("the match's pause time can't be read");
    const float now_s = w.clock - pause.total_ticks * tick;
    if (!(tick > 0) || !(now_s > 0)) return say("the clock doesn't read yet");
    const float rtt = clk.known ? clk.round_trip() : 0;
    const float delay_max = game::convars::get_or("citadel_melee_hit_delay_max_time", .16f);
    game::melee::Parry mine;
    Own own;
    if (game::melee::parry(w.local.entity, mine)) {
        own = {true, mine.start, mine.active, mine.cooldown_end};
        if (mine.start > g_last_start) {
            if (g_last_start > 0 && g_pressed_at >= 0 && mine.start >= g_pressed_at - tick) ++g_parries;
            g_last_start = mine.start;
        }
    }
    Heard heard_now[16];
    const int n = heard(heard_now, 16);
    const double t = now();
    inc::Danger best{};
    const game::Hero* who = nullptr;
    lunge::Verdict best_v{};
    float best_travel = 1;
    for (int i = 0; i < n; ++i) {
        const game::Hero* h = nullptr;
        for (int k = 0; k < w.heroes; ++k)
            if (game::hits::index_of(w.hero[k].handle) == heard_now[i].entity) h = &w.hero[k];
        if (!h || !h->enemy || !h->alive || h->dormant) continue;
        float earliest = 0, latest = 0;
        if (!heard_window(heard_now[i].hold, heard_now[i].lunge, t, rtt, delay_max, earliest, latest)) continue;
        // Both heroes where they'll be when a press sent now lands: the
        // snapshot is about a round trip behind that.
        lunge::Attacker at;
        at.feet = h->origin + h->velocity * rtt;
        at.velocity = h->velocity;
        if (!view_yaw(h->handle, at.view_yaw)) continue;
        at.t = -earliest;
        at.travel = travel_of(*h);
        lunge::Target me;
        me.feet = w.local.origin + w.local.velocity * (rtt * .5f);
        me.velocity = w.local.velocity;
        const lunge::Verdict v = lunge::predict(at, me, tick);
        if (!v.reachable) continue;
        if (best.coming() && best.earliest <= v.trigger) continue;
        best.from = inc::From::Heard;
        best.attacker = h->handle;
        best.parryable = true;
        best.kind = game::melee::Kind::Heavy;
        best.earliest = v.trigger;
        best.latest = v.end + delay_max;
        who = h;
        best_v = v;
        best_travel = at.travel;
    }
    if (!best.coming())
        return say("from sounds (heavy melee only): idle; %d pressed, %d parries started", g_presses, g_parries);
    p_seen.set("heard %s heavy%s: can reach you in %.3f s, lunge ends in %.3f s; %s on its heading (closest %.0f u)",
               who->name, best_travel > 1 ? " (more travel)" : "", best.earliest, best_v.end,
               best_v.likely ? "catches you" : "misses", best_v.closest);
    // Up a little before the soonest it can catch us (press_lead), so its
    // 0.75 s spans the rest of the lunge and the hit's delay with room either
    // side; no earlier, so a lunge steered off us before then costs nothing.
    const float lead = press_lead(best.earliest, best.latest, own.known ? own.active : .75f, tick);
    if (best.earliest > lead)
        return say("heard %s's heavy: watching, pressing in %.2f s", who->name, best.earliest - lead);
    best.earliest = std::fmax(0.f, best.earliest);
    // One press per heavy, known by its attacker and its charge sound: a
    // second press would restart the parry (logic.h, PressGate).
    const int key = game::hits::index_of(best.attacker);
    double hold_key = 0;
    for (int i = 0; i < n; ++i)
        if (heard_now[i].entity == key) hold_key = heard_now[i].hold > 0 ? heard_now[i].hold : heard_now[i].lunge;
    const uint64_t heavy = (uint64_t)(uint32_t)(key + 1) << 40 ^ (uint64_t)(hold_key * 1000);
    if (!g_gate.open(t, heavy))
        return say("pressed for %s's heavy %.2f s ago; %d pressed, %d parries started", who->name, t - g_gate.at,
                   g_presses, g_parries);
    const Decision d = decide(&best, 1, own, now_s, tick, -1, kRetry);
    if (d.act != Act::Press)
        return say("heard %s heavy: %s; %d pressed, %d parries started", who->name, act_name(d.act), g_presses,
                   g_parries);
    if (!c.press_key((uint64_t)held_key.wide())) return say("the press didn't write");
    g_pressed_at = now_s;
    // A parry shows only a round trip after its press.
    g_gate.pressed(t, heavy, own.active, std::fmax(kRetry, rtt + 4 * tick));
    c.defended = true;
    ++g_presses;
    g_next_probe = 0;
    GK_INFO("[parry] pressed from sounds: %s heavy, %.1f m%s, can reach you in %.3f s, lunge ends in %.3f s, %s on "
            "its heading (closest %.0f u), round trip %.0f ms; your parry read: start %.3f, %.2f s, now %.3f, %d "
            "paused ticks", who->name,
            distance(who->origin, w.local.origin) / 39.37f, best_travel > 1 ? " (more travel)" : "", best.earliest,
            best_v.end, best_v.likely ? "catches you" : "misses", best_v.closest, rtt * 1000, own.start, own.active,
            now_s, pause.total_ticks);
    say("pressed for %s's heavy, landing by %.3f s", who->name, best.latest);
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
    feature.set(Health::Ok);
    if (!game::server::ready()) return heard_path(c, w);

    const float now_s = game::server::time(), tick = game::server::interval();
    if (!std::isfinite(now_s) || !(tick > 0)) return say("the server's clock doesn't read");

    game::melee::Parry mine;
    Own own;
    if (game::melee::parry(w.local.entity, mine)) {
        own = {true, mine.start, mine.active, mine.cooldown_end};
        if (mine.start > g_last_start) {
            if (g_last_start > 0 && g_pressed_at >= 0 && mine.start >= g_pressed_at - tick) ++g_parries;
            g_last_start = mine.start;
        }
    }

    inc::Danger dangers[kMaxDangers];
    int seen = 0;
    int n = inc::scan(w, dangers, kMaxDangers, &seen);
    if (!puddle_punch.get()) {
        int k = 0;
        for (int i = 0; i < n; ++i)
            if (dangers[i].from != inc::From::Punch) dangers[k++] = dangers[i];
        n = k;
    }
    const Decision d = decide(dangers, n, own, now_s, tick, g_pressed_at, kRetry);
    if (d.danger.coming())
        p_seen.set("%s %s from 0x%X: in %.3f to %.3f s%s", inc::from_name(d.danger.from), game::melee::kind_name(d.danger.kind),
                   d.danger.attacker, d.danger.earliest, d.danger.latest, d.danger.sure ? ", queued on you" : "");

    if (d.act != Act::Press)
        return say("%s; %d melee read, %d coming; %d pressed, %d parries started", act_name(d.act), seen, n, g_presses,
                   g_parries);
    const double t = now();
    if (!g_gate.open(t, 0))
        return say("pressed %.2f s ago, its parry not over yet; %d pressed, %d parries started", t - g_gate.at,
                   g_presses, g_parries);
    if (!c.press_key((uint64_t)held_key.wide())) return say("the press didn't write");
    g_pressed_at = now_s;
    g_gate.pressed(t, 0, own.active, std::fmax(kRetry, 4 * tick));
    c.defended = true;
    ++g_presses;
    g_next_probe = 0;
    say("pressed for %s %s, landing in %.3f to %.3f s", inc::from_name(d.danger.from),
        game::melee::kind_name(d.danger.kind), d.danger.earliest, d.danger.latest);
}
GK_SUBSCRIBE(game::on_command, on_command, ev::order::late + 12);

} // namespace
} // namespace gk::parry
