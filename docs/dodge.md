# Predicting a defensive cast

The attack grid and command scan share `Threat::prediction`. Delivery
describes the installed data. Prediction identifies the hostile phase,
the evidence needed to locate it and the time of its effect. A projectile
record, target mask or disarm flag alone cannot establish any of these.

Run `python tools/threats.py --check --audit build/dodge.md` for each
hero ability and regular shop active. The report records eligibility.
A particular response still needs a current observation and a viable exit
or protection window. The dash and hero grids use the models below.
[Knockdown](#knockdown) has a separate Counterspell check.

For a detailed review run `python tools/hero_dodge.py --export`. The
Markdown and JSON reports in `build/hero-dodge.*` join the kit stages,
per-ability decisions, installed property values, class candidates and
movement profiles. Run with `--export --check` to compare both outputs.
The class names are leads for further investigation. A class in a client
schema alone says nothing about when an opponent sees its fields.

Ava changes Calico's form and speed. Victor's Shocking Reanimation has
a slow and a later stun on revival. Both stay out of automatic responses.
For an attached effect such as Seven's Static Charge, distinguish the
carrier from a bystander before evaluating movement. The carrier takes
the center along. Warden's Binding Word checks distance from the mark,
so the relevant question is how much farther the marked hero must move.

| Model | Required observation | Response |
|---|---|---|
| Direct | An identified shot or moving projectile on a collision course | Dash clear of the swept path or cover contact |
| Blast | A projectile that goes off on the first thing it touches | Dash clear of the direct hit and of the blast where it would land instead |
| Charged | Kinetic Carbine fired along a path that intersects your body | Check the remaining flight for an exit or cover |
| Tracked item | Projectile with a selected or inferred victim | Cover contact |
| Selected lift | Telekinesis in its delay with a confirmed target | Cover the lift |
| Pulse | Scorn, Affliction or Crippling Slash in its delay, Enchanter's Satchel in its delay or channel | Dash out of the circle around the caster before it goes off, or cover the pulse |
| Spot | Captivating Read or Icicle Drop cast, with the point it was cast at | Dash out of the circle at that point before it lands, or cover it |
| Armed blast | Essence Bomb moving and then stationary | Leave the area or cover the first explosion |
| Stake | Fired bullet flown to the first body on your side or the world | Leave the capture area or cover the initial tether |
| Seven Static Charge | Charge modifier, carrier and live shock radius | Protect the carrier or move a bystander clear |
| Bebop Sticky Bomb | Attached bomb and carrier | Protect the carrier or move a bystander clear |
| Infernus Concussive Combustion | Ignition and detonation times on the caster | Leave the moving blast or protect at detonation |
| Vyper Lethal Venom | Venom on your hero with a readable expiry | Try protection at expiry only |
| Lightning Scroll | Its timer on your hero, 3 s from the ultimate's hit that left it | Protection at expiry only |
| Violet Still Life | Its buildup on your hero, as long as Violet's channel | Protection at the channel's end only |
| Warden Binding Word | Debuff on your hero and original escape mark | Finish the remaining distance or protect at expiry |
| Celeste Radiant Daggers | Paired explosion positions and deadlines | Leave an imminent blast or cover its impact |

Haze's [Smoke Bomb](abilities/haze.md) is stealth and sprint with an
upgraded self-dispel. It has no attack to dodge. Majestic Leap likewise
moves its owner. Phantom Strike disarms an enemy, but the listed 0.35 s
cast delay gives no verified interval between seeing the victim selected
and the teleport applying its effect. All three stay out of both grids.
Opening an enabled grid discards obsolete overrides for unsupported attacks.

## Delayed effects

The initial cast, throw or selection cannot trigger these eight responses.
The scan checks each countdown again on every command. It matches the
enemy caster and ability to the active modifier on the correct pawn.
Losing the modifier removes that prediction. A dropped Sticky Bomb needs
a new attachment. Venom can have a shortened countdown. Its expiration
is a candidate for protection and still needs a damage check in a bot match.

Lightning Scroll is a passive item. When its owner's ultimate hits an
enemy hero, the item's proc gives that hero
`modifier_ultimate_burst_delayed_effect` (the client's
`CCitadel_Modifier_UltimateBurst_DelayedEffect`) for DelayBeforeStun,
3 s, which nothing shortens. When it runs out, lightning strikes that hero
wherever they are: Damage and a StunDuration stun (0.75 s, 1.5 s
upgraded). The scan reads that timer on your own hero every command, and
only that item makes its class, so an enemy's item list need not be read.
A timer of any other length is not taken as the item's. Counterspell
puts the strike in the middle of its window, and a hero's guard covers
it. Moving does not help, so the dash leaves it alone.

[Still Life](abilities/artist.md) is a channel on one enemy hero picked
at the cast, AbilityChannelTime long (2.6 s at base, longer with Violet's
duration items). The channel's start gives that hero
`modifier_citadel_artist_buildup` (the client's
`CCitadel_Modifier_Artist_BuildUp`; nothing else in the data makes it) for the
channel's own length, which nothing on the victim shortens. While Violet
keeps the victim in her cone and in sight, it deals DPS every
TickInterval. Losing them for longer than m_flBuildupGracePeriod (0.45 s)
ends the channel early. When the channel runs out and Violet still sees
the victim, the server stuns them for StunDuration (0.9 s) and deals
Damage, directly: the data keeps its projectile
(m_bShouldUseProjectiles) off. The channel's end removes the buildup
either way. The stun is an ordinary enemy debuff and the damage spirit
damage, so a Counterspell block up then stops both. The scan reads the
buildup on your own hero every command, whoever hosts the match. Its end
is the channel's, and a buildup shorter than the data's length is not
taken as Still Life's. Counterspell puts the end in the middle of its
window, and a hero's guard covers it. The dash leaves it alone. A channel
ended early takes the buildup, and the press, with it. If Violet loses
sight of you in the last 0.45 s, the channel still runs out with no stun,
and the press is spent.

Static Charge and Sticky Bomb both have a base 3.5 s countdown. A nearby
carrier can move the center. The planner projects the carrier's velocity
over the last second and includes the age of the position sample. It uses
the same approach for Infernus after ignition. Celeste's ground points
are stationary. If the two lists disagree in length the scan skips them.
Both Infernus and Celeste need a server ability with the matching owner
and subclass. When the client has no slot handle the scan accepts only
a unique match in the server pawn's ability list.

Binding Word checks horizontal travel from the original mark. A single
10 m dash from the center cannot cross the base 20 m boundary. Walk
toward the edge first. A dash can finish the escape once it has enough
distance and time. A hero already on course to escape keeps moving.
An unreachable mark stays available to a guard while the planner checks
other incoming shots.

## Straight and falling flights

A projectile or ability bullet is a Direct flight when its data says it
flies on its own: a speed, a trigger or bullet radius, no area radius, no
homing, no unit target, no movement and no delayed effect, and none of the
projectile behaviours that make it stick, touch only the world or go off
on a timer (`NOT_TOUCH` in `tools/threats.py`). Homing counts the
projectile classes the server builds on its tracked projectile, not only
the generic one: Chain Gang's chain steers at its target all the way.
Where the server's code launches something other than the record the
data suggests, the delivery follows the code (`DELIVERY_OVERRIDES`): Fire
Scarabs go out as one ability bullet a cast at the weapon record's speed,
size and gravity, Grapple Arm goes out as its ability bullet (its weapon record's
gravity, 0, not the projectile record's 0.05), and Develop Queen's queen
is a unit summoned at the target, not a projectile. A projectile or
bullet falls at `sv_gravity` times its own scale (`m_flGravityScale`,
`m_flBulletGravityScale`, or the scale the fire message sends). A scale or
radius the data leaves out is the record's constructor value (server.dll's
`CCitadelWeaponInfo`: gravity 1, radius 0; `CCitadelProjectileVData`:
gravity 1, trigger radius 1.5), except on a homing projectile, which
steers, and Luggage Cart, whose class moves itself (`MOVETYPE_CUSTOM`).
Direct also needs a contact size the record writes itself. An ability
bullet falls in ticks, its speed applied first: at each step's end it is
g dt / 2 below the continuous arc for every second of flight (6.25 units
a second at 800), so its arc is flown launched that much lower. The
flight and the dash planner both bend the path: the planner cuts it into
chords that stray under 2 units from the arc.

A projectile entity's velocity now comes from its launch, which the
server sends (`m_vInitialPosition`, `m_vInitialVelocity`): how far it has
gone along its heading gives its time in flight, and the arc at that time
gives its velocity, while it is still within a few units of that arc. Off
the arc (it bounced, turned or slowed), one that falls flies on from its
own move across the last tick, and one that doesn't from the velocity the
server sends for it. A homing projectile flies on from its own move. The
log notes, once per projectile near you, how the three agree.

## Blasts

A blast is a projectile or ability bullet that goes off on the first
thing it touches and damages everything within its radius, on that tick.
Each one is checked in the server's code (`BLAST` in `tools/threats.py`):

| Attack | What ends it | Radius |
|---|---|---|
| Pillow Toss | its projectile touching an enemy unit or the world (`PBF_DetonateOnHitTarget`, `PBF_DetonateOnHitWorld`, a 35 unit trigger) | 5 m |
| Petrifying Bola | the bullet's hit on an enemy unit or the world; run out in the open it does nothing | 12 m |
| Frost Grenade | the bullet's removal: a hit, or the end of its range or lifetime | 6.5 m |
| Pulse Grenade | the bullet's removal; its first pulse is the blast | 5.5 m |
| Vexing Bolt | its projectile touching an enemy unit or the world, or its lifetime's end (4 s); the blast has no line-of-sight test | 3.25 m |
| Alchemical Flask | any contact, by the projectile class's own touch handler (no `PBF_DetonateOnHit*` flag), or its lifetime's end | 5.5 m |

Vexing Bolt's unit target only steers a recast: its launch always flies
down the aim at its own speed (`InitialProjectileVelocity`, not the
projectile record's), and a recast turns each live bolt once. Both are
flown from the speed and heading the server sends, so the turn is taken
up on the next command.

The server centres a blast where the contact tick's step ends, up to a
step of flight past the contact, so the area grows by that step. Its
flight is stepped, falling, from the newest sample. Each chord of the arc
is traced once against the world alone (players and NPCs don't stop that
trace: the blast passes through its thrower's own side), and what is
learned is kept for the rest of the flight, so later commands trace only
what is still unknown. The bodies along it are swept a step at a time:
your own, and your teammates' and your troopers', each moved on to the
command's time. The result is up to two dangers with one source:

- a line for the direct hit, when it touches you, flown past you as far
  as it would go otherwise, so a dash along it is judged;
- an area of the caster's live radius (`Radius`, with upgrades) around
  where it would go off on a teammate, a trooper or the world, a tick
  either side of the contact, when it reaches you or the direct hit does.

The dash has to clear both: stepping out of the line next to the wall it
lands on is no exit. A teammate or trooper in front is predicted to take
the hit, but they can step aside, so the direct hit on you behind them
still counts for the dash: its line runs on past them as far as the world
lets it, and a dash back along it is no exit either. Guards leave that
shielded hit alone; it isn't worth a cooldown. An unknown trace (no visibility chain, or the
trace budget spent) leaves the direct hit alone. A touch blast that ends
its flight without touching anything goes off on nothing; a removal blast
goes off where it ends. Frost Grenade also stops on its thrower's own
heroes, which the scan doesn't count. Pulse Grenade's later, wider pulses,
Entangling Thorns, Thermal Detonator, Mystical Piano and Leech Therapy
leave a zone or a delayed effect, not a blast, and stay out.

## Charged shots

Paradox's [Kinetic Carbine](abilities/chrono.md) charges her next gun
bullet. The cast adds the charging modifier for MaxChargeDuration plus
SpeedBoostDuration (6 s at base), and the modifier makes its
`m_FullyChargedParticle` at once, sent to every player. The shot is the
next bullet her gun fires at any time while the modifier lasts, at any
charge. Nothing fires on its own: at the end the charge is simply gone.
The shot or the end removes the modifier, and that destroys the particle.
The bullet is her gun's (its speed, 7000 unit range and gravity) with the
ability's 16 unit radius (`BulletRadiusOverride`). It crosses 1000 units
in about 48 ms, too fast for anything after the trigger.

The scan waits for a fired gun bullet with the ability's radius override.
It must match the shooter's ability or a charge on that shooter at the
time of the shot. A destroy can arrive one tick before the bullet. Aim,
charge and expiry alone produce no danger.

The bullet's origin and angles determine its path. The scan advances it
by the age of the event and the command lead, using the gun's speed,
range and gravity unless the event overrides them. A miss or a spent
bullet needs no response. A dash needs enough flight time left to get
clear. A close shot can land before that is possible.

## Leaving an impact area

[Essence Bomb](abilities/ghost.md) starts its fuse on contact. The first
explosion has a base radius of 7 m and an arm time of 0.8 s. The tracker
brackets the stop between distinct positions and requires two ticks at
rest. A first sighting at rest, missing samples or a changed projectile
invalidate the deadline. It does not predict the later damage pool.

[Stake](abilities/hornet.md) is flown like a blast. Its bullet passes
through the thrower's side and stops on the world or the first unit on
yours (a direct hit included), and the server captures on that tick every
enemy unit within the capture radius (9 m base, the caster's spirit range
applied). It measures to a capsule whose radius is half the unit's
horizontal hull diagonal, so the area reaches a hull's corners. The fire
event supplies the launch position and angles, the aim's raise included.
The speed, range and gravity come from the ability's weapon record as the
game built it, so a gravity scale the data leaves out is the record's
default. The flight is traced through the world in chords and kept from
command to command, so a long lob is found in a few commands. Measured in
recordings at 64 ticks per second, the flight lasted 0.22 s at the 10th
percentile, 0.56 s at the median and 1.08 s at the 90th. The capture also
needs a line of sight from around the impact to the victim, which this
check doesn't model: a wall between can make it dash when it didn't need
to.

Scorn, Affliction and Crippling Slash (Pulse) are read from the listen
server's ability while it is in its cast delay: a circle around where
the caster stands, checked once when the delay ends. Enchanter's Satchel
bursts around Pocket when its channel ends, and sooner when Pocket cuts
it short, so its circle counts from the channel's start to its end. The
radius is the caster's live one when the client's formula gives it,
upgrades included, and the data's base otherwise. The scan reads the
cast again on every command, so a caster who walks during the delay
takes the circle along. Crippling Slash's 0.15 s delay leaves time to
clear only its edge.

Captivating Read and Icicle Drop (Spot) land at the point the cast was
aimed at. Every ability keeps that point outside the schema, set before
its cast delay starts and kept until its next cast; the server's offset
for it is found by its code's shape (`game/layout.h`, `kCastInfoSig`).
Captivating Read goes off `DetonationDelay` (1.25 s) after the delay ends, on
the area's next 0.1 s think, and slows whoever stands in it until then;
Icicle Drop lands `ImpactDelay` (1 s) after its cast. Both are checked
once, as circles of their `Radius`. A cylinder's height and whether the
search measures hulls or origins are not modelled.

Essence Bomb's model requires the network clock and the caster's radius
from the client formula, including known upgrades. A player already moving
clear does not trigger a response. Contact must persist throughout the
predicted time interval. The victim moves at current velocity, including
climb and descent. Terrain, other bodies, changes of direction, vertical
motion and unseen modifiers can move the real boundary.

The dash planner compares eight directions. For a possible ground slow
it checks the full range of distances down to the shortest for that
source across upgrade levels. An unreadable modifier list or overlapping reductions use
the largest single reduction in the data as a fallback. The source is an
estimate because an ability can apply several different modifiers. Air
dashes use full length. The planner checks the entire
relative flight for a straight shot and horizontal clearance during the
impact interval for an area. The clearance allowance covers the hull's
outer corners and two ticks of dash travel, with at least eight units
past the corners. The planner tests each command of delay up to four
ticks for a flight or its blast and two for a fixed timer.

When waiting one more command would use up that margin, the planner
sets up movement. Before pressing, it checks the previous command's
movement against the current attacks and traces the centre and sides
of the route. A turn preserves the world direction. A different route
needs a new movement command. Without time to set it up, the planner
leaves the attack to other defenses. A manual dash keeps its own input.
The rays do not simulate a swept player hull, ledges or changes in
elevation.

If no single dash clears the danger, the planner can test two in the
same direction. This requires two stamina above the configured reserve
or infinite stamina. In the air it also requires unlimited air dashes.
The route check covers both legs. After the first dash, the planner
reads stamina, movement restrictions, position and remaining danger
again. It skips the second press if you have already moved clear.

## What the client can see

In the local sandbox, `game/server` reads the listen server in the client
process. In [remote matches](architecture.md#remote-matches), the client
has only the data the server sends it.

| Source | Listen server | Remote matches |
|---|---|---|
| An enemy's cast in its delay or channel (`game/casting`) | from the server's own ability | not sent: the client copy of an enemy ability keeps its cast fields at zero |
| A projectile or ability bullet in flight | client entities, `GE_FireBullets` | the same |
| A tracked item's target | the server projectile's `m_hTarget` | judged from its heading (below) |
| Damage on you, with attacker and ability | `k_EUserMsg_Damage` | the same |
| Your own states | the client | the same |
| Knockdown countdown | The delayed stun modifier on your hero | The same local modifier, when available |
| Death Slam locking rope | Particle attached to Lash and your hero | The same particle, when received |
| Telekinesis on you | The server's selected pawn and cast delay | Its cast particle on your hero, sent as the cast starts |
| Static Charge, Sticky Bomb, Lethal Venom, Binding Word, Lightning Scroll, Still Life | Active pawn modifiers | The same modifiers when available |
| Concussive Combustion, Radiant Daggers | Server ability timers and ground points | No prediction without those fields |
| A cast's ground point (Captivating Read, Icicle Drop) | The server ability's cast info | Not sent |

In remote matches the scan can use observed countdowns, projectiles, ability
bullets and tracked items. A cast without a projectile needs another
warning, such as the rope that starts a Death Slam lock.
For Knockdown the initial application starts a visible countdown before
the stun. Counterspell can still act during that delay.

## Time

Every danger's `earliest` counts from when the command being built runs on
the server. The client's view of other entities is a snapshot no newer than
the command's client tick, and the command runs some ticks after it
(`game/net`: the controller's predicted tick base against the client tick,
and the commands in flight against the server's newest processed one). A
projectile or bullet seen on the client is flown forward by that lead and
the client's interpolation (`game/lagcomp`: `cl_interp_ratio` over the
update rate, at least a tick) before it is judged. A cast read from a server in this
process is already in the server's time.

## When a hit lands

- Cursed Relic, Rusted Barrel, Disarming Hex and the other tracked items:
  on a listen server, the scan matches the projectile's selected pawn by
  index and serial. A missing or different target skips the cast. In remote
  matches the scan uses heading: the client's `C_CitadelTrackedProjectile`
  declares no field to receive the target in. A tracked projectile flies
  at its target from its launch and turns toward it every tick. Its
  heading is sampled once per world: in the world it first shows in, its
  first step, from its launch point (`m_vInitialPosition`) to where it
  shows; then its own move. Both arrive with its creation, a tick of
  flight apart, and in recorded matches that step points at the victim
  more closely than the launch velocity (`m_vInitialVelocity`), which the
  launch code builds from the caster's eye angles. As soon as the middle of the samples so far is within 10 degrees
  of you, and the nearest teammate's at least 8 degrees further off, you
  are taken as the victim (`threats::heading_on`, `Danger::inferred`) for
  the rest of its flight. It isn't judged again: close in, a sidestep
  turns its line far off you while a teammate's stays steady. From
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
  delay (0.45 s base), independent of subsequent aim and distance. With
  the server in this process, that is its own record. In remote matches
  the cast particle (`m_TargetParticle`, `particles/abilities/wraith/`
  `wraith_psychic_lift_cast.vpcf`) is sent as the cast starts, created on
  the hero it lifts (`combat/cues`). The lift is taken to come the base
  delay after the particle was created: the time since it arrived plus the
  commands' lead and a tick. A delay an item shortens isn't seen this way.
- Other cast geometry remains available to offline tests. The command
  scan never spends a response on a guessed target from aim alone.
  A flight prediction cannot guarantee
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

Three defenses answer an attack: the dash, Counterspell and the
defensive ability of the hero you play. Combat / Dodge lists them in the
order they answer (`features/dodge/order`), Dash, Counterspell, Hero
ability by default, and arrows move each up or down. An attack goes to
the first defense that can take it:

| Defense | Can take an attack when |
|---|---|
| Dash | it is on and has a way out pressed or planned against it |
| Counterspell | it is on, the attack is in its picks, and on the last command either a press could go out (the item usable, no parry press still settling) and the attack's span fits half its window (three tenths for a tracked item), or a window already up covers the hit |
| Hero ability | it is on, it was ready on the last command, the attack is in its picks, and its cover starts before the attack lands and lasts until the attack can't land |

A defense lower in the order leaves the attack alone while one above it
can take it, and steps in when none can: out of stamina, cooling down,
too late for its cover. What one defense answered the others leave
alone anyway.

They share one scan per command. Counterspell also reads its timers
(Knockdown, Hotel Guest, Death Slam, Naptime) directly from the local
hero. The ledger distinguishes attacks by caster, ability and source when
available. A dash press that starts no dash in time gives its dangers
back. The dash keeps its direction keys held even when an ability is
pressed in the same command. Hero defenses use their own startup and
duration with two ticks of scheduling slack. The entire predicted impact
interval must fit inside protection.

Each defense's picks are set on the Enemy attacks card, a tab per
defense in the same order. An icon's tooltip names every defense that
answers it, first to last.

## Results

An input starts an attempt. The HUD waits for the observation window
to close. A dash follows each attack it tried to avoid. A hero defense
follows the attack that triggered it. The `[dodge] result` line records
the outcome in monotonic client time.

A dash attempt names the requested direction. The result uses horizontal
movement during the first 0.2 seconds of the observed dash, relative to
the view at the press. It needs 32 units of travel before a hit. If that
sample is missing, the notice leaves out the direction.

- **Failed** means the same attacker and ability dealt health or barrier
  damage during the window. A dash can start and still fail. Each report
  goes to the closest predicted landing among matching attempts.
- **Clear** means the defense was observed in time and no hit was seen.
  Missing reports can hide hits.
- **Unconfirmed** covers an unseen or late defense, an unknown attack
  or a new disable with no matching damage. Several abilities can cause
  the same disable.

## Lash and Death Slam

[The ability data](abilities/lash.md) describes Death Slam as a
channel with a lock, a lift and a slam. The lock can build again while
the channel continues. The damage in the landing area is a separate
question from the initial grab.

| Response | What it does |
|---|---|
| Melee parry | Watches melee and Puddle Punch. Death Slam has no entry in that path. |
| Counterspell | A separate check watches for the enemy's locking rope and taut cable on your hero. It times a single press so the window opens as the lock fills. |
| Dash dodge | The individual lock has no predicted exit. |
| Hero defensive abilities | Offline tests model lock and reacquisition. The individual lock deadline is unknown, so the command scan excludes it. |

The [recorded stages](abilities/lash.md#4-death-slam-citadel_ability_lash_ultimate)
separate the channel, grab, throw and landing. The enemy cast alone
identifies no victim. The cables must connect Lash to your pawn.

The server grabs a target only with a full lock, so the grab comes when
the lock fills at the soonest and when the channel ends at the latest.
Each locked target's lock is its own: the locking rope (the target
modifier's `m_LockingOnParticle`) appears when the lock starts, and the
taut cable (`m_LockedOnParticle`) replaces it the tick the lock fills,
`TimeToGainLockonStack` (0.7 s, 45 ticks) later while Lash keeps you in
sight. A lock that is lost removes the rope, and a new lock starts a new
one. The grab's rope replaces the taut cable on the grab tick.

The melee parry's cooldown outlasts the channel, so one Counterspell
window answers one slam. Counterspell sends the press so the window opens
two ticks before the lock fills: from the rope's arrival, the lock time,
and how far ahead a command runs. When that moment has passed, a press
still goes out while it can help: from the rope until a round trip after
the lock should have filled, and from the taut cable until the channel
ends. A rope still locking past that is a paused lock, and the taut cable
decides. A removed rope or taut cable, or a grab, ends the chance.

Measured in recordings at 64 ticks per second: the taut cable followed
the rope by 45 ticks in 85 of 90 locks (47, 47, 49 and 70 in four
paused ones, and one lost and restarted). Of 79 grabs after a lock
filled, 66 came within the 0.8 s window from that moment. The other 13
came 51 to 103 ticks after it: the caster held the channel. Counterspell
blocks were recorded with the window opened 4 and 10 ticks after the lock
filled and the grab 27 and 15 ticks after it. This check makes no
prediction for the landing damage.

## Targeted attacks in the installed table

These are classifications from the local game data. A projectile record
can describe only one part of a multi-stage attack. Only Wraith and the
seven tracked items below require server confirmation of the chosen pawn
in this version.

| Selection or effect | Examples | Decision |
|---|---|---|
| Tracked item | Cursed Relic, Disarming Hex, Rusted Barrel, Decay, Focus Lens, Slowing Hex, Spirit Sap | Predict contact after launch. Never dash. |
| Selected unit | Telekinesis, Knockdown, Still Life, Phantom Strike | Telekinesis uses the selected victim. Counterspell can time Knockdown from the victim's countdown and Still Life from the buildup on the victim. Phantom Strike has no verified advance warning. |
| Lock builds over time | Death Slam, Nox Nostra | Counterspell can use the Death Slam rope. Nox Nostra has no equivalent check. |
| Unit selection with an ambiguous projectile | Vortex Web, Rake, Audience Participation | Exclude from dash until the collision behavior is verified. |
| Target or modifier can bypass invulnerability | Bullet Dance, Vexing Bolt, Eternal Night, Shining Wonder | Do not spend a guard on the assumption it stops every effect. |
| A first modifier everything else depends on | Hotel Guest | Invulnerability, a spell block or unstoppable on the victim the tick it is cast stops all of it; nothing after the cast does. Nothing is pressed for the cast; Counterspell is timed to its checkout hit instead. |

The grid controls preferences within those limits. The dash costs only
stamina, so by default it answers every attack it can predict; the
grid turns single attacks off. A selected icon alone
cannot establish that the attack will hit. In particular, the remaining
hero projectiles still use direction and tracking metadata. Verify
multi-stage attacks against actual flight before extending the rules.

## Defensive abilities

Each ability is switched on under Combat / Dodge, Hero abilities: a
portrait per hero. The one of the hero you play joins the defenses as
Hero ability. Its attacks are picked under the Enemy attacks card's Hero
ability tab, the ability chosen under Ability. The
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

Counterspell is one of the defenses on Combat / Dodge, with its own
switch; Auto parry doesn't need to be on. By default it answers
ultimates, disables, tracked items, bombs and blasts where they land, and
attacks timed from their cues (`combat::counter::Against::Delayed`); its
tab on the Enemy attacks card sets single attacks apart. Which attacks it
can answer at all comes from `parry::spell_can`: the timers below,
[Apollo's attacks](#apollo), and the predictable tracked items, lifts,
straight shots, bombs and blasts invulnerability stops. The
installed item table gives `upgrade_counterspell` a base SpellParryDuration
of 0.8 seconds and AbilityCooldown of 23 seconds. The decision uses the
current item duration, cooldown and ordinary parry state. It skips missing
inventory, unknown times, disabled items and existing invulnerability.
An existing parry that covers the hit suppresses another defensive action.
The predicted interval must fit with one tick to spare at both ends, and
the press waits until the hit's latest time sits in the window's middle,
so a hit that comes a little earlier or later than foreseen still falls
inside. A tracked item waits until its hit sits at three tenths of the
window: its flight is foreseen at its soonest, and it only comes later
than that (a dash, a teleport or a run while it chases you).
Counterspell counts as able for the defenses below it only while a press
can go out, or while a window already up covers the hit; a window ended
by a block is over at its success end.

| Candidate | Evidence required before pressing | Still to establish in a match |
|---|---|---|
| Knockdown | Active delayed stun from Knockdown on your hero | Whether the scheduled parry prevents the stun at expiry |
| [Lightning Scroll](#delayed-effects) | Its 3 s timer on your hero, left by an enemy ultimate's hit | Whether the strike's damage and stun are both blocked at expiry |
| [Violet Still Life](#delayed-effects) | Its buildup on your hero while Violet channels | Whether the stun and the damage are both blocked at the channel's end |
| Cursed Relic, Disarming Hex, Rusted Barrel | Tracked projectile locked to the local pawn | Which disable and damage components are blocked |
| Decay, Focus Lens, Slowing Hex, Spirit Sap | Same selected victim and current flight | Initial application versus subsequent ticks |
| Wraith Telekinesis | Confirmed victim during the delay: the server's pick, or the cast particle on your hero | Lift and subsequent effects separately; the particle's timing in remote matches |
| [Lash Death Slam](#lash-and-death-slam) | Active locking rope or taut cable from an enemy Lash to your hero | Timing across interruptions, reacquisition and delayed release |
| Where a blast or Stake lands | Its flight traced to the end, the area reaching you, and neither the dash nor a guard taking it | Which parts of the blast or the capture are blocked |
| [Doorman Hotel Guest's checkout](#hotel-guest) | The hotel's timer on your own hero, applied with the hotel | That the hit lands on the timer's last tick, and the block's sound and heal on it |
| [Rem Naptime](#naptime) | The gaze's modifier on your hero, or your hero in the server's gaze list, while an enemy Rem channels | That the gaze's modifier reaches the client, and the block on the channel's last tick |
| [Apollo's four abilities](#apollo) | The attack's cue (a particle every player gets, or the ability's state in a match this process hosts) and its reach covering your hero | Each hit's tick against the model, and whether the block stops Riposte's knock-up |
| Haze Sleep Dagger, Bebop Grapple Arm | An observed straight shot intersecting the local path | Damage and sleep or displacement separately |
| [Delayed effects](#delayed-effects) | A confirmed deadline within half the current parry duration and a predicted hit | Check each effect separately, especially the damage from a debuff already applied |

Counterspell decides twice each command. Before the dash it answers
everything in the table but the landings. After the dash and the guards
it answers a landing that neither took, its window centred on the landing.
Each time it leaves alone an attack a defense above it in the
[order](#who-answers) can take. With the dash above it, a dash that has a
way out and is waiting for its moment holds Counterspell off. Its hold
lasts three ticks and is renewed each command while the way out stands.
Once it lapses (no stamina, no exit, a blocked path), the defenses below
answer.

These are candidates for testing. Neither the target flags nor the item
properties prove a complete block. The [Counterspell reference](https://deadlock.wiki/Counterspell)
describes exceptions and partial effects. Do not assume a later parry
removes an existing debuff or cancels an entire multi-hit ability.
Puddle Punch stays on the separate ordinary parry path.

### Knockdown

Knockdown has a 0.1 s cast and a separate 2 s countdown. The delay
modifier cannot be shortened by debuff reduction. The target's height
can change how long the resulting stun lasts. The countdown controls
when to parry.

Each command checks the local hero's current delayed stun modifiers for
Knockdown's item ID. The deadline is the last application time plus the
modifier duration. A missing or removed modifier leaves no scheduled
press. The first reachable deadline wins if several anvils are pending.
The decision uses the same pause-adjusted clock as parry and item cooldowns.

The press aims for half the current spell window before expiry, about
0.4 s at base duration. This leaves room for timing error on both sides.
A later observation can still qualify with at least one tick left. A
successful input write counts once per application. It does not confirm
that the game accepted the parry or blocked the stun.

### Hotel Guest

**The cast.** Hotel Guest has no cast delay. The tick the server processes
Doorman's cast, it starts the channel and applies a short freeze to the
victim (`modifier_doorman_hotel_transition_freeze`, command restricted),
and it does nothing else of the hotel when that freeze isn't created. The
freeze is an ordinary enemy debuff: invulnerability, unstoppable, or a
Counterspell block already up on that tick prevents it, and with it the
teleport, the hotel and the time stop on the way out. Those later
modifiers land through invulnerability, but only after the freeze. A press
after the cast is a tick too late, and nothing is pressed for the cast:
the hotel is let happen. `tools/threats.py` checks that the data still
keeps the freeze an ordinary debuff on every run.

**The checkout.** When the victim is moved into the hotel (1.0 s after the
cast), the server applies the hotel modifier and, in the same tick, a plain
timer (`damage_timer` in the data, shown at the centre of the victim's
HUD) for the ability's AbilityDuration (6.5 s, not reducible). The server
deals the checkout hit the tick the victim loses that timer:

| How the stay ends | The hit |
|---|---|
| The timer runs out | Damage plus LateCheckoutDamage (75 + 125 at base, 225 + 275 with the second upgrade), and the late-checkout sound |
| The victim reaches the exit first | Damage only; the server removes the timer at the touch |

It is one hit of spirit damage from Doorman's ultimate, with no damage
bits set. In the same tick, just before it, the server freezes the victim
again for the trip back; the victim returns 0.5 s later
(m_flTeleportToSourceDelay's default) with the time stop.

Counterspell's block zeroes enemy spirit damage while it is up, unless the
hit is marked to pass it, which this one isn't. Nothing in the hotel stops
a parry: the hotel modifier's states are about teleports and the play
area only. So the block can take the whole checkout hit. Counterspell reads
the timer from your own hero's modifiers (the `CCitadel_Modifier_Base`
from Hotel Guest applied in the same tick as
`CCitadel_Modifier_Doorman_Hotel_Victim`), so it works whoever hosts the
match, and presses Counterspell so the timer's end sits in the middle of
the window (about 0.4 s before it at base), once per stay, as for
[Knockdown](#delayed-effects).

Not covered: reaching the exit. That hit lands the moment you touch it,
with no timer end to aim at, so press parry yourself just before you step
in. The time stop on the way out comes 0.5 s after the hit, past the
block's back half, and isn't counted on.

### Naptime

Rem's ultimate is a channel (AbilityChannelTime 1.9 s at base, longer
with ability duration) after a 0.18 s cast delay. Every tick of the
channel the server rebuilds the ability's gaze list (`m_vecTargetsInCone`)
from two cone searches for enemies, and gives each enemy in it the gaze's
modifier (`citadel_modifier_familiar_staring`, the slow) for 0.12 s,
refreshed while they stay in the cone. That modifier is not a debuff, so
a Counterspell block doesn't refuse it and isn't spent on it.

The channel's end is the ability's channel start plus its channel time.
When it completes, the server gives every enemy still in the gaze list
`citadel_modifier_familiar_asleep` for SleepDuration. A channel ended
early (a stun on Rem) puts no one to sleep. The sleep is an ordinary
enemy debuff: no ignore-invulnerability attribute in its data or its code,
and neither the ability's target flags nor its behaviours pass a spell
block. So a Counterspell block up on the channel's last tick refuses it.

Counterspell is pressed so the channel's end sits in the middle of
the window (about 0.4 s before it at base), once per channel, while the
gaze holds your hero:

| | In a match this process hosts | In a match hosted elsewhere |
|---|---|---|
| The gaze holds you | The gaze's modifier on your hero, or your hero in the server's gaze list | The gaze's modifier on your hero |
| The channel's start | The server's ability (the particle only when that can't be read) | The gaze particle the channel's start creates (`m_BeamParticle`), its arrival less the command's lead |
| The channel's length | The game's evaluator on Rem's ability, else the game's formula for Rem, else the data's base | The same |

The base is a lower bound: duration items only lengthen the channel. A
gaze that leaves you before the last tick wastes the press; one that
finds you in the last 0.4 s still gets one with a tick to spare.

### Apollo

Each of Apollo's abilities hits with spirit damage or an ordinary enemy
debuff from a Signature or Ultimate ability, which a Counterspell block
up on the hit's tick stops. None is a projectile the client can follow,
so each is timed from a cue the server sends every player when the attack
starts (a particle), or, in a match this process hosts, from the ability's
own state on the server (`features/combat/fencer`). Their numbers come
from the game's data: `tools/threats.py` writes them to
`game/threats.generated.h` and stops when one is missing. They are
Counterspell's only (the dash and the hero guards leave them), on by
default, and set apart one by one on the Enemy attacks card like any
other attack.

| Ability | Cue | The hit | Reach | The window |
|---|---|---|---|---|
| Disengaging Sigil | The mark (`m_MarkParticle`) created as the cast delay starts; hosted, the delay itself | 33 ticks after the cue: the first tick past AbilityCastDelay (0.5 s) | A sphere of SigilRadius (6.5 m) placed along his view on the hit tick: 200 units along his aim from his eye, with 60 units of slack, or on the mark | Centred on the hit |
| Riposte | The dash particle (`m_RiposteDashParticle`) on Apollo as the counter-attack starts, its direction closer to you than to any teammate; hosted, the dash's target, which names you from his pick, before the dash | When the dash, homing on your centre at DashSpeed (3000 units a second), closes to DashRadius (2.2 m) | AbilityCastRange (35 m) | Centred on the hit |
| Flawless Advance | The sword charge (`m_SwordChargeEffect`) as each lunge's dash starts; hosted, the dash, the hold and the release | 5 to 9 ticks after the release, which comes when he lets go, at the latest HoldDurationMax (1.1 s) into the hold | A line from his eye along his aim, SlashRadius (1.6 m) wide, the attack dash plus SlashLength (13 m) long | Its end on the forced release's stab |
| Itani Lo Sahn | The windup (`m_UltHoldEffect`) on Apollo from the cast; hosted, the ability's state | The release comes when he lets go, at the earliest 97 ticks after the cast (past AbilityCastDelay 1.5 s); the dash reaches you a tick later within its width, and a tick more for each 156 units farther | DashRadius (7 m) either side of his aim, DashRange (27 m, more with its upgrade) plus 100 units long, in sight of the dash | Opening two ticks before the earliest hit |

The lunge's hold and the ultimate's are Apollo's to end, so their hits
have no single time. For the lunge the window's end falls on the stab of
the forced release (80 ticks after the hold starts at the most), which
covers the perfect window and every release after about 0.4 s of hold.
The ultimate has no forced release, so its window opens as the earliest
release can hit and covers holds of up to about 0.7 s past it.

Not covered:

- Sigil: the server places the sphere from his camera, which it doesn't
  send. The 200 units are the measured spread, not a read; a turn in the
  last ticks can move it off.
- Riposte: the dash particle comes on the dash's first tick. From close
  enough the dash reaches you before a press does (2.2 m plus 3000 units
  a second times the press's delay). Hosted, the target names you before
  the dash and the press goes out in time.
- Flawless Advance: a release before the window opens (a tap, or a hold
  under about 0.4 s) lands before the block. He has up to three lunges a
  cast and Counterspell takes one.
- Itani Lo Sahn: a hold past the window's end lands after it.
- His gun and his melee: bullets aren't Counterspell's, and melee is auto
  parry's. Bullets Riposte reflects are blocked by a window already up,
  but nothing presses for them.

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
