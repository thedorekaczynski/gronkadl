"""The Broker active report, from small VData fixtures and, when given, a real export.

Set GK_ABILITIES_VDATA to an exported scripts/abilities.vdata to check the
report against the game's data as well.
"""
import os
import unittest
from pathlib import Path

import item_actives as ia
import game_art

ACTIVE = "CITADEL_ABILITY_ACTIVATION_INSTANT_CAST"


def item(**extra) -> dict:
    v = {"m_eAbilityType": "EAbilityType_Item", "m_eChristmasBrokerTier": "EModTier_2",
         "m_eItemSlotType": "EItemSlotType_Tech", "m_eAbilityActivation": ACTIVE, "m_mapAbilityProperties": {}}
    v.update(extra)
    return v


def props(**values) -> dict:
    return {k: (p if isinstance(p, dict) else {"m_strValue": p}) for k, p in values.items()}


BOLT = item(
    m_eAbilityTargetingLocation="CITADEL_ABILITY_TARGETING_LOCATION_NONE",
    m_nAbilityTargetTypes="CITADEL_UNIT_TARGET_HERO_ENEMY",
    m_nAbilityTargetFlags="CITADEL_UNIT_TARGET_FLAG_PENETRATE_INVULNERABLE",
    m_bChristmasBrokerOfferedToOnePlayerPerTeam="true",
    m_mapAbilityProperties=props(
        AbilityCastDelay="0.3", AbilityCastRange="25m", AbilityCooldown="20",
        Damage={"m_strValue": "120", "m_strCSSClass": "tech_damage",
                "m_subclassScaleFunction": {"m_eSpecificStatScaleType": "ETechPower", "m_flStatScale": "0.5"}},
        SlowPercent={"m_strValue": "30", "m_eProvidedPropertyType": "MODIFIER_VALUE_MOVEMENT_SPEED_SLOW_PERCENT"},
        BonusHealth={"m_strValue": "100", "m_eProvidedPropertyType": "MODIFIER_VALUE_HEALTH_MAX"},
        FollowSpeed="8m", ArmTime="2", Stacks="3", CheerCut="20"),
    m_mapProjectileInfos={"primary": {"_class": "citadel_projectile", "m_flSpeed": "3937",
                                      "m_flTriggerRadius": "20", "m_nTargetTypes": "CITADEL_UNIT_TARGET_HERO_ENEMY",
                                      "m_nBehaviors": "PBF_DetonateOnHitTarget"}},
    m_SlowModifier={"_class": "modifier_slow_base", "_my_subclass_name": "modifier_bolt_slow",
                    "m_eDebuffType": "MODIFIER_DEBUFF_ENEMY_TEAM_ONLY",
                    "m_nEnabledStateMask": "MODIFIER_STATE_SLOWED | MODIFIER_STATE_BUSY_WITH_ACTION",
                    "m_nAttributes": "MODIFIER_ATTRIBUTE_IGNORE_INVULNERABLE",
                    "m_vecAutoRegisterModifierValueFromAbilityPropertyName": ["SlowPercent"]},
    m_AutoIntrinsicModifiers=[{"_class": "modifier_intrinsic_base",
                               "m_vecAutoRegisterModifierValueFromAbilityPropertyName": ["BonusHealth"]}],
)
WARD = item(
    m_eAbilityTargetingLocation="CITADEL_ABILITY_TARGETING_LOCATION_SELF",
    m_nAbilityTargetTypes="CITADEL_UNIT_TARGET_HERO",
    m_mapAbilityProperties=props(Radius="10m", AbilityDuration="4"),
    m_mapProjectileInfos={"primary": {"_class": "citadel_projectile", "m_AutoProjectileModifier": {
        "_class": "modifier_ward_aura", "m_iAuraSearchType": "CITADEL_UNIT_TARGET_HERO_FRIENDLY",
        "m_modifierProvidedByAura": {"_class": "modifier_base", "_my_subclass_name": "modifier_ward_buff",
                                     "m_nEnabledStateMask": "MODIFIER_STATE_SLOWED | MODIFIER_STATE_INVULNERABLE",
                                     "m_bDurationReducible": "false"}}}},
)
NAMES = {"upgrade_bolt": "Bolt", "upgrade_ward": "Ward", "CheerCut_postfix": "%"}


class OfferTests(unittest.TestCase):
    def test_only_active_enabled_broker_items(self):
        data = {"upgrade_bolt": BOLT,
                "upgrade_passive": item(m_eAbilityActivation="CITADEL_ABILITY_ACTIVATION_PASSIVE"),
                "upgrade_disabled": item(m_bDisabled="true"),
                "upgrade_shop": {k: v for k, v in BOLT.items() if k != "m_eChristmasBrokerTier"},
                "ability_hero": {**BOLT, "m_eAbilityType": "EAbilityType_Signature"},
                "_base": "not a dict"}
        report = "\n".join(ia.audit(data, NAMES))
        self.assertIn("| Bolt | T2 Spirit, offered to one player per team |", report)
        self.assertIn("1 active offers", report)
        for name in ("upgrade_passive", "upgrade_disabled", "upgrade_shop", "ability_hero"):
            self.assertNotIn(name, report)

    def test_units_follow_the_data(self):
        p = BOLT["m_mapAbilityProperties"]
        self.assertEqual(ia.value("AbilityCastRange", p["AbilityCastRange"]), "25 m")
        self.assertEqual(ia.value("FollowSpeed", p["FollowSpeed"]), "8 m/s")
        self.assertEqual(ia.value("ArmTime", p["ArmTime"]), "2 s")
        self.assertEqual(ia.value("SlowPercent", p["SlowPercent"]), "30%")
        self.assertEqual(ia.value("Stacks", p["Stacks"]), "3")
        # The shop's postfix wins over a guess from the name, per item first.
        self.assertEqual(ia.value("CheerCut", p["CheerCut"], NAMES), "20%")
        self.assertEqual(ia.value("CheerCut", p["CheerCut"], {**NAMES, "upgrade_bolt_CheerCut_postfix": "s"},
                                  "upgrade_bolt"), "20 s")

    def test_columns_and_damage(self):
        cols = ia.split(BOLT)
        self.assertEqual(cols["timing"], ["CastDelay 0.3 s", "Cooldown 20 s", "ArmTime 2 s"])
        self.assertIn("CastRange 25 m", cols["size"])
        self.assertEqual(cols["damage"], ["Damage 120 spirit + 0.5 x TechPower"])
        # Registered or stat-providing properties belong to their modifier, not the columns.
        self.assertFalse(any("SlowPercent" in c or "BonusHealth" in c for col in cols.values() for c in col))

    def test_sides_and_who(self):
        self.assertEqual(ia.sides("CITADEL_UNIT_TARGET_HERO_ENEMY | CITADEL_UNIT_TARGET_ALL_FRIENDLY"),
                         ["enemy hero", "allied units"])
        self.assertEqual(ia.sides("CITADEL_UNIT_TARGET_HERO"), ["hero (both teams)"])
        self.assertEqual(ia.who(BOLT), "cast: enemy hero; projectile primary: enemy hero")
        self.assertEqual(ia.who(item(m_eAbilityTargetingLocation="CITADEL_ABILITY_TARGETING_LOCATION_SELF")),
                         "no target mask (self cast)")
        self.assertIn("aura ward_aura: allied hero", ia.who(WARD))

    def test_recipients_come_from_the_data_only(self):
        by_name = {m["name"]: m for m in ia.modifiers(BOLT) + ia.modifiers(WARD)}
        slow = by_name["bolt_slow [slow_base]"]
        self.assertEqual(slow["recipient"], "enemy team (debuff type)")
        self.assertEqual(slow["states"], ["SLOWED"])           # the cast's busy state is dropped
        self.assertEqual(slow["values"], ["SlowPercent 30%"])
        self.assertEqual(by_name["intrinsic_base"]["recipient"], "owner, always (intrinsic)")
        self.assertEqual(by_name["ward_aura"]["recipient"], "the projectile's object (aura source)")
        buff = by_name["ward_buff [base]"]
        self.assertEqual(buff["recipient"], "aura: allied hero")
        self.assertIn("status resistance doesn't shorten it", buff["notes"])

    def test_defenses(self):
        text = ia.defenses(BOLT, ia.modifiers(BOLT))
        self.assertIn("targets invulnerable units", text)
        self.assertIn("ignores invulnerability: bolt_slow [slow_base]", text)
        self.assertIn("protective states: invulnerable", ia.defenses(WARD, ia.modifiers(WARD)))
        self.assertIn("no invulnerable-target flag", ia.defenses(WARD, []))

    def test_shared_states_and_limits(self):
        lines = ia.audit({"upgrade_bolt": BOLT, "upgrade_ward": WARD, "upgrade_odd": item()}, NAMES)
        text = "\n".join(lines)
        self.assertEqual(lines[0], "# Broker active items")
        self.assertIn("| slowed | Bolt, Ward |", text)
        self.assertNotIn("| invulnerable |", text)               # one item only
        self.assertIn("Cast masks that take heroes of both teams: Ward.", text)
        self.assertIn("No shop label for: `upgrade_odd`.", text)
        self.assertIn("| `upgrade_odd` |", text)


@unittest.skipUnless(os.environ.get("GK_ABILITIES_VDATA"), "GK_ABILITIES_VDATA not set")
class ExportTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        import source2
        path = Path(os.environ["GK_ABILITIES_VDATA"])
        cls.data = source2.KV3.parse(path.read_text(encoding="utf-8-sig"))
        game = source2.find_game()
        cls.names = game_art.item_tokens(game) if game else {}
        cls.lines = ia.audit(cls.data, cls.names)
        cls.offers = [n for n, v in cls.data.items() if ia.is_offer(v)]

    def test_every_offer_has_a_full_row(self):
        self.assertTrue(self.offers, "no Broker actives: has the format changed?")
        rows = [l for l in self.lines if l.startswith("| ") and l.count(" | ") == 8 and not l.startswith("| Item ")]
        self.assertEqual(len(rows), len(self.offers))
        if self.names:
            self.assertFalse([n for n in self.offers if not self.names.get(n)], "an offer has no shop label")

    def test_every_unregistered_number_is_reported(self):
        text = "\n".join(self.lines)
        for name in self.offers:
            v = self.data[name]
            reg = ia.registered(v)
            for key, p in ia._props(v).items():
                if ia._live(key, p) and key not in reg and not p.get("m_eProvidedPropertyType"):
                    self.assertIn(key.removeprefix("Ability") + " ", text, f"{name}.{key}")

    def test_every_modifier_is_listed(self):
        rows = [l for l in self.lines if l.count(" | ") == 6]
        for name in self.offers:
            count = sum(1 for _ in ia.modifiers(self.data[name]))
            label = self.names.get(name) or f"`{name}`"
            self.assertEqual(sum(1 for r in rows if r.startswith(f"| {label} | ") and "(no modifier)" not in r),
                             count, name)


if __name__ == "__main__":
    unittest.main()
