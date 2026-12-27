# Network messages

The client learns some things only from messages: that a bullet was fired
(the client keeps no record of another player's shot before its message),
that a melee hit, that an ability was used. `game/netmsg` reads them as they
arrive, `game/protobuf` decodes them, and `game/fired` keeps the bullets.
`game/netsend` sends client messages the way the game does ([Sent
messages](#sent-messages)); `game/mapline` draws on the team's map with
them ([Map lines](#map-lines)).

## Where messages arrive

`networksystem.dll`'s `CNetChan` handles a channel's incoming messages in
`ProcessMessages` (a virtual of `CNetChan`, the one that names itself to the
profiler as "CNetChan::ProcessMessages"). Before a message reaches its
handler it is offered to every message filter the channel holds: a vector
on the channel, each entry an object whose first virtual is
`bool filter(filter, message, channel)`. A filter that returns true takes
the message; ours never does. Two other virtuals add a filter to that
vector and take one out; no lock guards it.

The channels are processed on the game's main thread (two channels in a
match: about 64 and 39 passes a second). The DLL detours `ProcessMessages`
and, inside each call, adds its filter before the original runs and takes
it out after it (even if the original raises), so the vector is only ever
touched on the thread that reads it and never holds a filter past the call.
A nested call adds and removes its own.

How each piece is found (`netmsg::locate`), from `CNetChan`'s vtable by its
RTTI name:

- `ProcessMessages`: the slot whose function loads the profiler name.
- the filter add: a slot that takes the address of a field of the channel
  early (`lea rbx, [rcx + X]`) and increments the vector's count there.
- the filter remove: a slot that decrements a count at the same `X`.
- `X` must be read by `ProcessMessages`, and exactly one add and remove
  pair may match; otherwise nothing is hooked and the reason is logged.

## A message's bytes

Each message is a `CNetMessagePB<id, Proto>`: its vtable's slot 5 returns
its id (`mov eax, id; ret`) and slot 1 the protobuf inside it
(`lea rax, [rcx + offset]`, null-checked). Both shapes are checked per
vtable and cached. The protobuf is a protobuf 3.21 `Message`; its own
virtuals write it out: `ByteSizeLong` for its size, then
`_InternalSerialize` into a buffer of that size. A protobuf's vtable is
accepted only when its cached-size getter and setter (slots 8 and 14) agree
on the field. A message that doesn't write exactly its size, or isn't valid
wire format after, is refused and counted.

Every subscriber sees the same monotonic receive timestamp, sampled before
serialization. Nested channel callbacks have separate buffers so the
outer message remains valid through its last subscriber. Sound, bullet,
damage and particle times can be compared on this clock. A receive time
includes network transit and client dispatch. It cannot establish the
server tick of an event by itself.

## Names, not numbers

`client.dll` embeds every `.proto` file's descriptor (a protobuf
`FileDescriptorProto`, found through its `DescriptorTable` by the file's
name). Each file is copied once and shared by the message and field
lookups. Message ids are read from the descriptors' enums by name
(`ECitadelGameEvents`, `CitadelUserMessageIds`, `EBaseGameEvents`, `EBaseUserMessages`), and
field numbers by message and field name, a nested message's as
`Outer.Inner`, so an update that renumbers them is picked up.

| message | id's name | what's read |
|---|---|---|
| `CMsgFireBullets` | `GE_FireBullets` | every bullet fired, guns and abilities: origin, angles, shooter entity, ability entity, speed, radius and gravity overrides, max range, ability as a bullet, shot id |
| `CMsgRemoveBullet` | `GE_RemoveBullet` | a bullet ended early: shooter, shot id |
| `CCitadelUserMessage_MeleeHit` | `k_EUserMsg_MeleeHit` | the Developer page |
| `CCitadelUserMsg_AbilityNotify` | `k_EUserMsg_AbilityNotify` | the Developer page |
| `CCitadelUserMessage_ImportantAbilityUsed` | `k_EUserMsg_ImportantAbilityUsed` | the Developer page |
| `CCitadelUserMsg_AbilityInterrupted` | `k_EUserMsg_AbilityInterrupted` | the Developer page |
| `CCitadelUserMessage_Damage` | `k_EUserMsg_Damage` | a hit: damage to health, pre_damage, damage absorbed, victim, attacker, ability id, damage type, the victim's health |
| `CMsgSosStartSoundEvent` | `GE_SosStartSoundEvent` | a sound event started: its name's hash, the entity it plays from |
| `CUserMsg_ParticleManager` | `UM_ParticleManager` | a particle created (its name's hash, entity, modifier owner, team behaviour), a control point attached to an entity or moved, a particle destroyed, released, ended by name, or ended with an entity it is attached to |

The client registers no message class for `GE_PlayerAnimEvent`: it never
arrives.

## Sound events

`game/sounds` reads each started sound event: `soundevent_hash` and
`source_entity_index`. The hash is MurmurHash2 of the event's lowercased
name with the seed `0x53524332`, so a name is matched by hashing it
(`sounds::hash`). Some sounds are the only sign of what another player is
doing: the melee's state reaches only its owner, but every client is sent
`Player.Melee.Hold.Shared` from the attacker when a charge turns into a
heavy, and `Player.Melee.Dash.Ground` (or `.Air`) when the heavy lunge
starts. `features/parry/melee_sounds` writes a `[melee]` line for each one
from a hero within 25 m: the hero, the distance, how far its view is
turned from you, and for a lunge, the time since its charge. Developer /
Probes shows the counts under Parry.

## Particles

`game/particles` reads `CUserMsg_ParticleManager`: the particle's slot
(`index`) and one sub-message. Its fields are looked up by name in the
nested messages (`CUserMsg_ParticleManager.CreateParticle` and the rest).
Entity handles here carry the entity's index in their low 14 bits;
`0xFFFFFF` is none. The last 512 particles created are kept with the
control points set after them; a later create in the same slot ends the one
before.

A particle ends the way the client's particle manager ends it (client.dll,
its `CUserMsg_ParticleManager` handler):

| message | ends |
|---|---|
| `destroy_particle`, `release_particle_index` | the particle in its slot |
| `destroy_particle_named` | every particle with that name hash created on that entity |
| `destroy_particle_involving` | every particle with a control point attached to that entity |

Both destroys that name an entity end nothing when the entity isn't on the
client. Control point 0 is the entity a particle was created on, unless it
was created at the world origin (`PATTACH_WORLDORIGIN`), and an update that
attaches it to another entity replaces it: the client keeps one entry per
control point. So an involving for a hero also ends a cast aimed at it,
created on its caster with that hero on control point 1. A flag in the compiled particle
can also leave control point 0 without an entity; the message doesn't carry
it, so such a particle counts as on its entity.

A particle is sent as the 64-bit hash of its path: MurmurHash64B with the
seed `0xEDABCDEF` over `particles/.../name.vpcf`, the same id a compiled
resource gives its references. `tools/particles.py` writes
`game/particles.generated.h` from the game's VData: each particle that an
ability, a hero, a shop item or a unit points at, with the field that holds
it (`m_TargetModifier.m_WarningParticle` in Lash's Death Slam) and the roles
its field and file names give it (for the enemy, a warning, a cast, on the
target, an impact, held by a modifier). Its `--check` runs with the other
data checks. In recorded matches these rows name 9 in 10 particles created;
the rest are started by animations or by code.

A cast on one hero shows a particle carrying both heroes: the caster on one
slot (the particle's entity, its modifier owner, or a control point), the
target on another, fixed per particle (Warden's Lockdown cast: the caster on
its entity, the target on control points 2 and 3; Sticky Bomb's and Static
Charge's: the target on control point 1; Psychic Lift's: the target as its
entity). `combat/cues` reads any of them by one rule: a particle the data
names as an ability's, involving an enemy hero who holds it and one other
hero, is that ability aimed at the other hero. Over recorded matches the
ability then hit that hero after the delay the ability's own data gives:

| particle | cues followed by the hit | create to hit | the data's delay |
|---|---|---|---|
| Static Charge `m_CastParticle` | 94 % | 3.50 s | 3.5 s |
| Phantom Strike `m_CastParticle` | 93 % | 0.36 s | 0.35 s cast delay |
| Psychic Lift `m_TargetParticle` | 93 % | 1.4 to 1.7 s | 0.45 s delay, 1.25 s channel |
| Viper's Venom `m_CastVenomParticle` | 91 % | 3.00 s | 3.0 s |
| Sticky Bomb `m_CastBombParticle` | 79 % | 3.50 s | 3.5 s |
| Death Slam rope and lock | 74 % | 1.6 to 2.6 s | |
| Lockdown `m_CastParticle` | 55 % | 2.81 s | 2.8 s |

Particles on the caster alone (Death Slam's `m_UltimateCastEnemyParticle`) are cues with no
target.

Who is sent a particle is the server's choice per call: its create takes an
optional recipient filter, and without one every player gets it, the caster
too; later updates follow the create's recipients. `server.dll` sends the
casts above with no filter, so every player gets them with the target on a
control point: Lockdown, Static Charge, Venom, Sticky Bomb, Knockdown and
Phantom Strike. Psychic Lift's skips only the caster's own client while it
predicts the cast. Ghost's Blood Exchange sends
`ghost_blood_exchange_precast_enemy` to the target alone and the plain
precast to everyone else. Death Slam's `m_UltimateCastEnemyParticle` goes to
everyone but Lash, its `m_WarningParticle` to Lash's enemies, its ropes to
everyone. A field's name doesn't say who gets it. No server filter looks at
fog of war, and `team_behavior` is never written (always 0). Whether the
client hides a particle in fog by itself, or can attach a control point to
an entity it isn't sent, isn't settled statically. The Developer Network log writes each
enemy ability's particle as a `particle` line: its name and field, entity,
owner, control points, and who it is aimed at.

## Damage reports

`game/hits` keeps the last 256 ability hits (ECitadelDamageType
`CITADEL_DAMAGETYPE_ABILITY`) with at least 20 damage before mitigation.
Each measures what the target took: (damage + damage absorbed) /
pre_damage, the server's multiplier for the target's spirit resist, the
attacker's resist reduction and the target's damage taken changes.
Recorded matches show one attacker's same ability on a target scaled by
0.70 after it bought Spirit Resilience (30 TechResist), by 0.55 while it
was below the item's 50 % health threshold (30 + 15), and back to 0.70
after a heal. Scripts see your own hits on each enemy as `spirit_taken`
([scripting.md](scripting.md)). Which damage reports the client is sent
in a live match isn't established statically.

## Bullets fired

`game/fired` keeps the last 128 bullets, each with when it arrived. A
trooper's carries no ability (-1) and its range (1000 or 1400 u); a bot
hero's gun shot carries an entity index in its ability field. The local
player's own shots are predicted by the client and not sent back.

An ability fired as a bullet (`ability_as_bullet`) by an enemy hero is a
threat in flight (`combat/threats`, `from_shot`): the shooter is matched to
a hero by entity index, the ability to one of that hero's slots by the same,
and the bullet flown from where it is now (its origin plus its age at its
speed, along its angles) until its range, at its radius; where the message
carries no speed, radius or range, the ability's own row gives them. A cast
whose bullet a message covers isn't also judged from the caster's aim.

## Sent messages

`game/netsend` sends a client message the way the game's own code does,
read from the game's MapLine send (`client.dll`, the one function that
stores `CCitadelClientMsg_MapLine_t`'s vtable) and from how
`networksystem.dll` fills a message it receives:

1. **A new message.** Each client message has a class `<message>_t`
   (`CCitadelClientMsg_MapLine_t`). Its vtable's slot 3 returns the
   message's binding with the network system and registers the message on
   first use, handing the network system a factory (`lea r8,[rip+factory]`
   next to `mov edx,id`); slot 5 returns the id, slot 2 the protobuf inside
   it, slot 0 is the deleting destructor. The factory allocates the object
   (`mov ecx,size` then the allocator) and builds it empty: it is what the
   network system makes for a message it receives.
2. **Its fields.** `CNetworkMessages`' unserialize (`networksystem.dll`)
   reads a size and parses that many bytes into the message's protobuf with
   protobuf's `ParseFromArray`; on failure it records "Protobuf parse
   failed". The same parse fills ours from bytes written by `protobuf`'s
   `Writer`, so the message holds exactly what a received one with those
   bytes would.
3. **The post.** The game's send calls the event system (engine2's
   `GameEventSystemClientV001`, which it loads from a global) at slot 16,
   `PostEventAbstract`, with split-screen slot 0, `true`, no client list,
   the binding, the message, the object's size and buffer type 0xFF. Ours
   makes the same call. The global is told apart from the others the send
   loads by its value at runtime: the interface by name.
4. The message is destroyed; the post serialized it before returning (the
   game's send keeps its message on the stack).

A type is found once by name on the worker; bytes are queued from any
thread and sent on the game's thread as it builds a command, at most 16 a
command, a group of messages in the same command, and one still waiting
after a second is dropped. Pacing is the caller's.

## Map lines

Drawing on the map (holding the map's draw input and moving the cursor)
sends `CCitadelClientMsg_MapLine { CMsgMapLine mapline { int32 x, y; bool
initial } }`: x and y in world units, `initial` on the first point of a
stroke. From the game's code:

- **The server** (`server.dll`, the handler registered for the message)
  checks nothing about the point and limits nothing: its sender check
  returns true for every player. It sends the point on as
  `CCitadelUserMsg_MapLine` (sender_player_slot, mapline) to every player
  on the sender's team, the sender included, leaving out players who muted
  the sender. Only pings and chat have rate limits
  (`citadel_enable_ping_rate_limiting`, `citadel_enable_chat_rate_limiting`).
- **Every client** (`CHudMinimap`) keeps each point with the game time it
  arrived. A point without `initial` is joined to the same sender's
  previous point: a 6 px dark line under a 2 px one in the sender's colour.
  It is placed over the game rules' minimap box made square, clamped just
  inside its edge. A point is drawn fully for 5 seconds, fades out by 8 and
  is dropped then, so the start of a long stroke disappears while it is
  still being drawn. There is no limit on how many points a client keeps.
- **The game's own drawing** sends a point at most every 0.04 s, and only
  once the cursor has moved 2 px on the map (15 px to start a stroke).

`game/mapline` sends a stroke of up to 16 points as one group, with field
numbers read from `client.dll`'s own `.proto` files, and reads the points
the server sends back (`netmsg`'s MapLine).

## Not yet seen

An enemy ability fired as a bullet, a GE_RemoveBullet, and the four user
messages above have not been seen in a match yet: in the sandbox runs the
bots cast nothing at us, and a melee pressed from the console didn't swing.

## Reading parry timing

The Press feedback probe measures the interval from a command press to the
first new parry start visible on that pawn. On a hosted server the log
also compares the start with the predicted hit. On a remote server the
visibility interval includes replication and client sampling. It does
not measure when the server accepted the command or prove a block.

The combat network log labels Death Slam casts, locking cables, confirmed
locks and grab cables by their particle creation time. The cables must
identify the caster on control point 0 and victim on point 1. A cast
alone identifies no victim, and a lock has no fixed delay to a grab.
