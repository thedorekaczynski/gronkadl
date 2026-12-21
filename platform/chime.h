// platform/chime.h - a short, soft two-note chime for alerts, made here (no
// sound file) and played on the default output device without waiting.
//
// The tone: two sine notes a fifth apart (E6, then B6 75 ms later), each
// with a 5 ms rise and an exponential fade, 0.45 s in all, at `volume`
// times a quiet ceiling (never above -18 dBFS at volume 1, about -21 in
// practice), so even full volume is well below the game's own sounds.
#pragma once
#include <cstdint>
#include <vector>

namespace gk::chime {

// The chime as a 16-bit mono 48 kHz WAV file, peak at `volume` (0..1) of
// the quiet maximum. For tests and for play().
std::vector<uint8_t> wav(float volume);

// Plays it, cutting off one still playing. Any thread.
void play(float volume);

// Stops a chime still playing and frees it. Call before unloading.
void stop();

} // namespace gk::chime
