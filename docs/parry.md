# Parry

How the game runs melee and the parry, what auto parry reads, and how it
decides. Everything here is read from the installed `client.dll` and
`server.dll`, their schemas and the game's VData; what the code doesn't
show is listed at the end.

## What the client is sent

Every hero's melee is one ability class, `CCitadel_Ability_HoldMelee`; the
hero's VData (`CAbilityHoldMelee_VData`) sets its attacks. The client
registers every field of it under the network group
`LocalPlayerOwnerAndObserversExclusive`, and the same for
`CCitadel_Ability_Melee_Base`. So the client knows the state of its own melee
only: another player's charge, dash and attack never reach it. The parry's
fields (`CCitadel_Ability_MeleeParry`) carry no such group and reach
everyone.

In the local sandbox, the listen server runs in the client process.
Auto parry reads each melee's state from the server entities
(`game/server`, `game/melee`).

In [remote matches](architecture.md#remote-matches), the client has no
direct access to those entities. Every client receives two sound events
from the attacker (`game/sounds`):
`Player.Melee.Hold.Shared` when a charge passes the light attack's hold
time and turns heavy, and `Player.Melee.Dash.Ground` (or `.Air`) when the
heavy lunge starts, 0.35 s later (the 0.55 s heavy hold less the 0.2 s a
light can be held). Auto parry keeps both per enemy pawn. A parry sound
goes to the log only. The charge can warn of immediate contact. If the expected launch
time passes without a dash sound, the prediction expires. A later dash
sound starts its own clock.

## Predicting a heavy

Both paths use the same movement curves and overlap tests. The sound path
steps from the attacker snapshot through the command's round trip. It
accounts for half a round trip of lead on the local position. Both heroes
keep moving during the charge. With the server's entities, our own path
steps through the game's movement (`features/combat/forecast`): a jump
arcs under gravity and stops on the floor it left. The sound path projects
our current velocity, climb or descent included, to the strike.

The attacker's facing is the view angles of the command its server pawn
is running, the angles the server aims the strike's sphere and cone by.
They have no schema field and aren't networked; they are found by the
shape of the code that turns them into the melee's forward vector. The
eye angles stand in only when that code isn't found: they differ by the
third-person camera's offset, about a degree.

- Ground travel follows the horizontal heading. It turns toward the
  observed view at up to 700 degrees per second times the turn curve.
- Air travel uses its own speed curve and a fixed launch direction. The
  vertical speed multiplier falls from 1 at 20 degrees down to 0.1 at
  45 degrees up. The server supplies the launch direction locally. With
  only a sound, the facing sampled at launch approximates it.
- Travel is multiplied by 1 plus the sum of the attacker's item
  `MeleeDistanceScale` percentages. At base speed a full ground dash
  covers about 268 units and a level air dash about 250 units. The
  strike has its own range after movement stops.

The prediction follows observed aim. It is recomputed each command so a
turn can change the decision. The sound path leads predicted contact by
half the spare parry time, bounded by two ticks and 0.1 s. The generated
curves, lengths and trace widths are checked by `tools/melee_data.py --check`.

Auto parry reads the ability's cooldown, including reductions such as
Rebuttal. Light attacks have no advance sound cue, so they require
direct melee state.

## How the server runs a melee

The melee is a state machine (`EMeleeHold_AttackState`), its state in
`m_eCurrentAttackState` and the attack in `m_eCurrentAttackType`
(`EMeleeHold_AttackType`: Light, Heavy, HeavyAir, Slide):

1. **Charging** while the button is held. Released before
   `m_flLightAttackMaxHoldTime`, it's a light attack. Held for
   `m_flHeavyAttackRequiredHoldTime`, divided by a charge-speed modifier, it
   becomes heavy: HeavyAir with no ground under the hero, Slide while
   sliding.
2. **Dashing** (ground, air or slide). The attack triggers when the ability's
   time less `m_flStateStartTime` is past a float in the attack's
   `AttackData_t`: its movement curve's domain end, 0.3 s for the light
   attack and 0.4 s for heavy, heavy air and slide in `citadel_hold_melee`.
   An attack with `m_bWaitForGroundToTrigger` waits for the ground first. It
   triggers earlier on contact: after `m_flMinDashTime` since
   `m_flDashStartTime`, with an enemy within `m_flCollisionDistance` (50).
3. **Attacking**. The trigger collects the victims in front of the attacker
   (`MeleeAttackLength` 5 m, `MeleeHalfAngle` 30 degrees) and queues each as
   a pending hit: a 0x40-byte record on the ability with the deadline at +0,
   the victim's handle at +4 and the `AttackData_t` at +8.

### Who can be hit

The server runs the same pair of shape queries for contact and victim
selection. The origin is the attacker's collision centre. For normal melee
the axis follows the view, including pitch. With length L, both shapes must
overlap the victim, possibly at different points.

- A sphere of radius L limits distance in all three dimensions.
- A 16-sided frustum extends from the origin to L along the axis. Its
  starting radius is the attack's `m_flTraceConeHalfWidth` (default 48
  units). Its final radius is L times the tangent of `MeleeHalfAngle`.

Contact uses L = 50 units, giving an end radius of 28.9 units. The base
strike uses L = 196.85 units, giving an end radius of 113.7 units.
For a level swing at a stationary 32 by 32 by 72 unit hull directly
ahead at the same height, contact starts at 66 units between centres.
At 67 units the dash can continue. A target overhead can miss the
frustum even within the distance limit.

The predictor tests the nearest point of the collision box against the
sphere and uses separating axes for the box and frustum. A predicted hit
also requires clear traces along the travel and strike. A hit already
queued on the local pawn takes priority over prediction.

A pending hit's deadline is the trigger plus a delay the server sets per
victim: none when the attack can't be parried (`m_bCanBeParried` off), and
otherwise at most `citadel_melee_hit_delay_max_time` (0.16 s). The function
that computes it logs "Melee lagcomp was clamped due to excess latency" when
that cap applies. Auto parry takes the cap as the latest the hit can land.

Each tick, before any damage is dealt, the server tries each pending
victim's parry. A parry up at any tick before the deadline blocks the hit.

The ability's time is its own clock: the globals' current time less the game
rules' `m_nTotalPausedTicks` times the tick interval, held at
`m_nPauseStartTick` while the game is paused.

## The parry

`citadel_ability_melee_parry` sits in the Innate 3 slot. The game's
"Parry/Drop Urn" key sends `+in_ability_held`, the `IN_ABILITY_HELD` button
(1 << 42). In its VData the parry lasts `m_flActiveTime` (0.75 s) from the
press and its cooldown is 4.5 s. A started parry sets `m_flParryStartTime`.

## What auto parry does

Each command, on the game thread (`features/parry`):

1. For every enemy hero within reach of a dash, read its melee from the
   server (`game/melee`): the state, the times, the attack's `AttackData_t`
   (from the VData's `m_mapAttacks` by attack type) and the queued hits.
2. Judge each (`features/combat/incoming`):
   - a hit queued on us is **sure**, landing at its deadline;
   - for a dash, predict contact or timeout along both paths and check
     both shapes at the trigger. A dash that requires landing can wait
     for the ground. Damage follows within the configured delay limit.
   - a charge alone can still be cancelled.
   - for Puddle Punch, check the windup and attack states and the cylinder
     where the punch comes out (`Radius`, `PunchHalfHeight`).
3. Decide (`features/parry/logic`). The parry must cover the hit window.
   For predicted server dashes, keep checking until two ticks before
   contact or timeout. Skip attacks that cannot be parried, are already
   covered, or arrive during cooldown.
4. Press once. A press while the parry is up starts it again (the parry's
   start sets `m_flParryStartTime` and `m_flParryActiveTime` anew), and the
   client sees a press only a round trip after it is sent. So a heavy heard
   by its sounds is pressed for once, and after any press, Counterspell's
   included, no other goes out until its parry would be over: its active
   time plus a round trip and four ticks (at least 0.12 s).
   Before a press the game's own cast check is asked: stunned, silenced or
   parry disabled, no press goes out. When it can't be asked, timing
   decides alone. The command after a press can carry that key's release
   edge from the press itself; with no hold and no subtick step for the
   key, it isn't counted as the player's input.

Every value above that a game update can change is found by name (schema
fields, enumerators, the convar) or by the shape of the code that uses it
(`docs/architecture.md`, "Finding things in the game"), and `gk_tests` runs
each search against the installed `server.dll`.

## Counterspell and the cooldown display

The optional [Counterspell check](dodge.md#counterspell) runs alongside
melee parry. [Knockdown](dodge.md#knockdown) uses the countdown on your
hero, so it can work without seeing the enemy's cast. The candidate list records the effects that still need
individual confirmation. Owning the item alone does not establish
whether it can be used or what part of an effect it blocks.

Under Visuals / Players / ESP, Parry cooldown uses the observed end time.
The light blue label disappears on readiness, death, dormancy or missing
timing data. An early cooldown reset removes the label.

## What the code doesn't show

- Whether a parry stops Puddle Punch. The setting says so on its page.
- The order of Puddle Punch's portal telegraphs, so only its windup and
  attack are acted on.
- Whether the victim collision box exactly matches the physics shapes.
  Centre traces approximate cover. Future steering, terrain,
  slows and collisions with other victims can change a prediction.
- That the server's entity table is laid out as the client's (the same
  chunk table) is checked at run time, not proven: the server's identity at
  the local pawn's index must carry the client's handle before anything is
  read.
