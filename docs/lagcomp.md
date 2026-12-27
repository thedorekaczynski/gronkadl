# The server's rewind

When a player shoots, the server checks the shot against the other players
as the shooter saw them, not as they stand on the server now. It puts every
other player back where they stood at a target time, traces the shot, and
puts them back. This is `CLagCompensationManager` in `server.dll`. Below is
how it picks that time, read from its code, and what the client side does
with it (`game/lagcomp`, `features/combat/history`, `features/combat/backtrack`).

## A bullet

The target time comes from the shooter's command (`CBaseUserCmdPB`):

1. **The command's `client_tick`**, taken as a whole tick (fraction 0). The
   manager reads it from the controller's current command, or its last one
   when none is being run.
2. **The window.** The tick is used only while it lies within 200 ms of the
   server's tick less the shooter's latency. The test is
   `(int)(|command time - (now - latency)| * 1000) <= 200`, so anything past
   that falls back to the server's tick less latency. The 200 and the 1000
   are read from that test at runtime (`Shapes::rewind_window`).
3. **The clamp.** The time is moved forward to no more than `sv_maxunlag`
   (1 s) behind the server's tick, and back to no later than it. For a human
   target, `sv_maxunlag_player` takes the place of `sv_maxunlag` when it is
   above 0.
4. **Per player.** Each player is put back to that time less one tick, and
   less the shooter's `m_fLerpTime` rounded to ticks. `m_fLerpTime` must lie
   within 0..20 s or the rewind is skipped and logged, and the controller's
   `m_bLagCompensation` must be on.

A bullet in flight is traced a segment per tick (`CBulletSegmentLagCompensation`).
Each segment asks the manager again for the shooter's time, which comes from
the shooter's latest command. So the hit is judged against the others as the
shooter's client showed them when the bullet arrived, not when it was fired.

The command's `client_tick` can be moved back. While the moved tick stays in
the window, the server rewinds to it. To keep judging the bullet there, every
command until it lands must say its tick moved back by the same amount.

In a sandbox match (64 ticks a second, lerp 0) a command's tick runs 3 to 4
ticks behind the server's tick when it is built. That leaves about 7 ticks
(109 ms) to move back with 2 ticks to spare (`lagcomp::deepest`).

## Remote matches

With no server in this process, `lagcomp::rules` rebuilds the same rules
from the client (`Rules::from_server` false):

- **How far behind** the server's tick a command's tick is: the client's
  network clock (`game/net`). The controller's `m_nTickBase`, as the client
  predicts it, is the tick the command runs on; less the command's
  `client_tick`, that is `behind`. In the same CreateMove the field
  sometimes still holds the server's own value from a snapshot just
  received, so the most over the last half second is taken.
- **The window**: read from `server.dll`'s code, which the game keeps
  loaded for its hideout. The match server is the same build.
- **sv_maxunlag**: the convar as this game has it.
- **The lerp**: the `m_fLerpTime` a server in this process last kept for
  this client, since the same settings reach a match server; else worked out
  as the server's code does it (`lerp_from`): 0 when `cl_interpolate` is
  off (a user-info convar), else `cl_interp_ratio` clamped to
  `sv_client_min_interp_ratio`..`sv_client_max_interp_ratio` over
  `cl_updaterate` clamped to `sv_minupdaterate`..`sv_maxupdaterate`.

The latency the server subtracts is still not read. Leaving it out is the
cautious side: the window is centred on the server's tick less latency, so
a command's tick may in fact go further back than `deepest` allows.

## A melee hit

A melee attack (`CCitadel_Ability_HoldMelee`) reads no command tick. Its
hit waits a delay set from the victim's connection, not the attacker's:
the victim's latency (its network channel's Steam ping, in seconds), plus
a tick, plus a tick per command it has queued (one more against a
teammate), plus its lerp, clamped by `citadel_melee_hit_delay_max_time`.
A bot victim waits none. When the clamp applies the server logs
"Melee lagcomp was clamped due to excess latency". The hit is queued on the
ability (the pending-hit vector `game/server` finds).

## What the client keeps

`combat/history` records every other hero on each command, keyed by the tick
the game put in that command: feet, box and velocity, one second of them. The
server puts the others back to the command's tick less one. The client draws
them interpolated one to two ticks behind the newest it has. A record taken
while command tick T was built is therefore judged where it was drawn then,
when T is sent again, exactly as a shot fired at T would be.

`combat/backtrack` aims a shot `shift` ticks back at the record shown on
command tick (now + flight - shift). It does this only when the flight is no
longer than the shift, so the point is always a recorded one, never a
forecast. Its Hold then keeps the shift on every command until the bullet has
landed, plus four ticks.

## Checked in a match

- **The shift is honoured.** `tools/live.ps1 backtest` shot a moving bot
  drill target at where it was 6 to 8 ticks before, with the old chest at
  least 100 u from the new and no teleport in between. Shots that moved the
  tick back hit 4 of 4. The same shots without moving the tick hit 1 of 4.
- **The client against the server.** Developer / Probes / Game / Rewind
  history compares the client's positions with the server's own for the same
  ticks.

## Not known

- **Latency.** The latency the server subtracts isn't read. A local player's
  is a loopback's, and `deepest` keeps two ticks off the window's edge for it
  and for the ticks between the command and the server running it.
- **A teleport.** Whether the server rewinds across one is unproven (one
  test shot across the bot drill's teleport missed). So `history::continuous`
  turns down a record with a step past 40 u in one tick between it and now,
  and neither the backtrack nor its test shoots at one.
