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

A match the game hosts itself (the sandbox, or a map loaded from the
console, with any bots in it) is a listen server: `server.dll` runs in the
same process as the client. Its entities hold every melee's state, and auto parry reads them
there (`game/server`, `game/melee`).

In a match hosted elsewhere there is no server to read, but every client is
sent two sound events from the attacker (`game/sounds`):
`Player.Melee.Hold.Shared` when a charge passes the light attack's hold
time and turns heavy, and `Player.Melee.Dash.Ground` (or `.Air`) when the
heavy lunge starts, 0.35 s later (the 0.55 s heavy hold less the 0.2 s a
light can be held). Auto parry keeps both per enemy (`features/parry/heard.h`)
and steps each lunge forward a tick at a time the way the server moves it
(`features/parry/lunge`, from the HoldMelee dash update, vtable slot 415
of `CCitadel_Ability_HoldMelee` in `server.dll`):

- its speed is the heavy movement curve at the time into the lunge, times
  the attacker's melee travel scale: 1 plus the `MeleeDistanceScale` of
  each item it holds (Melee Charge 50, Crushing Fists 60, Runed Gauntlets
  150, from the items table);
- its direction turns toward where the attacker looks, at most
  `m_flHeavyMeleeMaxTurnRate` (700 degrees a second) times
  `m_HeavyTurnSpeedCurve` at the fraction of the lunge gone (full for the
  first 60 %, a quarter near the end), so a lunge can be steered onto you
  or off you;
- it triggers on contact (`m_flCollisionDistance`) or at the curve's end
  and catches who is within `MeleeAttackLength` and `MeleeHalfAngle`.

Both heroes are moved to where they'll be when a press sent now lands (a
round trip ahead of the snapshot). The worst case (the attacker steering
onto you as hard as the turn limit allows) decides: a lunge that can't
catch you that way is left alone, and one that can gets the parry two
ticks before the soonest it could, so a lunge steered off you before then
costs nothing. The likely case (it keeps steering where it looks now) is
reported beside it. The numbers come from `melee_data.generated.h`
(`tools/melee_data.py`, with a `--check`). The parry's own cooldown is
read from it, so an item that shortens it (Rebuttal, 1.25 s) is taken
as it is. A light melee sends no sound before it hits and isn't parried there.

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
   - a dash is predicted: when it triggers (its timeout, the landing for
     one that waits for the ground, or contact along both paths stepped
     forward with `combat/forecast`), and whether we are in its cone then.
     The facing at the trigger is taken as the attacker's facing now. It
     lands by `citadel_melee_hit_delay_max_time` after the trigger;
   - a charge alone is nothing: it can still be cancelled;
   - Puddle Punch, from its state (`m_eTelepunchState`): in the windup or
     the attack, with us inside the cylinder where the punch comes out
     (`Radius`, `PunchHalfHeight`).
3. Decide (`features/parry/logic`): press when the parry, up from the next
   tick for 0.75 s, is up when the hit is queued; wait while that's further
   off than the parry lasts; nothing when ours is up, on cooldown, or the
   attack can't be parried.
4. Press once. A press while the parry is up starts it again (the parry's
   start sets `m_flParryStartTime` and `m_flParryActiveTime` anew), and the
   client sees a press only a round trip after it is sent. So a heavy heard
   by its sounds is pressed for once, and after any press, Counterspell's
   included, no other goes out until its parry would be over: its active
   time plus a round trip and four ticks (at least 0.12 s).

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
- Whether the server's dash collects with the attacker's facing at the
  trigger or the dash's direction (`m_vGoalDir`); the facing is used.
- That the server's entity table is laid out as the client's (the same
  chunk table) is checked at run time, not proven: the server's identity at
  the local pawn's index must carry the client's handle before anything is
  read.
