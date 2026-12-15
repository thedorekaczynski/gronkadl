// platform/notice.h - short messages for the person playing: "Config saved",
// "Aim hit a fault and was switched off". The HUD shows them for a few seconds
// (features/hud/notices.cpp); the log is still where details go.
//
// post() may be called from any thread. A message the same as the newest one
// within a few seconds is not added again: the newest one's count goes up and
// its time restarts, so a repeat shows as "x3" instead of three cards.
#pragma once
#include <cstdint>

namespace gk::notice {

enum class Kind : uint8_t { Info, Good, Warn, Bad };

void post(Kind kind, const char* fmt, ...);

struct Item {
    uint32_t id;      // grows by one per new notice
    uint32_t rev;     // grows when a repeat restarts this one
    Kind kind;
    int count;        // 1, or how many times it was posted in a row
    char text[112];
};

// Copies up to `cap` of the newest notices, oldest first; returns how many.
int recent(Item* out, int cap);

} // namespace gk::notice
