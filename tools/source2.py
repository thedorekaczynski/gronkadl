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


class KV3:
    """A small reader for decompiled KV3 text: objects become dicts (in order),
    arrays lists, everything else the text of the value (prefixes kept, quotes
    dropped)."""

    TOKEN = re.compile(r'"""(.*?)"""|"((?:[^"\\]|\\.)*)"|([{}\[\]=,])|([^\s{}\[\]=,"]+)', re.S)

    def __init__(self, text: str):
        body = text.split("\n", 1)[1] if text.startswith("<!--") else text
        self.tokens = [(m.lastindex, m.group(m.lastindex)) for m in self.TOKEN.finditer(body)]
        self.i = 0

    def peek(self):
        return self.tokens[self.i] if self.i < len(self.tokens) else (0, "")

    def take(self):
        t = self.peek()
        self.i += 1
        return t

    def value(self):
        kind, text = self.take()
        if kind == 3 and text == "{":
            return self.obj()
        if kind == 3 and text == "[":
            return self.arr()
        if kind == 4 and text.endswith(":"):        # subclass: { }, resource_name:"...", soundevent:"..."
            nk, nt = self.peek()
            if nk == 3 and nt in "{[":
                return self.value()
            if nk in (1, 2):
                self.take()
                return text + nt
            return text
        return text

    def obj(self):
        out = {}
        while True:
            kind, text = self.take()
            if kind == 0 or (kind == 3 and text == "}"):
                return out
            if kind == 3 and text == ",":
                continue
            key = text
            self.take()                              # =
            out[key] = self.value()

    def arr(self):
        out = []
        while True:
            kind, text = self.peek()
            if kind == 0 or (kind == 3 and text == "]"):
                self.take()
                return out
            if kind == 3 and text == ",":
                self.take()
                continue
            out.append(self.value())

    @classmethod
    def parse(cls, text: str) -> dict:
        r = cls(text)
        r.take()                                     # the outer {
        return r.obj()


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
