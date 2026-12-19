"""Regression checks for ability descriptions. Run with python tools/test_ability_study.py."""
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

import ability_study as study


def tier(*bonuses):
    return {"m_vecPropertyUpgrades": [
        dict(m_strPropertyName=name, m_strBonus=value,
             **({"m_eUpgradeType": kind} if kind else {}))
        for name, value, kind in bonuses
    ]}


class DescriptionTests(unittest.TestCase):
    def test_adjacent_quotes_and_escaped_text_in_localization(self):
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / "labels.txt"
            path.write_text('  "first""A \\"name\\""\n"second" "Two"\n"first" "Later"\n',
                            encoding="utf-8-sig")
            records = study.localization(path)
            self.assertEqual(study.clean(records["first"]), 'A "name"')
            self.assertEqual(records["second"], "Two")

    def test_tooltip_sections_preserve_order_without_duplicates_or_tier_notes(self):
        keys = ["#bolt_passive", "#bolt_desc", "bolt_desc", "#bolt_t3_note", "#absent"]
        sections = [{"m_strLocString": key} for key in keys] + [{}]
        data = {"m_AbilityTooltipDetails": {"m_vecAbilityInfoSections": sections}}
        labels = {"bolt_passive": "Build {g:citadel_inline_attribute:'SpiritDPS'}.",
                  "bolt_desc": "Release", "bolt_t3_note": "Only at tier three"}
        self.assertEqual(study.descriptions("bolt", data, labels), ["Build Spirit DPS.", "Release"])
        self.assertEqual(study.descriptions("bolt", {}, labels), ["Release"])
        self.assertEqual(study.descriptions("other", {}, labels), [])

    def test_rake_keeps_damage_and_passive(self):
        ident = "ability_vampirebat_steallife"
        label = "Active: Slash with your parasol, dealing Spirit Damage. Passive: Float."
        expected = "Active: Slash enemies, dealing Spirit Damage. Passive: Float."
        self.assertEqual(study.descriptions(ident, {}, {ident + "_desc": label}), [expected])
        self.assertEqual(study.descriptions("other", {}, {"other_desc": label}), [label])

    def test_charge_unlock_uses_the_existing_recharge_interval(self):
        props = {"AbilityCooldownBetweenCharge": {"m_strValue": "14"}}
        text = "{s:AbilityCharges} charges, {s:AbilityCooldownBetweenCharge}s recharge"
        unlock = ("AbilityCharges", "2", None)
        def render(*rows):
            return study.tier_description(text, tier(*rows), props, "Infernus")
        self.assertEqual(render(unlock), "2 charges, 14s recharge")
        self.assertIn("-2s recharge", render(unlock, ("AbilityCooldownBetweenCharge", "-2", None)))
        self.assertIn("Charge?", render(unlock, ("AbilityCooldownBetweenCharge", "2", "EMultiplyBase")))
        self.assertIn("Charge?", render())
        for value in ("-1.0", "0", "14m", None):
            props["AbilityCooldownBetweenCharge"]["m_strValue"] = value
            self.assertIn("Charge?", render(unlock))

    def test_swap_range_and_cooldown(self):
        props = {"AbilityCastRange": {"m_strValue": "25m"}, "AbilityCooldown": {"m_strValue": "95"}}
        upgrade = tier(("AbilityCastRange", "13m", None), ("AbilityCooldown", "-30", None))
        self.assertEqual(study.fill("{s:AbilityCastRange}m", props, "Paradox"), "25m")
        result = study.tier_description("{s:AbilityCooldown}s Cooldown and +{s:AbilityCastRange}m Cast Range",
                                        upgrade, props, "Paradox")
        self.assertEqual(result, "-30s Cooldown and +13m Cast Range")

    def test_upgrade_types_and_aliases(self):
        props = {"BulletAmpDuration": {"m_strLocTokenOverride": "BuffDuration"}}
        upgrade = tier(("BulletAmpDuration", "6s", None), ("Damage", "54", "EAddToBase"),
                       ("Damage", "0.2", "EAddToScale"))
        result = study.tier_description("{s:hero_name} {s:buffduration}s {s:Damage} {s:Damage_scale}",
                                        upgrade, props, "Bebop")
        self.assertEqual(result, "Bebop 6s 54 0.2")

    def test_no_guess_for_missing_ambiguous_or_multiplier_values(self):
        props = {"Damage": {"m_strValue": "230"}}
        for upgrade in (tier(), tier(("Damage", "0.3", "EAddToScale")),
                        tier(("Damage", "120", "EMultiplyBase")),
                        tier(("Damage", "1", None), ("Damage", "2", None))):
            with self.subTest(upgrade=upgrade):
                rendered = study.tier_description("{s:Damage}", upgrade, props, "Hero")
                self.assertIn("Damage?", rendered)
                self.assertNotIn("230", rendered)

    def test_success_exit_with_no_export_cannot_validate_cached_data(self):
        with TemporaryDirectory() as temp:
            folder = Path(temp)
            cached = folder / "abilities.vdata"
            cached.write_bytes(b"earlier data")
            with patch.object(study, "DATA", folder), patch.object(study.subprocess, "run") as run:
                run.return_value.returncode = 0
                run.return_value.stdout = run.return_value.stderr = ""
                with self.assertRaisesRegex(SystemExit, "Could not export abilities"):
                    study.export(folder)
            self.assertEqual(cached.read_bytes(), b"earlier data")
            self.assertEqual(list(folder.iterdir()), [cached])

    def test_preserve_distinct_units(self):
        text = "{s:Range}m/s {s:Delay}s {s:Amount}% {s:Word}meters"
        values = {"Range": "24m", "Delay": "0.2s", "Amount": "50%", "Word": "10"}
        self.assertEqual(study.substitute(text, values, ""), "24m/s 0.2s 50% 10meters")
        self.assertEqual(study.substitute("{s:Range} m/s", values, ""), "24 m/s")


if __name__ == "__main__":
    unittest.main()
