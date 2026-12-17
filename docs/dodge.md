# Predicting a defensive cast

The attack grid and dash decision share `Threat::sidesteppable`. The
installed ability data drives `tools/threats.py`. A tracked projectile can
omit its tracking end time. The projectile class still identifies it.
A unit selection flag also excludes doubtful straight shots from dash.

## When a hit lands

- Cursed Relic, Rusted Barrel, Disarming Hex and the other tracked items
  use the local server projectile's selected pawn. Match index and serial
  before acting. A missing or different target skips the cast. From the
  observed position and velocity, step toward the moving victim each tick
  and check the whole segment against the moving body, including a partial
  final tick. A timed lock stops steering at its deadline. Repeat on each update. This is an
  estimate. Turn limits, acceleration, changing movement and delayed entity
  visibility can shift the hit. A point-blank hit may arrive too soon.
- [Wraith's March rework](https://deadlock.wiki/Update%3AMarch_6%2C_2026)
  removed projectile travel from Telekinesis. The installed data still has
  a projectile record. The server stores a pawn handle just after the crash
  position at cast start, then applies the lift at channel start. Only act
  during a pending delay for that pawn. Use the delay start and scaled
  delay (0.45 s base), independent of subsequent aim and distance.
- For other casts the sensor may infer victims from aim, range and movement.
  It does not know ground placement. A flight prediction cannot guarantee
  a collision. Damage immunity, stealth and status immunity alone do not
  establish full invulnerability. Existing debuffs may persist.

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
| Dynamo | Quantum Entanglement | Ability duration | Destination follows aim and may be invalid |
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
