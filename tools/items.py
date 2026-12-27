"""Every shop item from the installed game's own data.

    python tools/items.py [--game <Deadlock folder>] [--cli <Source2Viewer-CLI.exe>]
    python tools/items.py --check      exit 1 when the game's items differ from the table
    python tools/items.py --audit items.md --snapshot items.json.gz
    python tools/items.py --audit changes.md --against items.json.gz

Writes game/items.generated.h, the table game/items.cpp serves: each item's
internal name (what the shop's `buyitem` takes), the name the shop shows, its
id, tier, slot, cost, whether it is active, whether it is sold, its own
numbers (m_mapAbilityProperties: every value that isn't 0 or the default
every ability carries, with the stat it adds to, m_eProvidedPropertyType)
and the items it is built from (m_vecComponentItems).

Everything comes from the game's files: scripts/abilities.vdata (an item is
an ability whose m_eAbilityType is EAbilityType_Item), scripts/generic_data.vdata
(the shop and Broker prices by tier) and the shop's English names,
including event catalogs. An item's id is the engine's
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
SLOTS = {"EItemSlotType_WeaponMod": "Weapon", "EItemSlotType_Armor": "Vitality", "EItemSlotType_Tech": "Spirit"}
PASSIVE = "CITADEL_ABILITY_ACTIVATION_PASSIVE"
# Values every ability's property map carries when it doesn't use them.
DEFAULTS = {"AbilityUnitTargetLimit": 1.0, "AbilityCooldownBetweenCharge": -1.0, "ChannelMoveSpeed": -1.0}

# VData class -> concrete client modifier. Generic modifier_base instances
# cannot identify a phase. Only distinct classes with known roles go here.
# Damage multipliers and reductions (MODIFIER_VALUE_ALL_DAMAGE_MULTIPLIER,
# MODIFIER_VALUE_ALL_DAMAGE_TAKEN_REDUCTION) are not: the runtime reads them
# as the game sums them over every modifier (game/modifier_values).
SPIRIT_CLASSES = {
    "modifier_santas_suit_chimney_proof": "SantasSuit_ChimneyProof",
    "modifier_spiked_eggnog_buff": "SpikedEggnog_Buff",
    "modifier_ugly_sweater_wearer": "UglySweater_Wearer",
    "modifier_krampusnacht_rattled": "Krampusnacht_Rattled",
}


RESIST_STATS = ("MODIFIER_VALUE_TECH_RESIST", "MODIFIER_VALUE_TECH_RESIST_REDUCTION")
# The owner's own passives: always there, so already in a measured resist.
INTRINSIC = "m_AutoIntrinsicModifiers"


def modifier_tree(node, intrinsic: bool = False):
    """Each modifier in `node`, the ones nested in it too (an aura's, a cheer's
    sleep, a projectile's, a passive's debuff), and whether it is one of the
    owner's passives itself."""
    if isinstance(node, list):
        for x in node:
            yield from modifier_tree(x, intrinsic)
    elif isinstance(node, dict):
        if str(node.get("_class", "")).startswith("modifier_"):
            yield node, intrinsic
        for k, v in node.items():
            if isinstance(v, (dict, list)):
                yield from modifier_tree(v, k == INTRINSIC)


def spirit_rules(block: dict):
    """Only a live, enabled instance of the modifier supplies its effect.

    A listed class is matched by its client class. Any other modifier that
    registers a spirit resist change, outside the owner's passives, gives one
    rule with no class (None): the item's modifiers that aren't its owner's
    own passive (game/modifiers.h, spirit)."""
    props = block.get("m_mapAbilityProperties") or {}

    def resist(mod: dict) -> bool:
        # Read the stat itself. These amounts may already be in it.
        return any((props.get(key) or {}).get("m_eProvidedPropertyType") in RESIST_STATS
                   for key in mod.get("m_vecAutoRegisterModifierValueFromAbilityPropertyName", []))

    timed = False
    for mod, intrinsic in modifier_tree(block):
        if mod.get("_class") in SPIRIT_CLASSES:
            cls = "CCitadel_Modifier_" + SPIRIT_CLASSES[mod["_class"]]
            if mod["_class"] == "modifier_santas_suit_chimney_proof":
                yield cls, "Immune"
            if resist(mod):
                yield cls, "Resist"
        elif not intrinsic and resist(mod):
            timed = True
    if timed:
        yield None, "Resist"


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


def numbers_of(v: dict) -> list[tuple[str, float, str, bool]]:
    """Property name, base value, stat and whether the source unit is metres."""
    out = []
    for key, p in (v.get("m_mapAbilityProperties") or {}).items():
        if not isinstance(p, dict):
            continue
        raw = str(p.get("m_strValue", "")).strip()
        try:
            value = float(raw.removesuffix("m"))
        except ValueError:
            continue
        if value == 0 or DEFAULTS.get(key) == value:
            continue
        out.append((key, value, str(p.get("m_eProvidedPropertyType") or ""), raw.endswith("m")))
    return out


def items_of(abilities: dict, generic: dict, names: dict) -> list[dict]:
    prices = [int(float(p)) for p in generic.get("m_nItemPricePerTier", [])]
    broker_prices = [int(float(p)) for p in generic.get("m_nChristmasBrokerItemPricePerTier", [])]
    out = []
    for name, v in abilities.items():
        if not isinstance(v, dict) or v.get("m_eAbilityType") != "EAbilityType_Item":
            continue
        tier, slot = tier_of(v.get("m_iItemTier")), SLOTS.get(v.get("m_eItemSlotType"), "")
        broker = tier_of(v.get("m_eChristmasBrokerTier"))
        override = v.get("m_nShopPriceOverride")
        if broker:
            # Kit and threat generation read abilities alone and never use prices.
            if generic and broker >= len(broker_prices):
                raise ValueError(f"{name}: missing Broker price for tier {broker}")
            cost = broker_prices[broker] if generic else 0
        elif override is not None and float(override) >= 0:
            cost = int(float(override))
        else:
            cost = prices[tier] if 0 < tier < len(prices) else 0
        template = "_not_pickable" in v or not tier or not slot
        sold = not (true(v.get("m_bDisabled")) or true(v.get("m_bInDevelopment")) or true(v.get("m_bNotPurchasable"))
                    or template)
        out.append({
            "name": name,
            "display": names.get(name, ""),
            "id": murmur2(name.lower().encode()),
            "tier": tier,
            "broker": broker,
            "spirit": list(dict.fromkeys(spirit_rules(v))),
            "slot": slot or "None",
            "cost": cost,
            "active": (v.get("m_eAbilityActivation") or PASSIVE) != PASSIVE,
            "sold": sold,
            "street_brawl": "ERequirementStreetBrawl" in str(v.get("m_eAbilityRequirements") or ""),
            "numbers": numbers_of(v),
            "parts": [p for p in (v.get("m_vecComponentItems") or []) if isinstance(p, str)],
        })
    out.sort(key=lambda i: i["name"])
    return out


def c_float(v: float) -> str:
    s = repr(float(v))
    return s + "f" if ("." in s or "e" in s) else s + ".0f"


def table(items: list[dict]) -> str:
    ids = {i["name"]: i["id"] for i in items}
    numbers, parts = [], []
    rows = []
    for i in items:
        first, part_first = len(numbers), len(parts)
        numbers += i["numbers"]
        # A part the table doesn't hold (none today) is left out, not guessed.
        parts += [ids[p] for p in i["parts"] if p in ids]
        broker = f", {i['broker']}" if i["broker"] else ""
        rows.append(
            f"    {{{game_art.c_string(i['name'])}, {game_art.c_string(i['display'])}, 0x{i['id']:08X}u, {i['tier']}, "
            f"Slot::{i['slot']}, {i['cost']}, {str(i['active']).lower()}, {str(i['sold']).lower()}, "
            f"{str(i['street_brawl']).lower()}, {first}, {len(numbers) - first}, {part_first}, {len(parts) - part_first}{broker}}},")
    spirit = [f'    {{0x{i["id"]:08X}u, {game_art.c_string(cls) if cls else "nullptr"}, SpiritEffect::{effect}}},'
              for i in items for cls, effect in i["spirit"]]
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
        *rows,
        "};",
        "",
        f"inline constexpr Property kProperties[{len(numbers)}] = {{",
        *(f"    {{{game_art.c_string(n)}, {c_float(v)}, {game_art.c_string(p)}{', true' if metres else ''}}},"
          for n, v, p, metres in numbers),
        "};",
        "",
        # Never a zero-size array: an empty table still builds.
        f"inline constexpr int kSpiritRuleCount = {len(spirit)};",
        f"inline constexpr SpiritRule kSpiritRules[{max(1, len(spirit))}] = {{",
        *(spirit or ["    {0, nullptr, SpiritEffect::Resist},   // no rules: an unused row"]),
        "};",
        "",
        f"inline constexpr uint32_t kParts[{len(parts)}] = {{",
        *(f"    0x{p:08X}u," for p in parts),
        "};",
        "",
        "} // namespace gk::game::items",
        "",
    ]
    return "\n".join(lines)


def read_game(game: Path, cli: Path) -> tuple[dict, dict, dict]:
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
    return abilities, generic, game_art.item_tokens(game)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--game", default=None, help="the Deadlock folder (default: found through Steam)")
    ap.add_argument("--cli", default=None, help="Source2Viewer-CLI.exe (default: tools/source2.py's)")
    ap.add_argument("--check", action="store_true", help="only say whether the table matches the installed game")
    ap.add_argument("--snapshot", type=Path, help="save the installed item definitions and shop data as JSON or .json.gz")
    ap.add_argument("--audit", type=Path, help="write a Markdown item report without replacing the table")
    ap.add_argument("--against", type=Path, help="compare with an item snapshot or a directory of exported VData")
    a = ap.parse_args()
    if a.against and not a.audit:
        ap.error("--against requires --audit")
    abilities, generic, names = read_game(source2.game_arg(a.game), Path(a.cli) if a.cli else source2.default_cli())
    rows = items_of(abilities, generic, names)
    if not rows:
        raise SystemExit("no items in abilities.vdata: has the format changed?")
    missing = [i["name"] for i in rows if i["sold"] and not i["display"]]
    if missing:
        raise SystemExit("missing shop names: " + ", ".join(missing))
    if a.snapshot or a.audit:
        import item_report
        current = item_report.snapshot(abilities, generic, names)
        if a.audit:
            before = item_report.load(a.against) if a.against else None
            item_report.write(a.audit, rows, current, before, names, abilities)
        if a.snapshot:
            item_report.save(a.snapshot, current)
        if not a.check:
            return 0
    text = table(rows)
    n = len(rows)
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
