"""Which ability every particle belongs to, from the installed game's own data.

    python tools/particles.py [--game <Deadlock folder>] [--cli <Source2Viewer-CLI.exe>]
    python tools/particles.py --check      exit 1 when the game's data differs from the table
    python tools/particles.py --list       print the rows instead of writing them

Writes game/particles.generated.h, the table game/particles.cpp names
particles by. The server sends a particle as the 64-bit hash of its path
(MurmurHash64B, seed 0xEDABCDEF, over "particles/.../name.vpcf"); the same
id is a compiled resource's reference to it. The table holds every particle
a VData block points at (`resource_name:"particles/...vpcf"`), with the
field that holds it: its key path inside the block, from the outer key in,
`.` between keys and `[]` for an array. The blocks, in this order:

  each ability in every released hero's kit (owner: the hero's code);
  every other slot a hero binds, its weapon, melee, parry, dash
           (the hero's code when only that hero binds it, else "shared");
  each item the shop sells ("item");
  each released hero's own block in heroes.vdata ("hero_<code>");
  every unit in npc_units.vdata ("unit"): summons, troopers, bosses.

Particles started by animations or by code with a path of its own are not
in the VData and stay unnamed.

The role bits say what a field is for, from the words in its key and in
the particle's file name (both the game's own):

  Enemy    "enemy": the copy shown to the other team (m_UltimateCastEnemyParticle)
  Ally     "ally", "friendly", "owner", "self", "team": the caster's side
  Warning  "warning", "indicator", "preview", "telegraph", "range_finder"
  Cast     "cast", "precast", "charge", "channel", "windup", "lockingon", "lock_on"
  Target   "target", "victim", "lockedon", "locked": on the hero it is used on
  Impact   "impact", "explo", "hit", "detonat", "burst", "land"
  Modifier the key path crosses a modifier block (one with a _class
           modifier_...): it plays while that modifier is on a unit

Needs ValveResourceFormat's CLI; the game is found through Steam
(tools/source2.py).
"""
from __future__ import annotations

import argparse
import re
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import game_art  # noqa: E402  (the VPK path, the localization reader, the kit)
import items  # noqa: E402  (murmur2: the engine's token of a name)
import source2  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
TABLE = ROOT / "game" / "particles.generated.h"
SEED = 0xEDABCDEF

ROLES = [
    ("Enemy", ("enemy",)),
    ("Ally", ("ally", "friendly", "owner", "self", "team")),
    ("Warning", ("warning", "indicator", "preview", "telegraph", "range_finder")),
    ("Cast", ("cast", "charge", "channel", "windup", "lockingon", "lock_on")),
    ("Target", ("target", "victim", "lockedon", "locked")),
    ("Impact", ("impact", "explo", "hit", "detonat", "burst", "land")),
]
MODIFIER = "Modifier"


def murmur64b(data: bytes, seed: int = SEED) -> int:
    """MurmurHash64B: two 32-bit lanes, as the engine hashes a resource's path."""
    m, r, w = 0x5BD1E995, 24, 0xFFFFFFFF
    h1 = (seed ^ len(data)) & w
    h2 = (seed >> 32) & w
    i, n = 0, len(data)

    def mix(h: int, k: int) -> int:
        k = (k * m) & w
        k ^= k >> r
        k = (k * m) & w
        return ((h * m) & w) ^ k

    while n >= 8:
        h1 = mix(h1, int.from_bytes(data[i:i + 4], "little"))
        h2 = mix(h2, int.from_bytes(data[i + 4:i + 8], "little"))
        i += 8
        n -= 8
    if n >= 4:
        h1 = mix(h1, int.from_bytes(data[i:i + 4], "little"))
        i += 4
        n -= 4
    if n:
        h2 ^= int.from_bytes(data[i:i + n], "little")
        h2 = (h2 * m) & w
    h1 ^= h2 >> 18
    h1 = (h1 * m) & w
    h2 ^= h1 >> 22
    h2 = (h2 * m) & w
    h1 ^= h2 >> 17
    h1 = (h1 * m) & w
    h2 ^= h1 >> 19
    h2 = (h2 * m) & w
    return (h1 << 32) | h2


def path_hash(path: str) -> int:
    return murmur64b(path.lower().replace("\\", "/").encode())


def is_modifier(node) -> bool:
    return isinstance(node, dict) and str(node.get("_class", "")).startswith("modifier_")


def references(node, keys: tuple = (), in_modifier: bool = False):
    """(key path, particle path, inside a modifier block) for each particle under `node`."""
    if isinstance(node, dict):
        inside = in_modifier or is_modifier(node)
        for k, v in node.items():
            yield from references(v, keys + (k,), inside)
    elif isinstance(node, list):
        for v in node:
            yield from references(v, keys + ("[]",), in_modifier)
    elif isinstance(node, str):
        m = re.fullmatch(r'resource_name:(particles/.+\.vpcf)', node)
        if m:
            yield ".".join(keys).replace(".[]", "[]"), m.group(1), in_modifier


def roles(field: str, path: str, in_modifier: bool) -> list[str]:
    last = field.split(".")[-1].lower()
    stem = Path(path).stem.lower()
    out = [name for name, words in ROLES if any(w in last or w in stem for w in words)]
    if in_modifier:
        out.append(MODIFIER)
    return out


def rows_of(data: dict, kit: list, sold: list, heroes: dict, units: dict) -> list[dict]:
    """`heroes`: each released hero's parsed block by its code; `units`: npc_units.vdata parsed."""
    owners: list[tuple[str, str, dict]] = []
    seen = set()

    def add(name: str, owner: str, block) -> None:
        if name in seen:
            return
        if not isinstance(block, dict):
            raise SystemExit(f"{name}: bound or sold but not in abilities.vdata")
        seen.add(name)
        owners.append((name, owner, block))

    for h in kit:
        for a in h["abilities"]:
            add(a["id"], h["code"], data.get(a["id"]))
    # Every other slot a hero binds (its weapon, melee, parry, dash...): the
    # hero's own when only that hero binds it.
    bound: dict[str, set[str]] = {}
    for code, block in heroes.items():
        for name in (block.get("m_mapBoundAbilities") or {}).values():
            if isinstance(name, str) and name:
                bound.setdefault(name, set()).add(code)
    for name in sorted(bound):
        codes = bound[name]
        add(name, next(iter(codes)) if len(codes) == 1 else "shared", data.get(name))
    for name in sold:
        add(name, "item", data.get(name))
    # The heroes' own blocks, then the units (summons, troopers, bosses).
    for code, block in heroes.items():
        owners.append(("hero_" + code, code, block))
    for name, block in units.items():
        if isinstance(block, dict):
            owners.append((name, "unit", block))
    rows = []
    for ability, owner, block in owners:
        done = set()
        for field, path, in_mod in references(block):
            if (field, path) in done:
                continue
            done.add((field, path))
            token = items.murmur2(ability.lower().encode()) if ability in seen else 0
            rows.append(dict(hash=path_hash(path), path=path, ability=ability, owner=owner, token=token, field=field,
                             roles=roles(field, path, in_mod)))
    rows.sort(key=lambda r: (r["hash"], r["ability"], r["field"]))
    return rows


def table(rows: list[dict]) -> str:
    out = [
        "// Generated by tools/particles.py from the installed game's VData. Do not edit:",
        "// run the tool again. Included by game/particles.cpp only.",
        "#pragma once",
        '#include "game/particles.h"',
        "",
        "namespace gk::game::particles::data {",
        "",
        "// hash, path, block, token, owner (a hero's code, \"shared\", \"item\" or \"unit\"), field, roles;",
        "// sorted by hash",
        "constexpr Named kNamed[] = {",
    ]
    for r in rows:
        bits = " | ".join(f"Role::{x}" for x in r["roles"]) or "0"
        out.append(f'    {{0x{r["hash"]:016X}ull, {game_art.c_string(r["path"])}, {game_art.c_string(r["ability"])}, '
                   f'0x{r["token"]:08X}u, {game_art.c_string(r["owner"])}, {game_art.c_string(r["field"])}, '
                   f'uint8_t({bits})}},')
    out += ["};", "", "} // namespace gk::game::particles::data", ""]
    return "\n".join(out)


def build(game: Path, cli: Path) -> list[dict]:
    vpk = game / game_art.VPK
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        for n in ("abilities", "heroes", "npc_units"):
            r = subprocess.run([str(cli), "-i", str(vpk), "-o", str(work / f"{n}.vdata"), "-d", "-f", f"scripts/{n}.vdata_c"],
                               capture_output=True, encoding="utf-8", errors="replace")
            if r.returncode:
                raise SystemExit("Source2Viewer-CLI failed: " + (r.stderr or r.stdout)[-800:])
        abilities_text = (work / "abilities.vdata").read_text(encoding="utf-8-sig")
        heroes_text = (work / "heroes.vdata").read_text(encoding="utf-8-sig")
        units_text = (work / "npc_units.vdata").read_text(encoding="utf-8-sig")
    kit = game_art.build_kit(heroes_text, abilities_text, game_art.tokens(game / game_art.LOC_HEROES),
                             game_art.tokens(game / game_art.LOC_ABILITIES))
    data = source2.KV3.parse(abilities_text)
    parsed_heroes = source2.KV3.parse(heroes_text)
    heroes = {code: parsed_heroes["hero_" + code] for code, _ in game_art.heroes(heroes_text)}
    sold = [i["name"] for i in items.items_of(data, {}, {}) if i["sold"]]
    rows = rows_of(data, kit, sold, heroes, source2.KV3.parse(units_text))
    if len({r["ability"] for r in rows}) < 50:
        raise SystemExit("fewer than 50 abilities name a particle: has the format changed?")
    return rows


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--game", default=None, help="the Deadlock folder (default: found through Steam)")
    ap.add_argument("--cli", default=None, help="Source2Viewer-CLI.exe (default: tools/source2.py's)")
    ap.add_argument("--check", action="store_true", help="only say whether the table matches the installed game")
    ap.add_argument("--list", action="store_true", help="print the rows, tab-separated")
    a = ap.parse_args()
    rows = build(source2.game_arg(a.game), Path(a.cli) if a.cli else source2.default_cli())
    if a.list:
        for r in rows:
            print(f'{r["hash"]:016x}\t{r["owner"]}\t{r["ability"]}\t{r["field"]}\t{",".join(r["roles"])}\t{r["path"]}')
        return 0
    text = table(rows)
    summary = f"{len(rows)} rows, {len({r['hash'] for r in rows})} particles, {len({r['ability'] for r in rows})} abilities"
    if a.check:
        current = TABLE.read_text(encoding="utf-8") if TABLE.is_file() else ""
        if current != text:
            print(f"FAIL particles: {TABLE.relative_to(ROOT)} differs from the installed game; run tools/particles.py")
            return 1
        print(f"PASS particles: {summary}, as in the installed game")
        return 0
    TABLE.write_text(text, encoding="utf-8", newline="\n")
    print(f"{summary} -> {TABLE.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
