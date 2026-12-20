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

# The CSV contract includes the positions, not just the row count. In
# particular, the mirrored off-axis samples must survive a partial export.
GRID = ((2, 0), (6, 0), (8, 0), (8, 2), (8, -2), (8, 7),
        (0, 6), (-6, 0), (12, 0), (15, 0), (17, 0), (24, 0))
PULSES = ("ability_intimidate", "synth_affliction")
PATHS = ((7.9, 4), (10.9, -4))


def metres(value: str | None) -> float | None:
    if not value or not value.endswith("m"):
        return None
    try:
        n = float(value[:-1])
    except ValueError:
        return None
    return n if math.isfinite(n) and n >= 0 else None


def footprint(row: dict, tier: int) -> dict | None:
    """Use the same dimensions for the diagram and its independent checks."""
    def value(key):
        return row["props"][key]["tiers"][tier]

    ident = row["id"]
    if ident in ("ability_unicorn_radiantblast", "ability_lash_flog"):
        reach = metres(value("AbilityCastRange"))
        sweep = metres(value("ExtraSweepRadius")) if "ExtraSweepRadius" in row["props"] else 0
        try:
            angle = float(value("TargetingConeAngle"))
        except (TypeError, ValueError):
            return None
        if reach is None or not 0 < angle <= 180:
            return None
        return dict(kind="cone", reach=reach, angle=angle, sweep=sweep)
    if ident == "citadel_ability_shiv_dash":
        reach, radius = metres(value("DashRange")), metres(value("DashRadius"))
        if reach is None or radius is None:
            return None
        return dict(kind="sweep", reach=reach, radius=radius)
    if ident in RADIAL or ident == "ability_bullet_flurry":
        inner = metres(value("RadiusMin")) if ident == "ability_bullet_flurry" else 0
        radius = metres(value(RADIAL.get(ident, "Radius")))
        if inner is None or radius is None or radius < inner:
            return None
        return dict(kind="circle", radius=radius, inner=inner)
    return None


def inside(row: dict, x: float, y: float, tier: int = 0, body: float = 0) -> bool | None:
    return sample(footprint(row, tier), x, y, body)


def sample(shape: dict | None, x: float, y: float, body: float) -> bool | None:
    """None means the source doesn't settle this probe."""
    def between(value, low, high):
        if low <= value <= high:
            return True
        # Without a measured hit rule, a body that clips the shape but
        # whose centre is outside is neither a proven miss nor a hit.
        if value < low - body or value > high + body:
            return False
        return None

    if not shape or not math.isfinite(x) or not math.isfinite(y) or not 0 <= body < math.inf:
        return None
    r = math.hypot(x, y)
    if shape["kind"] == "cone":
        reach, angle, sweep = shape["reach"], shape["angle"], shape["sweep"]
        off = math.degrees(math.atan2(abs(y), x))
        # The field may be the included angle or the half angle.
        # Keep uncertain edges out of the comparison.
        if r <= reach and off <= angle / 2:
            return True
        if sweep is None:
            return None
        if r > reach + sweep + body or (x < -sweep - body and angle <= 90):
            return False
        return None
    if shape["kind"] == "sweep":
        reach, radius = shape["reach"], shape["radius"]
        return between(math.hypot(x - min(reach, max(0, x)), y), 0, radius)
    return between(r, shape["inner"], shape["radius"])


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
    if any(group.keys() != set(GRID) for group in samples.values()):
        raise ValueError("Incomplete or unexpected geometry grid")
    for row in rows:
        shapes = [footprint(row, tier) for tier in range(4)]
        probes = []
        for x, y in GRID:
            model = samples[row["id"]][x, y]
            values = [sample(shape, x, y, body) for shape in shapes]
            probes.append(dict(x=x, y=y, model=model, reference=values))
        if any(p["reference"][0] is not None for p in probes):
            row["footprints"] = shapes
            row["probes"] = probes


def crossings(rows: list[dict], path: Path) -> None:
    """Validate both directions against the source delay on each facing."""
    pulses = {row["id"]: row for row in rows if row["id"] in PULSES}
    if set(pulses) != set(PULSES):
        raise ValueError("Missing caster area in the roster")
    facings = range(16)
    pending = {(k, i, x, v) for k in pulses for i in facings for x, v in PATHS}
    results = {}
    for record in records(path, "ability facing_step start_m speed_mps delay_s contact_s"):
        ident = record["ability"]
        start, speed = float(record["start_m"]), float(record["speed_mps"])
        key = ident, int(record["facing_step"]), start, speed
        if key not in pending:
            raise ValueError(f"Duplicate or unexpected circle crossing {key}")
        pending.remove(key)
        row = pulses[ident]
        delay = float(row["props"]["AbilityCastDelay"]["tiers"][0])
        contact = record["contact_s"]
        end = abs(start + speed * delay)
        hit = inside(row, end, 0, body=16 / 39.37)
        if (not 0 <= delay < math.inf or not math.isclose(float(record["delay_s"]), delay, abs_tol=1e-6)
                or hit is None or bool(contact) != hit
                or hit and not math.isclose(float(contact), delay, abs_tol=1e-6)):
            raise ValueError(f"Circle crossing disagrees with area or windup {key}")
        results[ident, start, speed] = dict(start=start, speed=speed, end=round(end, 3), hit=hit)
    if pending:
        raise ValueError(f"Missing {len(pending)} circle crossings")
    for ident, row in pulses.items():
        row["crossings"] = dict(facings=len(facings), paths=[results[ident, x, v] for x, v in PATHS])
