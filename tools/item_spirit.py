"""Audit Spirit bonuses, conditional stats, immunities and proc filters in the item report.

Use the property flags and the modifier that registers each stat as independent
evidence. Keep conflicts visible. Display classes alone cannot identify damage,
and the shop description can explain a bonus that has no stat registration.
"""
from __future__ import annotations

from item_report import description
from items import DEFAULTS, PASSIVE, SLOTS, true as _true

# The item's own holiday tier. Its presence is what marks a holiday item.
BROKER_TIER = "m_eChristmasBrokerTier"
# A modifier lists the properties it registers as modifier values under this key.
REGISTER = "m_vecAutoRegisterModifierValueFromAbilityPropertyName"
# Entries of this list are carried while the item is held.
INTRINSIC = "m_AutoIntrinsicModifiers"
# The property's own word for "this one is not always on".
CONDITIONAL = "ConditionallyApplied"
# Spirit Power, as a provided modifier value and as a scaling stat.
SPIRIT_VALUE = "TECH_POWER"
SPIRIT_STAT = "ETechPower"
# Damage classes the game puts on a property it shows as damage.
DAMAGE_CLASSES = ("tech_damage", "bullet_damage", "melee_damage")
# State names that are an immunity, a damage block, or an untargetable window.
IMMUNE_STATES = ("IMMUNE", "INVULNERABLE", "UNKILLABLE", "UNSTOPPABLE", "UNTARGETABLE",
                 "NO_INCOMING_DAMAGE", "NO_OUTGOING_DAMAGE")
# Per-shot and per-source rules a proc modifier can carry.
PROC_FLAGS = ("m_bCanProcByOtherObjects", "m_bCanProcMultipleTimesFromSameShot",
              "m_bRollOnceForAllBulletsInAShot", "m_bRequiresTargetFilter")
# What the audit prints when nothing in the item's own block registers a stat.
NO_CARRIER = "not in this block"
# Item-level gates the holiday broker reads.
GATES = {"m_bChristmasBrokerDisabledInStreetBrawl": "not offered in Street Brawl",
         "m_bChristmasBrokerOfferedToOnePlayerPerTeam": "one player per team",
         "m_bChristmasBrokerOfferedToTrailingTeamOnly": "trailing team only"}


# ---------------------------------------------------------------- reading


def _text(value) -> str:
    return "" if value is None else str(value)


def number(value):
    """The number in a property value, or None. Keeps "45m" and "25%" readable."""
    text = _text(value).strip()
    if text[-1:] in ("m", "%"):
        text = text[:-1]
    try:
        return float(text)
    except ValueError:
        return None


def _short(value, prefix: str) -> list[str]:
    """The names in a flag string or list, each without its enum prefix."""
    items = value if isinstance(value, list) else _text(value).split("|")
    return [_text(part).strip().removeprefix(prefix) for part in items if _text(part).strip()]


def walk(block, path: tuple = ()):
    """Every dict inside a block, with the field path that reaches it."""
    if isinstance(block, dict):
        yield path, block
        for key, value in block.items():
            yield from walk(value, path + (key,))
    elif isinstance(block, list):
        for index, value in enumerate(block):
            yield from walk(value, path + (str(index),))


def holiday_items(abilities: dict) -> dict:
    """The item blocks that carry a holiday tier, by internal name."""
    return {name: block for name, block in abilities.items()
            if isinstance(block, dict) and block.get(BROKER_TIER)
            and block.get("m_eAbilityType") == "EAbilityType_Item"}


def replacements(offers: dict, abilities: dict):
    """Linked item definitions, including gifts and hatched items with no Broker tier."""
    for source, block in offers.items():
        for field, key in block.items():
            if not field.startswith("m_") or not isinstance(key, str) or key in offers:
                continue
            dest = abilities.get(key)
            if isinstance(dest, dict) and dest.get("m_eAbilityType") == "EAbilityType_Item":
                yield source, field, key


def registrations(block: dict) -> dict:
    """Property name -> the field paths of the modifiers that register it."""
    found: dict[str, list[tuple]] = {}
    for path, node in walk(block):
        for name in node.get(REGISTER) or []:
            if isinstance(name, str):
                found.setdefault(name, []).append(path)
    return found


def own_properties(block: dict) -> dict:
    """The properties this item sets: the template's unused zeroes left out."""
    kept = {}
    for name, prop in (block.get("m_mapAbilityProperties") or {}).items():
        if not isinstance(prop, dict):
            continue
        value = number(prop.get("m_strValue"))
        # A zero base can still mean, for example, 1.5 times heavy melee damage.
        if value is None or DEFAULTS.get(name) == value or (value == 0 and not scaling(prop)[0]):
            continue
        kept[name] = prop
    return kept


def sections(block: dict) -> dict:
    """Property name -> the tooltip areas the game shows it in."""
    where: dict[str, set] = {}
    for section in block.get("m_vecTooltipSectionInfo") or []:
        if not isinstance(section, dict):
            continue
        area = _text(section.get("m_eAbilitySectionType")).replace("EArea_", "")
        for attribute in section.get("m_vecSectionAttributes") or []:
            if not isinstance(attribute, dict):
                continue
            listed = list(attribute.get("m_vecAbilityProperties") or [])
            listed += list(attribute.get("m_vecElevatedAbilityProperties") or [])
            for important in attribute.get("m_vecImportantAbilityProperties") or []:
                if isinstance(important, dict) and important.get("m_strImportantProperty"):
                    listed.append(important["m_strImportantProperty"])
            for name in listed:
                if isinstance(name, str):
                    where.setdefault(name, set()).add(area)
    return where


def carrier(path: tuple) -> str:
    """How a registering modifier is named in the audit."""
    if not path:
        return "the item"
    if path[0] == INTRINSIC:
        return "intrinsic" if len(path) <= 2 else "intrinsic/" + "/".join(path[2:])
    return "/".join(part for part in path if not part.isdigit())


def timing(prop: dict, paths: list | None) -> tuple[str, str]:
    """Return the timing and its evidence. An apply filter is a separate condition."""
    flagged = CONDITIONAL in _short(prop.get("m_eStatsUsageFlags"), "")
    if not paths:
        return ("conditional" if flagged else "unclear",
                "flagged ConditionallyApplied, no modifier in this item registers it"
                if flagged else "no modifier in this item registers it, and no flag says when")
    if len(paths) > 1:
        return "unclear", "registered at multiple sites (" + ", ".join(map(carrier, paths)) + ")"
    held = len(paths[0]) == 2 and paths[0][0] == INTRINSIC
    if held and not flagged:
        return "always", "registered by " + INTRINSIC
    if not held and flagged:
        return "conditional", "registered by " + carrier(paths[0])
    return "unclear", ("registered by %s but flagged %s" % (carrier(paths[0]), CONDITIONAL)
                       if held else "registered by %s with no %s flag"
                       % (carrier(paths[0]), CONDITIONAL))


def scaling(prop: dict) -> tuple:
    """(per-point scale, the stats that scale it) for one property."""
    function = prop.get("m_subclassScaleFunction")
    if not isinstance(function, dict) or _true(function.get("m_bFunctionDisabled")):
        return None, []
    stats = [function.get("m_eSpecificStatScaleType")]
    stats += list(function.get("m_vecScalingStats") or [])
    return number(function.get("m_flStatScale")), list(dict.fromkeys(s for s in stats if isinstance(s, str)))


# ---------------------------------------------------------------- one item


def item_facts(name: str, block: dict, label: str = "") -> dict:
    """Everything the audit says about one holiday item, read from its block."""
    where = sections(block)
    paths = registrations(block)
    props = own_properties(block)

    stats, damage, scaled, conflicts = [], [], [], []
    for prop_name, prop in props.items():
        kind = _text(prop.get("m_eProvidedPropertyType"))
        scale, scale_stats = scaling(prop)
        value = _text(prop.get("m_strValue"))
        area = "/".join(sorted(where.get(prop_name, ()))) or "not shown"
        if kind:
            when, says = timing(prop, paths.get(prop_name))
            sites = paths.get(prop_name) or []
            gate = _text(prop.get("m_eApplyFilter")).replace("EApplyFilter_", "")
            stats.append({"property": prop_name, "value": value, "kind": kind, "when": when,
                          "says": says, "carrier": ", ".join(map(carrier, sites)) or NO_CARRIER,
                          "area": area, "gate": gate, "spirit": SPIRIT_VALUE in kind})
            if when == "unclear":
                conflicts.append("%s: %s %s" % (name, prop_name, says))
        # Shop styling also marks ammo, bullet speed and Spirit Power as damage.
        if (_true(prop.get("m_bIsAbilityDamageProperty")) or
                (prop.get("m_strCSSClass") in DAMAGE_CLASSES and not kind
                 and ("Damage" in prop_name or "DPS" in prop_name))):
            if _true(prop.get("m_bIsAbilityDamageProperty")):
                typed = "ability damage"
            elif prop_name in paths:
                typed = "registered by " + carrier(paths[prop_name][0])
            else:
                typed = "untyped"
            damage.append({"property": prop_name, "value": value, "scale": scale,
                           "stats": scale_stats, "css": _text(prop.get("m_strCSSClass")),
                           "area": area, "typed": typed})

        if SPIRIT_STAT in scale_stats:
            scaled.append({"property": prop_name, "base": _text(prop.get("m_strValue")),
                           "scale": scale, "stats": scale_stats,
                           "css": _text(prop.get("m_strCSSClass"))})

    procs, states, unspecified = [], [], []
    for path, node in walk(block):
        if not path:
            continue
        types = node.get("m_vecProcDamageTypes")
        flags = [flag for flag in PROC_FLAGS if _true(node.get(flag))]
        if types or flags or "proc" in _text(node.get("_class")):
            procs.append({"carrier": carrier(path),
                          "damage_types": _short(types, "CITADEL_DAMAGETYPE_") if types else [],
                          "targets": _short(node.get("m_nAbilityTargetTypes"), "CITADEL_UNIT_TARGET_"),
                          "flags": flags,
                          "registers": [n for n in node.get(REGISTER) or [] if isinstance(n, str)]})
        mask = _short(node.get("m_nEnabledStateMask"), "MODIFIER_STATE_")
        if not mask and path[-1].endswith("ImmunityModifier"):
            unspecified.append(carrier(path))
        hits = [state for state in mask if any(word in state for word in IMMUNE_STATES)]
        if hits:
            states.append({"carrier": carrier(path), "class": _text(node.get("_class")),
                           "states": hits, "others": [s for s in mask if s not in hits],
                           "attributes": _short(node.get("m_nAttributes"), "MODIFIER_ATTRIBUTE_"),
                           "debuff": _text(node.get("m_eDebuffType")).replace("MODIFIER_DEBUFF_", "")})

    gates = [text for field, text in GATES.items() if _true(block.get(field))]
    heroes = [h for h in block.get("m_vecDisabledOnHeroes") or [] if isinstance(h, str)]
    weight = number(block.get("m_flChristmasBrokerOfferWeight"))

    return {
        "name": name,
        "label": label or name,
        "tier": _text(block.get(BROKER_TIER)).replace("EModTier_", ""),
        "slot": SLOTS.get(block.get("m_eItemSlotType"), ""),
        "active": (block.get("m_eAbilityActivation") or PASSIVE) != PASSIVE,
        "stats": stats,
        "damage": damage,
        "scaled": scaled,
        "procs": procs,
        "states": states,
        "unspecified": unspecified,
        "imbue": _text(block.get("m_TargetAbilityEffectsToApply")),
        "imbue_excluded": [a for a in block.get("m_vecAbilitiesExcludedFromImbue") or []
                           if isinstance(a, str)],
        "gates": gates,
        "disabled_on": heroes,
        "offer_weight": weight,
        "conflicts": conflicts,
    }


# --------------------------------------------------- Vindicta's ultimate


def hero_ultimate(abilities: dict, hero: str) -> tuple:
    """(internal name, block) of a hero's ultimate, found through the animation
    source name the game's own data carries. (None, None) when the data has none."""
    for name, block in abilities.items():
        if not isinstance(block, dict):
            continue
        source = _text(block.get("m_strAG2SourceName"))
        if source.startswith(hero + "_") and block.get("m_eAbilityType") == "EAbilityType_Ultimate":
            return name, block
    return None, None


def ultimate_facts(abilities: dict, hero: str = "vindicta") -> dict:
    """What a hero's ultimate scales with, and what it carries separately."""
    name, block = hero_ultimate(abilities, hero)
    if block is None:
        return {"name": None, "hero": hero}
    spirit, separate = [], []
    for prop_name, prop in own_properties(block).items():
        scale, stats = scaling(prop)
        kind = _text(prop.get("m_eProvidedPropertyType"))
        if SPIRIT_STAT in stats:
            spirit.append({"property": prop_name, "base": _text(prop.get("m_strValue")),
                           "scale": scale,
                           "ability_damage": _true(prop.get("m_bIsAbilityDamageProperty"))})
        elif kind and SPIRIT_VALUE not in kind:
            separate.append({"property": prop_name, "value": _text(prop.get("m_strValue")),
                             "kind": kind, "usage": _text(prop.get("m_eStatsUsageFlags"))})
    return {"name": name, "hero": hero, "source": _text(block.get("m_strAG2SourceName")),
            "spirit_scaled": spirit, "separate": separate}


# ---------------------------------------------------------------- output


def _row(cells) -> str:
    return "| " + " | ".join(_text(cell).replace("|", r"\|").replace("\n", " ") or "-" for cell in cells) + " |"


def _table(header, rows) -> list[str]:
    if not rows:
        return []
    lines = [_row(header), "|" + "|".join([" --- "] * len(header)) + "|"]
    lines += [_row(row) for row in rows]
    return lines + [""]


def _signed(value: str) -> str:
    number_value = number(value)
    if number_value is None or number_value < 0:
        return value
    return "+" + value


def _scale_text(base: str, scale, stats=(SPIRIT_STAT,)) -> str:
    if scale is None:
        return base
    label = ", ".join("Spirit" if s == SPIRIT_STAT else s for s in stats) or "unspecified stat"
    return f"{base} + {scale:g} per {label}"


def _spirit_context(block: dict, text: str) -> str:
    """Find the properties behind the shop's description, even for code-driven bonuses."""
    props = own_properties(block)
    keys = []
    for key, prop in props.items():
        kind = _text(prop.get("m_eProvidedPropertyType"))
        conditional = CONDITIONAL in _short(prop.get("m_eStatsUsageFlags"), "")
        if SPIRIT_VALUE in kind and (conditional or prop.get("m_eApplyFilter")):
            keys.append(key)
        elif not kind and ("Spirit" in key or "TechPower" in key or
                           (conditional and prop.get("m_strCSSClass") == "tech_damage")):
            keys.append(key)
    if not keys or not text:
        return ""
    context = [k for k, p in props.items() if k not in keys and not p.get("m_eProvidedPropertyType")
               and (k.endswith(("Duration", "Delay", "Window", "Cooldown", "Distance"))
                    or k.startswith("Max") or "Damage" in k)]
    return ", ".join(f"{k} {props[k]['m_strValue']}" for k in keys + context)


def _ultimate_section(abilities: dict, facts: list[dict]) -> list[str]:
    ultimate = ultimate_facts(abilities)
    if not ultimate["name"]:
        return []
    name = ultimate["name"]
    lines = ["### Vindicta's ultimate", "",
             f"`{name}` (`{ultimate['source']}`) has the following base properties. "
             "A low-health bonus is conditional. Charge, upgrades, imbuements, defenses and "
             "separate hits can all change the final result.", ""]
    for hit in ultimate["spirit_scaled"]:
        value = _scale_text(hit["base"], hit["scale"])
        kind = " (ability damage)" if hit["ability_damage"] else ""
        lines.append(f"- `{hit['property']}` scales as {value}{kind}.")
    for other in ultimate["separate"]:
        kind = other["kind"].removeprefix("MODIFIER_VALUE_")
        lines.append(f"- `{other['property']}` grants {other['value']} `{kind}` separately.")
    for f in facts:
        rule = f["imbue"].removeprefix("CITADEL_TARGET_ABILITY_BEHAVIOR_")
        if not rule:
            continue
        if name in f["imbue_excluded"] or rule == "IMBUE_ACTIVE_NON_ULT":
            lines.append(f"- {f['label']} excludes this ultimate.")
        elif rule == "IMBUE_ACTIVE" and not f["disabled_on"]:
            lines.append(f"- {f['label']} allows active abilities and lists no exclusion for this ultimate.")
    return lines + [""]


def audit(abilities: dict, names: dict) -> list[str]:
    """Markdown section for the current export. Only items feed the stat tables."""
    offers = holiday_items(abilities)
    out = ["## Broker Spirit bonuses, damage and immunities", ""]
    if not offers:
        return out + [f"No items carry `{BROKER_TIER}`.", ""]
    links = sorted(replacements(offers, abilities))
    linked = {key: abilities[key] for _, _, key in links}
    items = {**offers, **linked}
    labels = {k: names.get(k) or k for k in items}
    for key in linked:
        labels[key] += f" (`{key}`)"
    facts = [item_facts(k, items[k], labels[k]) for k in sorted(items, key=labels.get)]
    stats = [(f["label"], stat) for f in facts for stat in f["stats"]]
    registered = sum(s["carrier"] != NO_CARRIER for _, s in stats)
    out += [f"Broker definitions ({len(offers)}) and linked items ({len(linked)}) account for "
            f"{len(stats)} stat properties. The export lists modifier registrations for {registered} "
            f"of them.", ""]
    if links:
        out += _table(["Broker item", "Reference", "Linked item"],
                      [[labels[src], field, labels[dst]] for src, field, dst in links])

    out += ["### Spirit Power", "",
            "The registration and the application filter are separate. A conversion applies only "
            "under its filter. These values already appear in the stat tables below.", ""]
    out += _table(["Item", "Property", "Value", "Registration", "Modifier", "Filter", "Stat"],
                  [[label, s["property"], _signed(s["value"]), "filtered" if s["gate"] and s["when"] == "always"
                    else s["when"], s["carrier"], s["gate"],
                    s["kind"].removeprefix("MODIFIER_VALUE_")] for label, s in stats if s["spirit"]])
    rows = []
    for f in facts:
        key = f["name"]
        block = items[key]
        text = description(names.get(key + "_desc", ""), block.get("m_mapAbilityProperties", {}))
        values = _spirit_context(block, text)
        if values:
            rows.append([f["label"], values, text])
    if rows:
        out += ["### When Spirit bonuses and amplification apply", "",
                "The shop text describes triggers and recipients. These properties include "
                "bonuses computed by the game without a direct stat registration. "
                "Use the evaluated ability values to avoid counting a bonus twice.", ""]
        out += _table(["Item", "Base properties", "Shop description"], rows)

    out += _ultimate_section(abilities, facts)
    out += ["### Spirit scaling", ""]
    out += _table(["Item", "Property", "Base", "Per Spirit", "Display class"],
                  [[f["label"], s["property"], s["base"], s["scale"], s["css"]]
                   for f in facts for s in f["scaled"]])
    out += ["### Damage, thresholds and coefficients", "",
            "The display class is a tooltip style. Untyped properties include coefficients and "
            "triggered hits. A display class alone cannot establish a damage event.", ""]
    out += _table(["Item", "Property", "Value", "Display class", "Tooltip", "Registration"],
                  [[f["label"], h["property"], _scale_text(h["value"], h["scale"], h["stats"]),
                    h["css"], h["area"], h["typed"]] for f in facts for h in f["damage"]])
    out += ["### Proc filters", "",
            "`m_vecProcDamageTypes` lists damage types accepted by a modifier. A missing list "
            "leaves the code's trigger conditions unresolved.", ""]
    out += _table(["Item", "Modifier", "Damage types", "Targets", "Shot rules", "Registers"],
                  [[f["label"], p["carrier"], ", ".join(p["damage_types"]) or "unspecified",
                    ", ".join(p["targets"]), ", ".join(flag.removeprefix("m_b") for flag in p["flags"]),
                    ", ".join(p["registers"])] for f in facts for p in f["procs"]])
    out += ["### Imbuements", ""]
    out += _table(["Item", "Allowed abilities", "Explicit exclusions", "Only while imbued"],
                  [[f["label"], f["imbue"].removeprefix("CITADEL_TARGET_ABILITY_BEHAVIOR_"),
                    ", ".join(f["imbue_excluded"]),
                    ", ".join(s["property"] for s in f["stats"] if s["gate"] == "OnlyIfImbued")]
                   for f in facts if f["imbue"]])
    out += ["### Immunity and damage blocks", ""]
    out += _table(["Item", "Modifier", "States", "Attributes", "Debuff", "Other states"],
                  [[f["label"], s["carrier"], ", ".join(s["states"]), ", ".join(s["attributes"]),
                    s["debuff"], ", ".join(s["others"])] for f in facts for s in f["states"]])

    def stat_text(s):
        suffix = f" ({s['gate']})" if s["gate"] else ""
        return f"{s['property']} {_signed(s['value'])}{suffix}"

    out += ["### Intrinsic stats", "",
            "A top-level intrinsic modifier registers each of these stats. Apply filters still matter.", ""]
    rows = []
    for f in facts:
        held = [stat_text(s) for s in f["stats"] if s["when"] == "always"]
        if held:
            rows.append([f["label"], f["slot"], ", ".join(held)])
    out += _table(["Item", "Slot", "Intrinsic stats"], rows)
    out += ["### Conditional and unresolved stats", "",
            "Read each stat with its modifier. A frozen structure's resistance belongs to that "
            "structure. The item owner only receives effects that apply to them.", ""]
    by_modifier = {}
    for label, stat in stats:
        if stat["when"] != "always":
            key = label, stat["carrier"], stat["when"]
            by_modifier.setdefault(key, []).append(stat_text(stat))
    out += _table(["Item", "Modifier", "Timing", "Stats"],
                  [[*key, ", ".join(values)] for key, values in by_modifier.items()])

    out += ["### What this data does not settle", "",
            "- Property names and tooltips alone cannot establish exact trigger order, uptime or stacking.",
            "- The ability's scaling data does not establish which damage-type filter accepts a given hit."]
    for f in facts:
        missing = [s["property"] for s in f["stats"] if s["carrier"] == NO_CARRIER]
        if missing:
            out.append(f"- {f['label']} lists {', '.join(missing)} without a modifier registration. "
                       "The exact application must be confirmed separately.")
        for site in f["unspecified"]:
            out.append(f"- {f['label']} has `{site}` without a state mask. Its protection is unspecified.")
        out.extend("- " + conflict for conflict in f["conflicts"])
    out += [""]
    rows = [[f["label"], f["tier"], f["slot"], "active" if f["active"] else "passive",
             ", ".join(f["gates"]), f["offer_weight"], ", ".join(f["disabled_on"])]
            for f in facts if f["gates"] or f["offer_weight"] is not None or f["disabled_on"]]
    if rows:
        out += ["### Offer restrictions", ""]
        out += _table(["Item", "Tier", "Slot", "Kind", "Conditions", "Weight", "Disabled on"], rows)
    return out


