#include "platform/binds.h"
#include <windows.h>

namespace gk::binds {
namespace {
Bind g_binds[kMax];
int g_n = 0;
SRWLOCK g_lock = SRWLOCK_INIT;
} // namespace

const Bind* find(const cfg::Var* target) {
    for (int i = 0; i < g_n; ++i) if (g_binds[i].target == target) return &g_binds[i];
    return nullptr;
}

bool set(cfg::Bool* target, int vk, Mode mode) {
    if (!target || (target->flags() & cfg::NoBind)) return false;
    AcquireSRWLockExclusive(&g_lock);
    int at = -1;
    for (int i = 0; i < g_n; ++i) if (g_binds[i].target == target) at = i;
    bool ok = true;
    if (vk == 0) {
        if (at >= 0) {
            if (g_binds[at].mode == Mode::Hold && g_binds[at].down) target->set(g_binds[at].before);
            g_binds[at] = g_binds[--g_n];
        }
    } else if (at >= 0) {
        if (g_binds[at].mode == Mode::Hold && g_binds[at].down) target->set(g_binds[at].before);
        g_binds[at] = Bind{target, vk, mode};
    } else if (g_n < kMax) {
        g_binds[g_n++] = Bind{target, vk, mode};
    } else {
        ok = false;
    }
    ReleaseSRWLockExclusive(&g_lock);
    return ok;
}

std::span<const Bind> all() { return {g_binds, (size_t)g_n}; }
void clear() {
    AcquireSRWLockExclusive(&g_lock);
    for (int i = 0; i < g_n; ++i) step(g_binds[i], false, false);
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
        if (down) b.target->toggle();
    } else if (down) {
        b.before = b.target->get();
        b.target->set(true);
    } else {
        b.target->set(b.before);
    }
}

void tick(bool suppressed, Allowed allowed) {
    AcquireSRWLockExclusive(&g_lock);
    for (int i = 0; i < g_n; ++i) {
        Bind& b = g_binds[i];
        step(b, (GetAsyncKeyState(b.vk) & 0x8000) != 0, !suppressed && (!allowed || allowed(b.target->path())));
    }
    ReleaseSRWLockExclusive(&g_lock);
}

const char* mode_name(Mode m) { return m == Mode::Hold ? "Hold" : "Toggle"; }

} // namespace gk::binds
