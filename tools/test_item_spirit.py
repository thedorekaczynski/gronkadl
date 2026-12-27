"""Checks for the holiday item audit. Run with python tools/test_item_spirit.py.

The fixtures are the shapes the game's data uses, written small: an item is a
block with m_eChristmasBrokerTier, a stat is a property with a provided value
type, and what carries the stat is the modifier that registers it by name.
"""
import unittest

import item_spirit as audit


def prop(value, **extra):
    """One m_mapAbilityProperties entry."""
    return dict(m_strValue=str(value), **extra)


def stat(value, kind, conditional=False, **extra):
    """A property that provides a modifier value."""
    flags = audit.CONDITIONAL if conditional else ""
    return prop(value, m_eProvidedPropertyType=kind, m_eStatsUsageFlags=flags, **extra)


def modifier(name, *registers, **extra):
    return dict(_class=name, _my_subclass_name=name,
                m_vecAutoRegisterModifierValueFromAbilityPropertyName=list(registers), **extra)


def item(tier="EModTier_2", properties=None, **extra):
    block = {"m_eAbilityType": "EAbilityType_Item", audit.BROKER_TIER: tier,
             "m_eItemSlotType": "EItemSlotType_Tech",
             "m_eAbilityActivation": "CITADEL_ABILITY_ACTIVATION_PASSIVE",
             "m_mapAbilityProperties": properties or {}}
    block.update(extra)
    return block


SPIRIT = "MODIFIER_VALUE_TECH_POWER"
RESIST = "MODIFIER_VALUE_BULLET_ARMOR_DAMAGE_RESIST"


class SelectionTests(unittest.TestCase):
    def test_only_items_with_a_holiday_tier_are_picked_up(self):
        data = {
            "upgrade_holly": item(),
            "upgrade_plain": {"m_eAbilityType": "EAbilityType_Item", "m_mapAbilityProperties": {}},
            "citadel_ability_shot": {"m_eAbilityType": "EAbilityType_Ultimate",
                                     audit.BROKER_TIER: "EModTier_2"},
            "not_a_block": "text",
        }
        self.assertEqual(list(audit.holiday_items(data)), ["upgrade_holly"])

    def test_template_zeroes_and_unused_defaults_are_not_the_item_s_own_numbers(self):
        block = item(properties={
            "TechPower": stat(0, SPIRIT),
            "AbilityUnitTargetLimit": prop(1),
            "ChannelMoveSpeed": prop(-1),
            "AbilityCooldownBetweenCharge": prop(-1.0),
            "BonusHealth": stat(175, "MODIFIER_VALUE_HEALTH_MAX"),
            "Radius": prop("15m"),
        })
        self.assertEqual(sorted(audit.own_properties(block)), ["BonusHealth", "Radius"])

    def test_a_number_keeps_its_unit_but_reads_as_a_number(self):
        self.assertEqual(audit.number("17.5m"), 17.5)
        self.assertEqual(audit.number("25%"), 25.0)
        self.assertEqual(audit.number("-30"), -30.0)
        self.assertIsNone(audit.number("resource_name:"))
        self.assertIsNone(audit.number(None))


class TimingTests(unittest.TestCase):
    """Which thing carries a stat, and never both at once."""

    def facts(self, block):
        return audit.item_facts("upgrade_test", block, "Test Item")

    def test_an_intrinsic_modifier_carries_its_stat_while_the_item_is_held(self):
        block = item(properties={"BulletResist": stat(8, RESIST)},
                     m_AutoIntrinsicModifiers=[modifier("modifier_intrinsic_base", "BulletResist")])
        carried = self.facts(block)["stats"]
        self.assertEqual([(s["property"], s["when"], s["carrier"]) for s in carried],
                         [("BulletResist", "always", "intrinsic")])

    def test_a_stat_registered_elsewhere_is_reported_under_that_modifier_only(self):
        block = item(properties={"BulletResist": stat(70, RESIST, conditional=True)},
                     m_FrozenAlliedStructureModifier=modifier("modifier_frozen", "BulletResist"))
        carried = self.facts(block)["stats"]
        self.assertEqual([(s["when"], s["carrier"]) for s in carried],
                         [("conditional", "m_FrozenAlliedStructureModifier")])

    def test_the_same_stat_is_never_counted_on_both_sides(self):
        """A resist a carrier modifier registers is not also a stat on the hero."""
        block = item(properties={"BonusHealth": stat(100, "MODIFIER_VALUE_HEALTH_MAX"),
                                 "BulletResist": stat(70, RESIST, conditional=True)},
                     m_AutoIntrinsicModifiers=[modifier("modifier_intrinsic_base", "BonusHealth")],
                     m_FrozenAlliedStructureModifier=modifier("modifier_frozen", "BulletResist"))
        facts = self.facts(block)
        held = [s["property"] for s in facts["stats"] if s["when"] == "always"]
        carried = [s["property"] for s in facts["stats"] if s["when"] == "conditional"]
        self.assertEqual(held, ["BonusHealth"])
        self.assertEqual(carried, ["BulletResist"])
        self.assertEqual(len(facts["stats"]), 2)

    def test_a_nested_modifier_inside_the_intrinsic_list_is_not_held(self):
        block = item(properties={"SlowPercent": stat(30, "MODIFIER_VALUE_MOVEMENT_SPEED_SLOW_PERCENT",
                                                    conditional=True)},
                     m_AutoIntrinsicModifiers=[dict(_class="modifier_rounds",
                                                    m_SlowModifier=modifier("modifier_slow", "SlowPercent"))])
        carried = self.facts(block)["stats"]
        self.assertEqual([(s["when"], s["carrier"]) for s in carried],
                         [("conditional", "intrinsic/m_SlowModifier")])

    def test_a_disagreement_between_the_two_signals_is_printed_not_resolved(self):
        block = item(properties={"BulletResist": stat(8, RESIST, conditional=True)},
                     m_AutoIntrinsicModifiers=[modifier("modifier_intrinsic_base", "BulletResist")])
        facts = self.facts(block)
        self.assertEqual(facts["stats"][0]["when"], "unclear")
        self.assertEqual(len(facts["conflicts"]), 1)
        self.assertIn("BulletResist", facts["conflicts"][0])

    def test_a_stat_no_modifier_in_the_block_registers_says_so(self):
        block = item(properties={"SpiritPower": stat(20, SPIRIT, conditional=True)})
        facts = self.facts(block)
        self.assertEqual(facts["stats"][0]["carrier"], audit.NO_CARRIER)
        self.assertEqual(facts["stats"][0]["when"], "conditional")

    def test_an_apply_filter_is_kept_beside_the_timing_rather_than_hidden_in_it(self):
        block = item(properties={"TechPowerPerWeaponDamage":
                                 stat(1, "MODIFIER_VALUE_TECH_POWER_PER_WEAPON_DAMAGE",
                                      m_eApplyFilter="EApplyFilter_OnlyIfImbued")},
                     m_AutoIntrinsicModifiers=[modifier("modifier_proc", "TechPowerPerWeaponDamage")])
        carried = self.facts(block)["stats"][0]
        self.assertEqual(carried["when"], "always")
        self.assertEqual(carried["gate"], "OnlyIfImbued")


class MagnitudeTests(unittest.TestCase):
    def test_a_spirit_scaled_magnitude_keeps_its_base_and_its_per_point_scale(self):
        block = item(properties={"Damage": prop(120, m_strCSSClass="tech_damage",
                                                m_subclassScaleFunction=dict(
                                                    _class="scale_function_tech_damage",
                                                    m_eSpecificStatScaleType="ETechPower",
                                                    m_flStatScale="0.9"))})
        scaled = audit.item_facts("upgrade_box", block)["scaled"]
        self.assertEqual([(s["property"], s["base"], s["scale"]) for s in scaled],
                         [("Damage", "120", 0.9)])

    def test_a_range_that_scales_with_an_ability_stat_is_not_a_spirit_magnitude(self):
        block = item(properties={"AbilityCastRange": prop("40m", m_subclassScaleFunction=dict(
            _class="scale_function_single_stat", m_eSpecificStatScaleType="ETechRange"))})
        self.assertEqual(audit.item_facts("upgrade_drop", block)["scaled"], [])

    def test_a_damage_number_with_no_type_is_marked_as_one_the_code_reads(self):
        block = item(properties={"ProcDamage": prop(200, m_strCSSClass="tech_damage")})
        hits = audit.item_facts("upgrade_sweater", block)["damage"]
        self.assertEqual(hits[0]["property"], "ProcDamage")
        self.assertIn("untyped", hits[0]["typed"])

    def test_the_tooltip_area_says_which_part_of_the_item_spends_a_number(self):
        block = item(properties={"ProcDamage": prop(200, m_strCSSClass="tech_damage"),
                                 "BonusHealth": stat(175, "MODIFIER_VALUE_HEALTH_MAX")},
                     m_AutoIntrinsicModifiers=[modifier("modifier_intrinsic_base", "BonusHealth")],
                     m_vecTooltipSectionInfo=[
                         {"m_eAbilitySectionType": "EArea_Innate",
                          "m_vecSectionAttributes": [{"m_vecAbilityProperties": ["BonusHealth"]}]},
                         {"m_eAbilitySectionType": "EArea_Passive",
                          "m_vecSectionAttributes": [
                              {"m_vecImportantAbilityProperties": [
                                  {"m_strImportantProperty": "ProcDamage"}]}]}])
        facts = audit.item_facts("upgrade_sweater", block)
        self.assertEqual(facts["damage"][0]["area"], "Passive")
        self.assertEqual(facts["stats"][0]["area"], "Innate")


class ProcAndStateTests(unittest.TestCase):
    def test_a_proc_reports_its_damage_filter_targets_and_shot_rules(self):
        block = item(m_AutoIntrinsicModifiers=[modifier(
            "modifier_proc", "TechPowerPerWeaponDamage",
            m_vecProcDamageTypes=["CITADEL_DAMAGETYPE_ABILITY", "CITADEL_DAMAGETYPE_MELEE"],
            m_nAbilityTargetTypes="CITADEL_UNIT_TARGET_ALL_ENEMY",
            m_bCanProcByOtherObjects="true", m_bRollOnceForAllBulletsInAShot="false")])
        procs = audit.item_facts("upgrade_nut", block)["procs"]
        self.assertEqual(len(procs), 1)
        self.assertEqual(procs[0]["damage_types"], ["ABILITY", "MELEE"])
        self.assertEqual(procs[0]["targets"], ["ALL_ENEMY"])
        self.assertEqual(procs[0]["flags"], ["m_bCanProcByOtherObjects"])
        self.assertEqual(procs[0]["registers"], ["TechPowerPerWeaponDamage"])

    def test_immunity_states_are_split_from_the_rest_of_the_mask(self):
        block = item(m_HiddenModifier=dict(
            _class="modifier_hidden",
            m_nEnabledStateMask="MODIFIER_STATE_INVULNERABLE | MODIFIER_STATE_KNOCKDOWN_IMMUNE "
                                "| MODIFIER_STATE_SHOOTING_DISABLED",
            m_nAttributes="MODIFIER_ATTRIBUTE_CANNOT_BE_PURGED",
            m_eDebuffType="MODIFIER_DEBUFF_NO"))
        states = audit.item_facts("upgrade_snowman", block)["states"]
        self.assertEqual(states[0]["states"], ["INVULNERABLE", "KNOCKDOWN_IMMUNE"])
        self.assertEqual(states[0]["others"], ["SHOOTING_DISABLED"])
        self.assertEqual(states[0]["attributes"], ["CANNOT_BE_PURGED"])
        self.assertEqual(states[0]["debuff"], "NO")

    def test_a_mask_with_no_immunity_in_it_is_left_out(self):
        block = item(m_SlowModifier=dict(_class="modifier_slow",
                                         m_nEnabledStateMask="MODIFIER_STATE_SLOWED"))
        self.assertEqual(audit.item_facts("upgrade_ball", block)["states"], [])

    def test_the_offer_gates_and_hero_gates_are_read_from_the_item(self):
        block = item(m_bChristmasBrokerDisabledInStreetBrawl="true",
                     m_bChristmasBrokerOfferedToOnePlayerPerTeam="true",
                     m_flChristmasBrokerOfferWeight="0.2",
                     m_vecDisabledOnHeroes=["hero_necro"])
        facts = audit.item_facts("upgrade_day", block)
        self.assertEqual(facts["gates"],
                         ["not offered in Street Brawl", "one player per team"])
        self.assertEqual(facts["offer_weight"], 0.2)
        self.assertEqual(facts["disabled_on"], ["hero_necro"])


class UltimateTests(unittest.TestCase):
    """Vindicta's ultimate is found through the game's own animation source name."""

    def data(self):
        return {
            "citadel_ability_hornet_snipe": {
                "m_eAbilityType": "EAbilityType_Ultimate",
                "m_strAG2SourceName": "vindicta_ability_assassinate",
                "m_mapAbilityProperties": {
                    "Damage": prop(90, m_bIsAbilityDamageProperty="true",
                                   m_subclassScaleFunction=dict(
                                       _class="scale_function_tech_damage",
                                       m_eSpecificStatScaleType="ETechPower",
                                       m_flStatScale="0.93")),
                    "WeaponDamageBonusPerKill": stat(
                        6, "MODIFIER_VALUE_WEAPON_DAMAGE_INCREASE"),
                    "TechPower": stat(0, SPIRIT),
                }},
            "citadel_ability_hornet_leap": {
                "m_eAbilityType": "EAbilityType_Signature",
                "m_strAG2SourceName": "vindicta_ability_flight",
                "m_mapAbilityProperties": {}},
        }

    def test_the_ultimate_is_found_by_its_source_name_not_by_a_written_down_key(self):
        name, block = audit.hero_ultimate(self.data(), "vindicta")
        self.assertEqual(name, "citadel_ability_hornet_snipe")
        self.assertEqual(block["m_eAbilityType"], "EAbilityType_Ultimate")

    def test_a_hero_the_data_has_no_ultimate_for_stays_unknown(self):
        self.assertEqual(audit.hero_ultimate(self.data(), "nobody"), (None, None))
        self.assertIsNone(audit.ultimate_facts(self.data(), "nobody")["name"])

    def test_spirit_scaled_damage_is_split_from_the_ability_s_own_weapon_stat(self):
        facts = audit.ultimate_facts(self.data(), "vindicta")
        self.assertEqual([(h["property"], h["base"], h["scale"], h["ability_damage"])
                          for h in facts["spirit_scaled"]], [("Damage", "90", 0.93, True)])
        self.assertEqual([(s["property"], s["kind"]) for s in facts["separate"]],
                         [("WeaponDamageBonusPerKill", "MODIFIER_VALUE_WEAPON_DAMAGE_INCREASE")])


class SectionTests(unittest.TestCase):
    def section(self, data, names=None):
        return "\n".join(audit.audit(data, names or {}))

    def test_an_empty_data_set_says_so_and_invents_nothing(self):
        text = self.section({})
        self.assertIn(audit.BROKER_TIER, text)
        self.assertNotIn("| Item |", text)

    def test_the_section_names_the_shop_label_and_the_carrier_of_each_stat(self):
        data = {"upgrade_sugar_cookie": item(properties={
            "BonusSpirit": stat(30, SPIRIT, conditional=True),
            "TechPowerReduction": stat(-30, SPIRIT, conditional=True)},
            m_RushModifier=dict(_class="modifier_rush",
                                m_vecAutoRegisterModifierValueFromAbilityPropertyName=["BonusSpirit"],
                                m_CrashModifier=modifier("modifier_crash", "TechPowerReduction")))}
        text = self.section(data, {"upgrade_sugar_cookie": "Sugar Cookie"})
        self.assertIn("| Sugar Cookie | BonusSpirit | +30 | conditional | m_RushModifier |", text)
        self.assertIn("m_RushModifier/m_CrashModifier", text)
        self.assertIn("-30", text)
        self.assertNotIn("upgrade_sugar_cookie", text)

    def test_an_item_with_no_shop_label_falls_back_to_its_internal_name(self):
        data = {"upgrade_holly": item(properties={"TechPower": stat(10, SPIRIT)},
                                      m_AutoIntrinsicModifiers=[
                                          modifier("modifier_intrinsic_base", "TechPower")])}
        self.assertIn("| upgrade_holly | TechPower | +10 | always | intrinsic |", self.section(data))

    def test_the_imbue_behaviour_and_what_it_cannot_imbue_are_both_reported(self):
        data = {"upgrade_present": item(
            m_TargetAbilityEffectsToApply="CITADEL_TARGET_ABILITY_BEHAVIOR_IMBUE_ACTIVE_NON_ULT",
            m_vecAbilitiesExcludedFromImbue=["ability_fencer_riposte"])}
        text = self.section(data)
        self.assertIn("IMBUE_ACTIVE_NON_ULT", text)
        self.assertIn("ability_fencer_riposte", text)

    def test_the_section_holds_no_em_dash_and_every_table_row_is_closed(self):
        data = {"upgrade_holly": item(properties={"TechPower": stat(10, SPIRIT)},
                                      m_AutoIntrinsicModifiers=[
                                          modifier("modifier_intrinsic_base", "TechPower")])}
        for line in audit.audit(data, {}):
            self.assertNotIn("\u2014", line)
            if line.startswith("|"):
                self.assertTrue(line.endswith("|"), line)

    def test_a_stat_with_no_named_carrier_is_listed_under_what_is_unsettled(self):
        data = {"upgrade_toy": item(properties={"SpiritPower": stat(20, SPIRIT, conditional=True)})}
        text = self.section(data, {"upgrade_toy": "Wind-Up Toy"})
        self.assertIn("### What this data does not settle", text)
        self.assertIn("Wind-Up Toy lists SpiritPower without a modifier registration", text)

    def test_related_gift_does_not_grant_its_stats_to_the_original_owner(self):
        gift = item(properties={"BonusSpirit": stat(2, SPIRIT, conditional=True)},
                    m_BuffModifier=modifier("modifier_gift", "BonusSpirit"))
        del gift[audit.BROKER_TIER]
        data = {"trade": item(m_GiftItem="gift"), "gift": gift, "unrelated": dict(gift)}
        text = self.section(data, {"trade": "Trade", "gift": "Trade"})
        self.assertIn("Broker definitions (1) and linked items (1)", text)
        self.assertIn("| Trade (`gift`) | BonusSpirit | +2 | conditional | m_BuffModifier |", text)
        self.assertNotIn("| Trade | BonusSpirit |", text)
        self.assertNotIn("unrelated", text)

    def test_shop_only_scaling_and_ammo_are_not_damage_events(self):
        bonus = item(properties={"SpiritPowerPerLevel": prop(3, m_strCSSClass="tech_damage"),
                                 "Ammo": prop(40, m_strCSSClass="bullet_damage"),
                                 "MaxStacks": prop(24)})
        self.assertFalse(audit.item_facts("bonus", bonus)["damage"])
        text = self.section({"bonus": bonus}, {"bonus_desc": "Up to {s:MaxStacks} doors."})
        self.assertIn("SpiritPowerPerLevel 3, MaxStacks 24 | Up to 24 doors.", text)

    def test_zero_base_and_disabled_scaling_are_distinct(self):
        factor = {"m_eSpecificStatScaleType": "EHeavyMeleeDamage", "m_flStatScale": "1.5"}
        melee = prop(0, m_bIsAbilityDamageProperty="true", m_subclassScaleFunction=factor)
        disabled = prop(50, m_bIsAbilityDamageProperty="true", m_subclassScaleFunction={
            "m_eSpecificStatScaleType": "ETechPower", "m_flStatScale": "3", "m_bFunctionDisabled": "true"})
        text = self.section({"hook": item(properties={"Melee": melee, "Damage": disabled})})
        self.assertIn("0 + 1.5 per EHeavyMeleeDamage", text)
        self.assertNotIn("per Spirit", text)

    def test_unknown_immunity_has_no_assumed_mask(self):
        text = self.section({"freeze": item(m_ImmunityModifier=modifier("modifier_base"))})
        self.assertIn("without a state mask", text)
        self.assertNotIn("INVULNERABLE", text)

    def test_an_excluded_ultimate_is_not_listed_as_eligible(self):
        data = UltimateTests().data()
        name, _ = audit.hero_ultimate(data, "vindicta")
        data["gem"] = item(m_TargetAbilityEffectsToApply="CITADEL_TARGET_ABILITY_BEHAVIOR_IMBUE_ACTIVE",
                           m_vecAbilitiesExcludedFromImbue=[name])
        text = self.section(data, {"gem": "Gem"})
        self.assertIn("Gem excludes this ultimate", text)
        self.assertNotIn("Gem allows active abilities", text)

    def test_multiple_registrations_are_reported_as_unresolved(self):
        both = item(properties={"TechPower": stat(10, SPIRIT)},
                    m_AutoIntrinsicModifiers=[modifier("modifier_base", "TechPower")],
                    m_BuffModifier=modifier("modifier_other", "TechPower"))
        facts = audit.item_facts("both", both)
        self.assertEqual([s["when"] for s in facts["stats"]], ["unclear"])
        self.assertIn("multiple sites", facts["conflicts"][0])


if __name__ == "__main__":
    unittest.main(verbosity=2)
