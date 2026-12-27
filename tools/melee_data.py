"""The melee's numbers for features/parry (lunge, light), from the installed
game's VData (citadel_hold_melee in scripts/abilities.vdata): the lunge's
speed curve (seconds -> units a second), the curve that scales its turn
rate over the lunge (fraction of the lunge -> fraction of the rate), the
turn rate, the attack's length and half angle, and the distance that
triggers it on contact. Also reads the Puddle Punch phase lengths and
half-height. Written to features/parry/melee_data.generated.h.

    python tools/melee_data.py            # export the VData, write the header
    python tools/melee_data.py --check    # compare with fresh data, change nothing

"""
import argparse
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import ability_study  # noqa: E402
import source2  # noqa: E402
import schema  # noqa: E402

OUT = ROOT / "features" / "parry" / "melee_data.generated.h"
METRE = 39.37


def block(text: str, name: str) -> str:
    m = re.search(rf"^\t{re.escape(name)} = \n\t\{{\n(.*?)^\t\}}\n", text, re.S | re.M)
    if not m:
        raise SystemExit(f"{name} isn't in abilities.vdata")
    return m.group(1)


def sub(text: str, key: str) -> str:
    """The body of `key = { ... }` (balanced), the first one in `text`."""
    m = re.search(rf"\b{re.escape(key)} = \s*\{{", text)
    if not m:
        raise SystemExit(f"no {key}")
    depth, i = 0, m.end() - 1
    for j in range(i, len(text)):
        if text[j] == "{":
            depth += 1
        elif text[j] == "}":
            depth -= 1
            if depth == 0:
                return text[i + 1:j]
    raise SystemExit(f"{key} doesn't close")


def curve(text: str):
    pts = [tuple(float(v) for v in g) for g in re.findall(
        r"x = ([-\d.e]+)\s+y = ([-\d.e]+)\s+m_flSlopeIncoming = ([-\d.e]+)\s+m_flSlopeOutgoing = ([-\d.e]+)", text)]
    lo = [float(v) for v in re.search(r"m_vDomainMins = \[ ([-\d.e]+), ([-\d.e]+) \]", text).groups()]
    hi = [float(v) for v in re.search(r"m_vDomainMaxs = \[ ([-\d.e]+), ([-\d.e]+) \]", text).groups()]
    if len(pts) < 2:
        raise SystemExit("a curve with fewer than two points")
    return pts, lo, hi


def number(text: str, key: str, default=None):
    m = re.search(rf"\b{re.escape(key)} = ([-\d.]+)", text)
    if m:
        return float(m.group(1))
    if default is None:
        raise SystemExit(f"no {key}")
    return default


def prop(text: str, name: str) -> str:
    return re.search(r'm_strValue = "([^"]+)"', sub(text, name)).group(1)


def distance(value: str) -> float:
    return float(value[:-1]) * METRE if value.endswith("m") else float(value)


def f(v: float) -> str:
    """A C++ float literal."""
    t = f"{v:.6g}"
    return (t if ("." in t or "e" in t) else t + ".0") + "f"


def trace_width(game: Path) -> float:
    """AttackData_t defaults: parry flags, then the width and a zero float."""
    image = schema.Image(schema.module_path(game, "server.dll"))
    fields, = [dict(r["fields"]) for r in schema.records(image).values() if r["name"] == "AttackData_t"]
    flags, width = fields["bIsHeavyAttack"], fields["m_flTraceConeHalfWidth"]
    start, size = image.sections[".text"]
    pattern = (re.escape(bytes([0xc7, 0x41, flags, 0, 1, 0, 1, 0x48, 0xc7, 0x41, width])) +
               b"(.{4})" + re.escape(b"\x48\x83\xc1"))
    matches = re.findall(pattern, image.data[start:start + size], re.S)
    if len(matches) != 1:
        raise SystemExit("AttackData_t trace width initializer changed")
    return struct.unpack("<f", matches[0])[0]


def light_max_hold(game: Path) -> float:
    """The light attack's longest hold when the VData sets none: what CAbilityMeleeVData's
    constructor stores (server.dll)."""
    image = schema.Image(schema.module_path(game, "server.dll"))
    return struct.unpack("<f", schema.default(image, "CAbilityMeleeVData", "m_flLightAttackMaxHoldTime"))[0]


def render(game: Path) -> str:
    text = (ability_study.DATA / "abilities.vdata").read_text(encoding="utf-8")
    melee = block(text, "citadel_hold_melee")
    punch = block(text, "viscous_telepunch")
    attacks = sub(melee, "m_mapAttacks")
    heavy = sub(attacks, "EAttackType_Heavy")
    air = sub(attacks, "EAttackType_HeavyAir")
    light = sub(attacks, "EAttackType_Light")
    width = trace_width(game)
    max_hold = number(melee, "m_flLightAttackMaxHoldTime", light_max_hold(game))
    up = [float(v) for v in re.search(r"m_AirMeleeUpScale = \[ (.*?) \]", melee)[1].split(",")]
    air_move, _, air_hi = curve(sub(air, "m_MovementSpeedCurve"))
    move, move_lo, move_hi = curve(sub(heavy, "m_MovementSpeedCurve"))
    if air_hi[0] != move_hi[0] or len(up) != 4:
        raise SystemExit("heavy air movement changed")
    turn, turn_lo, turn_hi = curve(sub(melee, "m_HeavyTurnSpeedCurve"))
    turn_rate = number(melee, "m_flHeavyMeleeMaxTurnRate")
    collision = number(melee, "m_flCollisionDistance")
    length = distance(prop(melee, "MeleeAttackLength"))
    half = float(prop(melee, "MeleeHalfAngle"))

    def points(name, pts):
        rows = ",\n".join(f"    {{{f(x)}, {f(y)}, {f(si)}, {f(so)}}}" for x, y, si, so in pts)
        return f"inline constexpr CurvePoint {name}[] = {{\n{rows},\n}};"

    return f"""// features/parry/melee_data.generated.h - written by tools/melee_data.py from
// citadel_hold_melee and viscous_telepunch (scripts/abilities.vdata). Don't edit:
// rerun the tool; its --check says when the game's numbers moved.
#pragma once

namespace gk::parry::melee_data {{

inline constexpr float kPortalTime = {f(number(punch, "m_flEnemyPortalTelegraphTime"))};
inline constexpr float kSelfTime = {f(number(punch, "m_flSelfPortalTelegraphTime"))};
inline constexpr float kPunchWindup = {f(number(punch, "m_flWindupTime"))};
inline constexpr float kPunchHeight = {f(distance(prop(punch, "PunchHalfHeight")))};

// A CPiecewiseCurve point: x, y, the slope coming in and going out.
struct CurvePoint {{ float x, y, in, out; }};

// The heavy lunge's speed (units a second) by seconds into it.
{points("kHeavySpeed", move)}
{points("kAirSpeed", air_move)}
inline constexpr float kAirUpScale[] = {{{", ".join(map(f, up))}}};
inline constexpr float kHeavyWidth = {f(number(heavy, "m_flTraceConeHalfWidth", width))};
inline constexpr float kAirWidth = {f(number(air, "m_flTraceConeHalfWidth", width))};
inline constexpr float kLightWidth = {f(number(light, "m_flTraceConeHalfWidth", width))};
// Seconds: a release by then is a light, triggered on that tick (m_flLightAttackMaxHoldTime).
inline constexpr float kLightMaxHold = {f(max_hold)};
inline constexpr float kHeavySpeedDomain = {f(move_hi[0])};   // seconds: the curve's end, the lunge's timeout

// The heavy lunge's turn rate scale by the fraction of the lunge gone.
{points("kHeavyTurn", turn)}
inline constexpr float kHeavyTurnMin = {f(turn_lo[1])}, kHeavyTurnMax = {f(turn_hi[1])};

inline constexpr float kHeavyMaxTurnRate = {f(turn_rate)};   // degrees a second (m_flHeavyMeleeMaxTurnRate)
inline constexpr float kCollisionDistance = {f(collision)};  // units: an enemy this close triggers it (m_flCollisionDistance)
inline constexpr float kAttackLength = {f(length)};          // units (MeleeAttackLength)
inline constexpr float kHalfAngle = {f(half)};               // degrees (MeleeHalfAngle)

}} // namespace gk::parry::melee_data
"""


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--game", default=None)
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--no-export", action="store_true", help="use the VData already exported")
    a = ap.parse_args()
    game = source2.game_arg(a.game)
    if not a.no_export:
        ability_study.export(game)
    out = render(game)
    if a.check:
        if not OUT.exists() or OUT.read_text(encoding="utf-8") != out:
            print(f"{OUT.name} is out of date: run python tools/melee_data.py")
            return 1
        print(f"{OUT.name}: up to date")
        return 0
    OUT.write_text(out, encoding="utf-8", newline="\n")
    print(f"wrote {OUT.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
