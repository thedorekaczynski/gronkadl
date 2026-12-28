// features/dodge/outcome.cpp - following each dodge to its result
// (outcome.h): the damage reports on you, and your states each command.
#include "features/dodge/dodge.h"
#include "features/dodge/outcome.h"
#include "core/log.h"
#include "core/clock.h"
#include "game/command.h"
#include "game/hits.h"
#include "game/net.h"
#include "platform/notice.h"
#include "game/states.h"
#include "game/world.h"
#include "platform/events.h"
#include <cmath>
#include <cstdio>
#include <mutex>

namespace gk::dodge {

namespace {

namespace T = game::threats;
namespace st = game::states;

constexpr int kWatches = 32;
outcome::Watch g_watch[kWatches];
std::mutex g_mu;
uint16_t g_was = 0;     // the effects your states showed last command

uint32_t g_pawn = 0;

const char* hero_named(const game::World& w, uint32_t handle) {
    for (int i = 0; i < w.heroes; ++i)
        if (w.hero[i].handle == handle && w.hero[i].name[0]) return w.hero[i].name;
    return "an enemy";
}

// What your states show now, as the threats table's effects.
struct Map { const game::enums::Value* state; uint16_t effect; const char* name; };
const Map kMap[] = {
    {&st::stunned, T::Effect::Stun, "stunned"},
    {&st::asleep, T::Effect::Sleep, "asleep"},
    {&st::silenced, T::Effect::Silence, "silenced"},
    {&st::disarmed, T::Effect::Disarm, "disarmed"},
    {&st::immobilized, T::Effect::Immobilize, "rooted"},
    {&st::silence_movement, T::Effect::NoMovement, "movement abilities silenced"},
    {&st::dash_disabled_debuff, T::Effect::NoDash, "dash locked"},
};

uint16_t effects_of(const game::LocalPlayer& me) {
    uint16_t e = 0;
    if (!me.states.known()) return 0;
    for (const Map& m : kMap)
        if (me.states.has(*m.state)) e |= m.effect;
    if (me.form) e |= T::Effect::Hex;
    return e;
}

const char* effect_name(uint16_t effects) {
    for (const Map& m : kMap)
        if (effects & m.effect) return m.name;
    return (effects & T::Effect::Hex) ? "hexed" : nullptr;
}

void message(const game::hits::Hit& h) {
    const game::World& w = game::world::for_command();
    if (!w.local.valid || h.victim != game::hits::index_of(w.local.pawn)) return;
    std::lock_guard lock(g_mu);
    if (g_pawn != w.local.pawn) return;
    // Several shots can have the same caster and ability. Credit each
    // report once, to the closest predicted landing still under review.
    outcome::Watch* best = nullptr;
    const float t = float(h.time);
    for (auto& k : g_watch) {
        if (!k.used || k.attacker != h.attacker || k.token != h.ability_id || t < k.pressed || t > k.until) continue;
        if (!best || std::fabs(t - k.lands) < std::fabs(t - best->lands)) best = &k;
    }
    if (best) outcome::damage(*best, h.attacker, h.ability_id, h.damage, t, h.absorbed);
}
GK_SUBSCRIBE(game::hits::on_hit, message, 0);

void pawn(uint32_t current) {
    if (current == g_pawn) return;
    for (auto& k : g_watch) k = {};
    g_was = 0;
    g_pawn = current;
}
void reset(const char*) {
    std::lock_guard lock(g_mu);
    pawn(0);
}
GK_SUBSCRIBE(ev::session_reset, reset, 0);

void on_command(game::Command&) {
    const game::World& w = game::world::for_command();
    std::lock_guard lock(g_mu);
    pawn(w.in_match && w.local.valid ? w.local.pawn : 0);
    if (!g_pawn) return;
    const float t = float(now());
    const uint16_t now_e = effects_of(w.local);
    const uint16_t fresh = now_e & ~g_was;   // only a state turning on counts
    g_was = now_e;
    const auto& s = w.local.states;
    const bool cover = s.known() && (s.has(st::invulnerable) || s.has(st::out_of_game));
    const bool dashing = s.known() && (s.has(st::ground_dashing) || s.has(st::air_dashing));
    for (outcome::Watch& k : g_watch) {
        if (!k.used) continue;
        outcome::states(k, fresh, effect_name(fresh & k.effects), cover, dashing, t);
        if (dashing && k.dash) outcome::motion(k, w.local.origin, t);
        if (!outcome::over(k, t)) continue;
        char line[320];
        outcome::verdict(k, line, sizeof line);
        GK_INFO("[dodge] result: %s", line);
        switch (outcome::result(k)) {
        case outcome::Result::Failed:
            if (k.damage) notice::post(notice::Kind::Bad, "%s failed against %s (%d damage)", k.by, k.what, k.damage);
            else notice::post(notice::Kind::Bad, "%s failed against %s (barrier hit)", k.by, k.what);
            break;
        case outcome::Result::Clear:
            notice::post(notice::Kind::Good, "%s against %s, no hit seen", k.by, k.what);
            break;
        case outcome::Result::Unconfirmed: break;
        }
        k = {};
    }
}
// Last: after every dodge pressed this command.
GK_SUBSCRIBE(game::on_command, on_command, ev::order::last);

} // namespace

void follow(const combat::threats::Danger& d, const char* by, float hold, bool is_dash, float yaw) {
    const game::World& w = game::world::for_command();
    if (!w.in_match) return;
    const game::net::Clock c = game::net::clock();
    const float delay = c.known ? std::fmax(c.lead_s(), c.round_trip()) + 2 * c.interval : .15f;
    char what[96];
    snprintf(what, sizeof what, "%s's %s", hero_named(w, d.attacker), d.kit ? d.kit->name : "projectile");
    std::lock_guard lock(g_mu);
    pawn(w.local.pawn);
    const float t = float(now());
    const int attacker = game::hits::index_of(d.attacker);
    outcome::Watch* slot = nullptr;
    for (auto& k : g_watch) {
        if (!k.used) { if (!slot) slot = &k; continue; }
        if (d.source && k.source == d.source && k.attacker == attacker && d.threat &&
            k.token == d.threat->token && t <= k.until && k.dash == is_dash) {
            k.until = std::fmax(k.until, t + d.latest + delay + .3f);
            return;
        }
    }
    if (slot) {
        *slot = outcome::start(d, attacker, t, delay, hold, by, what, is_dash, yaw);
        slot->trip = c.known ? c.round_trip() : 0.f;
    }
}

} // namespace gk::dodge
