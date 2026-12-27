"""What each active Broker offer does, read from the game's own data.

audit(abilities, names) takes the parsed scripts/abilities.vdata (KV3, as
tools/source2.py's KV3.parse returns it) and the English shop labels by
internal name, and returns a Markdown report as a list of lines.

An offer is an item (m_eAbilityType EAbilityType_Item) with a Broker tier
(any m_e*BrokerTier field) whose activation isn't passive, and that its VData
doesn't disable or mark in development. Everything in the report is a VData
field of that item:

  who        the ability's target mask (m_nAbilityTargetTypes), each
             projectile's (m_nTargetTypes) and each aura's (m_iAuraSearchType),
             split into self, allies, enemies and both teams; the targeting
             location says where it starts (SELF: at the caster)
  delivery   activation, targeting location and shape, behaviour bits, and
             each projectile record: class, speed, trigger radius, gravity,
             behaviours
  timing     AbilityCastDelay, AbilityChannelTime, AbilityDuration,
             AbilityCooldown and every other property shown as a duration,
             cast or cooldown, or named as a delay, time or interval
  size       every length (a value in metres), angle, count and speed
  damage     properties named as damage that add to no stat, with the kind
             the shop's style gives them (tech_damage: spirit, bullet_damage:
             weapon, melee_damage: melee) and their scaling
             (m_subclassScaleFunction: stat x scale)
  modifiers  every modifier subclass inside the item: the states it enables
             and clears, the properties registered on it
             (m_vecAutoRegisterModifierValueFromAbilityPropertyName), its
             m_flDuration, and who the data says receives it: the owner for
             m_AutoIntrinsicModifiers, an aura's search mask, the object a
             projectile leaves (m_AutoProjectileModifier), or the enemy team
             for MODIFIER_DEBUFF_ENEMY_TEAM_ONLY. Otherwise the code picks
             the recipient, and the report says so.
  defenses   PENETRATE_INVULNERABLE in the target flags,
             MODIFIER_ATTRIBUTE_IGNORE_INVULNERABLE and _CANNOT_BE_PURGED on a
             modifier, m_bDurationReducible false, and the protective states
             it enables

Values keep the data's units: "8m" is metres, m/s for a speed. Otherwise the
unit is the shop's own postfix token from `names` (<item>_<Property>_postfix,
then <Property>_postfix), else s or % when the display style
(m_strCSSClass) or the name says so. Projectile speeds are engine units a
second. A number with no unit in the data stays bare. `names` may hold the
whole English localization; labels are names[<item>]. Every value is the item's base, before spirit power and
other items. Nothing is taken from the description text.

The last column is how tools/threats.py's row() reads the item today, so a
difference between the two is visible.
"""
from __future__ import annotations

import re

import threats
from items import DEFAULTS, PASSIVE, SLOTS

UNITS_PER_METRE = 39.37
BROKER_TIER = re.compile(r"^m_e\w*BrokerTier$")
BROKER_FLAG = re.compile(r"^m_b\w*Broker(\w+)$")
# The time and footprint every ability carries, read first and by name.
CORE = ("AbilityCastDelay", "AbilityChannelTime", "AbilityDuration", "AbilityCooldown")
SECONDS_CSS = {"duration", "cast", "cooldown", "charge_cooldown"}
SECONDS_NAME = re.compile(r"(Duration|Delay|Time|Interval|TickRate|Cooldown|Seconds)$")
DAMAGE_NAME = re.compile(r"Damage|DPS")
DAMAGE_KIND = {"tech_damage": "spirit", "bullet_damage": "weapon", "melee_damage": "melee"}
SPEED = re.compile(r"Speed")
# Engine states that hide a unit from its own rendering and camera only.
COSMETIC = {"BUSY_WITH_ACTION", "DO_NOT_DRAW_MODEL", "DO_NOT_DRAW_PARTICLES", "UNIT_STATUS_HIDDEN",
            "INHIBIT_SOFT_CAMERA_COLLISION"}
# States that keep damage or control off their holder.
PROTECTIVE = {"INVULNERABLE", "NO_INCOMING_DAMAGE", "UNSTOPPABLE", "STATUS_IMMUNE", "SLOW_IMMUNE",
              "KNOCKDOWN_IMMUNE", "TECH_UNTARGETABLE_BY_ENEMIES", "TECH_DAMAGE_IMMUNE", "OUT_OF_GAME"}
SIDES = (("_ENEMY", "enemy"), ("_FRIENDLY", "allied"))
LOCATION = {"SELF": "at the caster", "NONE": "along the aim", "UNIT": "on a picked unit",
            "GROUND": "at a ground point", "MINIMAP_GROUND": "at a map point", "CUSTOM": "custom",
            "DEPLOYED_OBJECT": "from a deployed object"}


def _bits(value, prefix: str) -> list[str]:
    return [x.strip().replace(prefix, "") for x in str(value or "").split("|") if x.strip()]


def _number(text) -> float | None:
    m = re.fullmatch(r"\s*(-?\d+(?:\.\d+)?|-?\.\d+)\s*m?\s*", str(text or ""))
    return float(m.group(1)) if m else None


def _fmt(v: float) -> str:
    return f"{v:g}"


def _true(v) -> bool:
    return str(v).lower() in ("true", "1")


def value(key: str, p: dict, names: dict | None = None, item: str = "") -> str:
    """A property's value with the unit its data gives it: metres from the value, then the shop's own
    postfix token (<item>_<Property>_postfix or <Property>_postfix), then its display style or name."""
    raw = str(p.get("m_strValue", "")).strip()
    n = _number(raw)
    if n is None:
        return raw
    css = str(p.get("m_strCSSClass") or "")
    shown = p.get("m_eDisplayUnits") == "EDisplayUnit_MetersPerSecond"
    if raw.endswith("m"):
        return f"{_fmt(n)} m/s" if shown or SPEED.search(key) else f"{_fmt(n)} m"
    names = names or {}
    postfix = names.get(f"{item}_{key}_postfix", names.get(f"{key}_postfix"))
    if postfix is not None:
        postfix = postfix.strip()
        return _fmt(n) + ("%" if postfix == "%" else f" {postfix}" if postfix else "")
    if key.endswith("Percent") or key.endswith("Chance"):
        return f"{_fmt(n)}%"
    if css in SECONDS_CSS or SECONDS_NAME.search(key):
        return f"{_fmt(n)} s"
    return _fmt(n)


def is_offer(v) -> bool:
    if not isinstance(v, dict) or v.get("m_eAbilityType") != "EAbilityType_Item":
        return False
    if not any(BROKER_TIER.match(k) for k in v):
        return False
    if (v.get("m_eAbilityActivation") or PASSIVE) == PASSIVE:
        return False
    return not any(_true(v.get(k)) for k in ("m_bDisabled", "m_bInDevelopment", "m_bNotPurchasable"))


def _tier(v: dict) -> int:
    s = next((str(v[k]) for k in v if BROKER_TIER.match(k)), "")
    return int(s.rsplit("_", 1)[1]) if s.rsplit("_", 1)[-1].isdigit() else 0


def _words(camel: str) -> str:
    return re.sub(r"(?<!^)(?=[A-Z])", " ", camel).lower()


def offer(v: dict) -> str:
    flags = [_words(m.group(1)) for k in sorted(v) if (m := BROKER_FLAG.match(k)) and _true(v[k])]
    return ", ".join([f"T{_tier(v)} {SLOTS.get(v.get('m_eItemSlotType'), '?')}"] + flags)


def sides(mask) -> list[str]:
    """A target mask in words: 'enemy hero', 'allied hero', 'hero (both teams)'."""
    out = []
    for b in _bits(mask, "CITADEL_UNIT_TARGET_"):
        side = next((word for suffix, word in SIDES if b.endswith(suffix)), None)
        kind = b
        for suffix, _ in SIDES:
            kind = kind.removesuffix(suffix)
        kind = kind.lower().replace("_", " ").replace("all", "units")
        out.append(f"{side} {kind}" if side else f"{kind} (both teams)" if kind in ("hero", "units", "trooper", "minion")
                   else kind)
    return out


def _walk(node, path=()):
    if isinstance(node, dict):
        yield path, node
        for k, v in node.items():
            yield from _walk(v, path + (k,))
    elif isinstance(node, list):
        for i, v in enumerate(node):
            yield from _walk(v, path + (i,))


def who(v: dict) -> str:
    parts = []
    loc = str(v.get("m_eAbilityTargetingLocation", "")).replace("CITADEL_ABILITY_TARGETING_LOCATION_", "")
    ability = sides(v.get("m_nAbilityTargetTypes"))
    if ability:
        parts.append("cast: " + ", ".join(ability))
    for path, d in _walk(v):
        if "m_nTargetTypes" in d and path[:1] == ("m_mapProjectileInfos",):
            parts.append(f"projectile {path[1]}: " + ", ".join(sides(d["m_nTargetTypes"])))
        if d.get("m_iAuraSearchType"):
            parts.append(f"aura {_label(d)}: " + ", ".join(sides(d["m_iAuraSearchType"])))
    if not parts:
        parts.append("no target mask" + (" (self cast)" if loc == "SELF" else ""))
    return "; ".join(parts)


def delivery(v: dict) -> str:
    act = str(v.get("m_eAbilityActivation", "")).replace("CITADEL_ABILITY_ACTIVATION_", "").lower().replace("_", " ")
    loc = str(v.get("m_eAbilityTargetingLocation", "")).replace("CITADEL_ABILITY_TARGETING_LOCATION_", "")
    shape = str(v.get("m_eAbilityTargetingShape", "")).replace("CITADEL_ABILITY_TARGETING_SHAPE_", "").lower()
    keep = {"PROJECTILE", "PROJECTILE_PASS_THROUGH_WORLD", "PROJECTILE_FIRED_AS_BULLET", "MOVEMENT", "CHANNELLED",
            "USE_INSTANT_CAST_UNIT_TARGET_UI", "NO_TARGET", "CASTABLE_WHILE_BUSY", "CASTABLE_WHILE_DODGING"}
    bits = [b.lower() for b in _bits(v.get("m_AbilityBehaviorsBits"), "CITADEL_ABILITY_BEHAVIOR_") if b in keep]
    out = [f"{act}, {LOCATION.get(loc, loc.lower() or '?')}" + (f", {shape}" if shape else "")]
    if bits:
        out.append(" ".join(bits))
    for name, p in (v.get("m_mapProjectileInfos") or {}).items():
        if not isinstance(p, dict):
            continue
        speed = _number(p.get("m_flSpeed")) or 0
        bits_p = [b for b in _bits(p.get("m_nBehaviors"), "PBF_")]
        desc = [str(p.get("_class", "?"))]
        if speed:
            desc.append(f"{_fmt(speed)} u/s ({_fmt(round(speed / UNITS_PER_METRE, 1))} m/s)")
        if _number(p.get("m_flTriggerRadius")):
            desc.append(f"trigger radius {_fmt(_number(p['m_flTriggerRadius']))} u")
        if _number(p.get("m_flGravityScale")):
            desc.append(f"gravity x{_fmt(_number(p['m_flGravityScale']))}")
        if bits_p:
            desc.append(" ".join(bits_p))
        out.append(f"projectile {name}: " + ", ".join(desc))
    return "; ".join(out)


def _props(v: dict) -> dict:
    return {k: p for k, p in (v.get("m_mapAbilityProperties") or {}).items() if isinstance(p, dict)}


def registered(v: dict) -> dict[str, tuple]:
    """Property name -> the path of the modifier it is registered on."""
    out = {}
    for path, d in _walk(v):
        for name in d.get("m_vecAutoRegisterModifierValueFromAbilityPropertyName") or []:
            out.setdefault(str(name), path)
    return out


def _live(key: str, p: dict) -> bool:
    n = _number(p.get("m_strValue"))
    return n is not None and n != 0 and DEFAULTS.get(key) != n


def split(v: dict, names: dict | None = None, item: str = "") -> dict[str, list[str]]:
    """The properties no modifier carries, by column: timing, size, damage, other."""
    reg = registered(v)
    out = {"timing": [], "size": [], "damage": [], "other": []}
    props = _props(v)
    order = [k for k in CORE if k in props] + [k for k in props if k not in CORE]
    for key in order:
        p = props[key]
        if key in reg or p.get("m_eProvidedPropertyType") or not (_live(key, p) or "m_subclassScaleFunction" in p
                                                                     and DAMAGE_NAME.search(key)):
            continue
        text = value(key, p, names, item)
        if DAMAGE_NAME.search(key) and key != "DamageReduction":
            kind = DAMAGE_KIND.get(str(p.get("m_strCSSClass") or ""), "")
            scale = p.get("m_subclassScaleFunction") or {}
            stat = str(scale.get("m_eSpecificStatScaleType") or "").removeprefix("E")
            factor = _number(scale.get("m_flStatScale"))
            extra = f" + {_fmt(factor)} x {stat}" if stat and factor else ""
            out["damage"].append(f"{key} {text}{' ' + kind if kind else ''}{extra}")
        elif text.endswith(" s"):
            out["timing"].append(f"{key.removeprefix('Ability')} {text}")
        elif text.endswith(" m") or text.endswith("m/s") or re.search(r"Angle|Pitch|Count|Range|Radius|Width", key):
            out["size"].append(f"{key.removeprefix('Ability')} {text}")
        else:
            out["other"].append(f"{key} {text}")
    return out


def _label(d: dict) -> str:
    name = str(d.get("_my_subclass_name") or d.get("m_sLocalizationName") or d.get("_class") or "?")
    return name.removeprefix("modifier_")


def modifiers(v: dict, names: dict | None = None, item: str = "") -> list[dict]:
    """Every modifier subclass inside the item, with the data's evidence for its recipient."""
    props = _props(v)
    reg = registered(v)
    out = []
    for path, d in _walk(v):
        if not str(d.get("_class", "")).startswith("modifier_") or path[:1] == ("m_mapAbilityProperties",):
            continue
        fields = [str(p) for p in path if isinstance(p, str)]
        if "m_AutoIntrinsicModifiers" in fields:
            recipient = "owner, always (intrinsic)"
        elif fields and fields[-1] == "m_modifierProvidedByAura":
            parent = next((dd for pp, dd in _walk(v) if pp == path[:-1]), {})
            recipient = "aura: " + (", ".join(sides(parent.get("m_iAuraSearchType"))) or "no mask")
        elif fields and fields[-1] == "m_AutoProjectileModifier":
            recipient = "the projectile's object" + (" (aura source)" if d.get("m_iAuraSearchType") else "")
        elif d.get("m_eDebuffType") == "MODIFIER_DEBUFF_ENEMY_TEAM_ONLY":
            recipient = "enemy team (debuff type)"
        else:
            recipient = "set by code"
        states = [s for s in _bits(d.get("m_nEnabledStateMask"), "MODIFIER_STATE_") if s not in COSMETIC]
        clears = _bits(d.get("m_nDisabledStateMask"), "MODIFIER_STATE_")
        attrs = _bits(d.get("m_nAttributes"), "MODIFIER_ATTRIBUTE_")
        values = [f"{n} {value(n, props[n], names, item)}" for n, p in reg.items() if p == path and n in props
                  and _live(n, props[n])]
        notes = []
        if _number(d.get("m_flDuration")):
            notes.append(f"duration {_fmt(_number(d['m_flDuration']))} s")
        for a in attrs:
            if a in ("IGNORE_INVULNERABLE", "CANNOT_BE_PURGED", "PERMANENT", "MULTIPLE"):
                notes.append(a.lower().replace("_", " "))
        if str(d.get("m_bDurationReducible", "")).lower() == "false":
            notes.append("status resistance doesn't shorten it")
        nest = " > ".join(f.removeprefix("m_") for f in fields
                          if f.endswith("Modifier") or f.endswith("Modifiers"))
        cls = str(d.get("_class", "")).removeprefix("modifier_")
        label = _label(d) + (f" [{cls}]" if cls and cls != _label(d) else "")
        out.append(dict(path=path, name=label, nest=nest, recipient=recipient, states=states, clears=clears,
                        values=values, notes=notes, attrs=attrs))
    return out


def defenses(v: dict, mods: list[dict]) -> str:
    out = []
    flags = _bits(v.get("m_nAbilityTargetFlags"), "CITADEL_UNIT_TARGET_FLAG_")
    out.append("targets invulnerable units" if "PENETRATE_INVULNERABLE" in flags else "no invulnerable-target flag")
    for label, key in (("ignores invulnerability", "IGNORE_INVULNERABLE"), ("can't be purged", "CANNOT_BE_PURGED")):
        hit = [m["name"] for m in mods if key in m["attrs"] and "intrinsic" not in m["recipient"]]
        if hit:
            out.append(f"{label}: {', '.join(hit)}")
    grants = sorted({s.lower() for m in mods for s in m["states"] if s in PROTECTIVE})
    if grants:
        out.append("protective states: " + ", ".join(grants))
    return "; ".join(out)


def current(name: str, v: dict) -> str:
    r = threats.row({"id": name}, v)
    effects = ",".join(r["effects"])
    return f"{r['delivery']}" + (f" ({effects})" if effects else "") + f", {threats.prediction(r)}"


def _cell(items: list[str]) -> str:
    return "; ".join(items).replace("|", "/") if items else "-"


def audit(abilities: dict, names: dict) -> list[str]:
    """The Markdown report on every active Broker offer in `abilities`."""
    rows = sorted(((n, v) for n, v in abilities.items() if is_offer(v)),
                  key=lambda nv: (_tier(nv[1]), names.get(nv[0]) or nv[0]))
    lines = [
        "# Broker active items",
        "",
        f"{len(rows)} active offers (items with a Broker tier, not passive, not disabled), from scripts/abilities.vdata. "
        "Values are the data's base, before spirit power and other items; lengths keep the data's metres, "
        "projectile speeds are engine units a second, and a number with no unit in the data stays bare.",
        "",
        "## Delivery, timing and damage",
        "",
        "| Item | Offer | Who (target masks) | Delivery | Timing | Size | Damage | Defenses | tools/threats.py |",
        "|---|---|---|---|---|---|---|---|---|",
    ]
    effects = ["## Modifiers", "",
               "Recipient is what the data shows: intrinsic modifiers sit on the owner, an aura names its search "
               "mask, a debuff type can name the enemy team. Where it says \"set by code\" the data doesn't say "
               "who receives it.", "",
               "| Item | Modifier | Recipient | States | Clears | Values | Notes |",
               "|---|---|---|---|---|---|---|"]
    by_state: dict[str, list[str]] = {}
    unnamed, no_mask, both = [], [], []
    for name, v in rows:
        label = names.get(name) or f"`{name}`"
        if not names.get(name):
            unnamed.append(name)
        cols = split(v, names, name)
        mods = modifiers(v, names, name)
        lines.append(f"| {label} | {offer(v)} | {who(v)} | {_cell([delivery(v)])} | {_cell(cols['timing'])} | "
                     f"{_cell(cols['size'])} | {_cell(cols['damage'])} | {defenses(v, mods)} | {current(name, v)} |")
        if any("both teams" in s for s in sides(v.get("m_nAbilityTargetTypes"))):
            both.append(label)
        for m in mods:
            effects.append(f"| {label} | {m['name']}" + (f" ({m['nest']})" if m["nest"] else "") +
                           f" | {m['recipient']} | {_cell([s.lower() for s in m['states']])} | "
                           f"{_cell([s.lower() for s in m['clears']])} | {_cell(m['values'])} | {_cell(m['notes'])} |")
            if m["recipient"].startswith("owner, always"):
                continue
            if not m["states"] and not m["values"]:
                no_mask.append(f"{label}: {m['name']}")
            for s in m["states"]:
                by_state.setdefault(s.lower(), [])
                if label not in by_state[s.lower()]:
                    by_state[s.lower()].append(label)
        if cols["other"]:
            effects.append(f"| {label} | (no modifier) | set by code | - | - | {_cell(cols['other'])} | "
                           "registered on no modifier |")
    shared = ["## Shared states", "",
              "States that more than one offer's non-intrinsic modifiers enable, whoever receives them.", "",
              "| State | Items |", "|---|---|"]
    shared += [f"| {s} | {', '.join(items)} |" for s, items in sorted(by_state.items()) if len(items) > 1]
    if both:
        shared += ["", "Cast masks that take heroes of both teams: " + ", ".join(both) + "."]
    limits = ["## Limitations", "",
              "- Who receives a modifier is set by code unless the data names it (intrinsic, aura, projectile "
              "object, enemy-team debuff). A cast mask says what the cast can pick, not who each modifier lands on.",
              "- Effects that code applies without a state mask (knockback, fear, forced movement, swaps, "
              "teleports, damage immunity by type) show up only as their values or not at all.",
              "- A projectile's reach isn't in its record. Size lists only what the item sets.",
              "- Base values only: spirit power scaling is shown for damage, other scaling is not applied.",
              "- No description text was used. Item names are the localization's labels."]
    if unnamed:
        limits.append("- No shop label for: " + ", ".join(f"`{n}`" for n in unnamed) + ".")
    if no_mask:
        limits.append("- Modifiers with no state and no registered value (code-only): " + "; ".join(no_mask) + ".")
    return lines + [""] + effects + [""] + shared + [""] + limits
