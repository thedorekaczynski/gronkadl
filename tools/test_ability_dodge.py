"""Decision catalog and movement estimates, independent of a running game."""
import unittest

import hero_dodge as dodge


class HeroReviewTests(unittest.TestCase):
    def test_all_forms_and_exclusions(self):
        rows = dodge.rules()
        self.assertEqual(rows["ability_nano_catform"][0], "ignore")
        self.assertEqual(rows["ability_frank_revive"][0], "exclude")
        self.assertEqual(rows["ability_smoke_bomb"][0], "ignore")
        self.assertEqual(rows["ability_werewolf_maulingleap"][0], "path")
        self.assertEqual(rows["ability_warden_lock_down"][0], "escape")
        self.assertTrue(dodge.SPELLS <= rows.keys())
        self.assertTrue(dodge.WINDOWS.keys() <= rows.keys())
        for ident, (phase, _) in rows.items():
            if phase == "direct":
                self.assertIn(ident, dodge.threats.DIRECT)
            if phase in ("escape", "timer"):
                self.assertIn(ident, dodge.WINDOWS)

    def test_defensive_options(self):
        row = dict(id="citadel_ability_psychic_lift", delivery="Unit", delay=.45, through=False, ignores=False)
        self.assertEqual(dodge.responses("lift", row), ["guard", "Counterspell"])
        with self.assertRaises(ValueError):
            dodge.responses("direct", row)
        row.update(id="ability_frank_revive", delivery="None")
        self.assertEqual(dodge.responses("exclude", row), [])
        row.update(id="citadel_ability_static_charge", delivery="Unit")
        self.assertEqual(dodge.responses("timer", row), [])

    def test_protection_distinct_from_attacks(self):
        self.assertTrue(dodge.GUARDS.keys() <= dodge.rules().keys())
        self.assertIsNone(dodge.cover("ability_nano_catform", {}))
        self.assertIsNone(dodge.cover("ability_smoke_bomb", {}))
        c = dodge.cover("synth_pulse", {"AbilityCastDelay": {"base": ".15"},
                                        "AbilityChannelTime": {"base": "1.5"}})
        self.assertAlmostEqual(c["start"], .15 + 1/64)
        self.assertAlmostEqual(c["end"], 1.65 - 1/64)

    def test_exit_requires_more_than_touching(self):
        self.assertIsNone(dodge.crossing(10, 10, .68))
        self.assertIsNone(dodge.crossing(7, 5.5, .68))
        self.assertAlmostEqual(dodge.crossing(5, 10, .68), .37125)
        self.assertLess(dodge.crossing(9, 10, .62), dodge.crossing(9, 10, .72))

    def test_class_name_is_only_a_candidate(self):
        self.assertEqual(dodge.normalized("CCitadel_Modifier_StaticCharge"),
                         dodge.normalized("modifier_citadel_staticcharge"))
        self.assertNotEqual(dodge.normalized("CCitadel_Ability_StaticCharge"),
                            dodge.normalized("modifier_citadel_staticcharge"))
