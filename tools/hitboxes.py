"""Each released hero's head hitbox, from the installed game's models.

    python tools/hitboxes.py [--game <Deadlock folder>] [--cli <Source2Viewer-CLI.exe>]
    python tools/hitboxes.py --check      exit 1 when the game's models differ from the table

Writes game/hitboxes.generated.h, the table game/hitboxes.cpp serves: for the
model of every released hero (scripts/heroes.vdata's m_strModelName, the
heroes tools/game_art.py puts in the kit), the shape the aim point goes to.

Where the game keeps them. A model's hitbox sets are in its first embedded
mesh: CTRL's mesh 0 names its data block, the first MDAT block, whose
m_hitboxsets is an array of {key, value: CHitBoxSet}. The client's hitbox
trace (CHitboxSystem::TraceShapeAgainstHitboxesDefault) takes, when its caller
names no set, the set at index CSkeletonInstance::m_nHitboxSet of mesh 0's
array, so the table takes set 0 and keeps that index for the runtime to
compare.

A CHitBox (the schema in animationsystem.dll) is in its bone's space
(m_sBoneName). m_nShapeType: 0 a box from m_vMinBounds to m_vMaxBounds,
1 a sphere at m_vMinBounds, 2 a capsule from m_vMinBounds to m_vMaxBounds;
m_flShapeRadius for the last two. That is how the client builds the shape it
traces (client.dll's hitbox shape builder).

The head: of the set's hitboxes in a head hit group (HEAD_GROUPS, the client's
Hitgroup_t), the one whose centre has the most room around it: a sphere's or
capsule's radius, half a box's thinnest side; the first of equals. Several
heroes have more than one (a skull and a hat, the ears, a second capsule
across the jaw); the roomiest one is where an aim point is surest to land. A
translation-only hitbox turns with the entity rather than its bone and is
never the head.

Needs ValveResourceFormat's CLI; the game is found through Steam
(tools/source2.py).
"""
from __future__ import annotations

import argparse
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import game_art  # noqa: E402  (which heroes are released: the same rule as the kit)
from source2 import KV3, array, default_cli, game_arg  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
TABLE = ROOT / "game" / "hitboxes.generated.h"
VPK = "game/citadel/pak01_dir.vpk"

# Hitgroup_t in client.dll: HITGROUP_HEAD and HITGROUP_HEAD_NO_RESIST.
# game/hitboxes.cpp declares both by name, so gk_tests fails if the client
# renumbers them.
HEAD_GROUPS = {1: "HEAD", 19: "HEAD_NO_RESIST"}
SHAPES = {0: "Box", 1: "Sphere", 2: "Capsule"}


# ---- the model's text ---------------------------------------------------------------------------
def first_block(mdat: str) -> str:
    """The first block of a `-b MDAT` print: each block is its own top-level { }."""
    starts = [m.start() for m in re.finditer(r"^\{\s*$", mdat, re.M)]
    if not starts:
        raise ValueError("no MDAT block")
    return mdat[starts[0]:starts[1] if len(starts) > 1 else len(mdat)]


def mesh0_is_first_mdat(summary: str, ctrl: str) -> bool:
    """CTRL's mesh 0 keeps its data in the model's first MDAT block."""
    kinds = re.findall(r"-- Block: (\w+)", summary)
    mdat = [i for i, k in enumerate(kinds) if k == "MDAT"]
    found = re.search(r"m_nMeshIndex = 0\s+m_nDataBlock = (\d+)", ctrl)
    return bool(mdat and found and int(found.group(1)) == mdat[0])


def hitbox_sets(block: str) -> list[tuple[str, list[dict]]]:
    """(name, hitboxes) for each set of one MDAT block, in the array's order."""
    sets = KV3.parse("{ sets = [" + array(block, "m_hitboxsets") + "] }")["sets"]
    out = []
    for s in sets:
        value = s.get("value", s) if isinstance(s, dict) else {}
        boxes = value.get("m_HitBoxes", value.get("m_hitboxes", []))
        out.append((value.get("m_name", s.get("key", "")), boxes if isinstance(boxes, list) else []))
    return out


def room(box: dict) -> float:
    """How far the shape's centre is from its surface."""
    shape = int(box["m_nShapeType"])
    if shape == 0:
        lo, hi = map(float, box["m_vMinBounds"]), map(float, box["m_vMaxBounds"])
        return min(abs(b - a) for a, b in zip(lo, hi)) / 2
    return float(box["m_flShapeRadius"])


def head_of(boxes: list[dict]) -> dict | None:
    """The roomiest hitbox in a head group, or None."""
    best = None
    for box in boxes:
        if int(box.get("m_nGroupId", -1)) not in HEAD_GROUPS or int(box.get("m_nShapeType", -1)) not in SHAPES:
            continue
        if box.get("m_bTranslationOnly") == "true" or not box.get("m_sBoneName"):
            continue
        if best is None or room(box) > room(best):
            best = box
    return best


# ---- the table ----------------------------------------------------------------------------------
def number(text: str) -> str:
    v = float(text)
    if v == 0:
        v = 0.0   # -0.0 is 0 for a centre
    return repr(v) + "f"


def vector(values) -> str:
    return "{" + ", ".join(number(v) for v in values) + "}"


def line(model: str, set_index: int, box: dict, codes: list[str]) -> str:
    shape = int(box["m_nShapeType"])
    radius = box["m_flShapeRadius"] if shape else "0"
    return (f'    {{"{model}", "{box["m_sBoneName"]}", {set_index}, Shape::{SHAPES[shape]}, '
            f'{int(box["m_nGroupId"])}, {vector(box["m_vMinBounds"])}, {vector(box["m_vMaxBounds"])}, '
            f'{number(radius)}}},   // {", ".join(codes)}: {box["m_name"]}')


def table(rows: list[str]) -> str:
    return "\n".join([
        "// Generated by tools/hitboxes.py from the installed game's hero models. Do",
        "// not edit: run the tool again. Included by game/hitboxes.cpp only.",
        "#pragma once",
        '#include "game/hitboxes.h"',
        "",
        "namespace gk::game::hitboxes::data {",
        "",
        "// model, bone, set, shape, hit group, min (or centre), max, radius; in the bone's space",
        "constexpr Head kHeads[] = {",
        *rows,
        "};",
        "",
        "} // namespace gk::game::hitboxes::data",
        "",
    ])


def build(game: Path, cli: Path) -> tuple[str, list[str]]:
    """The table's text, and a line per hero for the console."""
    vpk = game / VPK
    if not cli.is_file() or not vpk.is_file():
        raise SystemExit(f"needs the VRF CLI ({cli}) and the installed game ({vpk})")

    def run(args) -> str:
        r = subprocess.run([str(cli), *map(str, args)], capture_output=True, encoding="utf-8", errors="replace")
        if r.returncode:
            raise SystemExit("Source2Viewer-CLI failed: " + (r.stderr or r.stdout)[-1500:])
        return r.stdout

    with tempfile.TemporaryDirectory(prefix="gk-hitboxes-") as folder:
        temp = Path(folder)
        run(["-i", vpk, "-o", temp / "heroes.vdata", "-d", "-f", "scripts/heroes.vdata_c"])
        models: dict[str, list[str]] = {}
        for code, block in game_art.heroes((temp / "heroes.vdata").read_text(encoding="utf-8-sig")):
            found = re.search(r"(models/[^\"]+\.vmdl)", game_art.scalar(block, "m_strModelName"))
            if found:
                models.setdefault(found.group(1), []).append(code)
        if not models:
            raise SystemExit("no released heroes with a model in heroes.vdata: has the format changed?")
        run(["-i", vpk, "-o", temp / "raw", "-f", ",".join(m + "_c" for m in models)])

        def one(model: str):
            raw = temp / "raw" / (model + "_c")
            if not raw.is_file():
                raise SystemExit(f"{model} did not export")
            if not mesh0_is_first_mdat(run(["-i", raw]), run(["-i", raw, "-b", "CTRL"])):
                raise SystemExit(f"{model}: mesh 0 isn't the first MDAT block; where are its hitbox sets?")
            sets = hitbox_sets(first_block(run(["-i", raw, "-b", "MDAT"])))
            if not sets:
                return model, None, ""
            return model, head_of(sets[0][1]), sets[0][0]

        with ThreadPoolExecutor(max_workers=4) as pool:
            results = list(pool.map(one, models))
    rows, report = [], []
    for model, box, set_name in results:
        codes = models[model]
        if box is None:
            report.append(f"  {', '.join(codes)}: no head hitbox in its first set ({model})")
            continue
        rows.append(line(model, 0, box, codes))
        report.append(f"  {', '.join(codes)}: {box['m_name']} on {box['m_sBoneName']}, "
                      f"{SHAPES[int(box['m_nShapeType'])].lower()}, room {room(box):.2f}, set {set_name}")
    if len(rows) < len(models) // 2:
        raise SystemExit(f"only {len(rows)} of {len(models)} models have a head hitbox: has the format changed?")
    return table(rows), report


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--game", default=None, help="the Deadlock folder (default: found through Steam)")
    ap.add_argument("--cli", default=None, help="Source2Viewer-CLI.exe (default: tools/source2.py's)")
    ap.add_argument("--check", action="store_true", help="only say whether the table matches the installed game")
    ap.add_argument("--list", action="store_true", help="print each hero's head hitbox")
    a = ap.parse_args()
    text, report = build(game_arg(a.game), Path(a.cli) if a.cli else default_cli())
    n = text.count("\n    {")
    if a.list:
        print("\n".join(report))
    if a.check:
        current = TABLE.read_text(encoding="utf-8") if TABLE.is_file() else ""
        if current != text:
            print(f"FAIL hitboxes: {TABLE.relative_to(ROOT)} differs from the installed game; run tools/hitboxes.py")
            return 1
        print(f"PASS hitboxes: {n} head hitboxes, as in the installed game")
        return 0
    TABLE.write_text(text, encoding="utf-8", newline="\n")
    print(f"{n} head hitboxes -> {TABLE.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
