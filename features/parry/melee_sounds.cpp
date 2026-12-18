// features/parry/melee_sounds.cpp - every hero's melee as other clients hear
// it, logged for timing a parry in a match hosted elsewhere (where the
// melee's own state never reaches this client: docs/parry.md).
//
// Two sound events play from the attacker for everyone:
//   - "Player.Melee.Hold.Shared" (the melee VData's m_strHoldBegin) when the
//     charge turns into a heavy;
//   - "Player.Melee.Dash.Ground" / ".Air" (the heavy attacks'
//     m_strMeleeDashSound) when the heavy lunge starts.
// Each one from a hero within kRange writes a "[melee]" line: the hero, how
// far, how far its view is turned from you, and for a lunge, how long after
// its hold sound. Damage reports on you come with their own lines
// (Developer / Combat / Network log), so the three can be lined up.
#include "core/clock.h"
#include "core/log.h"
#include "core/mem.h"
#include "game/angles.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/hits.h"
#include "game/sounds.h"
#include "game/world.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <cmath>

namespace gk::parry {
namespace {

constexpr float kRange = 25 * 39.37f;   // 25 m: past any melee's reach (a heavy reaches about 12)

struct Named { const char* name; const char* what; uint32_t hash; };
Named g_sounds[] = {
    {"Player.Melee.Hold.Shared", "heavy charge", 0},
    {"Player.Melee.Dash.Ground", "lunge", 0},
    {"Player.Melee.Dash.Air", "air lunge", 0},
};
const bool g_hashed = [] {
    for (Named& n : g_sounds) n.hash = game::sounds::hash(n.name);
    return true;
}();

struct Heard { int entity = -1; double hold = 0; };
Heard g_heard[64];
long g_holds = 0, g_lunges = 0, g_first = 0;
Probe p_sounds{"Parry", "Melee sounds"};
Probe p_last{"Parry", "Last melee sound"};

// How far `pawn`'s view is turned from looking at `at`, in degrees; -1 when
// its angles don't read.
float facing_off(uint32_t handle, V3 from, V3 at) {
    if (!game::fields::pawn::eye_angles.usable()) return -1;
    const uintptr_t pawn = game::ents::from_handle(handle);
    if (!pawn) return -1;
    const V3 ang = mem::rv<V3>(pawn + game::fields::pawn::eye_angles);
    if (!std::isfinite(ang.y)) return -1;
    const float to = std::atan2(at.y - from.y, at.x - from.x) * 57.29578f;
    return std::fabs(game::wrap180(to - ang.y));
}

void count() {
    static double next = 0;
    if (now() < next) return;
    next = now() + .5;
    p_sounds.set("%ld heavy charges, %ld lunges heard; %ld sound events", g_holds, g_lunges,
                 game::sounds::counts().decoded);
}

void heard(const game::sounds::Sound& s) {
    (void)g_hashed;
    if (!g_first++) GK_INFO("[melee] sound events arrive (first from entity %d)", s.entity);
    count();
    const Named* n = nullptr;
    for (const Named& k : g_sounds) if (k.hash == s.hash) n = &k;
    if (!n || s.entity < 0) return;
    const game::World& w = game::world::for_command();
    const game::Hero* h = nullptr;
    for (int i = 0; i < w.heroes; ++i)
        if (game::hits::index_of(w.hero[i].handle) == s.entity) h = &w.hero[i];
    if (!h || !w.local.valid) return;
    const float d = distance(h->origin, w.local.origin);
    const bool hold = n == &g_sounds[0];
    if (hold) ++g_holds;
    else ++g_lunges;
    if (d > kRange) return;
    Heard& e = g_heard[s.entity & 63];
    if (e.entity != s.entity) e = {s.entity, 0};
    char after[48] = "";
    if (hold) e.hold = s.time;
    else if (e.hold > 0 && s.time - e.hold < 2) snprintf(after, sizeof after, ", %.3f s after its charge", s.time - e.hold);
    const float off = facing_off(h->handle, h->origin, w.local.origin);
    char facing[32] = "facing unread";
    if (off >= 0) snprintf(facing, sizeof facing, "facing %.0f deg off you", off);
    GK_INFO("[melee] %s %s (#%d, %s) at clock %.4f, %.1f m away, %s%s", h->name, n->what, s.entity,
            h->enemy ? "enemy" : "teammate", w.clock, d / 39.37f, facing, after);
    p_last.set("%s %s, %.1f m, %s%s", h->name, n->what, d / 39.37f, facing, after);
}
GK_SUBSCRIBE(game::sounds::on_sound, heard, 0);

} // namespace
} // namespace gk::parry
