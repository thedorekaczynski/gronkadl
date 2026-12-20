// features/dodge/outcome.cpp - following each dodge to its result
// (outcome.h): the damage reports on you, and your states each command.
#include "features/dodge/dodge.h"
#include "features/dodge/outcome.h"
#include "core/log.h"
#include "game/command.h"
#include "game/hits.h"
#include "game/net.h"
#include "game/netmsg.h"
#include "game/states.h"
#include "game/world.h"
#include "platform/events.h"
#include <cstdio>
#include <mutex>

namespace gk::dodge {

namespace {

namespace T = game::threats;
namespace st = game::states;

constexpr int kWatches = 8;
outcome::Watch g_watch[kWatches];
std::mutex g_mu;
uint16_t g_was = 0;     // the effects your states showed last command

game::hits::Numbers g_numbers{};
bool g_looked = false;

const char* hero_named(const game::World& w, uint32_t handle) {
    for (int i = 0; i < w.heroes; ++i)
        if (w.hero[i].handle == handle && w.hero[i].name[0]) return w.hero[i].name;
    return "an enemy";
}

// What your states show now, as the threats table's effects.
uint16_t effects_of(const game::LocalPlayer& me, const char** first) {
    struct Map { const game::enums::Value* state; uint16_t effect; const char* name; };
    static const Map kMap[] = {
        {&st::stunned, T::Effect::Stun, "stunned"},
        {&st::asleep, T::Effect::Sleep, "asleep"},
        {&st::silenced, T::Effect::Silence, "silenced"},
        {&st::disarmed, T::Effect::Disarm, "disarmed"},
        {&st::immobilized, T::Effect::Immobilize, "rooted"},
        {&st::silence_movement, T::Effect::NoMovement, "movement abilities silenced"},
        {&st::dash_disabled_debuff, T::Effect::NoDash, "dash locked"},
    };
    uint16_t e = 0;
    *first = nullptr;
    if (!me.states.known()) return 0;
    for (const Map& m : kMap)
        if (me.states.has(*m.state)) {
            e |= m.effect;
            if (!*first) *first = m.name;
        }
    if (me.form) {
        e |= T::Effect::Hex;
        if (!*first) *first = "hexed";
    }
    return e;
}

void message(const game::netmsg::Message& m) {
    if (m.known != game::netmsg::Known::Damage) return;
    if (!g_looked) {
        g_looked = true;
        g_numbers = game::hits::numbers(game::netmsg::proto("citadel_usermessages.proto"));
    }
    game::hits::Hit h;
    if (!g_numbers.ok() || !game::hits::decode(m.data, m.size, g_numbers, h)) return;
    const game::World& w = game::world::for_command();
    if (!w.local.valid || h.victim != game::hits::index_of(w.local.pawn)) return;
    std::lock_guard lock(g_mu);
    for (outcome::Watch& k : g_watch) outcome::damage(k, h.attacker, h.ability_id, h.damage, w.clock);
}
GK_SUBSCRIBE(game::netmsg::on_message, message, 0);

void on_command(game::Command&) {
    const game::World& w = game::world::for_command();
    std::lock_guard lock(g_mu);
    if (!w.in_match || !w.local.valid) {
        for (outcome::Watch& k : g_watch) k = {};
        g_was = 0;
        return;
    }
    const char* first = nullptr;
    const uint16_t now_e = effects_of(w.local, &first);
    const uint16_t fresh = now_e & ~g_was;   // only a state turning on counts
    g_was = now_e;
    const auto& s = w.local.states;
    const bool cover = s.known() && (s.has(st::invulnerable) || s.has(st::out_of_game));
    const bool dashing = s.known() && (s.has(st::ground_dashing) || s.has(st::air_dashing));
    for (outcome::Watch& k : g_watch) {
        if (!k.used) continue;
        outcome::states(k, fresh, first, cover, dashing, w.clock);
        if (!outcome::over(k, w.clock)) continue;
        char line[320];
        outcome::verdict(k, line, sizeof line);
        GK_INFO("[dodge] result: %s", line);
        k = {};
    }
}
// Last: after every dodge pressed this command.
GK_SUBSCRIBE(game::on_command, on_command, ev::order::last);

} // namespace

void follow(const combat::threats::Danger& d, const char* by, float hold, bool is_dash) {
    const game::World& w = game::world::for_command();
    if (!w.in_match) return;
    const game::net::Clock c = game::net::clock();
    const float delay = c.known ? c.lead_s() + 2 * c.interval : .15f;
    char what[96];
    snprintf(what, sizeof what, "%s's %s", hero_named(w, d.attacker), d.kit ? d.kit->name : "projectile");
    std::lock_guard lock(g_mu);
    outcome::Watch* slot = &g_watch[0];
    for (outcome::Watch& k : g_watch)
        if (!k.used) { slot = &k; break; }
    *slot = outcome::start(d, game::hits::index_of(d.attacker), w.clock, delay, hold, by, what, is_dash);
}

} // namespace gk::dodge
