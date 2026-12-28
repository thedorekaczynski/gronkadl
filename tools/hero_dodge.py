"""Review every hero form against the installed data. No game process required.

python tools/hero_dodge.py --export
python tools/hero_dodge.py --check
"""
from __future__ import annotations

import argparse
from collections import Counter, defaultdict
import csv
import json
import math
from pathlib import Path
import re

import ability_shapes as shapes
import ability_study as study
import schema
import threats

MODELS = {"direct": "Direct", "blast": "ArmedBlast", "stake": "Stake", "pulse": "Pulse", "lift": "SelectedLift",
          "burst": "Blast", "charged": "Charged", "spot": "Spot"}
UNMODELED = {"ignore", "exclude", "punch", "release", "conditional", "zone", "multi", "path", "channel",
             "escape", "timer", "lock"}
DEADLINES = {
    "citadel_ability_static_charge": ("timer", "Charge"),
    "citadel_ability_sticky_bomb": ("timer", "Sticky"),
    "ability_fire_bomb": ("timer", "Combustion"),
    "ability_viper_venom": ("timer", "Venom"),
    "ability_warden_lock_down": ("escape", "Escape"),
    "ability_unicorn_luminousstrike": ("zone", "Daggers"),
}
SPELLS = {"citadel_ability_hook", "ability_sleep_dagger", "citadel_ability_psychic_lift", *DEADLINES}
# What the guard planner uses, independent of what the same ability does to enemies.
GUARDS = {
    "citadel_ability_tengu_stone_form": ("landing", "The planner assumes 1.8 s. Early contact can end flight."),
    "mirage_tornado": ("travel", "The exit follows facing. A wall can shorten travel."),
    "citadel_ability_infinity_slash": ("channel", "Later resistance is separate from initial invincibility."),
    "ability_nano_shadow_pulse": ("channel", "Track early return. Ava has no guard."),
    "synth_pulse": ("delayed channel", "Startup costs cast time. Another action can end the channel."),
    "citadel_ability_void_sphere": ("travel time", "Requires a usable destination and removes the hero during transit."),
    "ability_vampirebat_batblink": ("travel time", "The recast window does not extend protection."),
}


def cover(ident, props):
    if ident not in GUARDS:
        return None
    kind, limit = GUARDS[ident]
    tick = 1 / 64
    delay = 0
    def value(key):
        v = threats.number(props[key]["base"])
        if v is None or not math.isfinite(v) or v < 0:
            raise ValueError(f"Invalid {ident} {key}")
        return v
    if kind == "landing":
        start, end = 2 * tick, 2 * tick + 1.8
    elif kind == "travel":
        delay = value("AbilityCastDelay")
        start = delay + 2 * tick
        end = delay + value("AbilityCastRange") / value("TornadoSpeed") - tick
    else:
        if kind == "delayed channel":
            delay = value("AbilityCastDelay")
        start = delay + tick
        end = delay + value("AbilityChannelTime" if "channel" in kind else "AbilityDuration") - tick
    if not 0 <= start < end < 60:
        raise ValueError(f"No usable base cover for {ident}")
    return dict(start=start, end=end, kind=kind, limit=limit)


# Start of the specified phase, property to its deadline, optional radius.
# Static windows. Only an observed event can produce a runtime response.
WINDOWS = {
    "citadel_ability_sticky_bomb": ("attachment", "FuseTime", "Radius"),
    "citadel_ability_static_charge": ("charge on carrier", "ShockDelay", "ShockRadius"),
    "ability_fire_bomb": ("ignition", "ExplodeDelay", "Radius"),
    "ability_viper_venom": ("injection", "VenomDuration", None),
    "ability_warden_lock_down": ("position marked", "EscapeTime", "EscapeRange"),
    "ability_unicorn_luminousstrike": ("formation", "PreExplosionDuration", "ExplosionRadius"),
    "ability_bookworm_aoemagic": ("placement", "DetonationDelay", "Radius"),
    "ability_magician_animalhexarea": ("hex area created", "DetonationDelay", "Radius"),
    "ability_blood_bomb": ("rest", "ArmingDuration", "Radius"),
    "citadel_ability_storm_cloud": ("optional strike marked", "LightningStrikeDelay", "LightningStrikeRadius"),
    "ability_intimidate": ("cast start", "AbilityCastDelay", "Radius"),
    "synth_affliction": ("cast start", "AbilityCastDelay", "Radius"),
    "citadel_ability_psychic_lift": ("selection", "AbilityCastDelay", None),
}
# Explicit class matches where the gameplay name and schema differ.
ALIASES = {
    "modifier_warden_lockdown_debuff": "CCitadel_Modifier_LockDown_Debuff",
    "modifier_citadel_sticky_bomb_attached": "CCitadel_Modifier_StickyBombAttached",
    "ability_magician_animalhexarea": "CCitadel_Ability_Magician_AnimalCurse",
}


def rules(path=Path(__file__).with_suffix(".tsv")):
    result = {}
    with path.open(encoding="utf-8", newline="") as f:
        rows = csv.reader(f, delimiter="\t", strict=True)
        if next(rows, []) != ["id", "phase", "decision"]:
            raise ValueError("Bad hero decision header")
        for ident, phase, decision in rows:
            if ident in result or phase not in UNMODELED | MODELS.keys() or not decision.strip():
                raise ValueError(f"Invalid hero decision for {ident}")
            result[ident] = phase, decision
    if result.keys() != shapes.STAGES.keys():
        raise ValueError(f"Missing or stale decisions {result.keys() ^ shapes.STAGES.keys()}")
    return result


def responses(phase, row):
    expected, model = DEADLINES.get(row["id"], (phase, MODELS.get(phase, "Unsupported")))
    if expected != phase or threats.prediction(row) != model:
        raise ValueError(f"Decision disagrees with the predictor for {row['id']}")
    actions = []
    if phase in ("direct", "blast", "stake", "burst", "charged", "pulse", "spot") or (
            row["id"] in DEADLINES and model != "Venom"):
        actions.append("dash")
    if model != "Unsupported" and not (row["through"] or row["ignores"]):
        actions.append("guard")
        if row["id"] in SPELLS:
            actions.append("Counterspell")
    if phase == "punch":
        actions.append("melee parry")
    return actions


def normalized(name):
    return re.sub(r"^(?:c?citadel)?(ability|modifier)(?:citadel)?", r"\1", name.lower().replace("_", ""))


def schema_index(game, module):
    s = schema.Schema(schema.module_path(game, module))
    names = defaultdict(list)
    for name in s.by_name:
        if name.startswith(("CCitadel_Ability_", "CCitadel_Modifier_")) and "VData" not in name:
            names[normalized(name)].append(name)

    def resolve(key):
        matches = [ALIASES[key]] if key in ALIASES else names.get(normalized(key), [])
        if len(matches) != 1 or len(s.by_name.get(matches[0], [])) != 1:
            return None
        name = matches[0]
        at = s.by_name[name][0]
        fields = [f for f, _ in s.recs[at]["fields"]]
        timer = all(s.field(name, f) is not None for f in ("m_flDuration", "m_flLastAppliedTime"))
        return dict(name=name, fields=fields, timer=timer)
    return resolve


def dash_profiles(kit):
    data = study.KV3.parse((study.DATA / "heroes.vdata").read_text(encoding="utf-8-sig"))
    groups = defaultdict(list)
    for h in kit:
        stats = data["hero_" + h["code"]]["m_mapStartingStats"]
        values = tuple(float(stats[f"E{kind}Dash{prop}"]) for kind in ("Ground", "Air")
                       for prop in ("DistanceInMeters", "Duration"))
        if not all(math.isfinite(x) and x > 0 for x in values):
            raise ValueError(h["name"])
        groups[values].append(h["name"])
    return [dict(ground=d, duration=t, air=a, air_time=u, heroes=names)
            for (d, t, a, u), names in sorted(groups.items())]


def crossing(metres, distance, duration):
    """Linear horizontal movement after the planner's two-tick startup at 64 Hz."""
    if not (0 <= metres < distance and duration > 0):
        return None
    return 2 / 64 + metres * duration / distance


def field_text(p):
    base = p["base"] or "?"
    return base + "".join(f" T{i}={v or '?'}" for i, v in enumerate(p["tiers"][1:], 1)
                          if v != p["tiers"][i - 1])


def review(kit, data, lookups):
    decisions = rules()
    guns = threats.guns_of((study.DATA / "heroes.vdata").read_text(encoding="utf-8-sig"))
    rows = []
    for h in kit:
        for a in h["abilities"]:
            ident = a["id"]
            b = data[ident]
            profile = shapes.profile(h, a, b)
            phase, decision = decisions[ident]
            t = threats.row(a, b)
            if ident in threats.CHARGED:
                threats.charged_shot(t, b, data.get(guns.get(h["code"], "")))
            props = profile["props"]
            focus = list(dict.fromkeys(profile["focus"] + [k for k in threats.AFTER if k in props]))
            facts = {k: props[k] for k in focus if k != "AbilityCooldown"}
            classes = [b["_class"]] + [v for _, v, _ in study.modifiers(b) if v != "modifier_base"]
            candidates = {mod: [found for key in dict.fromkeys(classes) if (found := resolve(key))]
                          for mod, resolve in lookups.items()}
            window = None
            if ident in WINDOWS:
                start, key, radius = WINDOWS[ident]
                delay = float(props[key]["base"])
                if not (0 < delay < 60):
                    raise ValueError(ident)
                window = dict(start=start, seconds=delay, key=key, radius=props[radius] if radius else None)
            rows.append(dict(hero=h["name"], code=h["code"], id=ident, name=a["name"], form=a["form"],
                             phase=phase, decision=decision, actions=responses(phase, t), window=window,
                             cover=cover(ident, props),
                             stages=profile["stages"], facts=facts, delivery=t["delivery"], speed=t["speed"],
                             size=t["size"], schema=candidates, modifiers=study.modifiers(b)))
    if {r["id"] for r in rows} != decisions.keys() or len(rows) != len(decisions):
        raise ValueError("Hero roster changed. Check every added or removed ability and form.")
    return rows


def report(rows, profiles, cut):
    counts = Counter(a for r in rows for a in r["actions"])
    groups = Counter(r["phase"] for r in rows)
    modeled = sum(r["phase"] in MODELS or r["id"] in DEADLINES for r in rows)
    lines = ["# Hero dodge review", "",
             f"{sum(len(p['heroes']) for p in profiles)} heroes and {len(rows)} kit entries including alternate forms. "
             f"{modeled} have an incoming attack predictor. {counts['dash']} allow a dash, {counts['guard']} a hero "
             f"guard and {counts['Counterspell']} a Counterspell attempt. These overlap. Puddle Punch uses melee parry separately.",
             "", "A listed response still requires an enabled setting, a current observation, readiness and time. "
             "It does not establish that the game blocks every component. Unlisted responses stay off.",
             "", "## Movement by defending hero", "",
             "The stationary open-ground example uses a 16 unit body, 8 units of spare room and two startup ticks at "
             "64 Hz. Times give the earliest ideal straight exit from the center at base radius. The shorter dash "
             f"column illustrates the {cut:g}% fallback for unknown or overlapping reductions. The planner uses "
             "full distance without a slow and a source-specific bound for one possible slow. Terrain, movement restrictions, "
             "turns and observation age can remove an exit. Air travel is shown separately.", "",
             "| Ground | Air | Shorter ground | Heroes |", "|---|---|---|---|"]
    for p in profiles:
        lines.append(f"| {p['ground']:g} m / {p['duration']:g} s | {p['air']:g} m / {p['air_time']:g} s | "
                     f"{p['ground'] * (1-cut/100):g} m | {', '.join(p['heroes'])} |")
    lines += ["", "## Protection by defending hero", "",
              "These are the planner's base estimates from the press, in seconds. The complete impact interval "
              "must fit. A status flag on a nested modifier alone does not establish a defensive cast. "
              "Other heroes have no dedicated guard in the planner. Dash, parry and item checks are separate.", "",
              "| Hero | Guard | Starts | Ends | Limitation |", "|---|---|---|---|---|"]
    for r in rows:
        if c := r["cover"]:
            lines.append(f"| {r['hero']} | {r['name']} | {c['start']:.3f} | {c['end']:.3f} | {c['limit']} |")
    lines += ["", "## Timed effects", "",
              "Seconds start at the event shown. An attached effect travels with its carrier. A carrier cannot dash "
              "away from their own blast. Binding Word checks displacement from the mark. Its escape range is a "
              "movement requirement. A dash alone can fall short. All values precede scaling.", "",
              "| Ability | Start | Property | Base seconds | Radius or escape distance |",
              "|---|---|---|---|---|"]
    for r in rows:
        if w := r["window"]:
            lines.append(f"| {r['hero']} / {r['name']} | {w['start']} | {w['key']} | {w['seconds']:g} | "
                         f"{field_text(w['radius']) if w['radius'] else '-'} |")
    lines += ["", "## Ground exit screen", "",
              "Each pair gives full and shortened dash times in milliseconds, rounded up. A dash mark means one "
              "dash cannot clear the base radius from center. A start near the edge can change that. These are "
              "geometry tests only, including for effects with no current response. Compare each time to the "
              "remaining warning. For example a 0.2 s windup cannot accommodate a 628 ms exit. The live planner "
              "requires clearance at both lengths when ground slow is unknown. For a moving source the example "
              "assumes the center stays fixed. Attached effects here are for bystanders only.", "",
              "| Effect | Base | " + " | ".join(f"{p['duration']:g} s" for p in profiles) + " |",
              "|---|---|" + "---|" * len(profiles)]
    for r in rows:
        w = r["window"]
        prop = r["facts"].get("CaptureRadius") if r["phase"] == "stake" else w and w["radius"]
        if not prop or r["phase"] == "escape":
            continue
        radius = threats.number(prop["base"]) / threats.UNITS_PER_METRE
        cells = []
        for p in profiles:
            times = [crossing(radius + 24 / threats.UNITS_PER_METRE, p["ground"] * factor, p["duration"])
                     for factor in (1, 1 - cut/100)]
            cells.append(" / ".join(str(math.ceil(t*1000)) if t else "-" for t in times))
        lines.append(f"| {r['name']} | {radius:g} m | " + " | ".join(cells) + " |")
    lines += ["", "## All kits", "",
              "Ignore means no independent incoming hit on activation. Exclude means a deliberate opt-out. "
              "Other unmodeled phases name the missing observation or decision. Cast delay is windup, not flight "
              "or fuse time. A channel of 9999 is open-ended. T1 to T3 show changes from the previous tier. "
              "Speeds and collision radii for direct shots use engine units (39.37 per metre).",
              "", "Client fields are static name matches only. A timer means duration and last application exist "
              "in the class hierarchy. Neither field presence nor a matching name proves delivery to a victim. "
              "The JSON includes both client and server candidates, modifier records and property scaling.",
              "", " · ".join(f"{k} {v}" for k, v in sorted(groups.items()))]
    prev = ""
    for r in rows:
        if prev != r["hero"]:
            prev = r["hero"]
            lines += ["", f"### {prev}", ""]
        facts = [f"{k} {field_text(p)}" for k, p in r["facts"].items() if p["base"] != "9999"]
        if r["phase"] == "direct":
            facts.insert(0, f"{r['delivery']} {r['speed']:g} u/s, radius {r['size']:g} u")
        fields = []
        for c in r["schema"]["client"]:
            selected = [f for f in c["fields"] if re.search("Time|Target|Radius|Impact|Position|Location|Start|Launch|State", f)]
            if selected or c["timer"] and r["phase"] in ("timer", "escape"):
                fields.append(c["name"] + " (" + ", ".join(selected[:5] + (["timer"] if c["timer"] else [])) + ")")
        actions = ", ".join(r["actions"]) or "no automatic response"
        lines += [f"**{r['name']}** ({r['phase']}, {actions})  ",
                  " > ".join(r["stages"]) + ". " + r["decision"] + "  ",
                  " · ".join(facts) + ("  " if fields else "")]
        if fields:
            lines.append("Client candidates include " + ", ".join(fields) + ".")
        lines.append("")
    return "\n".join(lines)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--export", action="store_true")
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--out", type=Path, default=study.ROOT / "build")
    args = ap.parse_args()
    game = study.source2.game_arg(None)
    if args.export:
        study.export(game)
    kit, data, _ = study.read_data()
    profiles = dash_profiles(kit)
    rows = review(kit, data, {mod: schema_index(game, mod + ".dll") for mod in ("client", "server")})
    cut, _ = threats.dash_cut(data)
    outputs = {"hero-dodge.md": report(rows, profiles, cut),
               "hero-dodge.json": json.dumps(dict(profiles=profiles, cut=cut, abilities=rows), indent=2) + "\n"}
    for name, text in outputs.items():
        path = args.out / name
        if args.check:
            if not path.is_file() or path.read_text(encoding="utf-8") != text:
                raise SystemExit(f"Stale or missing {path}")
        else:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text, encoding="utf-8", newline="\n")
    print(f"Reviewed {len(kit)} heroes, {len(rows)} abilities and {len(profiles)} movement profiles")


if __name__ == "__main__":
    main()
