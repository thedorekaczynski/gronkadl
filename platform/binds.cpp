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
        g_binds[at].vk = vk; g_binds[at].mode = mode; g_binds[at].down = false;
    } else if (g_n < kMax) {
        g_binds[g_n++] = Bind{target, vk, mode};
    } else {
        ok = false;
    }
    ReleaseSRWLockExclusive(&g_lock);
    return ok;
}

std::span<const Bind> all() { return {g_binds, (size_t)g_n}; }
void clear() { AcquireSRWLockExclusive(&g_lock); g_n = 0; ReleaseSRWLockExclusive(&g_lock); }

void tick(bool suppressed) {
    AcquireSRWLockExclusive(&g_lock);
    for (int i = 0; i < g_n; ++i) {
        Bind& b = g_binds[i];
        const bool down = !suppressed && (GetAsyncKeyState(b.vk) & 0x8000) != 0;
        if (down == b.down) continue;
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
    ReleaseSRWLockExclusive(&g_lock);
}

const char* mode_name(Mode m) { return m == Mode::Hold ? "Hold" : "Toggle"; }

} // namespace gk::binds
