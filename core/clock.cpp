#include "core/clock.h"
#include <windows.h>
#include <atomic>

namespace gk {
namespace {
struct Counter {
    double inv = 0, freq = 0; int64_t origin = 0;
    Counter() {
        LARGE_INTEGER f{}, t{};
        QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t);
        inv = 1.0 / (double)f.QuadPart; freq = (double)f.QuadPart; origin = t.QuadPart;
    }
};
const Counter& counter() { static Counter c; return c; }
// Counter ticks added by advance().
std::atomic<int64_t> g_skipped{0};
} // namespace

double now() {
    LARGE_INTEGER t{}; QueryPerformanceCounter(&t);
    return (double)(t.QuadPart + g_skipped.load(std::memory_order_relaxed) - counter().origin) * counter().inv;
}
uint64_t now_ms() { return (uint64_t)(now() * 1000.0); }

void advance(double seconds) {
    if (seconds > 0 && seconds < 1e6) g_skipped.fetch_add((int64_t)(seconds * counter().freq), std::memory_order_relaxed);
}
} // namespace gk
