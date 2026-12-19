"""Every hero's abilities as the game defines them, one sheet per hero, for the
study of what each ability can be assisted with (docs/abilities/).

Reads the decompiled VData and the English localization, exported from the
installed game (Source2Viewer-CLI):

    python tools/ability_study.py --export      # export into .research/vdata, then write
    python tools/ability_study.py --check       # compare without rewriting the sheets
    python tools/ability_study.py               # write from what's already exported

Each sheet holds, per signature ability (and each form's), what the data says:
the game's own description with its numbers filled in, how it is cast and
aimed, every property with what it scales with, its upgrades, its projectile
or bullet, and the modifiers it applies with the states they set.

The study itself is written by hand between each ability's markers
(<!-- study:<id> --> ... <!-- /study -->); a rerun keeps it.
"""
from __future__ import annotations

import argparse
import re
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import game_art  # noqa: E402  (the hero list, forms and names come from the same code as the kit)
import source2  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / ".research" / "vdata"
OUT = ROOT / "docs" / "abilities"
FILES = ("abilities", "heroes", "modifiers", "generic_data")


KV3 = source2.KV3


# ---- the game's words ----------------------------------------------------------------------------
UNITS_PER_METRE = 39.37


def localization(path: Path) -> dict[str, str]:
    """"key" "text" pairs, with escaped quotes inside the text; first one wins."""
    out: dict[str, str] = {}
    text = path.read_text(encoding="utf-8-sig")
    for k, v in re.findall(r'^[ \t]*"([^"\n]+)"[ \t]*"((?:[^"\\\n]|\\.)*)"', text, re.M):
        out.setdefault(k, v)
    return out


def clean(s: str) -> str:
    def attribute(match):
        name = match[1].removesuffix("Icon")
        return " " + re.sub(r"(?<=[a-z])(?=[A-Z])", " ", name) + " "

    s = re.sub(r"<br\s*/?>", " ", s)
    s = re.sub(r"<[^>]+>", "", s)
    s = re.sub(r"\{g:citadel_binding:'(\w+)'\}", r" [\1] ", s)
    s = re.sub(r"\{g:citadel_inline_attribute:'(\w+)'\}", attribute, s)
    s = s.replace('\\"', '"')
    return re.sub(r"\s+([,.!?)])", r"\1", re.sub(r"\s+", " ", s)).strip()


def substitute(text: str, values: dict[str, str], hero: str) -> str:
    """Only use explicit property names and units supplied by the data."""
    def one(m):
        name = m[1]
        value = hero if name == "hero_name" else values.get(name)
        if not value:
            return f"`{name}?`"
        # The localization may supply the same unit as the data, e.g. 13m + m.
        unit = re.match(r" *(m|s|%)(?![A-Za-z])", text[m.end():])
        if unit and value.endswith(unit[1]):
            value = value[:-1]
        return value

    return re.sub(r"\{s:(\w+)\}", one, text)


def fill(text: str, props: dict, hero: str) -> str:
    values = {key: str(p["m_strValue"]).strip('"') for key, p in props.items()
              if isinstance(p, dict) and p.get("m_strValue") is not None}
    return substitute(text, values, hero)


# ---- one ability ------------------------------------------------------------------------------
STATES = re.compile(r"MODIFIER_STATE_\w+")


def tier_description(text: str, tier: dict, props: dict, hero: str) -> str:
    """Resolve a tier from its own rows, including explicit localization aliases."""
    bonuses = {}
    touched = set()
    for row in tier.get("m_vecPropertyUpgrades", []) or []:
        if not isinstance(row, dict):
            continue
        key, value = row.get("m_strPropertyName"), row.get("m_strBonus")
        touched.add(key)
        kind = row.get("m_eUpgradeType")
        if not key or value is None or kind not in (None, "EAddToBase", "EAddToScale"):
            continue
        suffix = "_scale" if kind == "EAddToScale" else ""
        prop = props.get(key) or {}
        for name in (key, prop.get("m_strLocTokenOverride")):
            if name:
                bonuses.setdefault((name + suffix).casefold(), []).append((key, str(value).strip()))

    # A tier that unlocks charges can describe the existing recharge
    # interval. It is an absolute value, not a bonus to that interval.
    recharge = "AbilityCooldownBetweenCharge"
    charges = bonuses.get("abilitycharges", [])
    if (len(charges) == 1 and charges[0][0] == "AbilityCharges" and
            charges[0][1].isdecimal() and int(charges[0][1]) > 0 and recharge not in touched):
        seconds = (props.get(recharge) or {}).get("m_strValue")
        if isinstance(seconds, str) and re.fullmatch(r"\d+(?:\.\d+)?", seconds) and float(seconds) > 0:
            bonuses.setdefault(recharge.casefold(), [(recharge, str(seconds))])
    values = {}
    for token in re.findall(r"\{s:(\w+)\}", text):
        matches = set(bonuses.get(token.casefold(), ()))
        if len(matches) == 1:
            values[token] = next(iter(matches))[1]
    return substitute(text, values, hero)


def upgrade_label(row: dict) -> str:
    key = row.get("m_strPropertyName", "?")
    kind = row.get("m_eUpgradeType")
    if kind:
        key += " " + {"EAddToBase": "base addition", "EMultiplyBase": "base multiplier",
                      "EAddToScale": "scaling addition", "EMultiplyScale": "scaling multiplier"}.get(kind, kind)
    if row.get("m_eScaleStatFilter"):
        key += " (" + row["m_eScaleStatFilter"] + ")"
    return f"{key} {row.get('m_strBonus', '?')}"


def strip(prefix: str, v) -> str:
    return str(v).replace(prefix, "") if v is not None else ""


def scaling(p: dict) -> str:
    f = p.get("m_subclassScaleFunction")
    if not isinstance(f, dict):
        return ""
    stat = f.get("m_eSpecificStatScaleType", "")
    many = f.get("m_vecScalingStats")
    scale = f.get("m_flStatScale")
    if many:
        return "scales with " + ", ".join(many)
    if stat and scale:
        return f"+ {scale} x {stat}"
    if stat:
        return f"scales with {stat}"
    return strip("scale_function_", f.get("_class", ""))


def walk(node, path=""):
    """Every (path, key, value) under a node."""
    if isinstance(node, dict):
        for k, v in node.items():
            yield path, k, v
            yield from walk(v, f"{path}.{k}" if path else k)
    elif isinstance(node, list):
        for i, v in enumerate(node):
            yield from walk(v, f"{path}[{i}]")


def numeric(v) -> bool:
    return isinstance(v, str) and re.fullmatch(r"-?\d+(\.\d+)?m?", v.strip('"')) is not None


def modifiers(b: dict) -> list[tuple[str, str, list[str]]]:
    """(field, modifier class, states it sets) for every modifier the ability carries."""
    out = []
    for path, k, v in walk(b):
        if isinstance(v, dict) and str(v.get("_class", "")).startswith("modifier"):
            states = sorted({s for _, kk, vv in walk(v) if "State" in kk and isinstance(vv, str)
                             for s in STATES.findall(vv)})
            out.append((f"{path}.{k}" if path else k, v["_class"], states))
    return out


def motion(b: dict) -> list[tuple[str, str]]:
    """Fields about how the cast travels: speeds, gravity, radii, ranges, lifetimes."""
    keys = re.compile(r"(?i)speed|gravity|radius|range|distance|lifetime|velocity|drag|bounce|homing|arc|width|length")
    noise = re.compile(r"(?i)recoil|movespeed|whiz|crit|reload|falloff|zoom|sound|camera|ShootMove")
    out = []
    for path, k, v in walk(b):
        if path.startswith("m_mapAbilityProperties") or path.startswith("m_vecAbilityUpgrades"):
            continue
        if isinstance(v, (dict, list)) or not keys.search(k) or noise.search(k):
            continue
        if not (numeric(v) or v in ("true", "false")):
            continue
        shown = str(v)
        if re.search(r"(?i)speed|velocity", k) and numeric(v) and not shown.endswith("m"):
            shown += f" ({float(shown) / UNITS_PER_METRE:.1f} m/s)"
        out.append((f"{path}.{k}" if path else k, shown))
    return out


def descriptions(ident: str, record: dict, loc: dict) -> list[str]:
    """Follow the tooltip's ordered sections, including alternate casts and forms."""
    tooltip = record.get("m_AbilityTooltipDetails") or {}
    keys = []
    for section in tooltip.get("m_vecAbilityInfoSections") or []:
        key = (section.get("m_strLocString") or "").removeprefix("#")
        if key and key in loc and not re.search(r"_t\d+_", key):
            keys.append(key)
    default = ident + "_desc"
    if default not in keys and default in loc:
        keys.insert(0, default)
    sections = [clean(loc[key]) for key in keys if loc[key]]
    if ident == "ability_vampirebat_steallife":
        # Keep Rake's action and scaling without the cosmetic weapon name.
        sections = [re.sub(r"\bSlash with your \w+, dealing\b", "Slash enemies, dealing", s)
                    for s in sections]
    return list(dict.fromkeys(sections))


def sheet(a: dict, b: dict, loc: dict, hero: str) -> str:
    props = b.get("m_mapAbilityProperties", {}) or {}
    lines = [f"### {a['slot'] + 1}. {a['name']} (`{a['id']}`)" + (f", form {a['form']}" if a["form"] else ""), ""]

    for desc in descriptions(a["id"], b, loc):
        lines += ["> " + fill(desc, props, hero), ""]
    tiers = b.get("m_vecAbilityUpgrades") or []
    for t in range(1, max(3, len(tiers)) + 1):
        d = loc.get(f"{a['id']}_t{t}_desc")
        if d:
            tier = tiers[t - 1] if t <= len(tiers) else {}
            lines.append(f"- T{t}: {tier_description(clean(d), tier, props, hero)}")
    if lines[-1].startswith("- T"):
        lines.append("")

    bits = [x.strip() for x in strip("CITADEL_ABILITY_BEHAVIOR_", b.get("m_AbilityBehaviorsBits", "")).split("|") if x.strip()]
    lines += [
        "| cast | |",
        "|---|---|",
        f"| activation | {strip('CITADEL_ABILITY_ACTIVATION_', b.get('m_eAbilityActivation', '?'))} |",
        f"| targeting | {strip('CITADEL_ABILITY_TARGETING_LOCATION_', b.get('m_eAbilityTargetingLocation', '?'))} |",
        f"| behaviours | {', '.join(bits) or '-'} |",
        f"| targets | {strip('CITADEL_UNIT_TARGET_', b.get('m_nAbilityTargetTypes', '-'))} |",
        f"| kind | {strip('EAbilityType_', b.get('m_eAbilityType', '-'))} |",
        f"| interrupted by | {', '.join(STATES.findall(str(b.get('m_bitsInterruptingStates', '')))) or '-'} |",
        "",
    ]

    rows = []
    for name, p in props.items():
        if not isinstance(p, dict):
            continue
        v = str(p.get("m_strValue", "")).strip('"')
        if v in ("", "0", "0.0", "-1") and name.startswith("Ability"):
            continue
        rows.append(f"| {name} | {v} | {scaling(p)} |")
    if rows:
        lines += ["| property | value | scaling |", "|---|---|---|", *rows, ""]

    ups = []
    for t, u in enumerate(b.get("m_vecAbilityUpgrades", []) or [], 1):
        bonus = [upgrade_label(x) for x in u.get("m_vecPropertyUpgrades", []) or []
                 if isinstance(x, dict)]
        ups.append(f"T{t}: " + (", ".join(bonus) or "-"))
    if ups:
        lines += ["Upgrades: " + "; ".join(ups), ""]

    mv = motion(b)
    if mv:
        lines += ["| travel | |", "|---|---|", *[f"| {k} | {v} |" for k, v in mv], ""]

    mods = modifiers(b)
    if mods:
        lines += ["Modifiers:", *[f"- `{c}` ({f})" + (": " + ", ".join(s) if s else "") for f, c, s in mods], ""]
    return "\n".join(lines)


# ---- the sheets ---------------------------------------------------------------------------------
def studies(path: Path) -> dict[str, str]:
    if not path.is_file():
        return {}
    # Trailing blank lines are the writer's, not the study's: without the
    # rstrip every rerun would add one.
    return {k: v.rstrip() + "\n" for k, v in
            re.findall(r"<!-- study:(\S+) -->\n(.*?)<!-- /study -->", path.read_text(encoding="utf-8"), re.S)}


def write(kit, abilities: dict, loc: dict, check=False) -> int:
    if not check:
        OUT.mkdir(parents=True, exist_ok=True)
    stale = []
    n = 0
    for h in kit:
        path = OUT / f"{h['code']}.md"
        kept = studies(path)
        missing = kept.keys() - {a["id"] for a in h["abilities"]}
        if missing:
            raise SystemExit(f"{path.name} has unmatched studies {sorted(missing)}")
        parts = [f"# {h['name']} (`{h['code']}`)", "",
                 "Generated by `tools/ability_study.py` from the installed game's VData and localization. "
                 "The study under each ability is written by hand and kept on a rerun. Distances are engine "
                 f"units ({UNITS_PER_METRE} a metre) unless they end in m. Tier descriptions use upgrade "
                 "values. The property table shows base values before spirit power and items. "
                 "A question mark after a property name indicates an unresolved tooltip value.", ""]
        forms = {i + 1: f for i, f in enumerate(h["forms"])}
        for a in h["abilities"]:
            if a["form"] == 1 and a is next(x for x in h["abilities"] if x["form"] == 1):
                f = forms[1]
                parts += [f"## {f['name']} form (from `{f['by']}`)", ""]
            parts.append(sheet(a, abilities[a["id"]], loc, h["name"]))
            parts += [f"<!-- study:{a['id']} -->", kept.get(a["id"], "_Not studied yet._\n"), "<!-- /study -->", ""]
            n += 1
        rendered = "\n".join(parts)
        if check:
            if not path.exists() or path.read_text(encoding="utf-8") != rendered:
                stale.append(path.name)
        else:
            path.write_text(rendered, encoding="utf-8", newline="\n")
    if stale:
        raise SystemExit("Outdated ability sheets: " + ", ".join(stale))
    return n


def export(game: Path) -> None:
    cli = source2.default_cli()
    vpk = game / game_art.VPK
    DATA.mkdir(parents=True, exist_ok=True)
    for f in FILES:
        # The extractor can return success after a failed write. A cached
        # export must never make a check against fresh data pass.
        with tempfile.NamedTemporaryFile(dir=DATA, suffix=".vdata", delete=False) as temp:
            target = Path(temp.name)
        try:
            r = subprocess.run([str(cli), "-i", str(vpk), "-o", str(target), "-d", "-f", f"scripts/{f}.vdata_c"],
                               capture_output=True, encoding="utf-8", errors="replace")
            if r.returncode or not target.is_file() or not target.stat().st_size:
                raise SystemExit(f"Could not export {f}: " + (r.stderr or r.stdout)[-800:])
            target.replace(DATA / f"{f}.vdata")
        finally:
            target.unlink(missing_ok=True)
    for name, rel in (("citadel_heroes_english.txt", game_art.LOC_ABILITIES),
                      ("citadel_gc_hero_names_english.txt", game_art.LOC_HEROES)):
        (DATA / name).write_bytes((game / rel).read_bytes())


def read_data():
    """Use the same roster, forms, identifiers and source values for every report."""
    abilities_text = (DATA / "abilities.vdata").read_text(encoding="utf-8-sig")
    heroes_text = (DATA / "heroes.vdata").read_text(encoding="utf-8-sig")
    loc = localization(DATA / "citadel_heroes_english.txt")
    hero_names = game_art.tokens(DATA / "citadel_gc_hero_names_english.txt")
    kit = game_art.build_kit(heroes_text, abilities_text, hero_names, loc)
    return kit, KV3.parse(abilities_text), loc


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--game", default=None, help="the Deadlock folder (default: found through Steam)")
    ap.add_argument("--export", action="store_true", help="export the VData and localization first")
    ap.add_argument("--check", action="store_true", help="compare generated sheets without changing them")
    a = ap.parse_args()
    if a.export:
        export(source2.game_arg(a.game))
    kit, abilities, loc = read_data()
    n = write(kit, abilities, loc, check=a.check)
    print(f"{len(kit)} heroes, {n} abilities -> {OUT.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
