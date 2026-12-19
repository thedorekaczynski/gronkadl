"""Reference geometry for the fixed probes in the offline cast replay.

All distances here are metres on flat ground. These point samples cannot
establish collision against a full body, cover, elevation or an active buff.
"""
from __future__ import annotations

from collections import defaultdict
import math
from pathlib import Path

from ability_replays import records


# The effect originates at the stationary caster. A radius on a projectile,
# placed area or landing does not satisfy this condition.
RADIAL = {
    "citadel_ability_bull_heal": "Radius",
    "citadel_ability_self_vacuum": "VacuumRadius",
    "ability_intimidate": "Radius",
    "synth_affliction": "Radius",
    "ability_frank_painaura": "Radius",
    "ability_werewolf_cripplingslash": "SlashRadius",
}


def metres(value: str | None) -> float | None:
    if not value or not value.endswith("m"):
        return None
    try:
        n = float(value[:-1])
    except ValueError:
        return None
    return n if math.isfinite(n) and n >= 0 else None


def inside(row: dict, x: float, y: float, tier: int = 0, body: float = 0) -> bool | None:
    """None means the source doesn't settle this probe."""
    def distance(key):
        return metres(row["props"][key]["tiers"][tier])

    def between(value, low, high):
        if low is None or high is None or high < low:
            return None
        if low <= value <= high:
            return True
        # Without a measured hit rule, a body that clips the shape but
        # whose centre is outside is neither a proven miss nor a hit.
        if value < low - body or value > high + body:
            return False
        return None

    if not math.isfinite(x) or not math.isfinite(y) or not 0 <= body < math.inf:
        return None
    r = math.hypot(x, y)
    ident = row["id"]
    if ident in ("ability_unicorn_radiantblast", "ability_lash_flog"):
        reach = distance("AbilityCastRange")
        try:
            angle = float(row["props"]["TargetingConeAngle"]["tiers"][tier])
        except (TypeError, ValueError):
            return None
        if reach is None or not 0 < angle <= 180:
            return None
        off = math.degrees(math.atan2(abs(y), x))
        # The field may be the included angle or the half angle.
        # Keep uncertain edges out of the comparison.
        if r <= reach and off <= angle / 2:
            return True
        sweep = distance("ExtraSweepRadius") if "ExtraSweepRadius" in row["props"] else 0
        if sweep is None:
            return None
        if r > reach + sweep + body or (x < -sweep - body and angle <= 90):
            return False
        return None
    if ident == "citadel_ability_shiv_dash":
        reach, radius = distance("DashRange"), distance("DashRadius")
        if reach is None or radius is None:
            return None
        return between(math.hypot(x - min(reach, max(0, x)), y), 0, radius)
    if ident in RADIAL:
        return between(r, 0, distance(RADIAL[ident]))
    if ident == "ability_bullet_flurry":
        return between(r, distance("RadiusMin"), distance("Radius"))
    return None


def attach(rows: list[dict], traces: Path) -> None:
    """Only compare with the base model when both inputs cover the same roster."""
    samples = defaultdict(dict)
    body = None
    for record in records(traces / "geometry.csv", "ability forward_m left_m body_radius_m model_contact"):
        radius = float(record["body_radius_m"])
        if not 0 <= radius < math.inf or (body is not None and body != radius):
            raise ValueError("Invalid or inconsistent probe radius")
        body = radius
        xy = float(record["forward_m"]), float(record["left_m"])
        group = samples[record["ability"]]
        if not all(map(math.isfinite, xy)) or xy in group or record["model_contact"] not in ("0", "1"):
            raise ValueError(f"Invalid geometry sample {record}")
        group[xy] = record["model_contact"] == "1"
    if not samples or len(samples) != len(rows) or set(samples) != {r["id"] for r in rows}:
        raise ValueError("Trace and reference rosters differ")
    grid = set(next(iter(samples.values())))
    if len(grid) != 12 or any(set(group) != grid for group in samples.values()):
        raise ValueError("Incomplete geometry grid")
    for row in rows:
        probes = []
        for (x, y), model in samples[row["id"]].items():
            values = [inside(row, x, y, tier, body) for tier in range(4)]
            probes.append(dict(x=x, y=y, model=model, reference=values))
        if any(p["reference"][0] is not None for p in probes):
            row["probes"] = probes
