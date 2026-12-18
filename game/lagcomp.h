// game/lagcomp.h - the server's rewind, and how far back a command may ask
// it to go.
//
// When a shot is traced, the server (CLagCompensationManager) puts every
// other player back where it stood at a target time, traces, and puts them
// back. For a bullet, the target time is the shooter's command's:
//   1. the command's client_tick, as a whole tick;
//   2. used only while it lies within the window (Shapes::rewind_window,
//      200 ms) of the server's tick less the shooter's latency; past that,
//      the server's tick less latency is used instead;
//   3. no further back than sv_maxunlag (sv_maxunlag_player for a human
//      target when that is above 0), and not ahead of the server's tick;
//   4. each player is then put back to that time less one tick and less the
//      shooter's m_fLerpTime rounded to ticks.
// A bullet still flying is judged again each tick by the shooter's latest
// command, so a command that moves its tick back must keep it moved until
// its bullets land. A melee hit reads no command tick: its rewind is the
// latency, a tick, the attack's own ticks and the lerp, clamped by
// citadel_melee_hit_delay_max_time.
//
// When this process hosts the match, every number comes from its server
// (game/server). Elsewhere the same rules are rebuilt from what the client
// has (Rules::from_server false):
//   - the tick length and how far behind the server's tick a command's tick
//     is: the client's network clock (game/net), the ticks from a command's
//     client tick to the tick it runs on;
//   - the window: read from server.dll's code, which the game keeps loaded
//     for its own hideout and which is the same build as the match server;
//   - sv_maxunlag: the convar as this game has it;
//   - the lerp: the one a server in this process last kept for this client
//     (the hideout's: the same settings reach a match server), else worked
//     out the way the server works out m_fLerpTime from a client's settings
//     (lerp_from).
// Any thread.
#pragma once

namespace gk::game::lagcomp {

struct Rules {
    bool known = false;
    bool from_server = false; // read from the match's server; else rebuilt from the client
    float interval = 0;       // seconds a tick
    float window = 0;         // seconds either side of the server's tick less latency
    float max_unlag = 0;      // sv_maxunlag
    float lerp = 0;           // the server's m_fLerpTime for you
    int behind = 0;           // ticks the newest command is behind the server's tick
    const char* why = "";     // what is missing, when not known
};

// The rules now, `command_tick` being the tick the game just put in its
// command. Cheap: a few reads.
Rules rules(int command_tick);

// The server's m_fLerpTime for a client, as its code sets it from the
// client's settings: 0 when the client doesn't interpolate, else the
// interp ratio clamped to [min_ratio, max_ratio] over the update rate
// clamped to [min_rate, max_rate]. A setting the client doesn't send reads
// 0 there. Pure.
float lerp_from(bool interpolates, float ratio, float min_ratio, float max_ratio, float rate, float min_rate,
                float max_rate);

// The rules rebuilt from the client: `clock_lead` ticks from the newest
// command's client tick (`clock_tick`) to the tick it runs on. Pure.
Rules from_client(int command_tick, int clock_tick, int clock_lead, float interval, float window, float max_unlag,
                  float lerp);

// The most ticks a command's tick may be moved back and still be what the
// server rewinds to, keeping `margin` ticks off the window's edge for the
// ticks between this command and the server running it. 0 when not known.
int deepest(const Rules& r, int margin = 2);

// The tick the server puts the others back to for a command saying `tick`.
int target(const Rules& r, int tick);

} // namespace gk::game::lagcomp
