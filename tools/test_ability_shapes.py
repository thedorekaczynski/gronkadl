"""Offline checks for the ability reference. No game data is needed."""
from pathlib import Path
import re
from tempfile import TemporaryDirectory
import unittest

import ability_geometry as geometry
import ability_shapes as shapes


def sample(ident, **props):
    return {"id": ident, "props": {
        k: {"tiers": [v] * 4 if not isinstance(v, list) else v} for k, v in props.items()
    }}


class AbilityTests(unittest.TestCase):
    def test_all_kit_forms_have_distinct_stage_entries(self):
        kit = (shapes.study.ROOT / "game/kit.generated.h").read_text(encoding="utf-8")
        abilities = kit.split("constexpr Ability kAbilities[] = {", 1)[1].split("};", 1)[0]
        identifiers = re.findall(r'^\s*\{"([^"]+)",.*Aim::', abilities, re.M)
        self.assertTrue(identifiers)
        self.assertCountEqual(identifiers, shapes.STAGES.keys())
        for ident, (_, sequence, _, _) in shapes.STAGES.items():
            self.assertTrue(sequence, ident)
        self.assertEqual(shapes.STAGES["citadel_ability_lash_ultimate"][1].split(" | "),
                         ["Search", "Lock", "Lift", "Throw", "Impact"])

    def test_catalog_rejects_bad_rows(self):
        header = "id\tshape\tstages\tfocus\tnote\n"
        row = "sample\twave\tland | travel\tRadius Delay\tNote\n"
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / "bad.tsv"
            for text in [row, header + row * 2, header + row.replace(" | ", "|"),
                         header + row.replace("Delay", "Radius"), header + row.replace("\tNote", "")]:
                with self.subTest(text=text), self.assertRaises(ValueError):
                    path.write_text(text, encoding="utf-8")
                    shapes.load_stages(path)

    def test_tier_additions_and_stat_scaling_are_independent(self):
        row = {"m_mapAbilityProperties": {"Reach": {"m_strValue": "10m"},
                                         "Time": {"m_strValue": ".7"}},
               "m_vecAbilityUpgrades": [
                   {"m_vecPropertyUpgrades": [{"m_strPropertyName": "Time", "m_strBonus": "-0.2"}]},
                   {"m_vecPropertyUpgrades": [{"m_strPropertyName": "Reach", "m_strBonus": "3m"}]},
                   {"m_vecPropertyUpgrades": [{"m_strPropertyName": "Reach", "m_strBonus": "0.5",
                                              "m_eUpgradeType": "EAddToScale", "m_eScaleStatFilter": "ETechRange"}]},
               ]}
        props = shapes.properties(row)
        self.assertEqual(props["Reach"]["tiers"], ["10m", "10m", "13m", "13m"])
        self.assertEqual(props["Time"]["tiers"], ["0.7", "0.5", "0.5", "0.5"])
        self.assertEqual(props["Reach"]["changes"][-1]["stat"], "ETechRange")

    def test_unknown_values_stay_unknown(self):
        for kind, value in [("EAddToBase", "2"), ("EAddToBase", "3%"), ("EMultiplyBase", "2m"),
                            ("EAddToBase", ""), ("other", "3m")]:
            change = [{"tier": 2, "value": value, "kind": kind}]
            self.assertEqual(shapes.value_at("4m", change, 1), "4m")
            self.assertIsNone(shapes.value_at("4m", change, 2))
        for unknown in ("", "NaN", "1m/s", "a+b", "1.0x"):
            self.assertIsNone(shapes.value_at(unknown, [], 0))
        self.assertEqual(shapes.value_at("0", [], 2), "0")

    def test_timing_observations_are_paired(self):
        result = shapes.replays.slam_intervals()
        self.assertEqual(result["count"], 29)
        self.assertEqual([(d["n"], d["low"], d["mid"], d["high"]) for d in result["ranges"]],
                         [(23, 45, 59, 100), (22, 64, 64, 64), (21, 14, 41, 82)])

    def test_cone_edges_and_range_changes(self):
        row = sample("ability_unicorn_radiantblast", AbilityCastRange=["10m", "10m", "13m", "13m"],
                     TargetingConeAngle="70", ExtraSweepRadius="2m")
        for left in (-2, 2):
            self.assertTrue(geometry.inside(row, 8, left))
        self.assertFalse(geometry.inside(row, -6, 0))
        self.assertIsNone(geometry.inside(row, 5, 5))
        self.assertIsNone(geometry.inside(row, 11, 0))
        self.assertTrue(geometry.inside(row, 11, 0, 2))
        self.assertFalse(geometry.inside(row, 16, 0, 2))
        self.assertIsNone(geometry.inside(row, float("nan"), 0))

    def test_swept_path_includes_the_middle_and_has_an_end(self):
        row = sample("citadel_ability_shiv_dash", DashRange="12m", DashRadius="2.5m")
        self.assertTrue(geometry.inside(row, 6, -2))
        self.assertTrue(geometry.inside(row, 6, 2.5))
        self.assertFalse(geometry.inside(row, 6, 2.51))
        self.assertFalse(geometry.inside(row, 15, 0))
        self.assertFalse(geometry.inside(row, -6, 0))

    def test_diagram_dimensions_are_shared_with_the_reference(self):
        dash = sample("citadel_ability_shiv_dash", DashRange=["12m", "12m", "14m", None], DashRadius="2.5m")
        self.assertEqual(geometry.footprint(dash, 2), {"kind": "sweep", "reach": 14, "radius": 2.5})
        self.assertIsNone(geometry.footprint(dash, 3))
        cone = sample("ability_lash_flog", AbilityCastRange="20m", TargetingConeAngle=["40", "40", "40", "65"])
        self.assertEqual(geometry.footprint(cone, 3), {"kind": "cone", "reach": 20, "angle": 65, "sweep": 0})
        ring = sample("ability_bullet_flurry", RadiusMin="0.75m", Radius="16m")
        self.assertEqual(geometry.footprint(ring, 0), {"kind": "circle", "radius": 16, "inner": .75})
        self.assertIsNone(geometry.footprint(sample("ability_bullet_flurry", RadiusMin="2m", Radius="1m"), 0))

    def test_radial_limits_ignore_facing(self):
        for ident, key in geometry.RADIAL.items():
            with self.subTest(ident=ident):
                shape = sample(ident, **{key: "8m"})
                self.assertTrue(geometry.inside(shape, -8, 0, body=.4))
                self.assertFalse(geometry.inside(shape, 8, 2))
                self.assertIsNone(geometry.inside(shape, 8, 2, body=.4))
                self.assertFalse(geometry.inside(shape, 0, -8.5, body=.4))
        for x, y in [(6, 0), (0, 6), (-6, 0), (0, -6)]:
            self.assertTrue(geometry.inside(sample("citadel_ability_self_vacuum", VacuumRadius="7m"), x, y))
        row = sample("ability_bullet_flurry", RadiusMin="0.75m", Radius="16m")
        self.assertFalse(geometry.inside(row, .5, 0))
        self.assertTrue(geometry.inside(row, -16, 0))
        self.assertFalse(geometry.inside(row, 0, 17))
        self.assertIsNone(geometry.inside(sample("citadel_ability_self_vacuum", VacuumRadius="12"), 2, 0))
        self.assertIsNone(geometry.inside(sample("unmapped"), 0, 0))

    def test_caster_area_does_not_follow_the_targeting_ui(self):
        for ident, more, delay in [("ability_intimidate", 1, ".2"), ("synth_affliction", 4, ".6")]:
            data = {
                "m_eAbilityTargetingLocation": "CITADEL_ABILITY_TARGETING_LOCATION_NONE",
                "m_nAbilityTargetTypes": "CITADEL_UNIT_TARGET_ALL_ENEMY",
                "m_mapAbilityProperties": {"Radius": {"m_strValue": "9m"},
                                           "AbilityCastDelay": {"m_strValue": delay}},
                "m_vecAbilityUpgrades": [{}, {"m_vecPropertyUpgrades": [
                    {"m_strPropertyName": "Radius", "m_strBonus": f"{more}m"}]}],
            }
            row = shapes.threats.row({"id": ident}, data)
            self.assertEqual(row["delivery"], "Around")
            self.assertAlmostEqual(row["delay"], float(delay))
            profile = {"id": ident, "props": shapes.properties(data)}
            self.assertTrue(geometry.inside(profile, -9, 0))
            self.assertFalse(geometry.inside(profile, 0, 9 + more, tier=1))
            self.assertTrue(geometry.inside(profile, 0, 9 + more, tier=2))
            self.assertFalse(geometry.inside(profile, 9.1 + more, 0, tier=3))
            # An untargeted directional attack can also have a radius.
            other = shapes.threats.row({"id": "ability_lash_flog"}, data)
            self.assertEqual(other["delivery"], "Aimed")

    def test_movement_item_with_an_enemy_mask_can_still_be_self_only(self):
        item = {"m_eAbilityType": "EAbilityType_Item",
                "m_eAbilityActivation": "CITADEL_ABILITY_ACTIVATION_INSTANT_CAST",
                "m_eAbilityTargetingLocation": "CITADEL_ABILITY_TARGETING_LOCATION_SELF",
                "m_nAbilityTargetTypes": "CITADEL_UNIT_TARGET_ALL_ENEMY",
                "m_AbilityBehaviorsBits": "CITADEL_ABILITY_BEHAVIOR_NO_TARGET | CITADEL_ABILITY_BEHAVIOR_MOVEMENT",
                "m_mapAbilityProperties": {"SlamDownRadius": {"m_strValue": "10m"},
                                           "SlowDuration": {"m_strValue": "2.5"}}}
        leap = shapes.threats.row({"id": "upgrade_rocket_booster"}, item)
        self.assertTrue(leap["item"] and leap["movement"])
        self.assertEqual(leap["delivery"], "None")
        self.assertEqual(shapes.threats.row({"id": "other_movement"}, item)["delivery"], "Around")

    def test_item_reference_uses_the_same_movement_classification_as_the_grid(self):
        data = {ident: {"m_mapAbilityProperties": {k: {"m_strValue": "1"} for k in fields.split()}}
                for ident, (_, _, fields) in shapes.ITEMS.items()}
        for ident in ("upgrade_rocket_booster", "upgrade_magic_carpet", "upgrade_warp_stone", "upgrade_phantom_strike"):
            data[ident]["m_AbilityBehaviorsBits"] = "CITADEL_ABILITY_BEHAVIOR_MOVEMENT"
        leap = data["upgrade_rocket_booster"]
        leap["m_nAbilityTargetTypes"] = "CITADEL_UNIT_TARGET_ALL_ENEMY"
        leap["m_mapAbilityProperties"]["SlamDownRadius"] = {"m_strValue": "10m"}
        data["upgrade_phantom_strike"]["m_nAbilityTargetTypes"] = "CITADEL_UNIT_TARGET_HERO_ENEMY"
        items = {i["name"]: i for i in shapes.item_records(data)}
        for name in ("Majestic Leap", "Magic Carpet", "Warp Stone"):
            self.assertEqual(items[name]["movementTarget"], "Self only")
        self.assertEqual(items["Phantom Strike"]["movementTarget"], "Affects an enemy")
        self.assertIsNone(items["Counterspell"]["movementTarget"])
        self.assertEqual(set(items["Majestic Leap"]["props"]),
                         {"CombatBarrier", "BarrierDuration", "InterruptCooldown", "AbilityCooldown"})

    def test_circle_crossings_require_the_right_caster_delay_and_all_orientations(self):
        rows = [sample("ability_intimidate", AbilityCastDelay="0.2", Radius="9m"),
                sample("synth_affliction", AbilityCastDelay="0.6", Radius="9m")]
        header = "ability,facing_step,start_m,speed_mps,delay_s,contact_s\n"
        lines = []
        for i in range(16):
            lines.extend([f"ability_intimidate,{i},7.9,4,0.2,0.2\n", f"ability_intimidate,{i},10.9,-4,0.2,\n",
                          f"synth_affliction,{i},7.9,4,0.6,\n", f"synth_affliction,{i},10.9,-4,0.6,0.6\n"])
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / "circles.csv"
            path.write_text(header + "".join(lines), encoding="utf-8")
            geometry.crossings(rows, path)
            self.assertEqual([p["end"] for p in rows[0]["crossings"]["paths"]], [8.7, 10.1])
            self.assertEqual([p["hit"] for p in rows[1]["crossings"]["paths"]], [False, True])
            for last in ["", lines[0], lines[-1].replace("0.6,0.6", "0.6,"),
                         lines[-1].replace("0.6,0.6", "0.6,0.2"), lines[-1].replace("0.6,0.6", "nan,0.6"),
                         lines[-1].replace("0.6,0.6", "0.2,0.2"), lines[-1].replace("10.9", "7.9")]:
                with self.subTest(last=last), self.assertRaises(ValueError):
                    path.write_text(header + "".join(lines[:-1]) + last, encoding="utf-8")
                    geometry.crossings(rows, path)

    def test_incomplete_or_duplicate_traces_are_rejected(self):
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / "geometry.csv"
            header = "ability,forward_m,left_m,body_radius_m,model_contact\n"
            rows = [sample("citadel_ability_self_vacuum", VacuumRadius="7m")]
            lines = "".join(f"citadel_ability_self_vacuum,{x},{y},0.4,1\n" for x, y in reversed(geometry.GRID))
            for content in [lines + lines, lines.replace(",1\n", ",bad\n"), "other,2,0,0.4,0\n",
                            lines.replace(",0.4,", ",0.5,", 1), lines.replace(",0.4,", ",nan,"),
                            lines.replace(",8,-2,", ",8,-3,"),
                            "citadel_ability_self_vacuum,2,0,0.4,1\n"]:
                path.write_text(header + content, encoding="utf-8")
                with self.assertRaises(ValueError):
                    geometry.attach(rows, Path(tmp))
            path.write_text(header + lines, encoding="utf-8")
            geometry.attach(rows, Path(tmp))
            self.assertEqual(len(rows[0]["probes"]), 12)
            self.assertEqual([(p["x"], p["y"]) for p in rows[0]["probes"]], list(geometry.GRID))
            self.assertEqual(rows[0]["footprints"][0]["radius"], 7)
            self.assertFalse(rows[0]["probes"][-1]["reference"][0])


if __name__ == "__main__":
    unittest.main()
