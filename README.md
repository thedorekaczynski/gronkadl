# gronkadl

An overlay and assists for Deadlock (Source 2), for local `-insecure` bot
matches: ESP, enemies on the game's minimap and arrows on your team's
map where they are, Eternal Night's darkness
and Snowblind's whiteout kept off your screen, silent aim and trigger,
active reload, a crosshair with the live spread, and per-hero ability
assists, on its own
D3D11 renderer and menu (no ImGui).

**Sandbox only.** The supported setup is a local bot match with `-insecure`.
The technical docs also describe [remote matches](docs/architecture.md#remote-matches).
A remote match runs on another machine. Either host arrangement can have
bot opponents, so server location alone cannot identify a bot match.
Remote matches, public matchmaking and ranked play are outside the supported setup.

## Build

Needs Visual Studio 2022 or later (Desktop development with C++). Everything
else is in the tree.

```powershell
powershell -File build.ps1                        # -> build\gronkadl.dll and the tools
build\gk_tests.exe   <scratch-dir>                # logic, and the installed game's code checked offline
build\gk_host.exe    <scratch-dir>                # loads, draws, unloads and reloads the DLL in a stand-in window
build\gk_harness.exe <out-dir> [scenario]         # the menu and ESP over a made-up match, as PNGs
python tools\review.py <out-dir> [--previous <earlier-dir>]  # open review.html in the output folder
build\gk_loader.exe --shots <out-dir> [names]     # every loader screen and state, as PNGs
build\gk_loader.exe --standin <scratch-dir>       # the loader loads and unloads the build in the stand-in, twice
python tools\package.py <folder> [--version v]    # the loader's folder: the loader, the build and its manifest
python tools\hero_dodge.py --export               # review every hero's attacks and movement profiles
python tools\build_watch.py [--force|--watch N]   # on a new game build, every check against it: what moved, what is off
python tools\anchors.py [--check|--fix|--record]  # each code pattern as recorded; a broken one found again by structure
```

## Item updates

[Item data](docs/items.md) explains how to compare installed game builds,
read active item effects and regenerate the shop, icon and threat tables.

## Offline ability tests

The simulation suite uses synthetic commands, movement and message buffers
plus recorded timing fixtures. It runs without a game installation. Run
from the repository root.

```powershell
powershell -File build.ps1 -Target gk_tests
build\gk_tests.exe build\sim --simulation
python -m unittest discover -s tools -p "test_ability*.py"
```

The interactive reference uses the same ability data as the hero sheets.
With the data exported, run `python tools/ability_shapes.py --simulate`
to run the suite and generate `build/abilities/index.html`. Open it locally. Add
`--export` to refresh the data from the installed game. To reuse the CSV
files from the run above, replace `--simulate` with `--traces build/sim`.
`--check` verifies an existing report without rewriting it.

The stage list distinguishes cast delay, travel, application and subsequent
effects. Recorded intervals are measured in ticks from the named event.
Movement errors are distances in a synthetic crossing. The geometry view
compares the base model to separate shape calculations on level ground.
Pick a tier to see its footprint. The comparison uses base values and
lists uncertain boundaries separately. Scorn and Affliction also show
inward and outward paths during the delay, each checked at 16 facings.
Differences are diagnostics and do not indicate a measured hit rate.

Open **Item effects and movement** to see which movement items affect an
enemy. Majestic Leap, Magic Carpet and Warp Stone move their user and stay
out of the dodge grid. Phantom Strike affects an enemy, but has no
verified advance cue for a defense. Generate the [dodge](docs/dodge.md)
eligibility table with `python tools/threats.py --check --audit build/dodge.md`.

`GK_REPLAY_SHOTS` can point to a local file of recorded bullet events for
an extra decoder check. Each frame starts with a four-byte little-endian
payload length followed by a serialized `CMsgFireBullets` using the recorded
schema in `tools/tests/replay_tests.cpp`. Raw recordings stay outside the tree.

## Use

`build\gk_loader.exe` is the loader: a small window that starts Deadlock
through Steam, or finds it running, and loads a build into it the moment the
game is up. It lists
the builds it finds (a `gronkadl.dll` next to it, packaged builds, files picked
or dropped on it) and checks each against its release's SHA-256. Settings
and config profiles live in the in-game menu. `tools\package.py` makes the
loader's folder: the loader, each build in `builds\<version>\` with its
manifest, and `current.ini` naming the release. The loader selects the newest
installed package at startup and when a new release arrives. A manual selection
lasts until then. For equal timestamps, `current.ini` takes priority.

In a sandbox bot match, `tools\live.ps1` drives it from a shell:

```powershell
powershell -File tools\live.ps1 inject              # load the newest build
powershell -File tools\live.ps1 reload              # unload, then load the newest build
powershell -File tools\live.ps1 log 40              # the end of the log
powershell -File tools\live.ps1 shot out.png        # a screenshot of the game
powershell -File tools\live.ps1 set esp.portrait On # a setting by its config path
powershell -File tools\live.ps1 menu Visuals/Players
```

INSERT opens the menu. Settings and logs live in `%APPDATA%\gronkadl\`. The
ESP layout preview shows each hero's real model once
`python tools/hero_models.py --apply` has exported them there (about 300 MB,
from the installed game).

## Layout

| folder | what |
|---|---|
| `core/`, `gfx/`, `platform/`, `ui/` | logging and memory, the renderer, settings and events, the menu |
| `game/` | everything read from the game |
| `features/` | one folder per feature: ESP, minimap, aim, trigger, abilities, HUD, developer pages |
| `app/` | the DLL: hooks, threads, unload |
| `launcher/`, `loader/` | the loader's decisions (tested in `gk_tests`), and its window |
| `tools/` | the harness, tests, test host, injector, live script and the generators that read the game's data |
| `docs/` | [architecture.md](docs/architecture.md) and `abilities/` (every hero's abilities, from the game's data) |
| `third_party/` | MinHook, nlohmann/json |

## Contributing

Commit subjects read `[area] What changed`, at most 80 characters (`[aim]
Backtrack holds the tick until the bullet lands`). `git config
core.hooksPath .githooks` turns on the commit-msg hook, which runs
`python tools/check_public.py` on each message; run it on the tree before a
push.

## License

[The Unlicense](LICENSE): public domain. MinHook (BSD 2-clause), Figtree, Geist
and Font Awesome Free (SIL OFL 1.1) and nlohmann/json (MIT) keep their own
licences, next to them.
