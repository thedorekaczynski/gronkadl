"""Build the offline ability reference from the same export as ability_study.py.

    python tools/ability_shapes.py --out build/abilities
    python tools/ability_shapes.py --export --simulate
    python tools/ability_shapes.py --traces build/sim --check

Never resolves an item buff or a conditional scale from inventory alone.
"""
from __future__ import annotations

import argparse
import csv
from decimal import Decimal
import json
from pathlib import Path
import re
import subprocess
import tempfile

import ability_study as study
import ability_geometry
import ability_replays as replays
import threats


def load_stages(path: Path) -> dict[str, tuple[str, str, str, str]]:
    """Read stages separately from cast targeting, transport and area of effect."""
    entries = {}
    with path.open(encoding="utf-8", newline="") as src:
        rows = csv.reader(src, delimiter="\t", strict=True)
        if next(rows, None) != ["id", "shape", "stages", "focus", "note"]:
            raise ValueError("Invalid stage header")
        for line, row in enumerate(rows, 2):
            if len(row) != 5 or any(value != value.strip() for value in row):
                raise ValueError(f"Invalid stage row at line {line}")
            ident, shape, stages, focus, note = row
            if not ident or ident in entries or not shape or not note:
                raise ValueError(f"Missing or duplicate stage entry at line {line}")
            if stages and any(not s.strip() or "|" in s for s in stages.split(" | ")):
                raise ValueError(f"Invalid stage sequence for {ident}")
            if len(focus.split()) != len(set(focus.split())):
                raise ValueError(f"Duplicate property for {ident}")
            entries[ident] = shape, stages, focus, note
    return entries


STAGES = load_stages(Path(__file__).with_name("ability_stages.tsv"))
DELIVERY = {
    "None": "No direct enemy delivery", "LockOn": "Lock-on", "Homing": "Tracked projectile",
    "Projectile": "Projectile", "Bullet": "Bullet record", "Unit": "Unit selection",
    "Ground": "Ground placement", "Around": "Caster or object area", "Aimed": "Directional",
}
TIMING = ("AbilityCastDelay", "AbilityChannelTime", "AbilityDuration", "AbilityCooldown")
DIMENSION = re.compile(r"Radius|Range|Width|Height|Length|Angle|Distance|Speed|Duration|Time|Delay|Interval|Gravity")
NUMERIC = re.compile(r"(-?(?:\d+(?:\.\d*)?|\.\d+))(m|s|%)?")


def value_at(base: str, changes: list[dict], tier: int) -> str | None:
    """Resolve only unambiguous additions to the base, preserving units."""
    match = NUMERIC.fullmatch(base)
    if not match:
        return None
    value, unit = Decimal(match[1]), match[2] or ""
    for change in changes:
        if change["tier"] > tier or change["kind"] in ("EAddToScale", "EMultiplyScale"):
            continue
        bonus = NUMERIC.fullmatch(change["value"])
        if change["kind"] != "EAddToBase" or not bonus or (bonus[2] or "") != unit:
            return None
        value += Decimal(bonus[1])
    return format(value, "f") + unit


def properties(record: dict) -> dict:
    changes = {}
    for i, tier in enumerate(record.get("m_vecAbilityUpgrades") or [], start=1):
        for row in (tier or {}).get("m_vecPropertyUpgrades") or []:
            if not isinstance(row, dict) or not row.get("m_strPropertyName"):
                continue
            changes.setdefault(row["m_strPropertyName"], []).append({
                "tier": i, "kind": row.get("m_eUpgradeType") or "EAddToBase",
                "value": str(row.get("m_strBonus", "")), "stat": row.get("m_eScaleStatFilter", ""),
            })
    result = {}
    props = record.get("m_mapAbilityProperties") or {}
    for name in dict.fromkeys([*props, *changes]):
        p = props.get(name)
        p = p if isinstance(p, dict) else {}
        base = str(p.get("m_strValue", "")).strip('"')
        bonuses = changes.get(name, [])
        result[name] = dict(base=base, scaling=study.scaling(p), changes=bonuses,
                            tiers=[value_at(base, bonuses, tier) for tier in range(4)])
    return result


def profile(hero: dict, ability: dict, record: dict) -> dict:
    ident = ability["id"]
    row = threats.row(ability, record)
    props = properties(record)
    custom = STAGES.get(ident)
    if custom:
        shape, stages, keys, note = custom
        missing = set(keys.split()) - set(record.get("m_mapAbilityProperties") or {})
        if missing:
            raise ValueError(f"{ident} lacks {sorted(missing)}")
        focus = keys.split()
    else:
        shape = "Passive" if ability["aim"] == "Passive" else DELIVERY[row["delivery"]]
        stages = ""
        note = "Delivery inferred from the data. The exact stages and contact shape have not been verified."
        focus = [name for name, prop in props.items() if DIMENSION.search(name) and name not in TIMING
                 and not name.startswith("Camera") and prop["base"] not in ("", "0", "0m", "-1")]
    timing = [n for n in TIMING if n in props and n not in focus and props[n]["base"] not in ("", "0", "-1")]
    return dict(hero=hero["name"], id=ident, name=ability["name"], slot=ability["slot"] + 1, form=ability["form"],
                shape=shape, stages=stages.split(" | ") if stages else [], note=note, aim=ability["aim"],
                delivery=row["delivery"], focus=focus + timing, props=props, motion=study.motion(record),
                horizontal="CAST_RANGE_IS_2D" in str(record.get("m_AbilityBehaviorsBits", "")))


# Keep conditions next to the fields they govern. None is inferred from
# ownership, and an item modifier is never added to an unrelated flight.
ITEMS = {
    "upgrade_arcane_surge": ("Arcane Surge", "The next eligible ability after a dash-jump.",
                             "AbilityDuration TechRangeMultiplierBuff TechRadiusMultiplierBuff "
                             "BonusAbilityDurationPercent SpiritPower"),
    "upgrade_kinetic_sash": ("Kinetic Dash", "A dash-jump grants a weapon buff until reload or expiry.",
                             "AbilityDuration BonusFireRate BonusClipSize"),
    "upgrade_quick_silver": ("Quicksilver Reload", "Use the imbued ability after charging.",
                             "AbilityChargeUpTime AmmoReloadPercent Damage BonusFireRate BuffDuration"),
    "upgrade_counterspell": ("Counterspell", "A charged parry can block an ability. A successful block grants a buff.",
                             "SpellParryDuration AbilityCooldown HealOnSuccess BuffDuration BonusMoveSpeed SpiritPower"),
    "upgrade_rocket_booster": ("Majestic Leap", "Launch yourself and gain a barrier. Use it again in the air to descend faster. "
                               "A hit from an enemy hero briefly blocks activation.",
                               "CombatBarrier BarrierDuration InterruptCooldown AbilityCooldown"),
    "upgrade_magic_carpet": ("Magic Carpet", "Summon the carpet to fly. You are immune to slows in flight. "
                             "Taking an action ends the flight.",
                             "SummonDuration AbilityDuration FlyMoveSpeed AbilityCooldown"),
    "upgrade_warp_stone": ("Warp Stone", "Teleport forward and gain temporary bullet resistance.",
                           "AbilityCastRange BulletResist CasterBuffDuration AbilityCooldown"),
    "upgrade_phantom_strike": ("Phantom Strike", "Teleport to an enemy and pull them down. The impact damages, "
                               "slows and disarms them.",
                               "AbilityCastRange AbilityCastDelay ImpactDamage SlowPercent SlowDuration AbilityCooldown"),
}


def item_records(data: dict) -> list:
    items = []
    for ident, (name, condition, fields) in ITEMS.items():
        props = properties(data[ident])
        if any(key not in props or props[key]["tiers"][0] is None for key in fields.split()):
            raise ValueError(f"Missing item value for {ident}")
        action = threats.row({"id": ident}, data[ident])
        items.append(dict(id=ident, name=name, condition=condition, props={k: props[k] for k in fields.split()},
                          movementTarget=("Self only" if action["delivery"] == "None" else "Affects an enemy")
                          if action["movement"] else None))
    return items


def roster(kit: list, data: dict) -> list:
    result = [profile(h, a, data[a["id"]]) for h in kit for a in h["abilities"]]
    ids = {a["id"] for a in result}
    if len(ids) != len(result):
        raise ValueError("Duplicate ability in the roster")
    if STAGES.keys() - ids:
        raise ValueError(f"Missing abilities: {sorted(STAGES.keys() - ids)}")
    observed = replays.releases()
    if observed.keys() - ids:
        raise ValueError("Unknown ability in recorded releases")
    for row in result:
        if row["id"] == "citadel_ability_lash_ultimate":
            row["recordings"] = replays.slam_intervals()
        if row["id"] in observed:
            row["release"] = observed[row["id"]]
    return result


def report(kit: list, data: dict, traces: Path | None) -> str:
    rows = roster(kit, data)
    bundle = dict(rows=rows, items=item_records(data), units=study.UNITS_PER_METRE)
    if traces:
        ability_geometry.attach(rows, traces)
        ability_geometry.crossings(rows, traces / "circles.csv")
        movement = replays.movement(traces / "movement.csv", data)
        bundle["clock"] = replays.contacts(traces / "contact.csv")
        for row in rows:
            if row["id"] in movement:
                row["movement"] = movement[row["id"]]
        checked = [p for row in rows for p in row.get("probes", []) if p["reference"][0] is not None]
        differences = sum(p["reference"][0] != p["model"] for p in checked)
        print(f"Base geometry, {len(checked)} comparable samples, {differences} differences")
    covered = sum(bool(r["stages"]) for r in rows)
    print(f"{len(kit)} heroes, {len(rows)} abilities, {covered} stage descriptions")
    encoded = json.dumps(bundle, ensure_ascii=False, allow_nan=False, separators=(",", ":"))
    template = Path(__file__).with_suffix(".html").read_text(encoding="utf-8")
    return template.replace("/*ABILITY_DATA*/", encoded.replace("<", r"\u003c"))


def simulate(kit: list, data: dict) -> str:
    test = study.ROOT / "build" / "gk_tests.exe"
    if not test.is_file():
        raise SystemExit("Build the gk_tests target before running the simulation")
    # A partial run must never pick up a trace from a previous run.
    with tempfile.TemporaryDirectory(dir=test.parent) as scratch:
        run = subprocess.run([str(test), scratch, "--simulation"], cwd=study.ROOT,
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT, encoding="utf-8", errors="replace")
        if run.returncode:
            raise SystemExit(run.stdout or f"Simulation exited with code {run.returncode}")
        if run.stdout.strip():
            print(run.stdout.strip().splitlines()[-1])
        return report(kit, data, Path(scratch))


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--export", action="store_true", help="Refresh the source data first")
    parser.add_argument("--game", help="Path to the game installation")
    parser.add_argument("--out", type=Path, default=study.ROOT / "build/abilities")
    source = parser.add_mutually_exclusive_group()
    source.add_argument("--simulate", action="store_true", help="Run the offline suite and include its results")
    source.add_argument("--traces", type=Path, help="Read the CSV traces from a complete offline simulation")
    parser.add_argument("--check", action="store_true", help="Check the report without changing it")
    args = parser.parse_args()
    if args.export:
        study.export(study.source2.game_arg(args.game))
    kit, data, _ = study.read_data()
    page = simulate(kit, data) if args.simulate else report(kit, data, args.traces)
    if args.check:
        if not (args.out / "index.html").exists() or (args.out / "index.html").read_text(encoding="utf-8") != page:
            raise SystemExit("The ability reference is missing or out of date")
    else:
        args.out.mkdir(parents=True, exist_ok=True)
        (args.out / "index.html").write_text(page, encoding="utf-8")
    print(args.out / "index.html")


if __name__ == "__main__":
    main()
