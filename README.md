# gronkadl

A DLL for Deadlock (Source 2) sandbox matches: ESP, aim and trigger, auto
parry, automatic dodges and Counterspell, and per-hero ability assists,
with its own D3D11 overlay and menu (no ImGui). C++20, MSVC, one native
dependency (MinHook, in the tree).

**Sandbox only.** The supported setup is a local bot match started with
`-insecure`. The technical docs also describe
[remote matches](docs/architecture.md#remote-matches): a remote match runs
on another machine, and either host arrangement can have bot opponents, so
where the server runs doesn't tell you whether it is a bot match. Remote
matches, public matchmaking and ranked play are outside the supported
setup.

## Features

The menu opens with INSERT. Its categories:

| Category | What's there |
|---|---|
| **Combat / Aim** | Aim at heroes, and if you choose troopers, Deadheads, ghouls and soul orbs. Head aim goes to the head hitbox's centre. pSilent with two profiles (Legit eases on and waits for alignment, Aggressive goes straight) and a hit chance each. Unsafe mode (under Settings) unlocks the Head aim point, a hit chance over 75% and headshots on more than 45% of engagements. A turn past fixed distances at the target (80 u sideways, 80 u up and down, 100 u along the line of sight) is never made |
| **Combat / Trigger** | Fires the moment the crosshair is on a target, in the same command. Active reload |
| **Combat / Parry** | Auto parry against melee: a heavy when its strike will connect with you, a light on its swing. [docs/parry.md](docs/parry.md) |
| **Combat / Dodge** | Three defenses in the order you set: the dash out of a predictable attack's way, Counterspell timed so the hit falls inside its window, and your hero's own defensive ability. Each enemy attack can be set per defense. [docs/dodge.md](docs/dodge.md) |
| **Heroes** | A page per hero with an assist: Sleep Dagger, Healing Needles, Guided Owl, Killing Blow, Assassinate, and enemy ability indicators. [docs/casting.md](docs/casting.md) |
| **Visuals / Players** | ESP: box, health bar, labels, ability cooldowns, unsecured souls. Chams. [docs/chams.md](docs/chams.md) |
| **Visuals / World** | Troopers, soul orbs on the ground and in the air (yours to secure, theirs to deny), enemies on the game's minimap, arrows on your team's map where enemies are, Eternal Night's darkness and Snowblind's whiteout kept off your screen |
| **Visuals / Crosshair** | A crosshair that shows your live spread |
| **Interface** | HUD panels and the Mid-Boss alert; a scoreboard with everyone in the match |
| **Scripts** | Lua (Luau) scripts, each in a sandbox with the permissions you allow. Ten ship with it. [docs/scripting.md](docs/scripting.md) |
| **Settings** | Binds (any switch, slider or choice on a key, with a value), config profiles, the menu's look, Unsafe mode |
| **Developer** | Live probes, logs, event timings |

## Running it

`build\gk_loader.exe` is the loader: a small window that starts Deadlock
through Steam, or finds it running, and loads a build the moment the game
is up. It lists the builds it finds (a `gronkadl.dll` next to it, packaged
builds, files picked or dropped on it) and checks each against its
manifest's SHA-256. `tools\package.py` makes the loader's folder: the
loader, each build in `builds\<version>\` with its manifest, and
`current.ini` naming the current one. The loader picks the newest build at
startup and when a new one arrives; a build you pick stays until then.

In a sandbox bot match, `tools\live.ps1` drives it from a shell:

```powershell
powershell -File tools\live.ps1 inject              # load the newest build
powershell -File tools\live.ps1 reload              # unload, then load the newest build
powershell -File tools\live.ps1 log 40              # the end of the log
powershell -File tools\live.ps1 shot out.png        # a screenshot of the game
powershell -File tools\live.ps1 set esp.portrait On # a setting by its config path
powershell -File tools\live.ps1 menu Visuals/Players
```

Settings and logs live in `%APPDATA%\gronkadl\`. The ESP layout preview
shows each hero's real model once `python tools/hero_models.py --apply` has
exported them there (about 300 MB, from the installed game).

## Building

Needs Visual Studio 2022 or later (Desktop development with C++). Everything
else is in the tree.

```powershell
powershell -File build.ps1                        # build\gronkadl.dll, the loader and the tools
powershell -File tools\qa.ps1                     # build, then every check below; ends with QA PASSED
build\gk_tests.exe   <scratch-dir>                # logic, and the installed game's code checked offline
build\gk_host.exe    <scratch-dir>                # loads, draws, unloads and reloads the DLL in a stand-in window
build\gk_harness.exe <out-dir> [scenario]         # the menu and ESP over a made-up match, as PNGs
python tools\review.py <out-dir> [--previous <earlier-dir>]  # review.html for those PNGs
build\gk_loader.exe --shots <out-dir> [names]     # every loader screen and state, as PNGs
build\gk_loader.exe --standin <scratch-dir>       # the loader loads and unloads a build in the stand-in, twice
python tools\package.py <folder> [--version v]    # the loader's folder
```

## Game updates

Everything a game update can change is found at runtime by name or shape,
or generated from the installed game by a tool with a `--check`:

```powershell
python tools\build_watch.py [--force|--watch N]   # on a new game build: every check against it, what moved, what is off
python tools\schema.py --check                    # every field offset in the code against the installed client
python tools\anchors.py [--check|--fix|--record]  # each code pattern as recorded; a broken one found again by structure
python tools\threats.py --check                   # how each ability and active item reaches an enemy
python tools\items.py --check                     # the items table
python tools\ability_study.py --export --check    # the per-hero ability sheets in docs/abilities
```

[Item data](docs/items.md) explains how to compare installed game builds,
read active item effects and regenerate the shop, icon and threat tables.

## Offline ability tests

The simulation suite uses synthetic commands, movement and message buffers
plus recorded timing fixtures, and runs without a game installation. From
the repository root:

```powershell
powershell -File build.ps1 -Target gk_tests
build\gk_tests.exe build\sim --simulation
python -m unittest discover -s tools -p "test_ability*.py"
```

`python tools/ability_shapes.py --simulate` runs the suite and writes an
interactive reference to `build/abilities/index.html`, from the same data
as the hero sheets. `--export` refreshes the data from the installed game,
`--traces build/sim` reuses the CSV files of an earlier run, and `--check`
verifies an existing report without rewriting it. It lists each ability's
stages (cast delay, travel, application, later effects) with their
recorded intervals in ticks, and draws each tier's footprint on level
ground. Differences there are diagnostics, not a measured hit rate.

`python tools/hero_dodge.py --export` reviews every hero's attacks and
movement profiles, and `python tools/threats.py --check --audit
build/dodge.md` writes the [dodge](docs/dodge.md) eligibility table.

`GK_REPLAY_SHOTS` can point to a local file of recorded bullet events for
an extra decoder check. Each frame starts with a four-byte little-endian
payload length followed by a serialized `CMsgFireBullets` using the recorded
schema in `tools/tests/replay_tests.cpp`. Raw recordings stay outside the tree.

## Docs

| Page | What |
|---|---|
| [architecture.md](docs/architecture.md) | The layers, the threads, how it finds things in the game and survives updates, how it is tested |
| [parry.md](docs/parry.md) | How the game runs melee and the parry, and how auto parry decides |
| [dodge.md](docs/dodge.md) | How each attack is predicted, and who answers it: the dash, Counterspell or a hero ability |
| [casting.md](docs/casting.md) | The per-hero ability assists |
| [lagcomp.md](docs/lagcomp.md) | How the server checks a shot against where players stood, and what the client does with it |
| [netmsg.md](docs/netmsg.md) | The game's messages it reads (bullets, melee, particles) and the ones it sends |
| [chams.md](docs/chams.md) | Chams |
| [scripting.md](docs/scripting.md) | The Lua scripting API and the shipped scripts |
| [menu.md](docs/menu.md) | The menu's design rules |
| [items.md](docs/items.md) | Item data and its generators |
| [abilities/](docs/abilities/) | Every hero's abilities, from the game's data |

## Layout

| Folder | What |
|---|---|
| `core/`, `gfx/`, `platform/`, `ui/` | Logging and memory, the renderer, settings and events, the menu |
| `game/` | Everything read from the game |
| `features/` | One folder per feature: ESP, minimap, aim, trigger, parry, dodge, abilities, HUD, scripts, developer pages |
| `app/` | The DLL: hooks, threads, unload |
| `launcher/`, `loader/` | The loader's decisions (tested in `gk_tests`), and its window |
| `scripts/` | The Lua scripts that ship with it |
| `tools/` | The harness, tests, test host, live script and the generators that read the game's data |
| `docs/` | The pages above |
| `third_party/` | MinHook, nlohmann/json |

## Contributing

Commit subjects read `[area] What changed`, at most 80 characters (`[aim]
Backtrack holds the tick until the bullet lands`). `git config
core.hooksPath .githooks` turns on the commit-msg hook, which runs
`python tools/check_public.py` on each message; run it on the tree before a
push. `tools\qa.ps1` must end with QA PASSED.

## License

[The Unlicense](LICENSE): public domain. MinHook (BSD 2-clause), Figtree, Geist
and Font Awesome Free (SIL OFL 1.1) and nlohmann/json (MIT) keep their own
licences, next to them.
