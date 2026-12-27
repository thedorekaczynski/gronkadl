"""Snapshots and readable comparisons of the game's item definitions for items.py."""
from __future__ import annotations

import gzip
import html
import json
import re
from collections import Counter
from pathlib import Path

import source2


def snapshot(abilities: dict, generic: dict, names: dict | None) -> dict:
    # Keep complete blocks. A proc filter, state or targeting rule can change
    # even when the flat numeric table stays byte-for-byte identical.
    blocks = {k: v for k, v in abilities.items()
              if isinstance(v, dict) and v.get("m_eAbilityType") == "EAbilityType_Item"}
    shop = {k: v for k, v in generic.items() if "Broker" in k or "Item" in k or k == "m_vecCorruptedPenaltyDefs"}
    shop.update({"StreetBrawl." + k: v for k, v in generic.get("m_StreetBrawl", {}).items() if "Broker" in k})
    if not blocks or not shop:
        raise ValueError("expected item definitions and shop settings")
    labels = None if names is None else {
        k: [names.get(k, ""), names.get(k + "_desc", "")] for k in blocks}
    return {"items": blocks, "shop": shop, "labels": labels}


def save(path: Path, data: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    raw = json.dumps(data, ensure_ascii=False, sort_keys=True).encode("utf-8")
    path.write_bytes(gzip.compress(raw, mtime=0) if path.suffix == ".gz" else raw)


def load(path: Path) -> dict:
    if path.is_dir():
        def read(name: str) -> dict:
            return source2.KV3.parse((path / (name + ".vdata")).read_text(encoding="utf-8-sig"))
        return snapshot(read("abilities"), read("generic_data"), None)
    raw = path.read_bytes()
    data = json.loads(gzip.decompress(raw) if path.suffix == ".gz" else raw)
    if not isinstance(data, dict) or not data.get("items") or not data.get("shop") or "labels" not in data:
        raise ValueError(f"{path} is not an item snapshot")
    return data


def changes(old, new, path=""):
    """Report nested changes by field, including changes inside modifier arrays."""
    if old == new:
        return
    if isinstance(old, dict) and isinstance(new, dict):
        for key in sorted(old.keys() | new.keys()):
            yield from changes(old.get(key), new.get(key), f"{path}.{key}" if path else key)
    elif isinstance(old, list) and isinstance(new, list):
        for i in range(max(len(old), len(new))):
            yield from changes(old[i] if i < len(old) else None, new[i] if i < len(new) else None, f"{path}[{i}]")
    else:
        def describe(v):
            if v is None:
                return "absent"
            text = v if isinstance(v, str) else json.dumps(v, ensure_ascii=False, sort_keys=True)
            return "`" + text.replace("`", "'") + "`"
        yield f"- `{path}` changed from {describe(old)} to {describe(new)}"


def description(text: str, props: dict) -> str:
    text = re.sub(r"<[^>]+>", " ", text.replace("{s:ability_status}", ""))
    text = re.sub(r"\{g:citadel_inline_attribute:'(\w+)'\}",
                  lambda m: re.sub(r"(?<=[a-z])(?=[A-Z])", " ", m[1]), text)
    text = re.sub(r"\{s:(\w+)\}", lambda m: props.get(m[1], {}).get("m_strValue", m[0]), text)
    return re.sub(r"\s+([,.:!?])", r"\1", " ".join(html.unescape(text).split()))


def effects(node):
    """Keep registered stats next to the modifier that actually supplies them."""
    if isinstance(node, list):
        for element in node:
            yield from effects(element)
    if not isinstance(node, dict):
        return
    name = node.get("_my_subclass_name") or node.get("_class", "")
    if name.startswith("modifier_"):
        fields = []
        for k, v in node.items():
            if k == "m_vecAutoRegisterModifierValueFromAbilityPropertyName":
                fields.append("registers " + ", ".join(v))
            elif k == "m_nEnabledStateMask":
                fields.append(v.replace("MODIFIER_STATE_", ""))
            elif k == "m_vecProcDamageTypes":
                fields.append("triggers on " + ", ".join(t.removeprefix("CITADEL_DAMAGETYPE_") for t in v))
            elif k.startswith("m_b") and any(word in k for word in ("Proc", "Roll", "Cooldown", "Bullet")):
                fields.append(f"{k[3:]}={v}")
        if fields or "proc" in name:
            yield name + (" (" + ", ".join(fields) + ")" if fields else "")
    for value in node.values():
        if isinstance(value, (dict, list)):
            yield from effects(value)


def details(row: dict, data: dict) -> list[str]:
    key = row["name"]
    block = data["items"][key]
    props = block.get("m_mapAbilityProperties", {})
    source = f"Broker tier {row['broker']}" if row["broker"] else f"Tier {row['tier']}"
    if row["sold"]:
        source += f", {row['cost']} souls"
    else:
        source += ", unavailable for purchase"
    kind = "active" if row["active"] else "passive"
    lines = [f"### {row['display'] or key} ({key})", "", f"{row['slot']} · {kind} · {source}", ""]
    text = description(data["labels"][key][1], props)
    if text:
        lines += [text, ""]
    stats = []
    for name, value, provides, metres in row["numbers"]:
        scale = props[name].get("m_subclassScaleFunction", {})
        part = f"{name} {value:g}" + ("m" if metres else "")
        if scale.get("m_flStatScale") and scale.get("m_bFunctionDisabled") != "true":
            part += f" + {scale['m_flStatScale']} x {scale.get('m_eSpecificStatScaleType') or scale.get('_class', '?')}"
        if provides:
            part += " (" + provides.removeprefix("MODIFIER_VALUE_") + ")"
        stats.append(part)
    if stats:
        lines.append("- Base properties · " + ", ".join(stats))
    for effect in effects(block):
        lines.append("- " + effect)
    for k, v in block.items():
        if "Broker" in k and k != "m_eChristmasBrokerTier":
            lines.append(f"- {k} = {v}")
    return lines + [""]


def write(path: Path, rows: list[dict], data: dict, before: dict | None, names: dict | None = None,
          abilities: dict | None = None) -> None:
    blocks = data["items"]
    index = {row["name"]: row for row in rows}
    order = lambda k: (index[k]["slot"], index[k]["tier"], index[k]["display"], k)
    lines = ["# Item data", "", "Values come from the game files. A property on a triggered modifier "
             "applies under that modifier's conditions. Item ownership alone does not establish a hit or a buff.", ""]
    selected = set(blocks)
    if before:
        old = before["items"]
        added, removed = blocks.keys() - old.keys(), old.keys() - blocks.keys()
        edited = {}
        for k in sorted(old.keys() & blocks.keys()):
            diff = list(changes(old[k], blocks[k]))
            if before["labels"] is not None:
                diff.extend(changes(before["labels"][k], data["labels"][k], "shop text"))
            if diff:
                edited[k] = diff
        summary = f"{len(old)} to {len(blocks)} definitions. {len(added)} added, {len(edited)} changed, {len(removed)} removed."
        lines += [summary, ""]
        if before["labels"] is None:
            lines += ["The earlier export contains no localization. Only game data is compared.", ""]
        if removed:
            lines += ["## Removed", ""] + ["- " + k for k in sorted(removed)] + [""]
        if edited:
            lines += ["## Changed", ""]
            for key, diff in edited.items():
                lines += [f"### {index[key]['display'] or key} ({key})", "", *diff, ""]
        shop = list(changes(before["shop"], data["shop"]))
        if shop:
            lines += ["## Shop settings", "", *shop, ""]
        selected = added
    else:
        summary = f"{len(blocks)} item definitions."
        lines += [summary, ""]
    if selected:
        counts = Counter((index[k]["slot"], "unavailable" if not index[k]["sold"] else
                          "active" if index[k]["active"] else "passive") for k in selected)
        lines += ["## Added items" if before else "## Items", "",
                  "| Slot | Active | Passive | Unavailable for purchase |", "|---|---:|---:|---:|"]
        for slot in sorted({slot for slot, _ in counts}):
            lines.append(f"| {slot} | {counts[slot, 'active']} | {counts[slot, 'passive']} | {counts[slot, 'unavailable']} |")
        lines.append("")
        for key in sorted(selected, key=order):
            lines.extend(details(index[key], data))
    if names and any(i["broker"] for i in rows):
        import item_actives
        import item_spirit
        lines.extend("#" + line if line.startswith("#") else line for line in item_actives.audit(blocks, names))
        # Snapshots stay item-only. Use the current ability export for the hero's own scaling.
        lines.extend(["", *item_spirit.audit(abilities or blocks, names)])
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"Item report: {summary} {path}")
