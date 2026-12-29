#include "game/view.h"
#include "game/engine.h"
#include "game/entities.h"
#include "game/fields.h"
#include "game/layout.h"
#include "core/clock.h"
#include "core/log.h"
#include "core/mem.h"
#include "platform/probe.h"
#include <atomic>
#include <cmath>
#include <cstring>

namespace gk::game::view {
namespace {
// Loose on purpose: the render matrix and the networked eye angles are not
// sampled together, and in third person the camera sits off the pawn. A shadow
// view or a previous-frame copy is wrong by far more.
constexpr float kAgreeDeg = 25.0f;

uintptr_t g_global = 0;            // &CViewRender* in client.dll
double g_next_sig = 0;
uintptr_t g_owner = 0;             // the CViewRender the member belongs to
int g_member = -1;                 // offset of the matrix in it, -1 unknown
bool g_verified = false, g_swept = false;
double g_next_sweep = 0;
int g_bad = 0;
std::atomic<uintptr_t> g_addr{0};  // owner + member once resolved: any thread reads through it
std::atomic<uint64_t> g_screen{0}; // packed w, h
State g_state = State::None;
Probe p_view{"Game", "View matrix"};

bool read_matrix(uintptr_t at, Matrix& m) { return mem::read(at, m.m, sizeof m.m); }

bool eye_angles(uintptr_t pawn, float& pitch, float& yaw) {
    if (pawn < 0x10000) return false;
    float eye[3];
    if (!mem::read(pawn + fields::pawn::eye_angles, eye, sizeof eye)) return false;
    if (!std::isfinite(eye[0]) || !std::isfinite(eye[1])) return false;
    pitch = eye[0]; yaw = eye[1];
    return true;
}

// The member offset, latched on every path that returns one.
int locate(uintptr_t owner, uintptr_t pawn) {
    if (g_member >= 0 && (g_verified || g_swept)) return g_member;
    const int pinned = layout::kActiveView + layout::kScreenMatrix;
    Matrix m;
    const bool shaped = read_matrix(owner + pinned, m) && plausible(m, screen());
    float pitch = 0, yaw = 0;
    if (!eye_angles(pawn, pitch, yaw)) {
        // Nothing to check against yet: the pinned block, provisionally.
        if (shaped) g_member = pinned;
        return shaped ? pinned : -1;
    }
    if (shaped && forward_error(m, pitch, yaw) < kAgreeDeg) {
        g_member = pinned;
        g_verified = true;
        return pinned;
    }
    // The pinned block disagrees with where the player looks: one sweep, rate
    // limited (2k guarded 64-byte reads).
    if (now() < g_next_sweep) return g_member;
    g_next_sweep = now() + 1;
    int best = -1;
    float best_err = kAgreeDeg;
    for (int off = 0; off + (int)sizeof m.m <= layout::kViewSweepBytes; off += 4) {
        if (!read_matrix(owner + off, m) || !plausible(m, screen())) continue;
        const float err = forward_error(m, pitch, yaw);
        if (err < best_err) { best_err = err; best = off; }
    }
    g_swept = true;
    if (best >= 0) {
        g_member = best;
        g_verified = true;
        GK_INFO("[view] matrix at view+0x%X (pinned said 0x%X), %.1f deg off the eye angles", best, pinned, best_err);
        return best;
    }
    if (shaped) {
        g_member = pinned;
        GK_WARN("[view] no block agrees with the eye angles; keeping the pinned view+0x%X unverified", pinned);
        return pinned;
    }
    GK_ERROR("[view] no matrix-shaped block in the view object: no projection");
    return -1;
}

void publish(uintptr_t addr, State s) {
    const uintptr_t was = g_addr.exchange(addr);
    const State before = g_state;
    g_state = s;
    if (was == addr && before == s) return;
    if (addr) p_view.set("view+0x%X, %s", g_member, s == State::Verified ? "checked against the eye angles" : "not checked yet");
    else p_view.set("searching");
}
} // namespace

void reset() {
    g_owner = 0; g_member = -1; g_verified = g_swept = false; g_next_sweep = 0; g_bad = 0;
    publish(0, State::None);
}

void tick(uintptr_t pawn) {
    if (!g_global) {
        if (now() < g_next_sig) return;
        g_next_sig = now() + 2;
        const mem::Module client = engine::client();
        if (!client) return;
        g_global = mem::rip(mem::scan(client, layout::kViewRenderSig), 3, 7);
        if (!g_global) { GK_ERROR("[view] the CViewRender signature found nothing in this build"); p_view.set("signature stale"); return; }
        GK_INFO("[view] CViewRender global at client+0x%llX", (unsigned long long)(g_global - client.base));
    }
    const uintptr_t owner = mem::rv<uintptr_t>(g_global);
    const bool typed = owner > 0x10000 && mem::rtti_name(owner) && strstr(mem::rtti_name(owner), "CViewRender");
    if (!typed) {
        // Null while the renderer is built or torn down; five misses to forget.
        if (g_addr.load() && ++g_bad >= 5) { GK_INFO("[view] CViewRender went away; resolving again"); reset(); }
        return;
    }
    if (owner != g_owner) { reset(); g_owner = owner; }
    const int member = locate(owner, pawn);
    if (member < 0) return;
    Matrix m;
    if (!read_matrix(owner + member, m) || !plausible(m, screen())) {
        if (++g_bad >= 5) { GK_INFO("[view] the matrix stopped looking like one; resolving again"); reset(); }
        return;
    }
    g_bad = 0;
    publish(owner + member, g_verified ? State::Verified : State::Provisional);
}

State state() { return g_state; }

bool matrix(Matrix& out) {
    const uintptr_t a = g_addr.load(std::memory_order_acquire);
    return a && read_matrix(a, out) && plausible(out, screen());
}

void set_screen(Screen s) {
    const uint64_t packed = (uint64_t)(uint32_t)std::lround(s.w) << 32 | (uint32_t)std::lround(s.h);
    g_screen.store(packed, std::memory_order_relaxed);
}
Screen screen() {
    const uint64_t p = g_screen.load(std::memory_order_relaxed);
    return {(float)(p >> 32), (float)(p & 0xFFFFFFFF)};
}

bool look(uint32_t handle, float& pitch, float& yaw) {
    return fields::pawn::eye_angles.usable() && eye_angles(ents::from_handle(handle), pitch, yaw);
}

} // namespace gk::game::view
