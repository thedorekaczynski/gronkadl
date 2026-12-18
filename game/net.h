#pragma once
// game/net - the network clock as this client sees it, in any match: the
// tick length, how many ticks after a command's client tick the server runs
// it, and how many commands are in flight (the round trip).
//
// Read from the client's own entities every command:
//   - the controller's m_nTickBase: the tick the command runs on. In
//     CreateMove it holds either the prediction (client tick + lead) or, in a
//     frame where a snapshot has just arrived and prediction hasn't run again,
//     the server's own value (the client tick itself);
//   - the pawn's CPlayer_MovementServices m_nLastCommandNumberProcessed: the
//     newest command the server ran. In the same two phases it is either
//     prediction's (one behind the newest) or the server's (the round trip,
//     in commands);
//   - the pawn's m_flSimulationTime over the tick base: the tick length, a
//     whole number of ticks a second.
// So each is taken as the most over the last half second: the prediction's
// lead and the server's count of commands in flight.
//
// Everything the client sees of others is a snapshot at most as new as the
// client tick, while the command being built acts `lead` ticks later. What
// the client sees is that much behind what the command will meet.
#include "core/base.h"
#include <cstdint>

namespace gk::game { struct Command; }

namespace gk::game::net {

struct Clock {
    bool known = false;
    float interval = 0;    // seconds a tick
    int tick = 0;          // the newest command's client tick
    int lead = 0;          // ticks from a command's client tick to the tick it runs on
    int in_flight = 0;     // commands sent and not yet run: the round trip in commands
    const char* why = "";  // what is missing, when not known
    float lead_s() const { return lead * interval; }
    float round_trip() const { return in_flight * interval; }
    int runs_at() const { return tick + lead; }   // the server tick the newest command runs on
};

// One command's readings. `tick_base`, `acked` and `sim` are 0 when unread.
struct Sample {
    double at = 0;          // now() when the command was built
    uint32_t number = 0;    // the command's number
    int tick = 0;           // its client tick
    int tick_base = 0;      // the controller's tick base then
    uint32_t acked = 0;     // the newest command number the pawn says ran
    float sim = 0;          // the local pawn's simulation time
};

// The clock from samples, oldest first; those older than `window` seconds
// before the newest are left out. Pure.
Clock from(const Sample* s, int n, double window = .5);

// The clock as of the newest command. Any thread.
Clock clock();
// Seconds a tick: the clock's, else the match server's; 0 when neither is
// known. Any thread.
float interval();

} // namespace gk::game::net
