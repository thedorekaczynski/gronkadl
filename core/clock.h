// core/clock.h - time from the performance counter.
//
// GetTickCount64 ticks every 15.6 ms: animations stepped by it stutter. Every
// clock in the program reads this one.
#pragma once
#include <cstdint>

namespace gk {
double now();          // seconds since an arbitrary start, sub-microsecond
uint64_t now_ms();     // milliseconds, same origin
} // namespace gk
