"""Hero and ability art and names from the installed game.

    python tools/game_art.py [--game <Deadlock folder>] [--cli <Source2Viewer-CLI.exe>]
    python tools/game_art.py --check      exit 1 when the game has changed since

Writes:
  assets/game_art.png         one atlas: every released hero's icon and card,
                              the icon of every ability in their kits, and of
                              every active item the shop sells and each
                              TIMER_PROCS item (the shop's own icon, in colour)
  game/kit.generated.h        the table game/kit.cpp serves: heroes, their
                              abilities, the names the game shows, atlas cells,
                              and the marks: white glyphs drawn here for what
                              the icon font has none of (the cone)
  game/hero_names.generated.h every hero code name the localization knows and
                              its display name, for game/heroes.cpp (models
                              and entity names carry the code, not the hero)
  assets/game_art.json        what it was built from (hashes), and the counts

Everything comes from the game's own files: heroes.vdata and abilities.vdata
(which heroes are released, which abilities each one has, which image each
uses), the localization the game shows (hero and ability names), and the
images themselves from pak01_dir.vpk. Nothing is typed in by hand, so a new
hero or a renamed ability is one run of this away.

A hero's kit is its four signature abilities, in slot order, then each form
the game can swap in: an ability that carries a slot map of its own (Silver's
Lycan Curse: m_mapWerewolfAbilities puts Go For The Throat, Mauling Leap and
Tail Whack in slots 1-3) is a form, named after that map ("Werewolf") and
the ability. Only what the game's data says swaps: a copied ultimate
(Sinclair's Audience Participation can hold any hero's), a hex or a silence
is the live game's business (game/abilities), not the kit's. Hexes and
silences never take an ability out of its slot; they stop it being cast.

Needs ValveResourceFormat's CLI and Pillow; the game is found through Steam
(tools/source2.py).
"""
from __future__ import annotations
import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

from PIL import Image, ImageDraw

sys.path.insert(0, str(Path(__file__).resolve().parent))
from source2 import default_cli, game_arg  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
ATLAS = ROOT / "assets" / "game_art.png"
TABLE = ROOT / "game" / "kit.generated.h"
NAMES = ROOT / "game" / "hero_names.generated.h"
MANIFEST = ROOT / "assets" / "game_art.json"

ICON = 64          # ability and hero icons, square
ITEM_ICON = 64     # active items' shop icons, square
CARD_H = 144       # hero cards keep their aspect at this height
PAD = 2            # around every cell, filled with its edge (no bleeding when filtered)
# The renderer's image pages are 2048 square and an image keeps a 1 px gutter
# on each side (gfx/images.cpp), so neither side may pass 2046. The atlas is
# the narrowest of these widths whose packing fits that height.
ATLAS_MAX = 2046
ATLAS_WIDTHS = (1024, 1280, 1536, 1792, ATLAS_MAX)

LOC_HEROES = "game/citadel/resource/localization/citadel_gc_hero_names/citadel_gc_hero_names_english.txt"
LOC_ABILITIES = "game/citadel/resource/localization/citadel_heroes/citadel_heroes_english.txt"
LOC_ITEMS = "game/citadel/resource/localization/citadel_gc_mod_names/citadel_gc_mod_names_english.txt"
VPK = "game/citadel/pak01_dir.vpk"


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def item_files(game: Path) -> list[Path]:
    """The base shop and any installed event catalogs, in lookup order."""
    base = game / LOC_ITEMS
    events = base.parents[1].glob("citadel_*_items/*_english.txt")
    return [base, *sorted(events)]


def inputs_of(game: Path) -> dict:
    paths = {"pak01_dir.vpk": game / VPK, "hero names": game / LOC_HEROES, "ability names": game / LOC_ABILITIES}
    paths.update({p.name: p for p in item_files(game)})
    return {name: sha256(path) for name, path in paths.items()}


def table_hash() -> str:
    return hashlib.sha256(TABLE.read_text(encoding="utf-8").encode("utf-8")).hexdigest()


# ---- the game's text formats ----------------------------------------------------------------
def roots(text: str) -> dict[str, str]:
    """Top-level blocks of a decompiled .vdata: name -> body."""
    found = list(re.finditer(r"^\t(\w+) =\s*$", text, re.M))
    return {m.group(1): text[m.end(): found[i + 1].start() if i + 1 < len(found) else len(text)]
            for i, m in enumerate(found)}


def scalar(block: str, key: str) -> str:
    m = re.search(r"^\t\t" + re.escape(key) + r" = (.+)$", block, re.M)
    return m.group(1).strip().strip('"') if m else ""


def image_path(value: str) -> str:
    """panorama:"file://{images}/heroes/haze_sm.psd" -> panorama/images/heroes/haze_sm_psd"""
    m = re.search(r"\{images\}/([^\"\s]+)", value)
    if not m:
        return ""
    p = Path(m.group(1))
    return "panorama/images/" + str(p.with_name(p.stem + "_" + p.suffix[1:])).replace("\\", "/")


def tokens(path: Path) -> dict[str, str]:
    """A localization file: "key" "text" pairs, first one wins."""
    out: dict[str, str] = {}
    for k, v in re.findall(r'^\s*"([^"\n]+)"[ \t]+"((?:\\.|[^"\\\n])*)"', path.read_text(encoding="utf-8-sig"), re.M):
        out.setdefault(k, v.replace(r'\"', '"'))
    return out


def item_tokens(game: Path) -> dict[str, str]:
    out = {}
    for path in item_files(game):
        for key, value in tokens(path).items():
            out.setdefault(key, value)
    return out


def c_string(s: str) -> str:
    """A C string literal; anything outside printable ASCII as 3-digit octal (UTF-8 bytes)."""
    out = []
    for b in s.encode("utf-8"):
        ch = chr(b)
        if ch in "\"\\":
            out.append("\\" + ch)
        elif 32 <= b < 127:
            out.append(ch)
        else:
            out.append("\\%03o" % b)
    return '"' + "".join(out) + '"'


# ---- the kit --------------------------------------------------------------------------------
def released(block: str) -> bool:
    # A released roster entry can still carry the development flag.
    state = scalar(block, "m_eHeroDevelopmentState")
    if scalar(block, "m_bDisabled") == "true" or state == "EHeroDevState_DebugOnly":
        return False
    return state == "EHeroDevState_Release" or scalar(block, "m_bInDevelopment") != "true"


def heroes(heroes_vdata: str) -> list[tuple[str, str]]:
    """(code, block) for every released hero with a signature kit, in file order."""
    out = []
    for key, block in roots(heroes_vdata).items():
        if not key.startswith("hero_") or key == "hero_base" or not released(block):
            continue
        if re.search(r"^\t\t\tESlot_Signature_\d = ", block, re.M):
            out.append((key[5:], block))
    return out


# NONE describes the targeting UI. These casts apply to nearby enemies
# around the caster, while other NONE casts follow a direction.
CASTER_CIRCLES = frozenset({"ability_intimidate", "synth_affliction"})
# Passive items whose proc leaves a timer on the enemy hero it lands on, its
# hit coming when the timer runs out. Listed with the actives (their icon),
# and in tools/threats.py as a Timer. Lightning Scroll: its owner's ultimate
# hit gives each enemy hero modifier_ultimate_burst_delayed_effect for
# DelayBeforeStun, not reducible; the strike and its stun come at its end.
TIMER_PROCS = frozenset({"upgrade_ultimate_burst"})


def build_kit(heroes_vdata: str, abilities_vdata: str, hero_names: dict, ability_names: dict):
    abilities = roots(abilities_vdata)
    with_icon = {k for k, b in abilities.items() if image_path(scalar(b, "m_strAbilityImage"))}

    def ability(a: str, slot: int, form: int) -> dict:
        b = abilities[a]
        loc = scalar(b, "m_eAbilityTargetingLocation").replace("CITADEL_ABILITY_TARGETING_LOCATION_", "")
        act = scalar(b, "m_eAbilityActivation").replace("CITADEL_ABILITY_ACTIVATION_", "")
        bits = {x.strip().replace("CITADEL_ABILITY_BEHAVIOR_", "")
                for x in scalar(b, "m_AbilityBehaviorsBits").split("|") if x.strip()}
        # How the cast is aimed, from the game's own targeting data.
        if act == "PASSIVE":
            aim = "Passive"
        elif "PROJECTILE" in bits or "PROJECTILE_FIRED_AS_BULLET" in bits:
            aim = "Projectile"   # thrown, or fired as a bullet (Silver's Slam Fire and bola)
        elif loc == "UNIT":
            aim = "Unit"
        elif loc in ("GROUND", "MINIMAP_GROUND"):
            aim = "Ground"
        elif loc == "NONE" and a not in CASTER_CIRCLES:
            aim = "Direction"
        else:
            aim = "Self"     # Caster area, deployed object, custom or not stated
        flags = [f for f, on in (("Channelled", "CHANNELLED" in bits), ("Toggle", "TOGGLE" in act),
                                 ("Movement", "MOVEMENT" in bits), ("Place", act == "PRESS")) if on]
        return dict(id=a, slot=slot, form=form, name=ability_names.get(a, ""), aim=aim, flags=flags,
                    image=image_path(scalar(b, "m_strAbilityImage")))

    def forms_of(owner: str) -> list[tuple[str, dict[int, str]]]:
        """Slot maps inside an ability: (map name, {slot: ability}). Weapons are left out."""
        out = []
        for m in re.finditer(r"^\t+m_map(\w+) =\s*\n\t+\{\n(.*?)^\t+\}", abilities.get(owner, ""), re.M | re.S):
            slots = {int(n) - 1: a for n, a in re.findall(r'ESlot_Signature_(\d) = "([^"]+)"', m.group(2))}
            if slots:
                out.append((m.group(1), slots))
        return out

    kit = []
    for code, block in heroes(heroes_vdata):
        key = "hero_" + code
        slots = dict(re.findall(r"^\t\t\tESlot_Signature_(\d) = \"([^\"]+)\"", block, re.M))
        if sorted(slots) != ["1", "2", "3", "4"]:
            raise SystemExit(f"{code}: signature slots are {sorted(slots)}, not 1-4")
        signature = [slots[str(i)] for i in range(1, 5)]
        for a in signature:
            if a not in with_icon:
                raise SystemExit(f"{code}: {a} has no icon")
        name = hero_names.get(f"{key}:n") or code.replace("_", " ").title()
        hero_id = scalar(block, "m_HeroID")
        if not hero_id.isdigit():
            raise SystemExit(f"{code}: no m_HeroID")
        icon = image_path(scalar(block, "m_strIconImageSmall"))
        card = image_path(scalar(block, "m_strIconHeroCard"))
        if not icon or not card:
            raise SystemExit(f"{code}: no icon or card")
        entries = [ability(a, i, 0) for i, a in enumerate(signature)]
        forms = []
        for owner in signature:
            for map_name, slots in forms_of(owner):
                label = re.sub(r"Abilities$", "", map_name) or ability_names.get(owner, owner)
                forms.append(dict(by=owner, name=label, first=len(entries), count=len(slots)))
                for slot, a in sorted(slots.items()):
                    if a not in with_icon:
                        raise SystemExit(f"{code}: form ability {a} has no icon")
                    entries.append(ability(a, slot, len(forms)))
        for e in entries:
            if not e["name"]:
                raise SystemExit(f"{code}: {e['id']} has no name in the game's localization")
        kit.append(dict(code=code, name=name, id=int(hero_id), icon=icon, card=card, abilities=entries, forms=forms))
    kit.sort(key=lambda h: h["name"].lower())
    return kit


# ---- the atlas ------------------------------------------------------------------------------
def fit(img: Image.Image, w: int, h: int) -> Image.Image:
    img = img.convert("RGBA")
    if img.size != (w, h):
        img = img.resize((w, h), Image.LANCZOS)
    return img


def padded(img: Image.Image) -> Image.Image:
    """The image with PAD pixels of its own edge around it."""
    w, h = img.size
    out = Image.new("RGBA", (w + 2 * PAD, h + 2 * PAD))
    out.paste(img, (PAD, PAD))
    out.paste(img.crop((0, 0, w, 1)).resize((w, PAD)), (PAD, 0))
    out.paste(img.crop((0, h - 1, w, h)).resize((w, PAD)), (PAD, h + PAD))
    col = out.crop((PAD, 0, PAD + 1, h + 2 * PAD))
    out.paste(col.resize((PAD, h + 2 * PAD)), (0, 0))
    col = out.crop((PAD + w - 1, 0, PAD + w, h + 2 * PAD))
    out.paste(col.resize((PAD, h + 2 * PAD)), (w + PAD, 0))
    return out


def shelves(order: list[tuple[str, Image.Image]], width: int):
    """Shelf packing at this width: name -> (x, y, w, h), and the height used."""
    cells = {}
    x = y = row = 0
    for name, img in order:
        w, h = img.width + 2 * PAD, img.height + 2 * PAD
        if x + w > width:
            x, y, row = 0, y + row, 0
        cells[name] = (x + PAD, y + PAD, img.width, img.height)
        x += w
        row = max(row, h)
    return cells, y + row


def pack(items: list[tuple[str, Image.Image]]):
    """Shelf packing, tallest first, at the narrowest width that fits one image
    page. Returns the atlas and name -> (x, y, w, h)."""
    order = sorted(items, key=lambda it: (-it[1].height, it[0]))
    for width in ATLAS_WIDTHS:
        cells, height = shelves(order, width)
        if height <= ATLAS_MAX:
            break
    else:
        raise SystemExit(f"the atlas is {height} px tall at {width} wide; an image page holds {ATLAS_MAX}")
    atlas = Image.new("RGBA", (width, height))
    for name, img in order:
        cx, cy, _, _ = cells[name]
        atlas.paste(padded(img), (cx - PAD, cy - PAD))
    return atlas, cells


# ---- output ---------------------------------------------------------------------------------
def table(kit, cells, atlas_size, actives=(), drawn=()) -> str:
    def cell(name):
        x, y, w, h = cells[name]
        return f"{{{x}, {y}, {w}, {h}}}"
    lines = [
        "// Generated by tools/game_art.py from the installed game; see assets/game_art.json.",
        "// Do not edit: run the tool again. Included by game/kit.cpp only.",
        "#pragma once",
        "",
        "namespace gk::game::kit::data {",
        "",
        f"constexpr int kAtlasW = {atlas_size[0]}, kAtlasH = {atlas_size[1]};",
        "",
        "// Each hero's abilities are a run in this table: the four signature",
        "// abilities in slot order (form 0), then each form's (form 1, 2, ...).",
        "constexpr Ability kAbilities[] = {",
    ]
    first, form_first = [], []
    n = nf = 0
    forms = []
    for h in kit:
        first.append(n)
        form_first.append(nf)
        for a in h["abilities"]:
            flags = " | ".join(f"Flag::{f}" for f in a["flags"]) or "0"
            lines.append(f"    {{{c_string(a['id'])}, {c_string(a['name'])}, {c_string(h['code'])}, {a['slot']}, "
                         f"{a['form']}, {cell('a:' + a['id'])}, Aim::{a['aim']}, uint8_t({flags})}},")
            n += 1
        for f in h["forms"]:
            forms.append(f"    {{{c_string(f['by'])}, {c_string(f['name'])}, {first[-1] + f['first']}, {f['count']}}},")
            nf += 1
    lines += ["};", "", "// What a hero becomes while an ability is active, and which abilities that brings."]
    lines += ["constexpr Form kForms[] = {"] + (forms or ["    {nullptr, nullptr, 0, 0},"]) + ["};"]
    lines += [f"constexpr int kFormCount = {len(forms)};", "", "constexpr Hero kHeroes[] = {"]
    for h, f, ff in zip(kit, first, form_first):
        lines.append(f"    {{{c_string(h['code'])}, {c_string(h['name'])}, {h['id']}, {cell('i:' + h['code'])}, "
                     f"{cell('c:' + h['code'])}, {f}, {len(h['abilities'])}, {ff}, {len(h['forms'])}}},")
    lines += ["};", "", "// Every active item the shop sells, and each passive one whose proc times a hit on",
              "// an enemy (Lightning Scroll): its name, the name the shop shows, its icon."]
    lines += ["constexpr Ability kItems[] = {"]
    lines += [f"    {{{c_string(i['name'])}, {c_string(i['display'] or i['name'])}, \"\", -1, 0, "
              f"{cell('t:' + i['name'])}, Aim::Self, {'Flag::Picture' if i.get('picture') else '0'}}},"
              for i in actives] or ["    {\"\", \"\", \"\", -1, 0, {}, Aim::Self, 0},"]
    lines += ["};", f"constexpr int kItemCount = {len(actives)};", ""]
    lines += ["// White glyphs drawn by the tool, for what the icon font has none of."]
    lines += ["constexpr Mark kMarks[] = {"]
    lines += [f"    {{{c_string(n)}, {cell('m:' + n)}}}," for n in drawn] or ["    {\"\", {}},"]
    lines += ["};", f"constexpr int kMarkCount = {len(drawn)};", "", "} // namespace gk::game::kit::data", ""]
    return "\n".join(lines)


MARK = 64         # the marks, square, drawn at 8x and scaled down


def marks() -> list[tuple[str, Image.Image]]:
    """White glyphs for what the icon font has none of, drawn with the same
    margin an ability icon has: the cone (an aim's or a lock-on's)."""
    s = MARK * 8
    pad = s * .14

    def glyph(mask: Image.Image) -> Image.Image:
        img = Image.new("RGBA", (s, s), (255, 255, 255, 0))
        img.putalpha(mask)
        return img.resize((MARK, MARK), Image.LANCZOS)

    # A 64 degree wedge from its tip at the bottom: as wide as it is tall.
    cone = Image.new("L", (s, s), 0)
    r = s - 2 * pad
    tip = (s / 2, s - pad)
    ImageDraw.Draw(cone).pieslice([tip[0] - r, tip[1] - r, tip[0] + r, tip[1] + r], 238, 302, fill=255)
    return [("cone", glyph(cone))]


def is_picture(img: Image.Image) -> bool:
    """A picture, not a white glyph: most of it opaque, or its opaque part coloured."""
    rgba = img.convert("RGBA")
    px = [p for p in rgba.getdata() if p[3] > 128]
    if not px:
        return False
    coloured = sum(1 for r, g, b, _ in px if max(r, g, b) - min(r, g, b) > 40 or max(r, g, b) < 150)
    return len(px) > 0.85 * rgba.width * rgba.height or coloured > 0.3 * len(px)


def actives_of(abilities_text: str, game: Path) -> list[dict]:
    """Every active item the shop sells, and each TIMER_PROCS item, with its
    image path: the shop's own icon (m_strShopIconLarge, in colour), else
    its ability image."""
    import items as item_data  # here, not at the top: tools/items.py imports this module
    import source2
    data = source2.KV3.parse(abilities_text)
    names = item_tokens(game)
    out = []
    for i in item_data.items_of(data, {}, names):
        if not (i["sold"] and (i["active"] or i["name"] in TIMER_PROCS)):
            continue
        b = data[i["name"]]
        shop = image_path(str(b.get("m_strShopIconLarge", "")))
        image = shop or image_path(str(b.get("m_strAbilityImage", "")))
        if image:
            out.append(dict(name=i["name"], display=i["display"], image=image, shop=bool(shop)))
    return out


def names_header(loc: Path) -> str:
    """Every "hero_<code>:n" in the hero-name localization, released or not."""
    names = {code: label for code, label in
             re.findall(r'"hero_([a-z0-9_]+):n"\s+"([^"\n]+)"', loc.read_text(encoding="utf-8-sig"))
             if not code.endswith(("_search", "_sort"))}
    names.setdefault("airheart", "Airheart")   # a hero model with no localization entry
    lines = ["// Generated by tools/game_art.py from the game's hero-name localization. Do not edit.",
             "// Included by game/heroes.cpp only.",
             "#pragma once",
             "static const HeroName kHeroes[] = {"]
    lines += [f"    {{{c_string(k)}, {c_string(v)}}}," for k, v in sorted(names.items())]
    lines += ["};", ""]
    return "\n".join(lines)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--game", default=None, help="the Deadlock folder (default: found through Steam)")
    ap.add_argument("--cli", default=None)
    ap.add_argument("--check", action="store_true", help="only say whether the outputs match the installed game")
    ap.add_argument("--keep", default=None, help="keep the exported files in this folder")
    a = ap.parse_args()
    game = game_arg(a.game)
    if not (game / VPK).is_file():
        print(f"the game isn't at {game}")
        return 1
    now = inputs_of(game)
    if a.check:
        old = json.loads(MANIFEST.read_text()) if MANIFEST.is_file() else {}
        names_ok = NAMES.is_file() and NAMES.read_text(encoding="utf-8") == names_header(game / LOC_HEROES)
        if (old.get("inputs") == now and ATLAS.is_file() and TABLE.is_file() and names_ok
                and old.get("atlas_sha256") == sha256(ATLAS)
                and old.get("table_sha256") == table_hash()):
            print(f"PASS game art: {old['heroes']} heroes, {old['abilities']} abilities, up to date")
            return 0
        print("STALE game art: run python tools/game_art.py")
        return 1

    cli = Path(a.cli) if a.cli else default_cli()
    if not cli.is_file():
        print(f"needs the VRF CLI ({cli})")
        return 1
    vpk = game / VPK

    def run(*args):
        r = subprocess.run([str(cli), *map(str, args)], capture_output=True, encoding="utf-8", errors="replace")
        if r.returncode:
            raise SystemExit("Source2Viewer-CLI failed: " + (r.stderr or r.stdout)[-1500:])

    with tempfile.TemporaryDirectory(prefix="gk-art-") as tmp:
        work = Path(a.keep) if a.keep else Path(tmp)
        (work / "scripts").mkdir(parents=True, exist_ok=True)
        for n in ("heroes", "abilities"):
            run("-i", vpk, "-o", work / f"scripts/{n}.vdata", "-d", "-f", f"scripts/{n}.vdata_c")
        kit = build_kit((work / "scripts/heroes.vdata").read_text(encoding="utf-8-sig"),
                        (work / "scripts/abilities.vdata").read_text(encoding="utf-8-sig"),
                        tokens(game / LOC_HEROES), tokens(game / LOC_ABILITIES))
        actives = actives_of((work / "scripts/abilities.vdata").read_text(encoding="utf-8-sig"), game)
        wanted = sorted({h["icon"] for h in kit} | {h["card"] for h in kit} |
                        {ab["image"] for h in kit for ab in h["abilities"]} | {i["image"] for i in actives})
        run("-i", vpk, "-o", work, "-d", "-f", ",".join(p + ".vtex_c" for p in wanted))

        def load(p: str) -> Image.Image:
            f = work / (p + ".png")
            if not f.is_file():
                raise SystemExit(f"not exported: {p}")
            return Image.open(f)

        items = []
        for h in kit:
            items.append(("i:" + h["code"], fit(load(h["icon"]), ICON, ICON)))
            card = load(h["card"])
            items.append(("c:" + h["code"], fit(card, round(card.width * CARD_H / card.height), CARD_H)))
            for ab in h["abilities"]:
                if not any(n == "a:" + ab["id"] for n, _ in items):
                    items.append(("a:" + ab["id"], fit(load(ab["image"]), ICON, ICON)))
        for i in actives:
            img = load(i["image"])
            i["picture"] = i["shop"] or is_picture(img)
            items.append(("t:" + i["name"], fit(img, ITEM_ICON, ITEM_ICON)))
        drawn = marks()
        items += [("m:" + name, img) for name, img in drawn]
        atlas, cells = pack(items)

    ATLAS.parent.mkdir(parents=True, exist_ok=True)
    atlas.save(ATLAS, optimize=True)
    TABLE.write_text(table(kit, cells, atlas.size, actives, [n for n, _ in drawn]), encoding="utf-8", newline="\n")
    NAMES.write_text(names_header(game / LOC_HEROES), encoding="utf-8", newline="\n")
    report = dict(
        inputs=now, atlas_sha256=sha256(ATLAS), table_sha256=table_hash(), atlas=list(atlas.size),
        heroes=len(kit), abilities=sum(len(h["abilities"]) for h in kit), items=len(actives),
        kit={h["name"]: {"abilities": [f"{ab['name']} ({ab['aim']})" for ab in h["abilities"] if not ab["form"]],
                         **{f"{f['name']} form": [f"{ab['name']} ({ab['aim']})"
                                                  for ab in h["abilities"][f["first"]:f["first"] + f["count"]]]
                            for f in h["forms"]}} for h in kit})
    MANIFEST.write_text(json.dumps(report, indent=1, ensure_ascii=False) + "\n", encoding="utf-8", newline="\n")
    print(f"game art: {report['heroes']} heroes, {report['abilities']} abilities, atlas {atlas.size[0]}x{atlas.size[1]}, "
          f"{ATLAS.stat().st_size // 1024} KiB")
    return 0


if __name__ == "__main__":
    sys.exit(main())
