"""Every shop item from the installed game's own data.

    python tools/items.py [--game <Deadlock folder>] [--cli <Source2Viewer-CLI.exe>]
    python tools/items.py --check      exit 1 when the game's items differ from the table

Writes game/items.generated.h, the table game/items.cpp serves: each item's
internal name (what the shop's `buyitem` takes), the name the shop shows, its
id, tier, slot, cost, whether it is active, and whether it is sold.

Everything comes from the game's files: scripts/abilities.vdata (an item is
an ability whose m_eAbilityType is EAbilityType_Item), scripts/generic_data.vdata
(the price of each tier, m_nItemPricePerTier) and the shop's English names
(resource/localization/citadel_gc_mod_names). An item's id is the engine's
token for its name: MurmurHash2 of the lowercased name with the seed
0x31415926, the number a player's m_vecAbilityUpgradeState holds and
game/properties.h's ability_id computes.

An item is sold unless its VData disables it, marks it in development or not
purchasable, or it has no tier or slot (a template other items inherit). The
tier 5 items that require Street Brawl (ERequirementStreetBrawl) are marked:
the server refuses them elsewhere.

Needs ValveResourceFormat's CLI; the game is found through Steam
(tools/source2.py).
"""
from __future__ import annotations

import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import game_art  # noqa: E402  (the VPK path and the localization reader)
import source2  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
TABLE = ROOT / "game" / "items.generated.h"
LOC_ITEMS = "game/citadel/resource/localization/citadel_gc_mod_names/citadel_gc_mod_names_english.txt"
SLOTS = {"EItemSlotType_WeaponMod": "Weapon", "EItemSlotType_Armor": "Vitality", "EItemSlotType_Tech": "Spirit"}
PASSIVE = "CITADEL_ABILITY_ACTIVATION_PASSIVE"


def murmur2(data: bytes, seed: int = 0x31415926) -> int:
    """MurmurHash2, 32-bit, as the engine hashes its string tokens."""
    m, r = 0x5BD1E995, 24
    n = len(data)
    h = (seed ^ n) & 0xFFFFFFFF
    i = 0
    while n - i >= 4:
        k = int.from_bytes(data[i:i + 4], "little")
        k = (k * m) & 0xFFFFFFFF
        k ^= k >> r
        k = (k * m) & 0xFFFFFFFF
        h = (h * m) & 0xFFFFFFFF
        h ^= k
        i += 4
    rest = n - i
    if rest == 3:
        h ^= data[i + 2] << 16
    if rest >= 2:
        h ^= data[i + 1] << 8
    if rest >= 1:
        h ^= data[i]
        h = (h * m) & 0xFFFFFFFF
    h ^= h >> 13
    h = (h * m) & 0xFFFFFFFF
    h ^= h >> 15
    return h


def true(v) -> bool:
    return str(v).lower() in ("true", "1")


def tier_of(v) -> int:
    s = str(v or "")
    return int(s.rsplit("_", 1)[1]) if s.startswith("EModTier_") and s.rsplit("_", 1)[1].isdigit() else 0


def items_of(abilities: dict, generic: dict, names: dict) -> list[dict]:
    prices = [int(float(p)) for p in generic.get("m_nItemPricePerTier", [])]
    out = []
    for name, v in abilities.items():
        if not isinstance(v, dict) or v.get("m_eAbilityType") != "EAbilityType_Item":
            continue
        tier, slot = tier_of(v.get("m_iItemTier")), SLOTS.get(v.get("m_eItemSlotType"), "")
        override = v.get("m_nShopPriceOverride")
        cost = int(float(override)) if override and float(override) > 0 else (prices[tier] if 0 < tier < len(prices) else 0)
        template = "_not_pickable" in v or not tier or not slot
        sold = not (true(v.get("m_bDisabled")) or true(v.get("m_bInDevelopment")) or true(v.get("m_bNotPurchasable"))
                    or template)
        out.append({
            "name": name,
            "display": names.get(name, ""),
            "id": murmur2(name.lower().encode()),
            "tier": tier,
            "slot": slot or "None",
            "cost": cost,
            "active": (v.get("m_eAbilityActivation") or PASSIVE) != PASSIVE,
            "sold": sold,
            "street_brawl": "ERequirementStreetBrawl" in str(v.get("m_eAbilityRequirements") or ""),
        })
    out.sort(key=lambda i: i["name"])
    return out


def table(items: list[dict]) -> str:
    lines = [
        "// game/items.generated.h - written by tools/items.py from the installed game's",
        "// data (scripts/abilities.vdata, generic_data.vdata, the shop's names). Don't",
        "// edit: run the tool. `python tools/items.py --check` says whether it is current.",
        "#pragma once",
        '#include "game/items.h"',
        "",
        "namespace gk::game::items {",
        "",
        f"inline constexpr Item kItems[{len(items)}] = {{",
    ]
    for i in items:
        lines.append(
            f"    {{{game_art.c_string(i['name'])}, {game_art.c_string(i['display'])}, 0x{i['id']:08X}u, {i['tier']}, "
            f"Slot::{i['slot']}, {i['cost']}, {str(i['active']).lower()}, {str(i['sold']).lower()}, "
            f"{str(i['street_brawl']).lower()}}},")
    lines += ["};", "", "} // namespace gk::game::items", ""]
    return "\n".join(lines)


def build(game: Path, cli: Path) -> str:
    vpk = game / game_art.VPK
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        for n in ("abilities", "generic_data"):
            r = subprocess.run([str(cli), "-i", str(vpk), "-o", str(work / f"{n}.vdata"), "-d", "-f", f"scripts/{n}.vdata_c"],
                               capture_output=True, encoding="utf-8", errors="replace")
            if r.returncode:
                raise SystemExit("Source2Viewer-CLI failed: " + (r.stderr or r.stdout)[-800:])
        abilities = source2.KV3.parse((work / "abilities.vdata").read_text(encoding="utf-8-sig"))
        generic = source2.KV3.parse((work / "generic_data.vdata").read_text(encoding="utf-8-sig"))
    names = game_art.tokens(game / LOC_ITEMS)
    items = items_of(abilities, generic, names)
    if not items:
        raise SystemExit("no items in abilities.vdata: has the format changed?")
    return table(items)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--game", default=None, help="the Deadlock folder (default: found through Steam)")
    ap.add_argument("--cli", default=None, help="Source2Viewer-CLI.exe (default: tools/source2.py's)")
    ap.add_argument("--check", action="store_true", help="only say whether the table matches the installed game")
    a = ap.parse_args()
    text = build(source2.game_arg(a.game), Path(a.cli) if a.cli else source2.default_cli())
    n = text.count("\n    {")
    if a.check:
        current = TABLE.read_text(encoding="utf-8") if TABLE.is_file() else ""
        if current != text:
            print(f"FAIL items: {TABLE.relative_to(ROOT)} differs from the installed game; run tools/items.py")
            return 1
        print(f"PASS items: {n} items, as in the installed game")
        return 0
    TABLE.write_text(text, encoding="utf-8", newline="\n")
    print(f"{n} items -> {TABLE.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
