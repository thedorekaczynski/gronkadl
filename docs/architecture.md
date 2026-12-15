# Architecture

gronkadl is one DLL, loaded into a Deadlock sandbox match, that draws an
overlay and a menu and edits the player's own commands. This page is how it is
put together: the layers, the threads, how it finds things in the game, how it
survives game updates, and how it is tested.

## Layers

Each layer uses only the layers above it.

| layer | what it is |
|---|---|
| **core** | `log` (bounded file, ring buffer, crash reports), `crash`, `clock`, `mem` (guarded reads and writes, pattern scan, RTTI), `build` (commit, uncommitted-changes id, build time) |
| **gfx** | the D3D11 renderer: SDF shapes, Gaussian shadows, layers, clip stacks, image atlases, outside textures; DirectWrite text (Figtree, kerning, sub-pixel phases); the input normaliser; `mesh`, a hero's skinned mesh with its idle loop drawn into a texture of its own |
| **platform** | the settings registry (`cfg::*`), JSON config and profiles, Hold/Toggle binds, the event bus (`GK_SUBSCRIBE`: ordered, timed, fault-isolated), the feature registry, probes, lifecycle (unload requests), `Triple<T>` snapshots, `steam` (avatars and profiles through the game's own Steam API) |
| **ui** | design tokens (`theme`), immediate-mode controls bound to settings, popovers, context menu, tooltips, search, the menu shell and its page registry, game art as icons |
| **game** | everything read from the game: modules, schema offsets by name, entities, the local player, the view matrix, projection, heroes, rigs and skeletons, the roster, the world snapshot, screen boxes, the command, traces and line of sight, every hero's kit, abilities and modifier states |
| **script** | Lua scripts (Luau, vendored in `third_party/luau`): the header and its permissions read without running the file, one VM per script with a 16 MB cap and a 2 ms budget per callback, the API (`api.cpp`), HTTPS GETs (`net`), the per-script store, all on a thread of its own; what a script draws is a recorded frame the render thread replays ([scripting.md](scripting.md)) |
| **features** | one folder per feature, each registering its own settings, page and event handlers |
| **app** | `DllMain` and the init thread; MinHook detours on Present, ResizeBuffers and CreateMove; the window procedure; the worker; unload |
| **tools** | the offline harness, the tests, the test host, the injector, the live-session script and the data generators |

### The game layer

| file | owns |
|---|---|
| `engine` | the game's modules and when they are loaded |
| `schema`, `fields`, `layout` | field offsets resolved from the game's SchemaSystem by class and name, with the dumped value as fallback and check (`fields.h`); what the schema doesn't publish: signatures, container ABI, private structs (`layout.h`) |
| `enums`, `modifiers` | enum values (modifier states, buttons) resolved by name in the client; a pawn's modifier-state mask |
| `entities`, `local` | the entity system and handles; the local controller and pawn |
| `view`, `projection` | the view matrix, found and checked against where the pawn looks; world to screen |
| `heroes`, `kit` | model name to hero; every released hero's abilities from the game's own data (`kit.generated.h`) |
| `rig`, `rig_plans`, `skeleton` | which bones make a hero's figure, for any anatomy; a per-model cache that reads only the bones drawn |
| `roster`, `world`, `frame` | which entities are worth reading; the `World` snapshot built each tick; the render thread's view of it with the matrix read that frame |
| `players` | everyone in the match from their controllers: name, Steam id, hero, team, match stats, and what their camera is on (who is watching you) |
| `screen`, `angles` | where a hero is on screen (only parts that don't swing set the box); view-angle maths |
| `command` | the CreateMove seam: the newest command in the ring, bound and handed to features (`on_command`), every write read back |
| `trace`, `los` | the engine's own point trace, and line of sight on the game's thread: self-tested, cached, budgeted |
| `abilities` | what sits in each slot right now (forms, copied ultimates), cooldowns and charges, by class |

### Features

| folder | what |
|---|---|
| `esp` | boxes, health, names, portraits and ability cooldowns on heroes; troopers and orbs; a layout you drag (`layout` is pure, `elements` draws for both the world and the preview, `preview` is the stage with the hero's real mesh, `edit` is the same drag on real heroes) |
| `aim` | target pick, headshot ratio, the hand model (`motion`, `hand`), pSilent on the command, the FOV circle |
| `trigger` | fires while a target is under the crosshair |
| `combat` | what aim and trigger share: candidate targets, line of sight, the gate (game focused, menu closed) |
| `abilities` | the hero pages and per-ability assists (Ivy's Stone Form steering) |
| `hud` | keybind list, spectator list, notices |
| `scripts` | the Scripts pages (the library with Allow / Deny, a page per script), and the replay of each script's panels and world marks |
| `scoreboard` | every player's avatar, hero, K/D/A, souls, damage, healing and objective damage, a card per team, and a button to their Steam profile |
| `developer` | status, probes, events, log, the movement test |
| `settings` | menu look, config profiles, unload |
| `crosshair`, `parry` | pages for features still to build |

## Threads

- **worker**: reads the game and decides. Each tick `game::tick()` runs the
  roster (a full entity walk ten times a second) and builds the `World`, then
  `ev::tick` runs. Features declare what they need (`roster::want`).
- **render** (Present): `ev::frame` refreshes `game::frame()`, the newest world
  plus the view matrix read now, so drawing follows the camera exactly. Then
  `ev::draw_world` (pixels), `ev::draw_hud` and the menu (logical units).
- **scripts**: every script's callbacks (`on_tick`, `on_draw`, `on_key`), each
  under its time budget; never the render or game thread. Web requests run on
  a background thread of their own.
- **game** (CreateMove): after the game builds the command, `on_command` hands
  it to features to edit. Every line-of-sight trace runs here too, where the
  game itself traces; other threads read what it published.

The worker publishes each `World` through a lock-free triple buffer
(`platform/snapshot.h`), one per reading thread, so a reader always gets a
whole snapshot. `gk_tests` races a writer against a reader over a 2 KiB struct
and counts zero torn reads in millions.

Unload runs in reverse: events off, the menu closed (the raw mouse given
back), the window procedure restored, hooks disabled, threads still inside a
hook waited for, GPU objects released, the config saved, the log closed, the
DLL freed. A new build can then be injected into the same game.

## Finding things in the game, and game updates

Nothing is an absolute address. Each kind of fact is found a different way,
and each one fails on its own, with the reason in the log and on the
Developer page:

| what | how it is found | a game update that changes it |
|---|---|---|
| field offsets (health, team, position, ...) | by class and field name in the game's SchemaSystem, on every load | is picked up; the log says what moved |
| what an entity is (hero, trooper, soul orb) | its exact RTTI class name (`roster::classify`) | a rename drops that kind; `gk_tests` checks each name is in the installed client |
| enum values (modifier states, buttons, observer modes) | by name in the client's enumerator records; a scoped enum (`PlayerConnectedState::`) by the enum's own name and its table | is picked up; the log says what moved |
| Steam (avatars, profiles) | the game's `steam_api64.dll` exports by name, the interface accessors by prefix (`SteamAPI_SteamFriends_v`) | a new interface version is picked up; without the DLL, no avatars and profiles open in the browser |
| the entity system, the view, CreateMove | byte patterns with wildcards over addresses and displacements (`layout.h`) | is picked up unless the fixed bytes change; then that part is off |
| CreateMove's helpers (input context, GetUserCmd, the ring) | from CreateMove's body, accepted by shape and by the constants they use | the same |
| the trace chain | one native caller by pattern, then calls at fixed offsets, each function's whole body hashed | **any** change in those bodies turns line of sight off (fails closed) |
| ring size, entry stride, protobuf offsets, the screen matrix offset | constants, cross-checked where the code allows (the ring's against GetUserCmd's own constants) | needs a new value by hand |

`gk_tests` maps the installed `client.dll` (found through Steam, or
`GK_CLIENT_DLL`) and runs every resolver on it, so after a patch one run says
what still resolves. `python tools/schema.py --check` reads the schema from
the same file on disk (the class records in `.data`: names, sizes, field
tables, bases) and compares every `Offset` and `Size` in the code with it;
`--fix` rewrites the numbers that moved. `tools/schema.py <Class>` prints a
class with its inherited fields, `--grep <regex>` finds a field anywhere: the
way to look a new field up. Nothing re-derives a broken pattern by itself
yet; the updater is in CLAUDE.md's tasks.

## Soul orbs and what isn't one

A soul orb is `CItemXP` (entity `item_xp`; prefabs `xp_orb`, `xp_orb_trooper`
and others in `scripts/misc.vdata`): the orb a trooper, hero or objective
sends up, which a shot secures or denies. A shot takes it only between
`m_flAttackableTime` and `m_flEndAttackableTime`: before, it is rising out of
the body (drawn faint, never shot); after, it is spent, though the entity can
linger (dropped from the world).

Under a dead trooper there is a second thing: `C_Citadel_Pickup_AssignedCurrencies`,
prefab `dropped_soul_orb`, which the server's trooper-death code spawns with
the missed bounty. It is vacuumed up by its own team from 659 units and
expires (`m_bSameTeamOnly`, `m_eCollectionMethod = VacuumTrigger`); it can't
be shot, so nothing here shows or targets it. The player data books the two
apart: `m_iCreepGoldAirOrb` and `m_iCreepGoldGroundOrb`.

## Hexed heroes

Sinclair's Rabbit Hex and Baba's hex swap a hero's model for a rabbit or a
pigeon. The hero is still named as themselves, from the player data's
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
| `game_art.py` | `assets/game_art.png` (every hero's icon and card, every ability icon), `game/kit.generated.h` (heroes with their hero ids, abilities, names, forms, how each is aimed), `game/hero_names.generated.h` | the menu, ESP, `game/kit` |
| `hero_models.py` | `%APPDATA%\gronkadl\hero-models\<hero>.ghm`, a cache (about 300 MB, not committed) | the ESP preview |
| `rig_fixture.py` | `tools/tests/rigs.generated.h`: every hero model's skeleton | `gk_tests` (rig selection on every real model) |
| `ability_study.py` | `docs/abilities/<hero>.md`: each ability's data, with a hand-written study kept between runs | people |
| `fa_icons.py`, `vendor.py` | the icon font, Figtree and nlohmann/json, from curl downloads | the build |

`game_art.py --check` and `hero_models.py` (without `--apply`) say whether the
outputs still match the installed game.

A `.ghm` is little-endian: a 32-byte header (`GHM2`, vertex, index, bone and
frame counts, fps), 28-byte vertices (position, snorm normal, four joints,
four weights summing to 255), 32-bit indices, then one 3x4 matrix per bone per
frame. Posed space is Y up, feet at 0, height 1. Skinning happens in the vertex
shader.

## Files at runtime

`%APPDATA%\gronkadl\` holds `config.json` (autosaved), `configs\<name>.json`
(profiles), `logs\gronkadl.log` (rotated), `hero-models\` and `scripts\` (the
Lua scripts, what was allowed, and each script's data). `GRONKADL_HOME`
moves everything but the meshes (the test host uses it).

Requests from outside the game are files there (`app/outside.h`):
`unload.request`, `probes.request`, `set.request`, `menu.request`. A file and
not an event, because a shell in another session can't open the game's
`Local\` objects. `tools/live.ps1` writes them.

## Testing

| | what | run |
|---|---|---|
| `gk_tests` | pure logic by area, plus the resolvers against the installed client | `build\gk_tests.exe <scratch> [filter]` |
| `gk_host` | a stand-in game (a window and a D3D11 swap chain) that loads the DLL, opens the menu, unloads, and does it again, checking Present and the window procedure are restored | `build\gk_host.exe <scratch>` |
| `gk_harness` | renders the menu and world features offscreen (WARP) through scripted input, against a made-up match (`tools/scene`), one PNG per state | `build\gk_harness.exe <out> [scenario]` |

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
