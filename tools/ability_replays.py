"""Summarize anonymous replay observations and validate offline test traces."""
from __future__ import annotations

from collections import defaultdict
import csv
from itertools import product
import math
from pathlib import Path
from statistics import median

FIXTURES = Path(__file__).with_name("tests")
RATE = 64
MOTIONS = ("still", "run", "stop", "reverse", "dash", "brake")
OFFSETS = (-8, -2, -1, 0, 1, 2, 8)
AGES = (0, 1, 2, 4, 8)
FLIGHTS = ("ability_sleep_dagger", "ability_unicorn_dazzlingorb",
           "citadel_ability_chrono_swap", "citadel_ability_shiv_dagger")


def records(path: Path, columns: str):
    with path.open(encoding="utf-8", newline="") as src:
        reader = csv.DictReader(src, strict=True)
        if reader.fieldnames != columns.split():
            raise ValueError(f"Unexpected columns in {path.name}")
        for row in reader:
            if None in row or None in row.values():
                raise ValueError(f"Incomplete row in {path.name} at {reader.line_num}")
            yield row


def interval(label: str, spans: list[int]) -> dict:
    if not spans:
        raise ValueError(f"No observations for {label}")
    return dict(label=label, n=len(spans), low=min(spans), mid=median(spans), high=max(spans))


def slam_intervals(path: Path = FIXTURES / "death_slam.csv") -> dict:
    """All cue times are ticks relative to the channel sound. -1 means absent."""
    columns = "grab throw first_impact last_impact miss notified_at_grab damage_rows"
    arrivals, lifts, flights = [], [], []
    misses = count = 0
    for row in records(path, columns):
        g, t, first, last, miss, victims, damage = map(int, row.values())
        count += 1
        if (min(g, t, first, last, miss) < -1 or min(victims, damage) < 0 or
                (g < 0 and (victims or damage or t >= 0)) or (g >= 0 and miss >= 0) or
                (t >= 0 and t < g) or (first < 0) != (last < 0) or
                (first >= 0 and (t < 0 or first < t or last < first or not victims))):
            raise ValueError(f"Inconsistent Death Slam cues for cast {count}")
        misses += miss >= 0
        if g >= 0:
            arrivals.append(g)
        if t >= 0:
            lifts.append(t - g)
        if first >= 0:
            flights.append(first - t)
    return dict(count=count, rate=RATE, misses=misses, unknown=count - misses - len(arrivals),
                ranges=[interval("Search to grab", arrivals), interval("Grab to throw", lifts),
                        interval("Throw to first impact", flights)])


def releases(path: Path = FIXTURES / "ability_releases.csv") -> dict:
    """One group per shooter, ability and tick. Unpaired groups carry delay -1."""
    columns = ("ability delay_ticks groups shots_per_group min_range_units max_range_units "
               "min_separation_deg max_separation_deg")
    grouped = defaultdict(dict)
    for row in records(path, columns):
        ident = row["ability"]
        delay, n, bullets = (int(row[k]) for k in ("delay_ticks", "groups", "shots_per_group"))
        low, high = float(row["min_range_units"]), float(row["max_range_units"])
        if (not ident or delay < -1 or delay in grouped[ident] or not 0 < n <= 100000 or bullets < 1
                or not (0 < low <= high < math.inf)):
            raise ValueError(f"Invalid release observation for {ident}")
        angles = [row["min_separation_deg"], row["max_separation_deg"]]
        span = list(map(float, angles)) if any(angles) else []
        if bool(span) != (bullets > 1) or (span and not 0 <= span[0] <= span[1] <= 180):
            raise ValueError(f"Invalid shot separation for {ident}")
        grouped[ident][delay] = n, bullets, low, high, span
    result = {}
    for ident, groups in grouped.items():
        extra = groups.pop(-1, (0,))[0]
        spans = [tick for tick, sample in groups.items() for _ in range(sample[0])]
        angles = [angle for sample in groups.values() for angle in sample[4]]
        info = interval("Use to first shot", spans)
        info.update(rate=RATE, instant=spans.count(0), extra=extra,
                    bullets=sum(n * bullets for n, bullets, *_ in groups.values()),
                    minimum=min(s[2] for s in groups.values()), maximum=max(s[3] for s in groups.values()),
                    separation=[min(angles), max(angles)] if angles else [])
        result[ident] = info
    return result


def movement(path: Path, data: dict) -> dict:
    """Check both the measurement grid and the inputs that produced the trace."""
    columns = ("ability motion change_tick observation_age_ticks release_time_s flight_speed "
               "plane_time_s forecast_y actual_y error_units")
    timing = {}
    for ident in FLIGHTS:
        source = data[ident]
        delay = float(source["m_mapAbilityProperties"]["AbilityCastDelay"]["m_strValue"])
        speed = float(source["m_mapWeaponInfos"]["primary"]["m_flBulletSpeed"])
        if not 0 <= delay < math.inf or not 0 < speed < math.inf:
            raise ValueError(f"Invalid flight source for {ident}")
        timing[ident] = delay, speed, delay + 700 / speed
    grid = set(product(FLIGHTS, MOTIONS, OFFSETS, AGES))
    errors = defaultdict(list)
    for row in records(path, columns):
        ident, motion = row["ability"], row["motion"]
        key = ident, motion, int(row["change_tick"]), int(row["observation_age_ticks"])
        if key not in grid:
            raise ValueError(f"Duplicate or unexpected movement sample {key}")
        grid.remove(key)
        values = [float(row[k]) for k in columns.split()[4:]]
        if not all(map(math.isfinite, values)) or any(abs(a-b) > 1e-5 for a, b in zip(values, timing[ident])):
            raise ValueError(f"Flight record and trace disagree for {key}")
        predicted, actual, error = values[3:]
        if error < 0 or abs(abs(predicted - actual) - error) > .002:
            raise ValueError(f"Invalid lateral error for {key}")
        errors[ident, motion].append(error)
    if grid:
        raise ValueError(f"Missing {len(grid)} movement samples")
    return {ident: [dict(motion=m, n=len(errors[ident, m]), mid=median(errors[ident, m]),
                         high=max(errors[ident, m])) for m in MOTIONS] for ident in FLIGHTS}


def contacts(path: Path) -> dict:
    """Compare the synthetic crossing with the measured clock, including late receipts."""
    columns = "lead_ticks in_flight receipt_age_ticks expected_seconds observed_seconds contact"
    grid = set(product((0, 2, 7, 12), (1, 7, 16), range(53)))
    total, hits = len(grid), 0
    for row in records(path, columns):
        key = tuple(int(row[k]) for k in columns.split()[:3])
        if key not in grid:
            raise ValueError(f"Duplicate or unexpected clock sample {key}")
        grid.remove(key)
        lead, _, age = key
        start = 974 / 2000 - (age + lead + 1) / RATE
        hit = start >= -52 / 2000
        observed = row["observed_seconds"]
        if (not math.isclose(float(row["expected_seconds"]), start, abs_tol=1e-6)
                or row["contact"] != str(int(hit)) or bool(observed) != hit
                or hit and not math.isclose(float(observed), max(0, start), abs_tol=.0001)):
            raise ValueError(f"Clock and contact disagree for {key}")
        hits += hit
    if grid:
        raise ValueError(f"Missing {len(grid)} clock samples")
    return dict(count=total, hits=hits, passed=total - hits)
