"""Item generation and update checks on small synthetic game exports."""
import copy
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

import build_watch
import game_art
import item_report
import items


def example():
    base = {"m_eAbilityType": "EAbilityType_Item", "m_iItemTier": "EModTier_1",
            "m_eItemSlotType": "EItemSlotType_Tech"}
    broker = dict(base, m_eChristmasBrokerTier="EModTier_2", m_eAbilityActivation="CITADEL_ABILITY_ACTIVATION_PRESS",
                  m_mapAbilityProperties={"MinDistance": {"m_strValue": "18m"}, "Bonus": {"m_strValue": "12"}},
                  m_AutoIntrinsicModifiers=[{"_class": "modifier_example", "m_vecProcDamageTypes": [
                      "CITADEL_DAMAGETYPE_ABILITY"], "m_bShouldApplyAbilityCooldown": "true"}])
    return ({"regular": base, "offer": broker,
             "gift": dict(base, m_bNotPurchasable="true", m_nShopPriceOverride="0")},
            {"m_nItemPricePerTier": ["0", "800"], "m_nChristmasBrokerItemPricePerTier": ["0", "0", "50"]},
            {"regular": "Regular", "offer": "Offer", "offer_desc": 'Adds <b>{s:Bonus}</b> points.'})


class ItemTests(unittest.TestCase):
    def test_audit_uses_current_hero_data_without_polluting_the_item_diff(self):
        data, shop, names = example()
        data["shot"] = {"m_eAbilityType": "EAbilityType_Ultimate", "m_strAG2SourceName": "vindicta_shot",
                        "m_mapAbilityProperties": {"Damage": {"m_strValue": "90", "m_subclassScaleFunction": {
                            "m_eSpecificStatScaleType": "ETechPower", "m_flStatScale": "0.93"}}}}
        current = item_report.snapshot(data, shop, names)
        self.assertNotIn("shot", current["items"])
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / "audit.md"
            item_report.write(path, items.items_of(data, shop, names), current, current, names, data)
            text = path.read_text(encoding="utf-8")
            self.assertIn("0 added, 0 changed, 0 removed", text)
            self.assertIn("## Broker active items", text)
            self.assertIn("### Vindicta's ultimate", text)
            self.assertIn("90 + 0.93 per Spirit", text)

    def test_modifier_registration_not_ownership(self):
        v = {"m_mapAbilityProperties": {"TechResist": {
            "m_strValue": "20", "m_eProvidedPropertyType": "MODIFIER_VALUE_TECH_RESIST"}}}
        self.assertEqual(list(items.spirit_rules(v)), [])
        v["m_BuffModifier"] = {"_class": "modifier_spiked_eggnog_buff",
                               "m_vecAutoRegisterModifierValueFromAbilityPropertyName": ["TechResist"]}
        self.assertEqual(list(items.spirit_rules(v)), [("CCitadel_Modifier_SpikedEggnog_Buff", "Resist")])

    def test_timed_resist_changes_any_class(self):
        v = {"m_mapAbilityProperties": {"Shred": {
            "m_strValue": "-9", "m_eProvidedPropertyType": "MODIFIER_VALUE_TECH_RESIST_REDUCTION"}},
             "m_AutoIntrinsicModifiers": [{"_class": "modifier_base",
                                           "m_vecAutoRegisterModifierValueFromAbilityPropertyName": ["Shred"]}]}
        self.assertEqual(list(items.spirit_rules(v)), [], "the owner's own passive is in a measured hit")
        # Its debuff on the victim, nested in the passive: a timed change.
        v["m_AutoIntrinsicModifiers"][0]["m_DebuffModifier"] = {
            "_class": "modifier_base", "m_vecAutoRegisterModifierValueFromAbilityPropertyName": ["Shred"]}
        self.assertEqual(list(items.spirit_rules(v)), [(None, "Resist")])
        # One inside a projectile record counts too.
        w = {"m_mapAbilityProperties": v["m_mapAbilityProperties"],
             "m_mapProjectileInfos": {"p": {"_class": "projectile_x", "m_AutoProjectileModifier": {
                 "_class": "modifier_trap", "m_RevealModifier": {
                     "_class": "modifier_base", "m_vecAutoRegisterModifierValueFromAbilityPropertyName": ["Shred"]}}}}}
        self.assertEqual(list(items.spirit_rules(w)), [(None, "Resist")])

    def test_an_empty_rule_table_still_builds(self):
        data, shop, names = example()
        rows = [dict(i, spirit=[]) for i in items.items_of(data, shop, names)]
        text = items.table(rows)
        self.assertIn("kSpiritRuleCount = 0;", text)
        self.assertIn("kSpiritRules[1] = {", text)
        self.assertNotIn("kSpiritRules[] = {", text)

    def test_damage_sums_are_not_hand_listed(self):
        # The runtime reads these as the game sums them (game/modifier_values).
        v = {"m_mapAbilityProperties": {"Reduction": {
            "m_strValue": "65", "m_eProvidedPropertyType": "MODIFIER_VALUE_ALL_DAMAGE_TAKEN_REDUCTION"}},
             "m_AsleepModifier": {"_class": "modifier_long_winters_nap_asleep",
                                  "m_vecAutoRegisterModifierValueFromAbilityPropertyName": ["Reduction"]}}
        self.assertEqual(list(items.spirit_rules(v)), [])
        v["m_mapAbilityProperties"]["Reduction"]["m_eProvidedPropertyType"] = "MODIFIER_VALUE_ALL_DAMAGE_MULTIPLIER"
        v["m_AsleepModifier"]["_class"] = "modifier_six_geese_a_laying_intrinsic"
        self.assertEqual(list(items.spirit_rules(v)), [])

    def test_prices_and_units(self):
        data, shop, names = example()
        rows = {i["name"]: i for i in items.items_of(data, shop, names)}
        self.assertEqual(rows["regular"]["cost"], 800)
        self.assertEqual(rows["offer"]["broker"], 2)
        self.assertEqual(rows["offer"]["cost"], 50)
        self.assertTrue(rows["offer"]["active"])
        self.assertIn(("MinDistance", 18, "", True), rows["offer"]["numbers"])
        self.assertFalse(rows["gift"]["sold"])
        self.assertEqual(rows["gift"]["cost"], 0)
        shop["m_nChristmasBrokerItemPricePerTier"][2] = "0"
        self.assertEqual(next(i for i in items.items_of(data, shop, names) if i["broker"])["cost"], 0)
        del shop["m_nChristmasBrokerItemPricePerTier"]
        with self.assertRaisesRegex(ValueError, "Broker price"):
            items.items_of(data, shop, names)

    def test_event_names_and_art_inputs(self):
        with TemporaryDirectory() as tmp:
            game = Path(tmp)
            for rel in (game_art.LOC_ITEMS, game_art.LOC_HEROES, game_art.LOC_ABILITIES, game_art.VPK):
                path = game / rel
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text('"regular" "Regular"\n')
            original = game_art.inputs_of(game)
            event = (game / game_art.LOC_ITEMS).parents[1] / "citadel_event_items/event_english.txt"
            event.parent.mkdir()
            event.write_text('"regular" "Other"\n"offer" "Offer"\n"offer_desc" "A <b class=\\"x\\">bonus</b>."\n')
            names = game_art.item_tokens(game)
            self.assertEqual(names["regular"], "Regular")
            self.assertEqual(names["offer"], "Offer")
            self.assertEqual(item_report.description(names["offer_desc"], {}), "A bonus.")
            self.assertNotEqual(original, game_art.inputs_of(game))

    def test_changes_include_modifier_only_edits_and_removals(self):
        data, shop, names = example()
        current = item_report.snapshot(data, shop, names)
        old = copy.deepcopy(current)
        old["items"]["gone"] = old["items"].pop("regular")
        del old["items"]["gift"]
        old["items"]["offer"]["m_AutoIntrinsicModifiers"][0]["m_bShouldApplyAbilityCooldown"] = "false"
        with TemporaryDirectory() as tmp:
            folder = Path(tmp)
            report = folder / "report.md"
            for file in ("items.json", "items.json.gz"):
                item_report.save(folder / file, old)
                self.assertEqual(item_report.load(folder / file), old)
            rows = items.items_of(data, shop, names)
            item_report.write(report, rows, current, old)
            text = report.read_text(encoding="utf-8")
            self.assertIn("2 added, 1 changed, 1 removed", text)
            self.assertIn("m_AutoIntrinsicModifiers[0].m_bShouldApplyAbilityCooldown", text)
            self.assertIn("gone", text)
            item_report.write(report, rows, current, None)
            text = report.read_text(encoding="utf-8")
            self.assertIn("Adds 12 points.", text)
            self.assertIn("triggers on ABILITY", text)
            self.assertIn("MinDistance 18m", text)

    def test_watch_keeps_baseline_when_rechecking_or_missing_an_export(self):
        with TemporaryDirectory() as tmp:
            folder = Path(tmp)
            self.assertNotIn("--against", build_watch.item_args(folder, "1", None)[0])
            (folder / "items-1.json.gz").touch()
            self.assertEqual(build_watch.item_args(folder, "2", {"build": "1"})[1], "1")
            last = {"build": "2", "item_base": "1"}
            self.assertEqual(build_watch.item_args(folder, "3", last)[1], "1")
            (folder / "items-2.json.gz").touch()
            self.assertEqual(build_watch.item_args(folder, "2", last)[1], "1")
            self.assertEqual(build_watch.item_args(folder, "3", last)[1], "2")
