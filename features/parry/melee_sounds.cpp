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
// its hold sound. "Player.Melee.Parry.Shared" is the parry's cast sound
// (citadel_ability_melee_parry's m_strCastSound): a parry started, blocked
// or not; a block plays "Player.Melee.Parry.Success.Shared".
// Enemies' charges and lunges are kept (heard.h) for auto parry. Damage
// reports on you have their own [melee] lines in parry.cpp.
#include "features/parry/heard.h"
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
#include <windows.h>
#include <cmath>
#include <iterator>
#include <utility>

namespace gk::parry {
namespace {

constexpr float kRange = 25 * 39.37f;   // 25 m: past any melee's reach (a heavy reaches about 12)

enum What { Charge, Lunge, AirLunge, Parried };
struct Named { const char* name; const char* what; uint32_t hash; };
Named g_sounds[] = {
    {"Player.Melee.Hold.Shared", "heavy charge", 0},
    {"Player.Melee.Dash.Ground", "lunge", 0},
    {"Player.Melee.Dash.Air", "air lunge", 0},
    {"Player.Melee.Parry.Shared", "parry", 0},
};
const bool g_hashed = [] {
    for (Named& n : g_sounds) n.hash = game::sounds::hash(n.name);
    return true;
}();

// Main thread writes, the game thread reads (heard()).
SRWLOCK g_lock = SRWLOCK_INIT;
HeardBook g_heard;
long g_holds = 0, g_lunges = 0, g_first = 0;
Probe p_sounds{"Parry", "Melee sounds"};
Probe p_last{"Parry", "Last melee sound"};

void count() {
    static double next = 0;
    if (now() < next) return;
    next = now() + .5;
    p_sounds.set("%ld heavy charges, %ld lunges heard; %ld sound events", g_holds, g_lunges,
                 game::sounds::counts().decoded);
}

void reset(const char*) {
    AcquireSRWLockExclusive(&g_lock);
    for (auto& h : g_heard.entries) h = {};
    ReleaseSRWLockExclusive(&g_lock);
}
GK_SUBSCRIBE(ev::session_reset, reset, 0);

void on_sound(const game::sounds::Sound& s) {
    (void)g_hashed;
    if (!g_first++) GK_INFO("[melee] sound events arrive (first from entity %d)", s.entity);
    count();
    int what = -1;
    for (int k = 0; k < (int)std::size(g_sounds); ++k) if (g_sounds[k].hash == s.hash) what = k;
    if (what < 0 || s.entity < 0) return;
    const game::World& w = game::world::for_command();
    if (!w.local.valid) return;
    const game::Hero* h = nullptr;
    for (int i = 0; i < w.heroes; ++i)
        if (game::hits::index_of(w.hero[i].handle) == s.entity) h = &w.hero[i];
    if (what == Parried) {
        // Which entity a parry's sound plays from isn't read from the game:
        // logged as heard.
        const bool you = game::hits::index_of(w.local.pawn) == s.entity;
        GK_INFO("[melee] parry sound from %s (#%d) at clock %.4f", you ? "you" : h ? h->name : "another entity", s.entity,
                w.clock);
        return;
    }
    if (!h || !h->alive || h->dormant) return;
    const float d = distance(h->origin, w.local.origin);
    const bool hold = what == Charge;
    if (hold) ++g_holds;
    else ++g_lunges;
    if (d > kRange) return;
    V3 view;
    const bool air = what == AirLunge;
    const bool known = view_angles(h->handle, view);
    char after[48] = "";
    if (h->enemy) {
        const V3 launch = air && known ? game::forward({view.x, view.y}) : V3{};
        AcquireSRWLockExclusive(&g_lock);
        const double start = g_heard.record(h->handle, s.time, hold, air, launch);
        ReleaseSRWLockExclusive(&g_lock);
        if (start > 0) snprintf(after, sizeof after, ", %.3f s after its charge", s.time - start);
    }
    const float off = facing_off(h->handle, h->origin, w.local.origin);
    char facing[32] = "facing unread";
    if (off >= 0) snprintf(facing, sizeof facing, "facing %.0f deg off you", off);
    GK_INFO("[melee] %s %s (#%d, %s) at clock %.4f, %.1f m away, %s%s", h->name, g_sounds[what].what, s.entity,
            h->enemy ? "enemy" : "teammate", w.clock, d / 39.37f, facing, after);
    p_last.set("%s %s, %.1f m, %s%s", h->name, g_sounds[what].what, d / 39.37f, facing, after);
}
GK_SUBSCRIBE(game::sounds::on_sound, on_sound, 0);

} // namespace

bool finish_swing(uint32_t handle, double time) {
    AcquireSRWLockExclusive(&g_lock);
    const bool matched = g_heard.landed(handle, time);
    ReleaseSRWLockExclusive(&g_lock);
    return matched;
}

int close_blocked(double at, double to_lunge, double span, uint32_t* out, int max) {
    AcquireSRWLockExclusive(&g_lock);
    const int n = g_heard.blocked(at, to_lunge, span, out, max);
    ReleaseSRWLockExclusive(&g_lock);
    return n;
}

int heard(Heard* out, int max, double within) {
    const double t = now();
    int n = 0;
    AcquireSRWLockShared(&g_lock);
    for (const Heard& e : g_heard.entries) {
        const double last = e.lunge > e.hold ? e.lunge : e.hold;
        if (!e.handle || !(last > 0) || t < last || t - last > within || n >= max) continue;
        out[n++] = e;
    }
    ReleaseSRWLockShared(&g_lock);
    for (int i = 1; i < n; ++i)
        for (int j = i; j > 0 && out[j].hold > out[j - 1].hold; --j) std::swap(out[j], out[j - 1]);
    return n;
}

bool view_angles(uint32_t handle, V3& out) {
    if (!game::fields::pawn::eye_angles.usable()) return false;
    const uintptr_t pawn = game::ents::from_handle(handle);
    if (!pawn) return false;
    return mem::read(pawn + game::fields::pawn::eye_angles, &out, sizeof out) &&
           std::isfinite(out.x) && std::isfinite(out.y);
}

float facing_off(uint32_t handle, V3 from, V3 at) {
    V3 ang;
    if (!view_angles(handle, ang)) return -1;
    const float to = std::atan2(at.y - from.y, at.x - from.x) * 57.29578f;
    return std::fabs(game::wrap180(to - ang.y));
}

} // namespace gk::parry
