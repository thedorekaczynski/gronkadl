"""Every hero's abilities as the game defines them, one sheet per hero, for the
study of what each ability can be assisted with (docs/abilities/).

Reads the decompiled VData and the English localization, exported from the
installed game (Source2Viewer-CLI):

    python tools/ability_study.py --export      # export into .research/vdata, then write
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
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import game_art  # noqa: E402  (the hero list, forms and names come from the same code as the kit)
import source2  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / ".research" / "vdata"
OUT = ROOT / "docs" / "abilities"
FILES = ("abilities", "heroes", "modifiers", "generic_data")


# ---- KV3 text ---------------------------------------------------------------------------------
class KV3:
    """A small reader for decompiled KV3 text: objects become dicts (in order),
    arrays lists, everything else the text of the value (prefixes kept, quotes
    dropped)."""

    TOKEN = re.compile(r'"""(.*?)"""|"((?:[^"\\]|\\.)*)"|([{}\[\]=,])|([^\s{}\[\]=,"]+)', re.S)

    def __init__(self, text: str):
        body = text.split("\n", 1)[1] if text.startswith("<!--") else text
        self.tokens = [(m.lastindex, m.group(m.lastindex)) for m in self.TOKEN.finditer(body)]
        self.i = 0

    def peek(self):
        return self.tokens[self.i] if self.i < len(self.tokens) else (0, "")

    def take(self):
        t = self.peek()
        self.i += 1
        return t

    def value(self):
        kind, text = self.take()
        if kind == 3 and text == "{":
            return self.obj()
        if kind == 3 and text == "[":
            return self.arr()
        if kind == 4 and text.endswith(":"):        # subclass: { }, resource_name:"...", soundevent:"..."
            nk, nt = self.peek()
            if nk == 3 and nt in "{[":
                return self.value()
            if nk in (1, 2):
                self.take()
                return text + nt
            return text
        return text

    def obj(self):
        out = {}
        while True:
            kind, text = self.take()
            if kind == 0 or (kind == 3 and text == "}"):
                return out
            if kind == 3 and text == ",":
                continue
            key = text
            self.take()                              # =
            out[key] = self.value()

    def arr(self):
        out = []
        while True:
            kind, text = self.peek()
            if kind == 0 or (kind == 3 and text == "]"):
                self.take()
                return out
            if kind == 3 and text == ",":
                self.take()
                continue
            out.append(self.value())

    @classmethod
    def parse(cls, text: str) -> dict:
        r = cls(text)
        r.take()                                     # the outer {
        return r.obj()


# ---- the game's words ----------------------------------------------------------------------------
UNITS_PER_METRE = 39.37


def localization(path: Path) -> dict[str, str]:
    """"key" "text" pairs, with escaped quotes inside the text; first one wins."""
    out: dict[str, str] = {}
    text = path.read_text(encoding="utf-8-sig")
    for k, v in re.findall(r'^\s*"([^"\n]+)"\s+"((?:[^"\\\n]|\\.)*)"', text, re.M):
        out.setdefault(k, v)
    return out


def clean(s: str) -> str:
    s = re.sub(r"<br\s*/?>", " ", s)
    s = re.sub(r"<[^>]+>", "", s)
    s = re.sub(r"\{g:citadel_binding:'(\w+)'\}", r" [\1] ", s)
    s = s.replace('\\"', '"')
    return re.sub(r"\s+", " ", s).strip()


def fill(s: str, props: dict) -> str:
    """{s:Prop} -> the property's base value, as the tooltip shows before scaling."""
    def one(m):
        p = props.get(m.group(1))
        return str(p.get("m_strValue", "?")).strip('"') if isinstance(p, dict) else "{" + m.group(1) + "}"
    return re.sub(r"\{s:(\w+)\}", one, s)


# ---- one ability ------------------------------------------------------------------------------
STATES = re.compile(r"MODIFIER_STATE_\w+")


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


def sheet(a: dict, b: dict, loc: dict) -> str:
    props = b.get("m_mapAbilityProperties", {}) or {}
    lines = [f"### {a['slot'] + 1}. {a['name']} (`{a['id']}`)" + (f", form {a['form']}" if a["form"] else ""), ""]

    desc = loc.get(a["id"] + "_desc", "")
    if desc:
        lines += ["> " + fill(clean(desc), props), ""]
    for t in (1, 2, 3):
        d = loc.get(f"{a['id']}_t{t}_desc")
        if d:
            lines.append(f"- T{t}: {fill(clean(d), props)}")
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
        bonus = [f"{x.get('m_strPropertyName')} {x.get('m_strBonus')}" for x in u.get("m_vecPropertyUpgrades", []) or []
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


def write(kit, abilities: dict, loc: dict) -> int:
    OUT.mkdir(parents=True, exist_ok=True)
    n = 0
    for h in kit:
        path = OUT / f"{h['code']}.md"
        kept = studies(path)
        parts = [f"# {h['name']} (`{h['code']}`)", "",
                 "Generated by `tools/ability_study.py` from the installed game's VData and localization. "
                 "The study under each ability is written by hand and kept on a rerun. Distances are engine "
                 f"units ({UNITS_PER_METRE} a metre) unless they end in m; numbers in the descriptions are "
                 "base values, before spirit power and items.", ""]
        forms = {i + 1: f for i, f in enumerate(h["forms"])}
        for a in h["abilities"]:
            if a["form"] == 1 and a is next(x for x in h["abilities"] if x["form"] == 1):
                f = forms[1]
                parts += [f"## {f['name']} form (from `{f['by']}`)", ""]
            parts.append(sheet(a, abilities.get(a["id"], {}), loc))
            parts += [f"<!-- study:{a['id']} -->", kept.get(a["id"], "_Not studied yet._\n"), "<!-- /study -->", ""]
            n += 1
        path.write_text("\n".join(parts), encoding="utf-8", newline="\n")
    return n


def export(game: Path) -> None:
    cli = source2.default_cli()
    vpk = game / game_art.VPK
    DATA.mkdir(parents=True, exist_ok=True)
    for f in FILES:
        r = subprocess.run([str(cli), "-i", str(vpk), "-o", str(DATA / f"{f}.vdata"), "-d", "-f", f"scripts/{f}.vdata_c"],
                           capture_output=True, encoding="utf-8", errors="replace")
        if r.returncode:
            raise SystemExit("Source2Viewer-CLI failed: " + (r.stderr or r.stdout)[-800:])
    for name, rel in (("citadel_heroes_english.txt", game_art.LOC_ABILITIES),
                      ("citadel_gc_hero_names_english.txt", game_art.LOC_HEROES)):
        (DATA / name).write_bytes((game / rel).read_bytes())


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--game", default=None, help="the Deadlock folder (default: found through Steam)")
    ap.add_argument("--export", action="store_true", help="export the VData and localization first")
    a = ap.parse_args()
    if a.export:
        export(source2.game_arg(a.game))
    abilities_text = (DATA / "abilities.vdata").read_text(encoding="utf-8-sig")
    heroes_text = (DATA / "heroes.vdata").read_text(encoding="utf-8-sig")
    loc = localization(DATA / "citadel_heroes_english.txt")
    hero_names = game_art.tokens(DATA / "citadel_gc_hero_names_english.txt")
    kit = game_art.build_kit(heroes_text, abilities_text, hero_names, loc)
    abilities = KV3.parse(abilities_text)
    n = write(kit, abilities, loc)
    print(f"{len(kit)} heroes, {n} abilities -> {OUT.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
