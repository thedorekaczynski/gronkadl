#include "platform/binds.h"
#include <algorithm>
#include <atomic>
#include <windows.h>

namespace gk::binds {
namespace {
Bind g_binds[kMax];
int g_n = 0;
std::atomic<uint64_t> g_revision{0};
SRWLOCK g_lock = SRWLOCK_INIT;
} // namespace

std::optional<Bind> find(const cfg::Var* target) {
    std::optional<Bind> result;
    AcquireSRWLockShared(&g_lock);
    for (int i = 0; i < g_n; ++i)
        if (g_binds[i].target == target) { result = g_binds[i]; break; }
    ReleaseSRWLockShared(&g_lock);
    return result;
}

bool set(cfg::Var* target, int vk, Mode mode, double value) {
    if (!target || !target->bindable()) return false;
    const bool is_switch = target->type() == cfg::Type::Bool;
    AcquireSRWLockExclusive(&g_lock);
    int at = -1;
    for (int i = 0; i < g_n; ++i) if (g_binds[i].target == target) at = i;
    // The same key and mode with a new value: the bind keeps its state, and
    // one that is on moves to the new value now.
    if (at >= 0 && !is_switch && vk && vk == g_binds[at].vk && mode == g_binds[at].mode) {
        Bind& b = g_binds[at];
        if (b.value != value) {
            b.value = value;
            if (target->bind_on()) target->bind_hold(true, value);
            ++g_revision;
        }
        ReleaseSRWLockExclusive(&g_lock);
        return true;
    }
    // A switch's Toggle has changed what is saved and stays; anything else
    // the old bind was doing ends with it.
    if (at >= 0 && (!is_switch || g_binds[at].mode == Mode::Hold)) target->bind_hold(false, 0);
    bool ok = true;
    if (vk == 0) {
        if (at >= 0) {
            g_binds[at] = g_binds[--g_n];
        }
    } else if (at >= 0) {
        g_binds[at] = Bind{target, vk, mode, value};
    } else if (g_n < kMax) {
        g_binds[g_n++] = Bind{target, vk, mode, value};
    } else {
        ok = false;
    }
    if (ok && (vk || at >= 0)) ++g_revision;
    ReleaseSRWLockExclusive(&g_lock);
    return ok;
}

Snapshot all() {
    Snapshot copy;
    AcquireSRWLockShared(&g_lock);
    copy.count = g_n;
    std::copy_n(g_binds, g_n, copy.entries);
    ReleaseSRWLockShared(&g_lock);
    return copy;
}

uint64_t revision() { return g_revision.load(); }
void clear() {
    AcquireSRWLockExclusive(&g_lock);
    for (int i = 0; i < g_n; ++i) {
        step(g_binds[i], false, false);
        if (g_binds[i].target->type() != cfg::Type::Bool) g_binds[i].target->bind_hold(false, 0);
    }
    if (g_n) ++g_revision;
    g_n = 0;
    ReleaseSRWLockExclusive(&g_lock);
}

void step(Bind& b, bool pressed, bool allowed) {
    if (!pressed) b.wait_release = false;
    else if (!allowed) b.wait_release = true;
    const bool down = pressed && allowed && !b.wait_release;
    if (down == b.down) return;
    b.down = down;
    if (b.mode == Mode::Toggle) {
        if (down) b.target->bind_toggle(b.value);
    } else {
        b.target->bind_hold(down, b.value);
    }
}

void tick(bool suppressed, Allowed allowed, Pressed pressed) {
    AcquireSRWLockExclusive(&g_lock);
    for (int i = 0; i < g_n; ++i) {
        Bind& b = g_binds[i];
        const bool down = pressed ? pressed(b.vk) : (GetAsyncKeyState(b.vk) & 0x8000) != 0;
        step(b, down, !suppressed && (!allowed || allowed(b.target->path())));
    }
    ReleaseSRWLockExclusive(&g_lock);
}

const char* mode_name(Mode m) { return m == Mode::Hold ? "Hold" : "Toggle"; }

} // namespace gk::binds
