#include "features/combat/lead.h"
#include "core/clock.h"
#include "game/bullet_speed.h"
#include <algorithm>
#include <cmath>

namespace gk::combat {
namespace {

// The longest flight looked at: farther than any gun's useful range.
constexpr double kMaxFlight = 3.0;
// The longest cast delay looked through.
constexpr double kMaxDelay = 1.5;

} // namespace

const Gun& local_gun(const game::World& w) {
    static thread_local Gun g_gun;
    static thread_local uint32_t g_pawn = 0;
    static thread_local game::weapon::Clip g_clip{};
    static thread_local double g_read_at = -1;
    const double now = gk::now();
    // A weapon swap can take more than one snapshot. Retry missing data
    // on the next command instead of retaining a failed read for half a second.
    if (g_gun.known && w.local.pawn && w.local.pawn == g_pawn && w.local.clip == g_clip && now >= g_read_at &&
        now < g_read_at + .5) return g_gun;
    g_pawn = w.local.pawn;
    g_clip = w.local.clip;
    g_read_at = now;
    const uintptr_t weapon = w.local.entity ? game::weapon::active(w.local.entity) : 0;
    g_gun = {};
    if (!weapon) return g_gun;
    game::weapon::Bullet b;
    if (!game::weapon::bullet(weapon, "primary", b)) {
        g_gun.why = "the weapon's bullet isn't readable";
        return g_gun;
    }
    // Your items and buffs on its speed, as the game puts them in.
    if (!game::weapon::with_items(w.local.pawn, b)) g_gun.base_why = game::bullet_speed::status();
    const char* why = "";
    if (!game::weapon::flight(b, g_gun.flight, &why)) {
        g_gun.why = why && *why ? why : "the bullet's flight isn't modelled";
        return g_gun;
    }
    g_gun.known = true;
    g_gun.vertical_bias = b.vertical_bias;
    g_gun.speed_is_base = b.speed_is_base;
    g_gun.why = "";
    return g_gun;
}

bool lead(const game::World& w, const Target& t, V3 from, const game::ballistics::Flight& flight, Lead& out,
          double delay) {
    out = {};
    if (!flight.valid() || !(delay >= 0) || delay > kMaxDelay) return false;
    const game::motion::Rules rules = live_rules();
    // Long enough to reach the target, with room for it to run, and the
    // whole of it, delay included, inside one track.
    double horizon = kMaxFlight;
    if (flight.range > 0) horizon = std::min(horizon, (double)flight.range / flight.speed);
    if (flight.lifetime > 0) horizon = std::min(horizon, (double)flight.lifetime);
    horizon = std::min(horizon, (Track::kMax - 2) * (double)rules.tick - delay);
    if (horizon <= 0) return false;
    static thread_local Track track, shifted;
    if (!forecast(w, t, delay + horizon + rules.tick, rules, track)) return false;
    // The forecast runs on through walls; a hero stops at one.
    if (t.kind == Kind::Hero && t.index >= 0 && t.index < w.heroes) clip_to_walls(w.hero[t.index], track);
    const Track* path = &track;
    if (delay > 0) {
        // The path from the moment the projectile leaves.
        shifted.dt = track.dt;
        shifted.n = std::min(Track::kMax, (int)(horizon / track.dt) + 2);
        for (int i = 0; i < shifted.n; ++i) shifted.p[i] = track.at(delay + i * (double)track.dt);
        path = &shifted;
    }
    Shot s;
    if (!intercept(from, flight, *path, s)) return false;
    out.aim = s.aim;
    out.meet = s.meet;
    out.time = s.time;
    return true;
}

} // namespace gk::combat
