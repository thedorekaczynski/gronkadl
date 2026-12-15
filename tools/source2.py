"""What the game-data tools share: where Deadlock is installed, where the
ValveResourceFormat CLI is, and small readers for the KV3 text it exports.

The game is found through Steam's own library list (the registry's Steam path,
then steamapps/libraryfolders.vdf), so no install path is written down. Pass
--game to a tool to point it somewhere else.

The VRF CLI (Source2Viewer-CLI.exe, https://github.com/ValveResourceFormat/ValveResourceFormat)
is GRONKADL_VRF_CLI, or .research/vrf-cli/Source2Viewer-CLI.exe in this
checkout or a folder above it.
"""
from __future__ import annotations

import os
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
APP_ID = "1422450"   # Deadlock


def steam_roots() -> list[Path]:
    roots: list[Path] = []
    try:
        import winreg
        for hive, key in ((winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam"),
                          (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\WOW6432Node\Valve\Steam")):
            try:
                with winreg.OpenKey(hive, key) as handle:
                    for name in ("SteamPath", "InstallPath"):
                        try:
                            roots.append(Path(winreg.QueryValueEx(handle, name)[0]))
                        except OSError:
                            pass
            except OSError:
                pass
    except ImportError:
        pass
    return roots


def find_game() -> Path | None:
    """The Deadlock install folder, from Steam's libraries; None when not found."""
    libraries: list[Path] = []
    for root in steam_roots():
        libraries.append(root)
        vdf = root / "steamapps" / "libraryfolders.vdf"
        if vdf.is_file():
            text = vdf.read_text(encoding="utf-8-sig", errors="replace")
            libraries += [Path(p.replace("\\\\", "\\")) for p in re.findall(r'"path"\s+"([^"]+)"', text)]
    for lib in libraries:
        manifest = lib / "steamapps" / f"appmanifest_{APP_ID}.acf"
        if manifest.is_file():
            m = re.search(r'"installdir"\s+"([^"]+)"', manifest.read_text(encoding="utf-8-sig", errors="replace"))
            game = lib / "steamapps" / "common" / (m.group(1) if m else "Deadlock")
            if game.is_dir():
                return game
    return None


def game_arg(value: str | None) -> Path:
    """--game, or the install Steam knows; exits with a message when neither."""
    if value:
        return Path(value)
    game = find_game()
    if game is None:
        raise SystemExit("Deadlock not found in Steam's libraries: pass --game <Deadlock folder>")
    return game


def default_cli() -> Path:
    env = os.environ.get("GRONKADL_VRF_CLI")
    if env:
        return Path(env)
    for base in (ROOT, *ROOT.parents):
        cand = base / ".research" / "vrf-cli" / "Source2Viewer-CLI.exe"
        if cand.is_file():
            return cand
    return ROOT / ".research" / "vrf-cli" / "Source2Viewer-CLI.exe"


def array(text: str, key: str) -> str:
    """The body of KV3 array `key = [ ... ]`, brackets and quotes balanced."""
    match = re.search(r"\b" + re.escape(key) + r"\s*=\s*\[", text)
    if not match:
        raise ValueError("Missing array: " + key)
    start = match.end()
    depth, quoted, escaped = 1, False, False
    for at in range(start, len(text)):
        c = text[at]
        if escaped:
            escaped = False
            continue
        if c == "\\" and quoted:
            escaped = True
            continue
        if c == '"':
            quoted = not quoted
        if quoted:
            continue
        if c == "[":
            depth += 1
        elif c == "]":
            depth -= 1
            if not depth:
                return text[start:at]
    raise ValueError("Unclosed array: " + key)


def numbers(text: str) -> list[float]:
    return [float(v) for v in re.findall(r"[-+]?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?", text)]
