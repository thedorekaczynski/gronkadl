"""Where a map's breakable crates and Sinner's Sacrifices stand, read from the
installed game's map: its entity lump, decompiled by ValveResourceFormat's CLI.

    python tools/map_props.py out.json                 # dl_midtown
    python tools/map_props.py out.json --map dl_hideout
    python tools/map_props.py --demo                   # the parser, on text made up here

The JSON is what the harness's real-map scenarios read (GK_MAP_PROPS):

    {"map": "dl_midtown",
     "crates":  [{"x": .., "y": .., "z": .., "kind": "crate" | "troll"}, ...],
     "sinners": [{"x": .., "y": .., "z": ..}, ...]}

Crates are the map's citadel_breakable_prop entities (every subclass: wooden
crates, item containers, tough crates, bells) and its punchable troll: the
entities the game spawns as C_Citadel_BreakableProp*. A Sinner's Sacrifice
is spawned at each info_neutral_trooper_spawn whose neutralsubclass is
neutral_sinners_sacrifice.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from source2 import default_cli, game_arg  # noqa: E402

CRATE_CLASSES = {"citadel_breakable_prop": "crate", "citadel_breakable_prop_punchable_troll": "troll"}
SINNER_SUBCLASS = "neutral_sinners_sacrifice"


def blocks(text: str):
    """Each entity of a decompiled .vents: its keys and their raw values."""
    for chunk in re.split(r"^====\d+====\s*$", text, flags=re.M):
        keys = {}
        for line in chunk.splitlines():
            m = re.match(r"^(\S+)\s+(.*?)\s*$", line)
            if m:
                keys[m.group(1)] = m.group(2)
        if keys:
            yield keys


def text_of(value: str) -> str:
    return value[1:-1] if len(value) >= 2 and value[0] == value[-1] == '"' else value


def origin(value: str):
    nums = re.findall(r"-?\d+(?:\.\d+)?(?:[eE][-+]?\d+)?", value or "")
    return [float(n) for n in nums[:3]] if len(nums) >= 3 else None


def props(text: str) -> dict:
    crates, sinners = [], []
    for e in blocks(text):
        cls = text_of(e.get("classname", ""))
        at = origin(e.get("origin", ""))
        if at is None:
            continue
        x, y, z = (round(v, 1) for v in at)
        if cls in CRATE_CLASSES:
            crates.append({"x": x, "y": y, "z": z, "kind": CRATE_CLASSES[cls]})
        elif cls == "info_neutral_trooper_spawn" and text_of(e.get("neutralsubclass", "")) == SINNER_SUBCLASS:
            sinners.append({"x": x, "y": y, "z": z})
    return {"crates": crates, "sinners": sinners}


def read_map(game: Path, name: str, cli: Path) -> dict:
    vpk = game / "game" / "citadel" / "maps" / f"{name}.vpk"
    if not cli.is_file() or not vpk.is_file():
        raise SystemExit(f"needs the VRF CLI ({cli}) and the map ({vpk})")
    with tempfile.TemporaryDirectory() as tmp:
        lump = f"maps/{name}/entities/default_ents.vents_c"
        r = subprocess.run([str(cli), "-i", str(vpk), "-o", tmp, "-d", "-f", lump], capture_output=True,
                           encoding="utf-8", errors="replace")
        out = Path(tmp) / f"maps/{name}/entities/default_ents.vents"
        if r.returncode or not out.is_file():
            raise SystemExit("Source2Viewer-CLI failed: " + (r.stderr or r.stdout)[-1500:])
        found = props(out.read_text(encoding="utf-8", errors="replace"))
    return {"map": name, **found}


DEMO = """====0====
classname                      "citadel_breakable_prop"
subclass_name                  "citadel_breakable_prop_wooden_crate"
origin                         [ -720.0, -4160.0, 384.0 ]

====1====
origin                         [ 3440.0, -2048.0, 2496.0 ]
neutralsubclass                "neutral_sinners_sacrifice"
classname                      "info_neutral_trooper_spawn"

====2====
neutralsubclass                "neutral_camp_vaults"
classname                      "info_neutral_trooper_spawn"
origin                         [ 1.0, 2.0, 3.0 ]

====3====
classname                      "citadel_breakable_prop_punchable_troll"
origin                         [ 10.5, -2.25, 1e2 ]

====4====
classname                      "citadel_breakable_prop"
"""


def demo() -> int:
    got = props(DEMO)
    want = {"crates": [{"x": -720.0, "y": -4160.0, "z": 384.0, "kind": "crate"},
                       {"x": 10.5, "y": -2.2, "z": 100.0, "kind": "troll"}],
            "sinners": [{"x": 3440.0, "y": -2048.0, "z": 2496.0}]}
    ok = got == want
    print("demo:", "ok" if ok else f"got {got}")
    return 0 if ok else 1


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out", nargs="?", help="the JSON to write")
    ap.add_argument("--map", default="dl_midtown")
    ap.add_argument("--game", help="the Deadlock folder (default: from Steam's libraries)")
    ap.add_argument("--cli", help="Source2Viewer-CLI.exe (default: GRONKADL_VRF_CLI, else .research/vrf-cli)")
    ap.add_argument("--demo", action="store_true")
    a = ap.parse_args()
    if a.demo:
        return demo()
    if not a.out:
        ap.error("the JSON to write")
    found = read_map(game_arg(a.game), a.map, Path(a.cli) if a.cli else default_cli())
    Path(a.out).write_text(json.dumps(found, indent=1), encoding="utf-8")
    print(f"{a.map}: {len(found['crates'])} crates, {len(found['sinners'])} Sinner's Sacrifices -> {a.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
