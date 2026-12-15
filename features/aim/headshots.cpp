#include "features/aim/headshots.h"
#include <windows.h>
#include <cmath>

namespace gk::aim {

namespace {
constexpr float kGain = .5f, kBand = 20, kFloor = 2, kCeil = 98, kWarmup = 5, kDecay = .94f;
} // namespace

float HeadshotLimit::chance(float ceiling) const {
    if (ceiling <= 0) return 0;
    if (ceiling >= 100) return 100;
    float p = ceiling;
    const float rate = achieved();
    if (rate >= 0 && shots_ >= kWarmup) p += kGain * (ceiling - rate);
    p = std::fmax(ceiling - kBand, std::fmin(ceiling + kBand, p));
    return std::fmax(kFloor, std::fmin(kCeil, p));
}

void HeadshotLimit::engage(bool active, uint32_t target, float ceiling, Random random) {
    if (!active) {
        active_ = decided_ = false;
        return;
    }
    const bool fresh = !active_ || !decided_ || target != target_;
    active_ = true;
    if (!fresh) return;
    target_ = target;
    const float p = chance(ceiling);
    head_ = p >= 100 || (p > 0 && (double)random() < (double)p * (4294967296.0 / 100.0));
    decided_ = true;
    observed_ = false;
}

void HeadshotLimit::observe(bool head) {
    if (!decided_ || observed_) return;
    observed_ = true;
    shots_ = shots_ * kDecay + 1;
    heads_ = heads_ * kDecay + (head ? 1.f : 0.f);
}

void HeadshotLimit::reset() { *this = {}; }

uint32_t HeadshotLimit::system_random() {
    static thread_local uint64_t s = 0;
    if (!s) {
        LARGE_INTEGER t{};
        QueryPerformanceCounter(&t);
        s = (uint64_t)t.QuadPart ^ ((uint64_t)GetCurrentThreadId() << 32);
        if (!s) s = 0x9E3779B97F4A7C15ull;
    }
    s ^= s >> 12;
    s ^= s << 25;
    s ^= s >> 27;
    return (uint32_t)((s * 2685821657736338717ull) >> 32);
}

} // namespace gk::aim
