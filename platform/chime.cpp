#include "platform/chime.h"
#include <windows.h>
#include <mmsystem.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

namespace gk::chime {
namespace {

constexpr int kRate = 48000;
constexpr float kSeconds = .45f;
constexpr float kPeak = .126f;   // -18 dBFS
constexpr float kPi = 3.14159265f;

void put32(std::vector<uint8_t>& v, uint32_t x) { for (int i = 0; i < 4; ++i) v.push_back((uint8_t)(x >> (8 * i))); }
void put16(std::vector<uint8_t>& v, uint16_t x) { v.push_back((uint8_t)x); v.push_back((uint8_t)(x >> 8)); }
void tag(std::vector<uint8_t>& v, const char* t) { v.insert(v.end(), t, t + 4); }

// One note from `start` seconds: a 5 ms rise, then a fade with time constant `tau`.
float note(float t, float start, float hz, float tau) {
    const float s = t - start;
    if (s < 0) return 0;
    const float rise = std::min(1.f, s / .005f);
    return rise * std::exp(-s / tau) * std::sin(2 * kPi * hz * s);
}

std::mutex g_lock;
std::vector<uint8_t> g_playing;   // PlaySound reads it while it plays
// Destroyed before g_playing (the reverse of construction): a chime still
// playing when the DLL unloads stops before its buffer goes. stop() at
// shutdown has usually done it already.
struct Stop {
    ~Stop() {
        if (!g_playing.empty()) PlaySoundW(nullptr, nullptr, 0);
    }
} g_stop;

} // namespace

std::vector<uint8_t> wav(float volume) {
    volume = std::clamp(std::isfinite(volume) ? volume : 0.f, 0.f, 1.f);
    const int n = (int)(kRate * kSeconds);
    std::vector<uint8_t> v;
    v.reserve(44 + n * 2);
    tag(v, "RIFF"); put32(v, 36 + n * 2); tag(v, "WAVE");
    tag(v, "fmt "); put32(v, 16); put16(v, 1); put16(v, 1); put32(v, kRate); put32(v, kRate * 2); put16(v, 2); put16(v, 16);
    tag(v, "data"); put32(v, n * 2);
    for (int i = 0; i < n; ++i) {
        const float t = (float)i / kRate;
        // Two halves: together they never pass the peak.
        float x = .5f * note(t, 0, 1318.5f, .09f) + .5f * note(t, .075f, 1975.5f, .12f);
        // The last 20 ms fade to nothing, so the end never clicks.
        const float tail = std::min(1.f, (kSeconds - t) / .02f);
        x *= tail * kPeak * volume;
        const int s = (int)std::lround(std::clamp(x, -1.f, 1.f) * 32767);
        put16(v, (uint16_t)(int16_t)s);
    }
    return v;
}

void play(float volume) {
    if (!(volume > 0)) return;
    std::lock_guard<std::mutex> l(g_lock);
    // Stop any chime still playing before its buffer is replaced.
    PlaySoundW(nullptr, nullptr, 0);
    g_playing = wav(volume);
    PlaySoundW(reinterpret_cast<LPCWSTR>(g_playing.data()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

void stop() {
    std::lock_guard<std::mutex> l(g_lock);
    if (g_playing.empty()) return;
    PlaySoundW(nullptr, nullptr, 0);
    g_playing.clear();
    g_playing.shrink_to_fit();
}

} // namespace gk::chime
