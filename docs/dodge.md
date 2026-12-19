# Predicting a defensive cast

The attack grid and dash decision share `Threat::sidesteppable`. The
installed ability data drives `tools/threats.py`. A tracked projectile can
omit its tracking end time. The projectile class still identifies it.
A unit selection flag also excludes doubtful straight shots from dash.

## What the client can see

A match the game hosts itself (the sandbox, a map loaded from the console)
runs its server in the same process, and `game/server` reads it. A match
hosted elsewhere doesn't, and the client is sent less:

| Source | Hosted here | Hosted elsewhere |
|---|---|---|
| An enemy's cast in its delay or channel (`game/casting`) | from the server's own ability | not sent: the client copy of an enemy ability keeps its cast fields at zero |
| A projectile or ability bullet in flight | client entities, `GE_FireBullets` | the same |
| A tracked item's target | the server projectile's `m_hTarget` | judged from its heading (below) |
| Damage on you, with attacker and ability | `k_EUserMsg_Damage` | the same |
| Your own states | the client | the same |

So elsewhere, the dodges answer what is already flying: projectiles, ability
bullets and tracked items. Casts that land without a projectile (a unit
target, an area around the caster, a lock-on) aren't seen before they land.

## Time

Every danger's `earliest` counts from when the command being built runs on
the server. The client's view of other entities is a snapshot no newer than
the command's client tick, and the command runs some ticks after it
(`game/net`: the controller's predicted tick base against the client tick,
and the commands in flight against the server's newest processed one). A
projectile or bullet seen on the client is flown forward by that lead and a
tick of interpolation before it is judged. A cast read from a server in this
process is already in the server's time.

## When a hit lands

- Cursed Relic, Rusted Barrel, Disarming Hex and the other tracked items:
  with the server here, the server projectile's selected pawn, matched by
  index and serial; a missing or different target skips the cast. Elsewhere,
  the projectile's heading: a homing projectile turns toward its target
  every tick, so once the middle of its last samples is within 10 degrees
  of you, and the nearest teammate's at least 8 degrees further off, you
  are taken as the victim (`threats::heading_on`, `Danger::inferred`). From
  the observed position and velocity, step toward the moving victim each
  tick and check the whole segment against the moving body, including a
  partial final tick. A timed lock stops steering at its deadline. Repeat on
  each update. This is an estimate. Turn limits, acceleration, changing
  movement and delayed entity visibility can shift the hit. A point-blank
  hit may arrive too soon.
- [Wraith's March rework](https://deadlock.wiki/Update%3AMarch_6%2C_2026)
  removed projectile travel from Telekinesis. The installed data still has
  a projectile record. The server stores a pawn handle just after the crash
  position at cast start, then applies the lift at channel start. Only act
  during a pending delay for that pawn. Use the delay start and scaled
  delay (0.45 s base), independent of subsequent aim and distance. This
  needs the server in this process.
- For other casts the sensor may infer victims from aim, range and movement.
  It does not know ground placement. A flight prediction cannot guarantee
  a collision. Damage immunity, stealth and status immunity alone do not
  establish full invulnerability. Existing debuffs may persist.

## What each state stops

From the server's own checks: the damage gate, the modifier's prevent check
and the unit filter every ability and projectile hit goes through.

| State | Damage | New enemy debuffs | Targeted or touched by enemy abilities |
|---|---|---|---|
| INVULNERABLE | zeroed, every type | all refused | no |
| UNSTOPPABLE | lands | a modifier that stuns, roots, puts to sleep, restricts commands, chains, locks movement input or movement abilities, or moves you (lift, pull) is refused whole; one that only silences, disarms, hexes, slows or locks the dash lands | yes |
| OUT_OF_GAME | not checked by the damage gate | refused | no, even for abilities that go through invulnerability |

An ability with PENETRATE_INVULNERABLE, or a modifier with
IGNORE_INVULNERABLE, goes through invulnerability. So unstoppable alone
doesn't answer Cursed Relic (silence and disarm) or the rabbit hex, and
answers Telekinesis (its lift carries the stun). Becoming invulnerable
removes nothing already on you.

A hex (Sinclair's rabbit, Baba's pigeon) sets DISARMED, DASH_DISABLED,
SHOOTING_DISABLED, COMBAT_ABILITIES_DISABLED and MELEE_DISABLED, among
others: no dash, no gun, no abilities until it ends. The dash's gate reads
DASH_DISABLED; an ability's own cast check (`game/orders`) refuses the
rest.

## Who answers

The dash goes first each command, then each defensive ability, all from one
scan of the dangers. What one of them answered is left alone by the others
until it can no longer land (`features/dodge/ledger.h`), so a hit never
spends both. A dash press that starts no dash in time gives its dangers
back. The dash keeps its direction keys held even when an ability is
pressed in the same command.

## Results

Every press is followed until what it answered can no longer land, then one
`[dodge] result` line is logged: hit (a damage report on you from that
attacker and ability, or a state it applies turning on in its landing
window) or clear, with the dash seen going or the cover seen on you, how
long after the press and for how long (`features/dodge/outcome.h`).

## Lash and Death Slam

[The ability data](abilities/lash.md) describes Death Slam as a
channel with a lock, a lift and a slam. The lock can build again while
the channel continues. The damage in the landing area is a separate
question from the initial grab.

| Response | What it does |
|---|---|
| Melee parry | Watches melee and Puddle Punch. Death Slam has no entry in that path. |
| Counterspell | The single-impact picker excludes Death Slam. This is a limitation of the picker. Whether the item can stop any individual phase in the game remains unverified. |
| Dash dodge | Only considers straight projectiles and bullets. Death Slam is a lock, so it stays out of the dash list. |
| Hero defensive abilities | The threat model considers the first possible lock and possible reacquisition. The guard test covers a protection window long enough for the remaining channel and a shorter one that leaves another chance to lock. |

The [recorded stages](abilities/lash.md#4-death-slam-citadel_ability_lash_ultimate)
separate the channel, grab, throw and landing. The recordings show no
individual lock sound. They cannot establish which events an individual
client receives in time to act. The response above does not infer a grab
deadline from the channel sound.

## Targeted attacks in the installed table

These are classifications from the local game data. A projectile record
can describe only one part of a multi-stage attack. Only Wraith and the
seven tracked items below require server confirmation of the chosen pawn
in this version.

| Selection or effect | Examples | Decision |
|---|---|---|
| Tracked item | Cursed Relic, Disarming Hex, Rusted Barrel, Decay, Focus Lens, Slowing Hex, Spirit Sap | Predict contact after launch. Never dash. |
| Selected unit | Telekinesis, Knockdown, Phantom Strike | Use the cast deadline plus any separate effect delay. Knockdown has a delayed stun. |
| Lock builds over time | Death Slam, Nox Nostra | Predict lock completion. Protection must start before the lock completes. |
| Unit selection with an ambiguous projectile | Vortex Web, Sticky Bomb, Rake, Audience Participation | Exclude from dash until the collision behavior is verified. |
| Target or modifier can bypass invulnerability | Bullet Dance, Vexing Bolt, Eternal Night, Shining Wonder, Hotel Guest | Do not spend a guard on the assumption it stops every effect. |

The grid controls preferences within those limits. A selected icon alone
cannot establish that the attack will hit. In particular, the remaining
hero projectiles still use direction and tracking metadata. Verify
multi-stage attacks against actual flight before extending the rules.

## Defensive abilities

Each ability is opt-in under Combat / Dodge. Choose the hero under Set for. The card shows the full ability name. The
default guard selection covers ultimates, disables and tracked items,
subject to per-attack choices and penetration or modifier exceptions.
The current full invulnerability state suppresses redundant responses
to blockable hits. The remaining duration of an existing state is unknown.

| Hero | Ability | Timing used | Check in a bot match |
|---|---|---|---|
| Ivy | Stone Form | Conservative 1.8 s after two ticks | Flight and landing change with terrain |
| Mirage | Dust Devil | Cast delay and travel from range and speed | Shortened travel against obstacles |
| Yamato | Shadow Transformation | Initial channel only | Later resistance and status immunity are different |
| Calico | Return to Shadows | Channel time | Verify first and last protected tick |
| Pocket | Enchanter's Satchel | Cast delay then channel | Another action can end protection early |
| Dynamo | Quantum Entanglement | Ability duration: invulnerable, unstoppable and out of game, unable to act | Destination follows aim and may be invalid |
| Mina | Sanguine Retreat | Ability duration | Check destination and recast behavior |

The [status reference](https://deadlock.wiki/Status_Effects) and
[crowd control notes](https://deadlock.wiki/Crowd_Control) identify
candidates. Installed ability data supplies the phase properties. The
table describes the prediction model. Exact timing still needs live checks.

Developer / Status / Probes shows the last observed invulnerability interval
in ticks and seconds. Both transitions must be visible on the same pawn
with no missing ticks. Other effects can grant the same state, so an
interval alone cannot identify its source or establish what it blocked.

Apollo's Riposte requires a successful deflection for invulnerability.
His ultimate depends on landing the attack. Victor's revive is automatic.
Haze's Smoke Bomb has zero base phase-out duration. Ethereal Shift is an
item and needs a separate activation path. None is treated as an
unconditional hero defense.

## Counterspell

Combat / Parry has an opt-in Counterspell switch under Auto parry. The
installed item table gives `upgrade_counterspell` a base SpellParryDuration
of 0.8 seconds and AbilityCooldown of 23 seconds. The decision uses the
current item duration, cooldown and ordinary parry state. It skips missing
inventory, unknown times, disabled items and existing invulnerability.
An existing parry that covers the hit suppresses another defensive action.
The predicted interval must fit with one tick to spare at both ends.

| Candidate | Evidence required before pressing | Still to establish in a match |
|---|---|---|
| Cursed Relic, Disarming Hex, Rusted Barrel | Tracked projectile locked to the local pawn | Which disable and damage components are blocked |
| Decay, Focus Lens, Slowing Hex, Spirit Sap | Same selected victim and current flight | Initial application versus subsequent ticks |
| Wraith Telekinesis | Confirmed victim during the delay | Lift and subsequent effects separately |
| Haze Sleep Dagger, Bebop Grapple Arm | An observed straight shot intersecting the local path | Damage and sleep or displacement separately |

These are candidates for testing. Neither the target flags nor the item
properties prove a complete block. The [Counterspell reference](https://deadlock.wiki/Counterspell)
describes exceptions and partial effects. Do not assume a later parry
removes an existing debuff or cancels an entire multi-hit ability.
Puddle Punch stays on the separate ordinary parry path.

## Limits of the timing model

The predicted windows are checked at both ends. Dust Devil reserves time
inside the travel interval. A wall can end the actual trip earlier.
Overlapping impacts compete for the earliest eligible response. Missing
projectiles, expired lifetimes and snapshots older than 100 ms yield no
new tracked prediction. A prediction cannot withdraw an input already
accepted by the game.

[Apollo's Riposte](abilities/fencer.md) grants invulnerability on a
successful deflection. His ultimate requires the slow-motion phase.
Ethereal Shift (`upgrade_self_bubble`) has 4 seconds of base AbilityDuration
and a separate 5-second BuffDuration in the item table. Neither field
alone proves four or five seconds of protection. It requires an item
activation path and measured phase boundaries. Unknown ground placement
remains excluded.
