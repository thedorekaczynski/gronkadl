#pragma once
// game/rules - the match's game rules (C_CitadelGameRules, reached through
// its C_CitadelGameRulesProxy entity), for what every client is sent of
// them: match phase, winner and pause times.
//
// Abilities and weapons keep their times on their own clock: the game's
// time less every tick the match spent paused (m_nTotalPausedTicks). A
// match that was paused for 45 s has its reload windows 45 s behind the
// pawn's simulation time, so a time compared with an ability's must have
// the pause taken off first.
#include <cstdint>

namespace gk::game::rules {

// Snapshotted with the scoreboard. Null phase means no reliable reading.
struct Match {
    const char* phase = nullptr;
    int winning_team = 0;  // 0 until a playing team has won
    int paused = -1;       // -1 when unavailable
};
Match match();

struct Pause {
    bool known = false;
    int total_ticks = 0;     // m_nTotalPausedTicks
    int start_tick = 0;      // m_nPauseStartTick
    bool paused = false;     // m_bGamePaused

    // Simulation time on the running ability clock. NaN while paused or
    // when the conversion is unknown. An unpaused match with no pauses
    // needs no tick length.
    float ability_time(float simulation, float interval) const;
    // The ability clock to compare an ability's times with, kept from one
    // reading to the next (`held`, 0 at first): ability_time when it reads;
    // `held` while paused (that clock stands still); `simulation` itself
    // when the pause count is unknown, which is right in a match never
    // paused. 0 when the simulation time is unknown. Pure.
    float clock(float simulation, float interval, float held) const;
};
// Any thread. Finds the proxy by walking the entities at most once a
// second while it isn't known.
Pause pause();

// Whole minutes of match time, as the server counts them for its rules that
// grow by the minute (the soul bag minimum): 0 before the pre-game wait,
// then the game's time less m_flGameStartTime, in whole minutes. `clock` is
// the ability clock (World::ability_clock); that the server's own count
// leaves paused time out the same way isn't shown. -1 when unknown. Any
// thread.
int minutes(float clock);
// The count itself, from the game state, the start time and the clock;
// `pregame` is EGameState_PreGameWait's value. Pure.
int whole_minutes(int state, int pregame, float start, float clock);

} // namespace gk::game::rules
