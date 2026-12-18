# Received messages

The client learns some things only from messages: that a bullet was fired
(the client keeps no record of another player's shot before its message),
that a melee hit, that an ability was used. `game/netmsg` reads them as they
arrive, `game/protobuf` decodes them, and `game/fired` keeps the bullets.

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

## Names, not numbers

`client.dll` embeds every `.proto` file's descriptor (a protobuf
`FileDescriptorProto`, found through its `DescriptorTable` by the file's
name). Message ids are read from the descriptors' enums by name
(`ECitadelGameEvents`, `CitadelUserMessageIds`, `EBaseGameEvents`), and field numbers by
message and field name, so an update that renumbers them is picked up.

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

## Not yet seen

An enemy ability fired as a bullet, a GE_RemoveBullet, and the four user
messages above have not been seen in a match yet: in the sandbox runs the
bots cast nothing at us, and a melee pressed from the console didn't swing.
