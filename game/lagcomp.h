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
// Every number comes from the match's own server.dll (game/server), so this
// is known only when this process hosts the match; elsewhere it says so.
// Any thread.
#pragma once

namespace gk::game::lagcomp {

struct Rules {
    bool known = false;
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

// The most ticks a command's tick may be moved back and still be what the
// server rewinds to, keeping `margin` ticks off the window's edge for the
// ticks between this command and the server running it. 0 when not known.
int deepest(const Rules& r, int margin = 2);

// The tick the server puts the others back to for a command saying `tick`.
int target(const Rules& r, int tick);

} // namespace gk::game::lagcomp
