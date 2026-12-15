#include "platform/notice.h"
#include "core/clock.h"
#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace gk::notice {
namespace {

constexpr int kRing = 16;
constexpr double kMergeWindow = 3.0;   // seconds: a repeat inside this is folded in

SRWLOCK g_lock = SRWLOCK_INIT;
Item g_ring[kRing];
double g_posted[kRing];
int g_n = 0, g_head = 0;   // g_head: where the next one goes
uint32_t g_next_id = 1;

} // namespace

void post(Kind kind, const char* fmt, ...) {
    char text[sizeof(Item::text)];
    va_list va;
    va_start(va, fmt);
    vsnprintf(text, sizeof text, fmt, va);
    va_end(va);
    const double t = now();

    AcquireSRWLockExclusive(&g_lock);
    const int newest = (g_head + kRing - 1) % kRing;
    if (g_n > 0 && g_ring[newest].kind == kind && t - g_posted[newest] < kMergeWindow &&
        !strcmp(g_ring[newest].text, text)) {
        ++g_ring[newest].count;
        ++g_ring[newest].rev;
        g_posted[newest] = t;
    } else {
        Item& it = g_ring[g_head];
        it = {g_next_id++, 0, kind, 1, {}};
        memcpy(it.text, text, sizeof text);
        g_posted[g_head] = t;
        g_head = (g_head + 1) % kRing;
        if (g_n < kRing) ++g_n;
    }
    ReleaseSRWLockExclusive(&g_lock);
}

int recent(Item* out, int cap) {
    AcquireSRWLockShared(&g_lock);
    const int n = g_n < cap ? g_n : cap;
    for (int i = 0; i < n; ++i) out[i] = g_ring[(g_head + kRing - n + i) % kRing];
    ReleaseSRWLockShared(&g_lock);
    return n;
}

} // namespace gk::notice
