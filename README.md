# gronkadl

An overlay and assists for Deadlock (Source 2), for local `-insecure` bot
matches: ESP, enemies on the game's minimap, silent aim and trigger,
active reload, a crosshair with the live spread, and per-hero ability
assists, on its own
D3D11 renderer and menu (no ImGui).

**Sandbox only.** The game is launched with `-insecure` (VAC off for the
session) and the DLL is loaded into a local bot match. Nothing here is used in
online, ranked or any real match.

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
python tools\build_watch.py [--force|--watch N]   # on a new game build, every check against it: what moved, what is off
python tools\anchors.py [--check|--fix|--record]  # each code pattern as recorded; a broken one found again by structure
```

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
