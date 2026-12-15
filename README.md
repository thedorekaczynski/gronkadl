# gronkadl

An overlay and assists for Deadlock (Source 2), for local `-insecure` bot
matches: ESP, silent aim and trigger, and per-hero ability assists, on its own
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
```

## Use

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
| `features/` | one folder per feature: ESP, aim, trigger, abilities, HUD, developer pages |
| `app/` | the DLL: hooks, threads, unload |
| `tools/` | the harness, tests, test host, injector, live script and the generators that read the game's data |
| `docs/` | [architecture.md](docs/architecture.md) and `abilities/` (every hero's abilities, from the game's data) |
| `third_party/` | MinHook, nlohmann/json |

[CLAUDE.md](CLAUDE.md) has the rules and the task list.

## License

[The Unlicense](LICENSE): public domain. MinHook (BSD 2-clause), Figtree and
Font Awesome Free (SIL OFL 1.1) and nlohmann/json (MIT) keep their own licences,
next to them.
