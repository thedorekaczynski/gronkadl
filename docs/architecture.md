# Architecture

gronkadl is one DLL, loaded into a Deadlock sandbox match, that draws an
overlay and a menu and edits the player's own commands. This page is how it is
put together: the layers, the threads, how it finds things in the game, how it
survives game updates, and how it is tested.

## Remote matches

In a **remote match**, another machine hosts the match server. In the local
sandbox, the game runs a **listen server** in the client process. A server
can also run in a separate process on the same machine. Finding no match
server in the client process alone leaves the host location unknown.

A **bot match** has bots as all opponents. Use **remote bot match** only
when both the host location and the opposing roster are known. Public
matchmaking describes how players joined. It tells you neither where the
server runs nor who controls each opponent.

## Layers

Each layer uses only the layers above it.

| layer | what it is |
|---|---|
| **core** | `log` (bounded file, ring buffer, crash reports), `crash`, `clock`, `mem` (guarded reads and writes, pattern scan, RTTI), `build` (commit, uncommitted-changes id, build time) |
| **gfx** | the D3D11 renderer: SDF shapes, Gaussian shadows, layers, clip stacks, image atlases, outside textures; DirectWrite text (Figtree, kerning, sub-pixel phases); the input normaliser; `mesh`, a hero's skinned mesh with its idle loop drawn into a texture of its own |
| **platform** | the settings registry (`cfg::*`), JSON config and profiles, Hold/Toggle binds, the event bus (`GK_SUBSCRIBE`: ordered, timed, fault-isolated), the feature registry, probes, lifecycle (unload requests), `Triple<T>` snapshots, `steam` (avatars and profiles through the game's own Steam API), `chime` (a soft two-note alert sound, made in code) |
| **ui** | design tokens (`theme`), immediate-mode controls bound to settings, popovers, context menu, tooltips, search, the menu shell and its page registry, game art as icons; what building the menu costs, each page and card (`profile`); things switched on and off (`items`: a row with its switch, what it asks for or its details set in under it, a row of buttons, output) |
| **game** | everything read from the game: modules, schema offsets by name, entities, the local player, the view matrix, projection, heroes, rigs and skeletons, the roster, the world snapshot, screen boxes, the command, traces and line of sight, every hero's kit, abilities and modifier states |
| **script** | Lua scripts (Luau, vendored in `third_party/luau`): the header and its permissions read without running the file, one VM per script with a 16 MB cap and a 10 ms budget per callback, only for the scripts turned on, the API (`api.cpp`), HTTPS GETs (`net`), the per-script store, all on a thread of its own; what a script draws is a recorded frame the render thread replays ([scripting.md](scripting.md)) |
| **features** | one folder per feature, each registering its own settings, page and event handlers |
| **app** | `DllMain` and the init thread; MinHook detours on Present, ResizeBuffers, CreateMove, the minimap update, the whiteout panel's and the post-process controller's updates, each player pawn's outline decision and each channel's `ProcessMessages`; the window procedure; the worker; unload |
| **tools** | the offline harness, the tests, the test host, the injector, the live-session script and the data generators |

### The game layer

| file | owns |
|---|---|
| `engine` | the game's modules and when they are loaded |
| `schema`, `fields`, `layout` | field offsets resolved from the game's SchemaSystem by class and name, with the dumped value as fallback and check (`fields.h`); what the schema doesn't publish: signatures, container ABI, private structs (`layout.h`) |
| `enums`, `modifiers` | enum values (modifier states, buttons) resolved by name in the client; a pawn's modifier-state mask; its barrier left (the barrier tracker found in its modifier list by class); the next-cast bonuses on it (Arcane Surge's and Wind-Up Toy's watcher, by class, disabled ones too) and the ability each is on; Hotel Guest's checkout timer on it (the plain modifier the ability applies in the same tick as its hotel modifier) |
| `modifier_values` | two modifier values a hit depends on, summed by the game's own code over every modifier that provides them: the attacker's `ALL_DAMAGE_MULTIPLIER` for the ability that hit, and what the target's `ALL_DAMAGE_TAKEN_REDUCTION` leaves past the barrier (2 - its sum). The client's GetAllDamageMultiplier and the sum it reads the reduction with are found by shape, the match kept being the one that sums the value's number in the client's enum. Each is called on the stat context the client's stat code builds for the attacker, with the ability's handle, the target's handle and the damage written where the game's own damage-info filler puts them, as the server's damage code fills its own; the id goes in for the multiplier only, as the server's. The server's part also carries the damage info itself, which these calls lack. For your own pawn (`m_bPredictedOwner`) the client's sums can pass over a modifier for prediction, on the value numbers flagged in a table the client fills from a fixed list; that list holds neither value, and a value flagged there for your pawn isn't read |
| `entities`, `local` | the entity system and handles; the local controller and pawn |
| `view`, `projection` | the view matrix, found and checked against where the pawn looks; world to screen |
| `heroes`, `kit` | model name to hero; every released hero's abilities, every active item the shop sells and the passive ones whose proc times a hit (Lightning Scroll), with their names and icons from the game's own data (an item's is the shop's own, in colour) (`kit.generated.h`); marks drawn for what the game has no icon of (the cone) |
| `rig`, `rig_plans`, `skeleton` | which bones make a hero's figure, for any anatomy; a per-model cache that reads only the bones drawn |
| `hitboxes` | each released hero's head hitbox from its model (`hitboxes.generated.h`, written by `tools/hitboxes.py`): of the first hitbox set's shapes in a head hit group, the one with the most room around its centre. A hero's head point is that centre, placed by its bone's current transform the way the game places a hitbox (position + scale x the bone's rotation of the centre); the head bone's joint, at the bottom of the skull, when the model isn't in the table (a skin, a form), its bone isn't there, another hitbox set is in use (`m_nHitboxSet`) or the bone doesn't read as a transform |
| `souls` | each hero's unsecured souls and what a kill on them drops in a soul bag: your own from your pawn, everyone else's from the particle they carry them in (Unsecured souls) |
| `roster`, `world`, `frame` | which entities are worth reading; the `World` snapshot built each tick (each hero's slots and, ten times a second, every shop item it holds); the render thread's view of it with the matrix read that frame |
| `players` | everyone in the match from their controllers: name, Steam id, hero, team, match stats, and what their camera is on (who is watching you) |
| `screen`, `angles` | where a hero is on screen (only parts that don't swing set the box); view-angle maths |
| `command` | the CreateMove seam: the newest command in the ring, bound and handed to features (`on_command`), every write read back |
| `trace`, `los` | the engine's own point trace, and line of sight on the game's thread: self-tested, cached, budgeted. Sight counts Cosmic Veils one way, as the game's own sight check does: a veil is a flat quad of the map's collision that a trace hits only through its outward face, so a hero inside one is hidden from outside, and from inside you see out. That a veil is hit from one side only is proven in the match (the line traced back from the far end misses it); veils hit both ways stop counting. A shot's path ignores veils: bullets pass them |
| `abilities` | what sits in each slot right now (forms, copied ultimates), cooldowns, charges and upgrade tiers bought, by class |
| `orders` | whether an ability can be cast now, by the client's own check of it (ECitadelAbilityOrder): trained, hidden, passive, its resource, a charge, a ground position, every state on its owner that blocks it (stunned, asleep, disarmed, silenced, muted, rooted, chained, busy with another cast) and its own cast delay and cooldown, each class answering its own parts; found by shape from the schema's offsets, with its virtual slot in C_CitadelBaseAbility's vtable, and called through the ability's own vtable so each class's own rules come with it (about 30 hero abilities have them: Djinn's Mark waits for its marks, Bounce Pad for the ground, Puddle Punch for a spot to land; each ability's study in docs/abilities names its own); called guarded on the game thread, only on an ability by its RTTI, the reason named from the game's enum. Your own slots' answers are published for scripts |
| `convars` | console variables by name through tier0's ICvar (`sv_gravity`, `sv_friction`, ...) |
| `weapon`, `ballistics` | a gun's or an ability's bullet from its VData (`m_mapWeaponInfos`), an ability's entity projectile (`m_mapProjectileInfos`), and their flight: speed along the aim, gravity added each tick before the move, range and lifetime |
| `vdata`, `properties` | an entity's VData and the keyed maps in it; an ability's property by name from the game's own evaluator, marked Live (your hero's), Client (another hero's: what the client knows of them), Formula (another hero's ability with no entity on the client: the evaluator's own GetValueWithUpgrades on a view of ours, with their networked upgrade bits and a stat context the game builds for their pawn) or Base (the VData's text, "8m" in units). Each ability class keeps a view per property its code reads, listed in one array: the initializer, the remover and the evaluator are found by shape, the array only walked when exactly one remover names it, and each view checked to be still in it before the call; the formula's pieces are found from the evaluator and its refresh (docs/abilities/values.md). A hero's stat (`stat`, ids by name in `stats.h`): the stat calculator GetValueWithUpgrades asks, on a context built for the pawn with ability id 0, as the game's movement code does |
| `camera` | turning your view: a bounded, damped step toward a direction, written through CCitadelInput's own SetViewAngles and read back through GetViewAngles (the newest pending mouse sample's angles, else the input's), both found by shape and their displacements checked against each other; the input is the `this` of the CreateMove call in progress, so only the command hook turns the view |
| `bullet_speed` | a gun's speed with the shooter's items and buffs (the speed override modifier, then `EBulletSpeedIncrease`), from the client's own resolver: found as the one function that names "BulletSpeed" and loads 0xB2, its reads checked against the schema, called with a bullet of our own that draws no random number |
| `motion` | the game's walk move, one tick at a time: friction and acceleration on the ground; drag, air control and gravity in the air |
| `chat` | a line in the match chat through the chat box's own send (`CCitadelChatController::SendChatTextMessage`), with the channel built as the chat box builds it: type 1 the team, 2 everyone, and the target from the send's own target call; queued from any thread, sent one a second on the game thread; control characters dropped. Scripts' `chat.*` |
| `console` | a console command run as if typed in the game's console, through the engine's own console command method; queued from any thread, sent on the game thread; one line each. The live test harness only (map, team, hero, shop, cheats) |
| `items` | the shop's items from the game's data (`items.generated.h`, written by `tools/items.py`: name, shop name, id, tier, slot, price, active, sold, Street Brawl, its own numbers with the stat each adds to, the items it is built from), the price with what you hold (`cost_with`: less each held part), and the items a pawn holds: each `citadel_item` ability's subclass id is the item's id |
| `spread` | the spread of a gun's next shot, in degrees, from the client's own functions: the sum of the scaled current spread, the penalty and the fire spread, through the wrapper a shot is fired from (0 for a perfect first shot at rest); each bullet's pitch and yaw move by up to that much, so it is the cone's edge |
| `server` | the match's server, when this process hosts it (the sandbox or a map loaded from the console is a listen server: `server.dll` runs beside the client). Its entity system by the client's own signature, checked by the server's identity at the local pawn's index carrying the client's handle (the same index, and the server's serial cut to the bits the network sends: the server keeps a wider serial than it sends, its mask read from every networked-handle encoder in `server.dll`, which must agree); the ability clock (the globals' current time less the game rules' paused ticks, pinned while paused) from the one function the server's abilities read their time through. Its offsets resolve from its own schema scope once it is loaded (`schema::resolve_module`) |
| `net` | the network clock as the client sees it, in any match: the tick length (the local pawn's simulation time over its tick base), how many ticks after its client tick a command runs (the controller's predicted `m_nTickBase`), and the commands in flight (the newest the server says it ran, `m_nLastCommandNumberProcessed`), each the most over the last half second since CreateMove sometimes reads a snapshot's value before prediction runs again |
| `lagcomp` | the server's rewind for a shot (docs/lagcomp.md): the command's `client_tick` while it lies within the window (200 ms, read from the server's own test) of the server's tick less latency, no further back than `sv_maxunlag`, each player put back a tick and the lerp before it; how many ticks a command's tick may be moved back (`deepest`) and the tick the others go back to (`target`). Read from the listen server when available. In remote matches, rebuilt from the client (`net`, the window from the loaded `server.dll`'s code, the lerp the hideout's server kept or the server's own formula) |
| `melee` | every hero's melee (`CCitadel_Ability_HoldMelee`) and Puddle Punch read from the server, since the client is sent another player's melee state not at all (LocalPlayerOwnerAndObserversExclusive): the state, the attack type and its `AttackData_t` from the hero's VData (its timeout found in the code that tests it), and the hits it has queued (the vector found from the function that fills it); our own parry from the client |
| `outline` | the game's own outline pass for player pawns ([docs/chams.md](chams.md)): the function that answers how each pawn is outlined this frame (a mode, a colour, an edge width, how far up the fill reaches), found as the one that reads `citadel_player_outline_enemies` and checked by its one caller; `on_decide` hands each answer to features on the game's main thread; the fill material's slot in the client's precache table, and the fill material's text at another strength |
| `material` | materials made at runtime from KeyValues3 text by the engine itself: tier0's `LoadKV3` by its exported name, the material system's create (`VMaterialSystem2_001`, its slot by shape); the text and name stay on the process heap and a made material is never released |
| `netsend`, `mapline` | client messages sent the way the game sends them ([docs/netmsg.md](netmsg.md#sent-messages)): a message by its protobuf name built by its own factory (`<message>_t`'s binding slot), filled from protobuf bytes (`protobuf`'s `Writer`) by `networksystem.dll`'s parse, posted through the event system the game's own MapLine send posts with; queued from any thread, sent on the game thread as it builds a command, a group in one command; `mapline` a stroke on the team's map in world units, with the game's own timings (a point drawn 5 s, gone at 8 s) |
| `minimap` | the game's own minimap: each team record's rows (`m_vecFOWEntities`: entity, class, shown, health and position as bytes), the map's box from the game rules, a position as the row's bytes the way the game decodes them; CHudMinimap's update, found as the one function its constructor registers that reads the rows; a `Pass` of edits that hold for one update and are put back after it, each only where the row is still the same entity and holds what was written |
| `screen_fx` | what Eternal Night and Snowblind draw over your own view, and leaving it out. The particles each one puts on your screen: their names blanked in the modifiers' VData (the game's own lookup by ability id, each step checked by its RTTI class; only a name reading as the path the particle table gives that field), put back when the option goes off and at unload. Eternal Night's colour table: the post-process controller's per-frame update (the slot of `CCitadelPostProcessingController`'s vtable that walks its states, every offset read from that code), where each Blinded entry for your hero ends before the update runs, while the darkness modifier holds you. Snowblind's whiteout: the HUD panel's update, run with `SCREEN_WHITEOUT` cleared on your hero and set back right after |
| `survival` | whether a hit can kill a hero at all, the one verdict every kill call uses (Assassinate, the ability marks, Killing Blow, scripts' `game.spirit_hit`): dies, can't die (immune to that kind of hit: bullet, spirit or execute; `UNKILLABLE` or `UNKILLABLE_HIDDEN`; Cheat Death's immunity, `CModifier_CheatDeathImmunity`, found by class since its unkillable flag is set in the server's code), saved (Cheat Death, Christmas Miracle or Victor's Shocking Reanimation ready: an item's readiness from the match's server entity, its cooldown end and paused remainder; the ultimate's from the player data), or unknown (a Mistletoe link on them, or any of those unread) |
| `midboss` | the health fraction under which the Mid-Boss roars ("MidBoss.LowHealth", heard by every player) when a given team hits it: `m_flLowHealthSoundHealthFraction` moved toward its Leading value by how far that team is ahead, or toward its Trailing value by how far behind, from the client's own function for it. The boss itself is a world unit (`C_NPC_MidBoss`), kept while out of view and never dropped for nearer units; `m_bHasPlayedLowHealthSound` says it has roared |
| `protobuf`, `netmsg`, `fired`, `hits` | the messages the client receives ([docs/netmsg.md](netmsg.md)): a message filter installed on each network channel around its `ProcessMessages` (CNetChan's slots found by shape in `networksystem.dll`), each message's id and protobuf from its own vtable, written out through the protobuf's own virtuals and read field by field (`protobuf`: the wire format, and the game's own descriptors embedded in `client.dll`, so field numbers and message ids come by name); `on_message` for the ones read; every bullet the server says was fired (`fired`: GE_FireBullets, where from, which way, its speed, radius and range overrides, ended early by GE_RemoveBullet); the damage the server reports (`hits`: k_EUserMsg_Damage, before and after the target's mitigation, so each of your spirit hits measures what the target took) |
| `casting`, `threats` | every enemy's cast under way, from the match's server (in its delay, channelling, just gone off; its delay and channel; where the caster stands and faces), their four abilities and their active items (an item's entity is found by its subclass id); how each kit ability and active item reaches an enemy hero, from the game's data (`threats.generated.h`, written by `tools/threats.py`: delivery, timing, reach, size, the time it lands after going off, what it does, whether invulnerability stops it; where the server's code shows a delivery its data doesn't, the code's) |

### Features

| folder | what |
|---|---|
| `esp` | Hero labels, portraits, health, ability and parry cooldowns. Drag elements on the menu preview only. World ESP includes troopers, air orbs, ground orbs with an optional team filter, and the enemy Guided Owl. |
| `aim` | target pick (heroes first, then Graves' Deadheads and Ghouls, then troopers, then soul orbs, whatever the priority; a Deadhead aimed at its origin, its one hitbox sphere's centre), headshot ratio, the hand model (`motion`, `hand`), pSilent on the command, the FOV circle; Backtrack: a hero out of sight now is a candidate where a record of it is in sight (`combat/backtrack`), and the shot's command and every one until its bullet lands say the record's tick; Unsafe mode's locks and the correction limits (`limits`): without Unsafe mode (a toggle on Settings / Menu) the Head aim point is locked, Hit chance and the headshot ceiling have caps, and a saved value or a key's value past a lock is brought back inside it each frame; the correction limits are fixed (100 u along the line of sight, 80 u sideways, 80 u up and down, 170 u in all), always applied with or without Unsafe mode and not set from the menu; they take the whole turn (onto the target, or past it for a miss) as a distance at the target's range in the view's axes (X along the line of sight, Y sideways, Z up and down), both shots carrying the gun's bias and recoil; a candidate past the limits isn't picked, and the led point's turn is judged again and refused whole before the hand eases any of it, as is any turn of 90 degrees or more |
| `trigger` | fires while a target is under the crosshair |
| `reload` | The gun and owner must both allow Active Reload. The tick interval comes from the network clock (`game/net`). The weapon's times run on the abilities' clock, which stops while the match is paused, so the command's time is the pawn's simulation time less every paused tick (`game/rules`: m_nTotalPausedTicks). The configured delay starts on the first safe tick and is capped within the window. A pause shifts the window but the pawn handle, gun and original start time identify the reload. Each reload ends with a `[reload]` log line: the window, the command times seen, and what stopped a press when none went. |
| `combat` | what aim and trigger share: candidate targets, line of sight, the gate (game focused, menu closed); the prediction: a target's path stepped forward a tick at a time (`forecast`), stopped at a wall one trace finds along a hero's run (from just outside its box, at knee height; a stop, not a slide, as the wall's angle isn't known), the first meeting of a projectile with it (`intercept`), and the local gun's lead (`lead`); melee and Puddle Punch coming at us (`incoming`): a hit the server queued on us, or a dash that will trigger (at its timeout, at the ground for one that waits for it, or on contact) with us in its cone, when; whether a shot can't miss (`sure`): the target stepped forward under every input it could hold from now on (as it moves, stopping, running toward 16 directions at its top speed from the game's stat calculator, four jumps at the jump's VerticalSpeed), each path checked against the projectile's flight, a hit being the projectile's sphere touching the hero's core (the middle 70 % of its collision box's height, 60 % of its half-width). A dash, a movement ability, an item or a wall isn't counted. Spirit damage as it reaches health (`damage`), in the server's order: the caster's ETechDamageScale, the target's ETechArmorDamageReduction (both from the stat calculator), then the target's barrier (the barrier tracker in its modifier list). Who draws the circle at the crosshair (`circle`). Incoming abilities (`threats`) use the [attack classification](dodge.md) to distinguish observed direct shots, selected victims, tracked items, caster pulses and impact areas. The area predictors (`landing`) time the first blast or tether from a measured stop or traced impact. Each hero defense (`guards`) supplies a protection interval that must cover the incoming event (`counter`). Dash planning (`sidestep`) checks eight directions against the flight or impact area, across the range of dash distances a slow permits and at each command before the exit closes. Heroes left out of a pick while invisible, or while what is aimed can't hurt them (`targets`: invisible, and `game/survival`'s bullet_immune and spirit_immune, from each hero's modifier states; never on unknown states). Each other hero as the client showed it on each command, keyed by the command's tick (`history`: a second of feet, box and velocity), and a shot at one of those records (`backtrack`): aimed at the record shown on tick (now + flight - shift), only when the flight is no longer than the shift, so the point is a record and never a forecast; the Hold keeps every command's tick moved until the bullet lands |
| `abilities` | Hero-scoped binds, [cast requests and prediction](casting.md), Stone Form, Killing Blow and Assassinate. Guided Owl marks ready lethal targets in red and near-lethal targets in orange, with optional distance and alerts. Damage estimates require readable resistance and barrier. Assassinate's also requires the ability clock, your damage multiplier on the target and the target's damage taken reduction (`game/modifier_values`), and no next-cast bonus bound to Assassinate; a mark that can't be confirmed shows "?". Every kill call asks `game/survival` first: no kill mark, Killing Blow press or Assassinate shot on a hero who can't die now or has a save ready, "?" where that isn't known, and Assassinate's Lowest health priority ranks such a hero after the rest. |
| `dodge` | [Attack classification and timing](dodge.md). The menu and command scan share the same prediction models. A protective ability must cover the predicted impact interval. The dash, Counterspell and the hero's ability answer in the order the player sets (`order`): each says whether it can take an attack, and one lower in the order leaves it to one above that can ([Who answers](dodge.md#who-answers)). |
| `hud` | keybind list, spectator list, notices |
| `scripts` | the Scripts pages (the Library, where each script is turned on once what it asks for is allowed, and a page per script that is on), and the replay of each script's panels and world marks |
| `scoreboard` | every player's avatar, hero, K/D/A, souls, damage, healing and objective damage, a card per team, and a button to their Steam profile |
| `developer` | status, probes, events, log, the menu's cost (Menu: the whole frame, each page, the slowest cards, floating windows and submitted draw calls by layer), the live tests (movement, fire, backtrack, lead, cast, console, shop); the rewind's ticks, settings and each enemy's history against the server's own positions (Game / Rewind); each hero's top speed from the stat calculator next to the fastest you ran (Movement); the messages the client receives (Net: each id's count a second, the bullets fired lately, the last of each message read in its descriptor's own names) |
| `settings` | menu look, config profiles, unload |
| `chams` | [Model and Outline fill](chams.md). The scene pass draws covered enemy surfaces first and visible surfaces with normal depth. The outline path supports health fill and opacity. |
| `mapdraw` | an arrow on the team's map (`game/mapline`) where each enemy the client can place is, pointing the way it faces: a networked one at its position with its eye angles, one the game's minimap shows but the client isn't sent at the row's position, heading from where the row went (a diamond until it moves); a dead one gets none. Skip enemies on the map uses the original team rows before local icon edits. It skips visible icons and waits for missing or stale rows. A new arrow when an enemy moves half an arrow or turns 30 degrees (at most every "New arrow every" seconds) or before its last one fades; one arrow every 0.2 s at most, the game's own drawing pace (`logic` is the pure part). What it sent and how many of its points came back: Developer, probes, Map drawing |
| `minimap` | enemy heroes on the game's own minimap, its icons and death markers: an enemy the client has networked and alive is shown where it is now; one dead by its player's data is marked dead, not revealed; one the client isn't sent stays the game's (`logic` is the pure rule). What it did in the last update: Developer, probes, Minimap |
| `midboss` | a notice, and a soft chime (`platform/chime`, made in code, never above -18 dBFS), when the Mid-Boss loses health with neither you nor a living teammate within 1600 units of it: the client isn't told who hits it, so that is the enemy team. A second notice when its health comes within 10 points of where it roars for the enemy team. Health read while the boss is out of view decides nothing (`logic` is the pure rule). What it sees: Developer, probes, Mid-Boss |
| `screen` | Visuals / World, the Screen effects card: Eternal Night's darkness and Snowblind's whiteout (and a snowball's splat) left off your screen, through `game/screen_fx`. Slows and the like still apply. What each part did: Developer, probes, Screen effects |
| `crosshair` | our own crosshair (dot, cross, circle, T, classic) at the screen's centre and the spread ring: the gun's spread read on the game thread each command through `game/spread`, its radius tan(spread) x the live focal length; a gun with several pellets a shot (its record's `m_iBullets`) draws a circle on the cone's edge in shotgun mode. What it reads: Developer, probes, Crosshair |
| `parry` | The melee and Puddle Punch checks use `combat/incoming`. A light melee is read from the attacker's predicted modifier states (its press and its release) and its swing particle ([Light melee](parry.md#light-melee)). Optional [Counterspell](dodge.md#counterspell) requires item ownership, readiness and an eligible incoming effect, or a timer on your own hero that ends in a hit: Knockdown's stun, [Hotel Guest's checkout](dodge.md#hotel-guest) (one press per timer). A defense marks the command to avoid a second action. |

## Threads

- **worker**: reads the game and decides. Each tick `game::tick()` runs the
  roster (a full entity walk ten times a second) and builds the `World`, then
  `ev::tick` runs. Features declare what they need (`roster::want`).
  Short updates aim for a 4 ms start interval using a private waitable timer.
  Only snapshot collection can run at normal priority. A tick lasting at
  least 1 ms keeps the worker below normal for the next 250 ms. Maintenance
  stays below normal and missed updates never run back to back. The Worker
  pacing probe separates peak start interval, wake lateness and work time.
- **render** (Present): `ev::frame` refreshes `game::frame()`, the newest world
  plus the view matrix read now, so drawing follows the camera exactly. Then
  `ev::draw_world` (pixels), `ev::draw_hud` and the menu (logical units).
- **scripts**: every script's callbacks (`on_tick`, `on_draw`, `on_key`), each
  under its time budget; never the render or game thread. It sleeps until
  something is due or the menu wakes it. Web requests run on a background
  thread of their own.
- **game** (CreateMove): after the game builds the command, `on_command` hands
  it to features to edit. Every line-of-sight trace runs here too, where the
  game itself traces; other threads read what it published.
- **the game's main thread** (its UI scheduler): the minimap update, where
  `game::minimap::on_update` hands features the rows to edit before the
  game's code copies them. The minimap feature gets the enemies from the
  worker through a Triple of its own. Each network channel's
  `ProcessMessages` runs here too: the message filter is installed around
  each call and every message read is handed to `netmsg::on_message`. Each
  player pawn's outline decision runs here as well, every frame:
  `outline::on_decide` hands features the game's answer to change, and chams
  gets the heroes from the worker through its own Triple. So do the whiteout
  panel's update and the post-process controller's (`game/screen_fx`), with
  what is wanted and your hero's handle published by the worker.

The worker publishes each `World` through a lock-free triple buffer
(`platform/snapshot.h`), one per reading thread, so a reader always gets a
whole snapshot. `gk_tests` races a writer against a reader over a 2 KiB struct
and counts zero torn reads in millions.

Unload runs in reverse: events off, the menu closed (the raw mouse given
back), the window procedure restored, hooks disabled, threads still inside a
hook waited for, GPU objects released, the config saved, the log closed, the
DLL freed. A new build can then be injected into the same game.

When the game quits with the DLL still loaded, none of that runs. Windows
ends every other thread, then runs the DLL's static destructors. Worker
threads kept in static storage are a `StaticThread` (`core/thread.h`), which
lets go of a thread nobody joined instead of calling `std::terminate`.
`gk_host` quits a second stand-in game with the DLL loaded and requires exit
code 0.

## Finding things in the game, and game updates

Nothing is an absolute address. Each kind of fact is found a different way,
and each one fails on its own, with the reason in the log and on the
Developer page:

| what | how it is found | a game update that changes it |
|---|---|---|
| field offsets (health, team, position, ...) | by class and field name in the game's SchemaSystem, on every load | is picked up; the log says what moved |
| what an entity is (hero, trooper, soul orb, the owl, Graves' Deadheads and Ghouls) | its exact RTTI class name (`roster::classify`) | a rename drops that kind; `gk_tests` checks each name is in the installed client |
| enum values (modifier states, buttons, observer modes) | by name in the client's enumerator records; a scoped enum (`PlayerConnectedState::`) by the enum's own name and its table | is picked up; the log says what moved |
| Steam (avatars, profiles) | the game's `steam_api64.dll` exports by name, the interface accessors by prefix (`SteamAPI_SteamFriends_v`) | a new interface version is picked up; without the DLL, no avatars and profiles open in the browser |
| the entity system, the view, CreateMove | byte patterns with wildcards over addresses and displacements (`layout.h`) | is picked up unless the fixed bytes change; then that part is off |
| CreateMove's helpers (input context, GetUserCmd, the ring) | from CreateMove's body, accepted by shape and by the constants they use | the same |
| the minimap update | CHudMinimap's vtable by its RTTI name, the code that loads it (its constructor), the functions it registers there (`lea rdx,[rip+fn]` before a call), and of those the one that reads `m_vecFOWEntities` at the schema's offset | is picked up unless the class is renamed or no longer registers it; more than one match and it isn't hooked |
| the whiteout panel's update (screen effects) | `CCitadel_Hud_ScreenEffect_Whiteout`'s vtable by its RTTI name, its constructor, the functions it registers, and of those the one that loads the string `whiteout_strength` | is picked up unless the class is renamed or the name moves; none or several and Snowblind's whiteout stays, with the reason |
| the post-process controller's update (screen effects) | `CCitadelPostProcessingController`'s vtable by its RTTI name, and the one slot whose function walks every state's record, steps back one entry at a time and compares each entry's pawn; the record's and the entry's layout are read from those instructions | is picked up while the walk keeps its shape; none or several and Eternal Night's colour stays, with the reason |
| the outline decision (chams) | the console variable `citadel_player_outline_enemies` by name: its registration (`lea rdx,name; lea rcx,variable`), then the one function that loads the variable's value; its one caller must set the width's and the fill's defaults (4 and -1) just before the call | is picked up unless the variable is renamed or read elsewhere too; then chams is off, with the reason |
| the fill's material (chams) | its name `materials/dev/glow_health_color.vmat`, loaded once, by the precache code that stores the name, then the slot's address 0x10 further on; the material system's create as the first interface slot that opens by allocating and tags the name as `vmat`; `LoadKV3` by its exported name | is picked up unless the name or the table's layout changes; then the fill is the game's own, faint, with the reason |
| received messages | `networksystem.dll`'s CNetChan vtable by its RTTI name: `ProcessMessages` the slot that names itself to the profiler, the filter add and remove the slots that push to and pull from the vector it reads; each message's id and protobuf offset from its own vtable's shape, each protobuf's cached-size pair checked; message ids and field numbers by name from the game's descriptors in `client.dll` | is picked up while the shapes hold; a second matching pair, or none, and nothing is read, with the reason |
| the console command queue (the live console) | engine2.dll's import of tier0's `CCommandBuffer::AddText` (by name), the functions that call it, then the one `CEngineClient` vtable method (its RTTI vtable) that calls one of those; the interface object's vtable must be that one | is picked up unless the method stops calling into the queue; none or several and the live console is off, with the reason |
| a client message | `<message>_t`'s vtable by its RTTI name: slot 5 its id (`mov eax,id; ret`), slot 3's body the factory it registers (`lea r8,[rip+factory]` with `mov edx,id`), the factory's allocation its size (`mov ecx,size`). `gk_tests` checks the MapLine's id against the `.proto` enum and refuses a name the client doesn't have | is picked up unless the class is renamed or registers differently; then that message isn't sent, with the reason |
| the parse and the post | `networksystem.dll`: the call before "Protobuf parse failed" in `CNetworkMessages`' unserialize, the one whose opening clears the message (both paths must agree). `client.dll`: the game's MapLine send (the one function storing `CCitadelClientMsg_MapLine_t`'s vtable), each global it loads followed by a slot read off it; at runtime the one holding engine2's `GameEventSystemClientV001`. `gk_tests` finds both and refuses a copy without the parse's message | is picked up unless the unserialize or the send changes shape; then no client message is sent, with the reason |
| the chat box's send | its opening bytes, once in client.dll, then its body: the channel-type test, the job it allocates, and the target call (`mov rcx,[rip+global]; mov rax,[rcx]; call [rax+slot]; cmp [rdi+8],rax`) giving the global and the slot. `gk_tests` finds it in the installed client and refuses a copy without the target call | is picked up unless the opening or the target check changes; then scripts' chat is off, with the reason |
| the active reload window | the schema's fields by name; gk_tests checks that exactly one function in the client reads them all together (the window's fraction and duration, the delay start, end and paused time, `m_bInReload`, `m_bCanActiveReload`) and that every button pressed is the client's `IN_` value | a renamed field turns the feature off with a reason; a changed formula fails the test |
| where the Mid-Boss roars | the client's copy of the server's threshold function (its HUD draws the roar marker with it): the one function that loads `CNPC_MidBossVData`'s base and Leading fractions as a pair at the schema's offsets and also loads the Trailing one; called with the boss's VData only when that VData's class name says Mid-Boss | is picked up while the loads keep that shape; none or several and the alert goes on without the roar point, with the reason |
| a gun's spread | the one function that computes `mulss x,[r+m_currentSpread]; addss x,[r+m_flSpreadPenalty]; addss x,[r+m_currentFireSpread]` at the schema's offsets, then the one function that calls it and compares the record's `m_bFirstShotPerfectAccuracy` | is picked up unless the sum or the check changes shape; none or more than one and the crosshair draws no ring |
| the match's server (melee) | `server.dll`'s schema by name; its entity system by the client's signature; the ability clock by its code's shape (the rules and globals loads, the current time's and the tick's displacements read from it); a melee attack's timeout as the field the timeout test compares (its state start checked against the schema's); the queued hits' vector from the function that logs "Melee lagcomp was clamped" and appends 0x40-byte records; the networked handle's serial mask from every encoder (`and ecx,7FFFh; shr eax,15; and eax,<mask>`), all agreeing; the rewind's window from its test (`cvttss2si; cmp eax,<ms>`, the scale read from the `mulss` before it). `gk_tests` runs each on the installed `server.dll` and checks each is refused when its shape is gone | is picked up unless a shape changes; then auto parry waits with the reason, and Backtrack stays off with its own |
| a hit's damage multiplier and damage taken reduction | GetAllDamageMultiplier by its shape (no modifier property: 1.0; each value divided by 100; the sum's answer read as type and float; a default of 1.0 set lazily), the one of that shape that sums `MODIFIER_VALUE_ALL_DAMAGE_MULTIPLIER`'s number in the client's enum; the client's one read of `MODIFIER_VALUE_ALL_DAMAGE_TAKEN_REDUCTION` by its shape the same way, with its 2 - x and its default of 1.0; both called sums must check the modifier values' cache key and hold the same filter for a predicted owner (its test of `m_bPredictedOwner` at the schema's offset, the table's holder and displacement, both skips landing together). The reduction's sum must keep its answer in the room the read gives it (0x20 bytes below the modifier part it passes) and write it as two aligned 16-byte stores; the read must fill that part just before from a damage info, and the filler's slots for the ability, the unit hit and the damage are read from its stores, each after its read of `m_hAttacker`, `m_hAbility`, `m_pEntity` or `m_flDamage` at the schema's offset. The stat context builder's last stores must end at the context's size. `gk_tests` finds them all in the installed client and refuses copies with each check broken | is picked up while the shapes hold, and when the enum renumbers; none or several and no Assassinate estimate is lethal, with the reason |
| the trace chain | one native caller by pattern, then calls at fixed offsets; each function's whole body hashed, and hashed again with every rip-relative displacement and 32-bit branch or call target counted as zero (decoded with MinHook's hde64, plus the SSE4 and VEX forms it doesn't know) | a relink (addresses moved, every instruction and size the same) is accepted; any other change in those bodies turns line of sight off (fails closed) |
| ring size, entry stride, protobuf offsets, the screen matrix offset | constants, cross-checked where the code allows (the ring's against GetUserCmd's own constants) | needs a new value by hand |

`gk_tests` maps the installed `client.dll` (found through Steam, or
`GK_CLIENT_DLL`) and runs every resolver on it, so after a patch one run says
what still resolves. `python tools/schema.py --check` reads the schema from
the same file on disk (the class records in `.data`: names, sizes, field
tables, bases) and compares every `Offset` and `Size` in the code with it;
`--fix` rewrites the numbers that moved. `tools/schema.py <Class>` prints a
class with its inherited fields, `--grep <regex>` finds a field anywhere: the
way to look a new field up.

`python tools/build_watch.py` reads Steam's build id from the app manifest
beside the game. On a build it hasn't checked, it runs `gk_tests` and the
`--check` of schema, items, threats, game_art, melee_data, particles,
hitboxes and souls against it, and compares each check with the last build's run:
**off** (failing now), **moved** (still
passing, at another address or slot: found again by name or shape), **changed**
(still passing, another count or value) and **passing again**. Only the cases
that read the installed game (`gk_tests` prints a `GAME` line after each) are
compared detail by detail; the rest only count when they fail. The report and
the run it compares against go to `%APPDATA%\gronkadl\builds\`; `--watch N`
looks every N minutes.

`python tools/anchors.py` heals a broken pattern from the last good build.
Each pattern the code searches a whole module for (an anchor; the tool's
table is checked against every such search in the code) is recorded in
`tools/anchors.json` on a good build: the function its match sits in (the
unwind table's; a leaf without an entry is its matched instructions), that
function's size, its fingerprint with every rip-relative displacement and
32-bit branch or call target counted as zero, where the match sits, its
instruction sequence and the strings it references. On a build where a
pattern no longer finds that code as the code takes it (the first match, the
only one, or all), the function is found again: **relinked** when one
function has the recorded size and fingerprint (the new pattern keeps the old
one's length and wildcards, with each relocated byte a wildcard, so every
offset the code takes into the match holds); **changed** when the candidates
(the functions referencing a recorded string, else those of about its size)
are ranked by how much of the instruction sequence they share. `--fix`
rewrites `game/layout.h` only for a relink, or for a changed function that is
clearly the one (90 % alike and 5 points ahead) whose matched instructions
kept their lengths and whose new pattern matches as the code needs; the rest
are printed. Then `gk_tests` checks each resolver's shape as always.
`--selftest` breaks each anchor on purpose, its pattern and (in a copy) its
code, and requires every heal to land where the anchor was.

## Air orbs and ground orbs

The player data books the two kinds of soul orb apart, `m_iCreepGoldAirOrb`
and `m_iCreepGoldGroundOrb`, and the menu uses those names.

An air orb is `CItemXP` (entity `item_xp`; prefabs `xp_orb`, `xp_orb_trooper`
and others in `scripts/misc.vdata`): the orb a trooper, hero or objective
sends up, which a shot secures or denies. A shot takes it only between
`m_flAttackableTime` and `m_flEndAttackableTime`: before, it is rising out of
the body (drawn faint, never shot); after, it is spent, though the entity can
linger (dropped from the world). Aim and trigger target only these.

The server gives an air orb the team of the side that didn't make the kill:
a trooper's or hero's own team, or, for a neutral, the team opposite its
killer. A shot from another team secures it; one from the orb's own team
counts only while denying is allowed (`citadel_orb_allow_deny`), as a deny.
Visuals / World / Air orbs draws the two in separate colours.

A ground orb is `C_Citadel_Pickup_AssignedCurrencies`, prefab
`dropped_soul_orb`, which the server's trooper-death code spawns under the
trooper with the missed bounty. It is vacuumed up by its own team from 659
units and expires (`m_bSameTeamOnly`, `m_eCollectionMethod = VacuumTrigger`);
once taken it flies to its `m_hVacuumTarget` and is dropped from the world.
When one is collected or runs out the server clears its `m_bActive` and hides
or removes it a moment later, so an inactive one is dropped too.
Visuals / World / Ground orbs shows these drops. Our team only is on
by default and hides unassigned drops as well as enemy drops. The filter
leaves air orbs alone. Ground drops cannot be shot.

Grey Talon's Guided Owl in flight is `C_Citadel_Projectile_Guided_Arrow`,
a networked projectile of its own class: ESP marks an enemy's where it is.

## Unsecured souls

Souls from jungle troopers and their orbs, breakables, world pickups and soul
bags come in unsecured (the game's "Haunted Souls"). They count in the
balance (`m_iGold`), and the pawn's currency slot `EDeathPenaltyGold`
(`m_nCurrencies`) says how many of them are still unsecured. Lane troopers
and hero kills are secured at once. Once a second some of the pile secures:
a fixed amount growing with the match minutes, a share of the pile, more for
a hero behind the enemy team's average net worth. A purchase lowers only the
balance; when the refund window closes, the pile is cut to what is left, so
secured souls go first.

A death drops min(balance, pile) and clears the pile. A soul bag
(`citadel_pickup_soulbag`) spawns only when that is more than
`citadel_player_neutral_gold_drop_min` plus
`citadel_player_neutral_gold_drop_min_increase_per_minute` for each whole
match minute; it holds exactly that, and taking it makes those souls the
taker's unsecured souls. The bag is taken by a heavy punch on a sphere of
`m_flCollisionRadius` (7 units), and the server scales the bag from 1 to 8.5
by its souls (the scene node's `m_flScale`, which every client is sent); it
raises the bag by that scale times the radius, plus 8, so it clears the floor.
Dropped souls draws a circle as big as that sphere around each bag.

`m_nCurrencies` is sent only to the pawn's own player and those watching
them, so `game/souls` reads only your own there. Every other hero's comes
from the particle each hero holding unsecured souls wears,
`particles/generic/holding_gold_neutral.vpcf`, which the server creates with
no recipient filter (every player, no visibility test): its control point 1
is set to the pile remapped from 0..2000 to 1..5, clamped, each time the pile
changes. Exact below 2000, "2000 or more" there. The server destroys the
particle when the pile runs out and while the hero is obscured or invisible
to enemies, so after a destroy the pile is unknown until it is made again;
one made before the DLL loaded can't be tied to its hero until its next one.
Those slots are followed past the particle list `game/particles` keeps,
which drops the oldest.

Under Visuals / Players, Unsecured souls has its own switch and text
colour. The colour of dropped bags is separate. The label shows what
a kill would drop in a bag, when the
pile and the balance are known and a bag would spawn. The match minutes are
counted on the ability clock less `m_flGameStartTime`, from the pre-game
wait on; that the server leaves paused time out the same way isn't shown.
`tools/souls.py` reads the particle's range from the server's code next to
its path, the bag minimum's defaults from their registrations and the
bag's radius from `scripts/misc.vdata` into `game/souls.generated.h`, with a
`--check`. The bag minimum's convars belong to the server: a server that
changes them isn't seen.

## Hexed heroes

Every hero is named from the player data's `m_nHeroID` first, and from its
model only when that doesn't read. The model still says whether a form is
worn. Sinclair's Rabbit Hex and Baba's hex swap a hero's model for a rabbit
or a pigeon. The hero is still named as themselves, from the player data's
`m_nHeroID` (mapped through each hero's `m_HeroID` in `heroes.vdata`, in the
kit), else from what that pawn was last seen as; never as the form. Aim takes
the middle of the form's body from its own bones, whatever the point setting
or the headshot limit says.

## Players and who is watching

Each player has a controller (`CCitadelPlayerController`, entity slots
1..64): their name, Steam id (0 for a bot), team, connection state, and
`m_PlayerDataGlobal` with the hero, level, souls, K/D/A, damage, healing and
objective damage the scoreboard shows. The match relay (GOTV, `m_bIsHLTV`) is
one of them: left off the scoreboard, but a spectator like any other.

The spectator list is spectator cameras only: someone watches you when the
pawn their controller has now (`m_hPawn`: the observer pawn while dead or
spectating; `m_hHeroPawn` only when that doesn't resolve) has observer
services whose mode is `OBS_MODE_IN_EYE` (first person) or `OBS_MODE_CHASE`
(third) and whose target is your pawn. That covers dead teammates, spectators
and the relay. A living player's own camera is `OBS_MODE_NONE`, so someone who
can merely see you is never on it; free roaming watches no one.

Avatars come from the Steam client the game already runs: someone who isn't
your friend has no avatar until Steam has fetched their information, which
the first ask starts. The profile button opens the Steam overlay on them, or
the browser when the overlay is off.

## Data the tools generate

All from the installed game, through ValveResourceFormat's CLI
(`tools/source2.py` finds the game through Steam and the CLI).

| tool | writes | used by |
|---|---|---|
| `game_art.py` | `assets/game_art.png` (every hero's icon and card, every ability icon, every active item's shop icon, the drawn marks), `game/kit.generated.h` (heroes with their hero ids, abilities, names, forms, how each is aimed), `game/hero_names.generated.h` | the menu, ESP, `game/kit` |
| `hero_models.py` | `%APPDATA%\gronkadl\hero-models\<hero>.ghm`, a cache (about 300 MB, not committed) | the ESP preview |
| `rig_fixture.py` | `tools/tests/rigs.generated.h`: every hero model's skeleton | `gk_tests` (rig selection on every real model) |
| `hitboxes.py` | `game/hitboxes.generated.h`: each released hero model's head hitbox (bone, shape, its ends or bounds and radius in the bone's space, hit group, the set's index) | `game/hitboxes`, the head aim point |
| `souls.py` | `game/souls.generated.h`: the carry particle's path and range, the soul bag minimum's defaults, the bag's radius (Unsecured souls) | `game/souls` |
| `ability_study.py` | `docs/abilities/<hero>.md`: each ability's data, with a hand-written study kept between runs | people |
| `fa_icons.py`, `vendor.py` | the icon font, Figtree and nlohmann/json, from curl downloads | the build |

`game_art.py --check`, `hitboxes.py --check`, `souls.py --check` and
`hero_models.py` (without `--apply`) say whether the outputs still match the
installed game.

A model keeps its hitbox sets in its first embedded mesh (mesh 0's data block,
the first `MDAT`), in the order `m_nHitboxSet` indexes them. A `CHitBox` is in
its bone's space: a box from its min to its max bounds, a sphere at its min
bounds, a capsule between the two, with its radius. The bones in a model
state are 0x20 bytes each: position, a uniform scale, then the rotation as a
quaternion x, y, z, w. The client's hitbox trace copies them whole as the
hitbox transforms, and the physics places a sphere at position + scale x the
centre turned by that quaternion, its radius times the scale.

A `.ghm` is little-endian: a 32-byte header (`GHM2`, vertex, index, bone and
frame counts, fps), 28-byte vertices (position, snorm normal, four joints,
four weights summing to 255), 32-bit indices, then one 3x4 matrix per bone per
frame. Posed space is Y up, feet at 0, height 1. Skinning happens in the vertex
shader.

## Files at runtime

Hold shortcuts temporarily enable a switch without changing its saved
value. A switch edit made during a hold takes effect on release.
Loading a profile releases previous holds before applying the profile.
The menu and keybind display read copies of the current bindings.

Developer / Log shows messages from the current session. The feed holds up to 256 recent messages. The arrow beside the filter opens a floating copy. When the log
file is open, the list and file use the same rate limits and collapse
consecutive duplicates. The Dropped messages total counts discarded entries.
The breakdown separates per-source limits, the overall limit and a full
write queue. Last limited source shows the most recent bracketed tag.
Most limited source counts rate-limited messages by tag across the session.
The log also records the leading tag and count on a clean shutdown.
Changing ability values remain available in Developer / Status / Probes.

The same page shows the nearest eligible enemy's spirit resistance,
barrier and health while marks are evaluated. These client readings may
omit item effects. Under Net, Last Paradoxical Swap reports the range
sent for a matching remote ability shot and the observed upgrade tier.
Local shots are predicted and may have no matching message. An absent
range stays unknown and never changes the cast limit.

`%APPDATA%\gronkadl\` holds `config.json` (autosaved), `configs\<name>.json`
(profiles), `logs\gronkadl.log` (rotated), `hero-models\` and `scripts\` (the
Lua scripts, what was allowed, and each script's data). The loader keeps
`loader.ini` and `logs\loader.log` there. `GRONKADL_HOME` moves everything but
the meshes (the test host uses it).

Requests from outside the game are files there (`app/outside.h`):
`unload.request`, `probes.request`, `set.request`, `menu.request`. A file and
not an event, because a shell in another session can't open the game's
`Local\` objects. `tools/live.ps1` writes them.

## The loader

`gk_loader.exe` is a separate program and uses none of the DLL's layers. Its
window is borderless with its own rounded corners and shadow: Direct2D draws
into a premultiplied swap chain on DirectComposition, text in Geist (embedded
by `loader/loader.rc`). Per-monitor DPI, one instance (a second start brings
the first forward), its place remembered.

| part | what it is |
|---|---|
| `launcher/model` | the decisions, with no Windows in them: the load's phases (Ready, Launching, Waiting, Replacing, Loading, Loaded, Failed, Cancelled), when the game is up, the options file, build manifests, a DLL's header; tested in `gk_tests` |
| `loader/system` | Steam and the game's install (the registry, `libraryfolders.vdf`, the app manifest), one look at the game's process and modules, launching through Steam, loading and unloading |
| `loader/app` | the lists and the threads: the watcher (the game's process, its modules and window, our module, every 400 ms), the hasher (each build's SHA-256), the injector; it carries out what the model asks for and writes the log |
| `loader/screens`, `ui`, `paint` | Home, Builds, Options, Log; the controls; shapes, text, the G mark and icons |

- **Builds** come from `builds\<name>\build.json` and its DLL, `current.ini`
  next to the loader, a `gronkadl.dll` next to it, and files picked or
  dropped on the window. A release's DLL must match the SHA-256 in its
  manifest, or it can't be loaded.
- **When** it loads: as soon as the game is up, meaning its process,
  `client.dll`, a render system (`rendersystemdx11.dll` or
  `rendersystemvulkan.dll`) and a visible window. There is no timer: the DLL
  waits inside the game for what each part needs (D3D11 for the overlay,
  `client.dll` and its schema for the rest). A game on Vulkan stops the load
  with a note to add `-dx11`, since the overlay draws through DirectX 11. The
  game is started through Steam when it isn't running, unless Options says
  not to.
- **Loading** copies the build to `%TEMP%\gronkadl-live\gronkadl-<12 hex of
  its SHA-256>.dll` and calls `LoadLibraryW` on a thread in the game. The
  copy's name says which build is in the game, and the build's own file is
  never locked. The four newest older copies stay; the rest are deleted.
- **Unloading** sets the DLL's `Local\gronkadl-unload-<pid>` event (the loader
  runs in the user's session), or writes `unload.request` when it can't.
- **Settings** are the DLL's alone: the loader never reads or writes
  `config.json` or the profiles; the in-game menu owns them.
- `gk_loader.exe --shots <dir> [names]` draws every screen and state offscreen,
  including the mark's animations frame by frame.

## Testing

| | what | run |
|---|---|---|
| `gk_tests` | pure logic by area, plus the resolvers against the installed client | `build\gk_tests.exe <scratch> [filter]` |
| `gk_host` | a stand-in game (a window and a D3D11 swap chain) that loads the DLL, opens the menu, unloads, and does it again, checking Present and the window procedure are restored; then a second one that quits with the DLL loaded and must exit with code 0 | `build\gk_host.exe <scratch>` |
| `gk_harness` | renders the menu and world features offscreen (WARP) through scripted input, against a made-up match (`tools/scene`), one PNG per state | `build\gk_harness.exe <out> [scenario]` |
| loader shots | every loader screen and state from made-up lists, one PNG each, and the mark turning into a check, an X and back, frame by frame | `build\gk_loader.exe --shots <out> [names]` |
| loader stand-in | the loader's way into a game, against `gk_host --external`: the copy named by its hash, `LoadLibraryW` on a remote thread, the build seen in the game's modules, the unload event, twice; the stand-in checks the overlay, the menu and a clean unload each time, and must not count as up (it has none of the game's modules) | `build\gk_loader.exe --standin <scratch>` |
| loader look | what the watcher sees of a process once: its window, `client.dll`, the render system, our build, and whether the game counts as up | `build\gk_loader.exe --look [exe]` |
| loader folder | packages the loader and the build into a folder (`builds\<version>\` with its manifest, `current.ini`), then reads it back: every DLL against its SHA-256 | `python tools\package.py <folder> [--version v]`, `--check` |
| live tests | in a running match, with no one at the controls: `movetest` (written movement moves the hero), `firetest` (shots led and straight at an enemy hero: fired, hit, flight time), `leadtest` (each hero's forecast against where it went, next to standing still and a straight line), `casttest` (a slot cast through the cast assist at enemy heroes, pSilent whatever its card says: hit or missed, split by the sure-hit check's verdict), `stonetest` (Ivy's Stone Form steering), `console` (console lines in order: `map dl_midtown`, `changeteam 2`, `selecthero hero_tengu`, `sv_cheats 1`, `givegold 5000`; `!names` lists every convar, `!get` reads one, `!say` and `!team` post a chat line, `!ability` presses a slot, `!fire` holds the attack, `!heroes` lists each hero's player name, team, position and items, `!server` runs a line on the server's console), `shop` (an item bought or given by name: held, souls and bullet speed before and after), `type` (a chat line typed on the desktop, Enter or Shift+Enter). Each writes a request file and reads its answer from the log (`features/developer`) | `powershell -File tools\live.ps1 <test> [arg]` |

## Conventions

- **A feature is a folder.** It registers its settings, page and event
  handlers itself; deleting the folder removes the feature. One with logic
  declares a `Feature` named after its folder and reports its health; the bus
  ties a fault in that folder to it and turns it off.
- **Game memory is read only in `game/`**, through the guarded reads in
  `core/mem`. Features read `game::frame()` (render thread) or
  `world::for_command()` (command thread).
- **Features ask for what costs** (`roster::want`) only while they're on.
- **Pure parts stay pure**: anything that turns game data into numbers without
  reading memory has its own file and its tests.
- **One answer per question**: screen boxes come from `game/screen`, line of
  sight from `features/combat/sight`, so ESP, aim and trigger never disagree.
- **Settings** are `cfg::*` objects with a path, a label and help text; the UI
  binds to them and the config saves them. Nothing ships bound.
- **UI**: every colour, size and duration comes from `ui/theme`. State shows as
  text or as the control itself, never as a status dot.
- **Logging**: `GK_INFO/WARN/ERROR` on a change of state, not every frame.
