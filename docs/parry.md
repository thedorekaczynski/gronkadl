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
everyone, and so does every pawn's predicted modifier state mask, where a
melee press shows ([Light melee](#light-melee)).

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
uses the larger of command lead and estimated round trip to advance the
attacker snapshot. It adjusts the local position by half that lead. Both heroes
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
  strike has another 197 units of reach. A ground heavy launched from
  10.4 m away can therefore connect even at base travel distance.

The prediction follows observed aim. It is recomputed each command so a
turn can change the decision. The sound path leads predicted contact by
half the spare parry time, bounded by two ticks and 0.1 s. The generated
curves, lengths and trace widths are checked by `tools/melee_data.py --check`.
If the command would arrive after predicted contact, a confirmed lunge
can still warrant a press while a full tick fits inside the remaining
hit delay. A charge sound alone cannot use that extra time.

Auto parry reads the ability's cooldown, including reductions such as
Rebuttal. Light attacks have no advance sound cue: they are known by their
swing instead ([Light melee](#light-melee)).

## How the server runs a melee

The melee is a state machine (`EMeleeHold_AttackState`), its state in
`m_eCurrentAttackState` and the attack in `m_eCurrentAttackType`
(`EMeleeHold_AttackType`: Light, Heavy, HeavyAir, Slide):

1. **Charging** while the button is held. Released by
   `m_flLightAttackMaxHoldTime` (0.2 s: no VData sets it, so it is the
   value `CAbilityMeleeVData`'s constructor stores), it's a light attack,
   triggered on the release's own tick: a light has no dash. A release
   after that waits for the heavy. Held for
   `m_flHeavyAttackRequiredHoldTime`, divided by a charge-speed modifier, it
   becomes heavy: HeavyAir with no ground under the hero, Slide while
   sliding.
2. **Dashing** (ground, air or slide), the heavy's. The attack triggers when
   the ability's time less `m_flStateStartTime` is past its movement curve's
   domain end, 0.4 s for heavy, heavy air and slide in `citadel_hold_melee`.
   (`AttackData_t`'s `m_flAttackStateTime`, 0.3 s for every attack, is not
   a dash.) An attack with `m_bWaitForGroundToTrigger` waits for the ground
   first. It triggers earlier on contact: after `m_flMinDashTime` since
   `m_flDashStartTime`, with any unit it could hit within
   `m_flCollisionDistance` (50). That is the strike's own query at the
   shorter length, so any of the attacker's enemies counts, a hero or a
   trooper standing in front of you as much as you.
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

Each unit the two shapes share is kept when the attacker's ability may
target it (the game's unit filter: the other team, the unit types it
hits) and a trace from the attacker's eye reaches it. A melee keeps every
such unit, not only the nearest, so a body in front of you doesn't shield
you from a strike that reaches you too. It does end the dash early, and a
strike from there can fall short of you.

The predictor tests the nearest point of the collision box against the
sphere and uses separating axes for the box and frustum. Contact is
tested against your teammates and your troopers along the dash as well as
against you, each moving on at its last velocity. A heavy whose dash ends
on one of them, with its strike from there short of you, is left alone,
and the log names who took it. The neutral camps and summons aren't
modelled. A predicted hit also requires clear traces along the travel and
strike. A hit already queued on the local pawn takes priority over
prediction.

A pending hit's deadline is the trigger plus a delay the server sets per
victim from the victim's own connection: its latency (the network
channel's Steam ping, in seconds), a tick, its queued commands and its
interpolation, at most `citadel_melee_hit_delay_max_time` (0.16 s). A bot
victim gets none, and none when the attack can't be parried
(`m_bCanBeParried` off). The function that computes it logs "Melee lagcomp
was clamped due to excess latency" when that cap applies. Auto parry takes
the cap as the latest a heavy's hit can land.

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

## Light melee

A light is parried like a heavy: every hero's light keeps
`m_bCanBeParried` and `m_bParryStunsAttacker` on (the `AttackData_t`
constructor's values; no hero's melee VData changes them), and a parried
light stuns its attacker as a heavy does. In a remote match two cues reach
every client (`features/parry/light`):

- **The press.** On the server tick the melee button goes down, nine
  modifier states turn on together in the attacker pawn's
  `m_bvEnabledPredictedStateMask`: `AIR_JUMPS_DISABLED`, `DASH_DISABLED`,
  `BUSY_WITH_ACTION`, `SHOOTING_DISABLED`, `JUMP_DISABLED`,
  `MANTLE_DISABLED`, `AIM_FORWARD_WITH_PITCH`, `LADDER_DISABLE` and
  `IN_ABILITY_DISABLE_ZOOM`. The field has no network group, so every
  client gets it, and the client recomputes it only for the pawn it
  predicts, its own. In replays all nine rose together only at melee
  presses. A light's trigger turns the five movement locks off again; a
  heavy adds `MOVEMENT_INPUT_DISABLED` and `IS_IN_CHARGE_MELEE` 13 ticks
  after the press. A press reads as a rise of the nine after a read without
  them, so a hero coming into view mid-press gives none.
- **The swing.** On the trigger tick the server creates the light's swing
  particle (`m_mapAttacks.EAttackType_Light.m_MeleeSwingParticle`) for
  every player but the attacker, on the attacker's pawn. Its sound,
  `<Hero>.Melee.Swing`, comes about two ticks later, so it isn't used.

**The press is only noted.** Nothing before the release tells a light
from a heavy. A light triggers on its release, at most 0.2 s after the
press. A heavy shows its charge 13 ticks after the press, lunges 0.35 s
later and can be steered through its charge and dash, holding its contact
off to the dash's end. A parry raised at the press is spent before such a
heavy lands, and its 4.5 s cooldown leaves the attacks after it open. So
nothing is pressed for a press: a heavy is answered at its own contact
([Predicting a heavy](#predicting-a-heavy)), a light at its swing.

**The swing leaves a tick.** The server queues a light's hit at its trigger
and deals it the victim's own latency, a tick, its queued commands and its
lerp later, at most `citadel_melee_hit_delay_max_time` (0.16 s). A command
runs as many ticks after its client tick as that latency and queue
(`game/net`), so the hit is due that lead, a tick and the lerp after the
swing's tick. Measured in remote matches: every light that landed showed
its swing 7 ticks before the hit, with commands running 6 ticks ahead. The
parry is pressed in the first command that sees the swing, while that
command runs no later than the tick the hit is due; on that tick itself,
the server's order within the tick decides. A lead past the cap, a late
snapshot or a lost command leaves no time.

**Light melee** chooses:

- **On its swing** (the default): the five locks lifting on consecutive
  reads within the light hold confirm a release, and a gap breaks that
  transition. The light's particle can also confirm a swing on its own. A
  saved press option loads as this.
- **Off**: no light melee is parried. Heavies still are.

A charge leaves the attack to the heavy parry. A hit on you retires the
light. Seeing both cues gives one attempt. Where the server supplies an
actual queued hit, its deadline takes precedence. A light within 400 units
that goes unanswered logs why, with the swing's tick, the tick a press
would run on and the tick the hit is due: its hit due before a press can
run, out of reach, a blocked path, a press already out, or the parry not
castable.

Before answering a swing the attacker must be within the strike's reach
plus 43 units and within its half angle plus 15 degrees of its view's yaw,
or within 60 units from any side, with a clear path. Replays of 177 light
hits on heroes put a fifth of them outside the strike's own shape at the
trigger; these margins widen the reach check. Passing it alone cannot
confirm a swing or a block.

Each light hit on the local hero logs how long before the hit its press
and its swing came, the swing in ticks too, and a rise of the parry's
`m_flParrySuccessEndTime` logs a block with what the last press was for.

## Puddle Punch

The server checks for a parry on entry into the attack state. A block
skips the damage and launch. With server state available, the end of
windup gives the deadline. The portal can be well outside melee range
of its caster.

In a remote match the world warning gives the portal position, surface
normal and radius. The later cast identifies Viscous. Auto parry requires
one matching enemy cast, allowing four ticks of timing error and one
percent of radius drift. It uses the newer radius, projects the local
collision box along its current velocity and checks the cylinder pointing
out of the portal. This works with floor, wall and ceiling placements.
A missing direction, ambiguous pairing or destroyed cue prevents a press.

The phase lengths come from the installed ability data. Round each up
to a whole tick with at least one tick per state. At 64 Hz the current
enemy warning, self warning and windup take 29, 1 and 13 ticks. A late
cast can leave too little time to deliver a command.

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
   - for [Puddle Punch](#puddle-punch), check the portal cylinder before
     the attack starts.
3. Decide (`features/parry/logic`). The parry must cover the hit window.
   For predicted server dashes, keep checking until two ticks before
   contact or timeout. Skip attacks that cannot be parried, are already
   covered, or arrive during cooldown.
4. Press once. A press while the parry is up starts it again (the parry's
   start sets `m_flParryStartTime` and `m_flParryActiveTime` anew), and the
   client sees a press only a round trip after it is sent. So a heavy heard
   by its sounds is pressed for once, and after any press, Counterspell's
   included, no other goes out until its parry would be over: its active
   time plus a round trip and four ticks (at least 0.12 s). The parry is
   followed every command, whichever defense pressed. A parry that blocks
   a hit is over at its success end (`m_flParrySuccessEndTime`, the block
   plus 0.3 s), so the hold ends with the first command that runs after
   it. The block zeroes the parry's start on the server, so the parry is
   still known as the one pressed by its success end rising after that
   start. Every hit the server checks before the success end is parried
   as well, so none is pressed for. A blocked melee sends no damage
   report: the block closes each heavy whose lunge was heard, or was due
   after its charge, before the block and within the lunge, the hit's
   delay and a round trip of it, so its sounds don't read as a heavy still
   coming once the block has reset the cooldown. A press whose parry doesn't show within that round trip and four
   ticks, and two ticks more, started none: the hold ends, and the attack
   it was for can be pressed for again (Counterspell gives the attack
   back to the other defenses).
   Before a press the game's own cast check is asked: stunned, silenced or
   parry disabled, no press goes out. When it can't be asked, timing
   decides alone. The command after a press can carry that key's release
   edge from the press itself; with no hold and no subtick step for the
   key, it isn't counted as the player's input.

Every value above that a game update can change is found by name (schema
fields, enumerators, the convar) or by the shape of the code that uses it
(`docs/architecture.md`, "Finding things in the game"), and `gk_tests` runs
each search against the installed `server.dll`.

## Reading a miss

Each decoded melee damage report on the current hero writes a `[melee]`
line independently of the optional network log. It gives the attacking
hero when known, ability token, health and barrier damage, distance in
the latest snapshot and the last recent observation for that attacker.
An unknown distance reads as -1. Snapshot distance can differ from both
launch and contact. A press and a visible parry start are separate events.
The log can only cover reports that reach the client and survive rotation.

## Counterspell

The [Counterspell check](dodge.md#counterspell) presses the same parry
for an ability or item. It is one of the defenses on Combat / Dodge, with
its own switch, and runs whether or not Auto parry is on. [Knockdown](dodge.md#knockdown) uses the countdown on your
hero, so it can work without seeing the enemy's cast.
[Death Slam](dodge.md#lash-and-death-slam) uses the locking rope and taut cable on your hero.
The candidate list records the effects that still need
individual confirmation. Owning the item alone does not establish
whether it can be used or what part of an effect it blocks.

## What the code doesn't show

- Whether portal geometry alone predicts every victim. Obstacles can
  still stop the server's separate trace, and you can change direction.
- Whether the victim collision box exactly matches the physics shapes.
  Centre traces approximate cover. Future steering, terrain,
  slows, a unit turning or stopping, and units the client isn't sent
  can change a prediction.
- That the server's entity table is laid out as the client's (the same
  chunk table) is checked at run time, not proven: the server's identity at
  the local pawn's index must carry the client's handle before anything is
  read.
