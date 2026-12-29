// features/parry/light.cpp - the light melee cues (light.h) as the game
// sends them: each enemy hero's predicted modifier mask, read every command
// auto parry runs, and the light's swing particle as it is created. Writes
// the [melee] lines and the probe; auto parry (parry.cpp) takes the lights
// under way from here.
#include "features/parry/light.h"
#include "core/clock.h"
#include "core/log.h"
#include "features/parry/heard.h"
#include "features/parry/melee_data.generated.h"
#include "game/entities.h"
#include "game/hits.h"
#include "game/net.h"
#include "game/particles.h"
#include "game/world.h"
#include "platform/events.h"
#include "platform/probe.h"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstring>

namespace gk::parry::light {
namespace {

// The swing particle's field in every hero's melee block.
constexpr const char* kSwingField = "m_mapAttacks.EAttackType_Light.m_MeleeSwingParticle";
constexpr float kLogRange = 1400;   // the swing sound's own reach: past it, no line

SRWLOCK g_lock = SRWLOCK_INIT;
Book g_book;
std::atomic<float> g_rtt{0}, g_tick{1.f / 64};
std::atomic<long> g_presses{0}, g_by_mask{0}, g_by_particle{0}, g_alone{0}, g_heavies{0}, g_from_swing{0};
Probe p_light{"Parry", "Light melee"};

void say() {
    static double next = 0;
    const double t = now();
    if (t < next) return;
    next = t + .5;
    p_light.set("%ld presses seen; light swings: %ld by the locks, %ld by the particle, %ld with no press seen; "
                "%ld heavy charges; parried from the swing %ld",
                g_presses.load(), g_by_mask.load(), g_by_particle.load(), g_alone.load(), g_heavies.load(),
                g_from_swing.load());
}

void where(const game::Hero& h, const game::World& w, char* out, size_t n) {
    const float off = facing_off(h.handle, h.origin, w.local.origin);
    const float m = distance(h.origin, w.local.origin) / 39.37f;
    if (off >= 0) snprintf(out, n, "%.1f m away, facing %.0f deg off you", m, off);
    else snprintf(out, n, "%.1f m away, facing unread", m);
}

void reset(const char*) {
    AcquireSRWLockExclusive(&g_lock);
    g_book = {};
    ReleaseSRWLockExclusive(&g_lock);
}
GK_SUBSCRIBE(ev::session_reset, reset, 0);

// The game's main thread, as each particle is created.
void on_particle(const game::particles::Particle& p) {
    bool swing = false;
    for (int i = 0; p.first && i < p.named && !swing; ++i) swing = !strcmp(p.first[i].field, kSwingField);
    if (!swing) return;
    const int entity = p.entity >= 0 ? p.entity : p.point_entity(0);
    if (entity < 0) return;
    const game::World& w = game::world::for_command();
    if (!w.local.valid) return;
    const game::Hero* h = nullptr;
    for (int i = 0; i < w.heroes; ++i)
        if (game::hits::index_of(w.hero[i].handle) == entity) h = &w.hero[i];
    if (!h || !h->enemy) return;
    Light l{};
    // It came with a snapshot newer than the newest command's client tick.
    const auto clk = game::net::clock();
    const int tick_seen = clk.known && clk.tick > 0 ? clk.tick + 1 : 0;
    AcquireSRWLockExclusive(&g_lock);
    const Cue c =
        g_book.particle(h->handle, p.time, melee_data::kLightMaxHold, g_rtt.load(), g_tick.load(), tick_seen);
    g_book.last(h->handle, l);
    ReleaseSRWLockExclusive(&g_lock);
    if (c != Cue::Swing) return;
    ++g_by_particle;
    if (!(l.press > 0)) ++g_alone;
    say();
    if (distance(h->origin, w.local.origin) > kLogRange) return;
    char at[64];
    where(*h, w, at, sizeof at);
    if (l.press > 0)
        GK_INFO("[melee] %s light swing, %.0f ticks after its press (particle), %s", h->name,
                (l.swing - l.press) / g_tick.load(), at);
    else
        GK_INFO("[melee] %s light swing with no press seen (particle), %s", h->name, at);
}
GK_SUBSCRIBE(game::particles::on_create, on_particle, 0);

} // namespace

void poll(const game::World& w, double t, float rtt, float tick, int client_tick) {
    if (rtt >= 0 && rtt < 1) g_rtt = rtt;
    if (tick > 0 && tick < 1) g_tick = tick;
    for (int k = 0; k < w.heroes; ++k) {
        const game::Hero& h = w.hero[k];
        if (!h.enemy || !h.handle || h.handle == w.local.pawn) continue;
        Read r;
        if (h.alive && !h.dormant)
            if (const uintptr_t pawn = game::ents::from_handle(h.handle)) {
                game::modifiers::States s;
                if (game::modifiers::predicted(pawn, s)) r = classify(s);
            }
        Light l{};
        AcquireSRWLockExclusive(&g_lock);
        const Cue c = g_book.read(h.handle, r, t, melee_data::kLightMaxHold, tick, client_tick);
        if (c != Cue::None) g_book.last(h.handle, l);
        ReleaseSRWLockExclusive(&g_lock);
        if (c == Cue::None) continue;
        if (c == Cue::Press) ++g_presses;
        else if (c == Cue::Swing) ++g_by_mask;
        else ++g_heavies;
        say();
        if (distance(h.origin, w.local.origin) > kLogRange) continue;
        char at[64];
        where(h, w, at, sizeof at);
        if (c == Cue::Press) GK_INFO("[melee] %s melee press, %s", h.name, at);
        else if (c == Cue::Swing)
            GK_INFO("[melee] %s light swing, %.0f ticks after its press (locks), %s", h.name, (l.swing - l.press) / tick,
                    at);
        else if (l.press > 0)
            GK_INFO("[melee] %s heavy charge, %.0f ticks after its press", h.name, (l.heavy - l.press) / tick);
        else GK_INFO("[melee] %s heavy charge with no press seen", h.name);
    }
}

int lights(Light* out, int max, double t) {
    AcquireSRWLockShared(&g_lock);
    const int n = g_book.open(out, max, t, 1);
    ReleaseSRWLockShared(&g_lock);
    return n;
}

bool last(uint32_t handle, Light& out) {
    AcquireSRWLockShared(&g_lock);
    const bool found = g_book.last(handle, out);
    ReleaseSRWLockShared(&g_lock);
    return found;
}

void finish(uint32_t handle, double at) {
    AcquireSRWLockExclusive(&g_lock);
    g_book.finish(handle, at);
    ReleaseSRWLockExclusive(&g_lock);
}

void pressed(const Light& l) {
    AcquireSRWLockExclusive(&g_lock);
    g_book.mark_pressed(l.handle, l.key());
    ReleaseSRWLockExclusive(&g_lock);
    ++g_from_swing;
    say();
}

} // namespace gk::parry::light
