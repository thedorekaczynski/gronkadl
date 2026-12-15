#include "core/clock.h"
#include <windows.h>

namespace gk {
namespace {
struct Counter {
    double inv = 0; int64_t origin = 0;
    Counter() {
        LARGE_INTEGER f{}, t{};
        QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t);
        inv = 1.0 / (double)f.QuadPart; origin = t.QuadPart;
    }
};
const Counter& counter() { static Counter c; return c; }
} // namespace

double now() {
    LARGE_INTEGER t{}; QueryPerformanceCounter(&t);
    return (double)(t.QuadPart - counter().origin) * counter().inv;
}
uint64_t now_ms() { return (uint64_t)(now() * 1000.0); }
} // namespace gk
