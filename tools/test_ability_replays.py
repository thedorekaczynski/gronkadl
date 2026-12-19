"""Timing, motion and report contracts using only local data and fixtures."""
import math
from itertools import product
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

import ability_replays as replay


class ReplayTests(unittest.TestCase):
    def test_missing_cues_are_not_misses(self):
        info = replay.slam_intervals()
        self.assertEqual((info["misses"], info["unknown"]), (5, 1))
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / "casts.csv"
            source = (replay.FIXTURES / "death_slam.csv").read_text(encoding="utf-8")
            for row in ["-1,121,157,159,-1,3,3", "57,121,157,159,80,3,3", "57,-1,157,159,-1,3,3",
                        "57,121,157,99,-1,3,3", "-2,-1,-1,-1,-1,0,0", "57,121,157"]:
                with self.subTest(row=row), self.assertRaises(ValueError):
                    path.write_text(source.replace("57,121,157,159,-1,3,3", row), encoding="utf-8")
                    replay.slam_intervals(path)

    def test_shot_groups_are_not_use_counts(self):
        data = replay.releases()
        light = data["ability_unicorn_radiantblast"]
        self.assertEqual((light["n"], light["bullets"]), (465, 465 * 16))
        self.assertGreater(light["maximum"], light["minimum"])
        self.assertEqual(light["separation"], [39.579, 87.362])
        wonder = data["ability_unicorn_dazzlingorb"]
        self.assertEqual((wonder["n"], wonder["instant"], wonder["mid"], wonder["high"]), (63, 23, 8, 883))
        knife = data["citadel_ability_shiv_dagger"]
        self.assertEqual((knife["instant"], knife["extra"]), (282, 8))
        self.assertEqual((data["ability_sleep_dagger"]["instant"],
                          data["citadel_ability_chrono_swap"]["instant"]), (237, 60))

    def test_contradictory_release_observations(self):
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / "events.csv"
            source = (replay.FIXTURES / "ability_releases.csv").read_text(encoding="utf-8")
            for row in ["1,0,1,10,20,,", "-2,1,1,10,20,,", "1,1,1,20,10,,", "1,1,2,10,20,,",
                        "1,1,1,nan,20,,", "1,1,2,10,20,0,200", "0,1,1,10,20,,"]:
                with self.subTest(row=row), self.assertRaises(ValueError):
                    path.write_text(source + "ability_sleep_dagger," + row + "\n", encoding="utf-8")
                    replay.releases(path)

    def test_clock_grid_requires_complete_matching_contacts(self):
        header = "lead_ticks,in_flight,receipt_age_ticks,expected_seconds,observed_seconds,contact\n"
        lines = []
        for lead, flight, age in product((0, 2, 7, 12), (1, 7, 16), range(53)):
            time = .487 - (lead + age + 1) / 64
            passed = time < -.026
            observed = "" if passed else str(max(time, 0))
            lines.append(f"{lead},{flight},{age},{time},{observed},{int(not passed)}\n")
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / "clock.csv"
            path.write_text(header + "".join(lines), encoding="utf-8")
            self.assertEqual(replay.contacts(path), {"count": 636, "hits": 321, "passed": 315})
            for bad in [lines[1:], lines * 2, ["0,1,0,0.471375,nan,1\n"] + lines[1:]]:
                path.write_text(header + "".join(bad), encoding="utf-8")
                with self.assertRaises(ValueError):
                    replay.contacts(path)

    def test_motion_requires_current_source_values_and_finite_errors(self):
        header = ("ability,motion,change_tick,observation_age_ticks,release_time_s,flight_speed,"
                  "plane_time_s,forecast_y,actual_y,error_units\n")
        inputs = {ident: {"m_mapAbilityProperties": {"AbilityCastDelay": {"m_strValue": "0.25"}},
                          "m_mapWeaponInfos": {"primary": {"m_flBulletSpeed": 2800}}}
                  for ident in replay.FLIGHTS}
        lines = [f"{ident},{mode},{dt},{age},0.25,2800,0.5,10,7,3\n"
                 for ident, mode, dt, age in product(replay.FLIGHTS, replay.MOTIONS, replay.OFFSETS, replay.AGES)]
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / "motion.csv"
            path.write_text(header + "".join(lines), encoding="utf-8")
            data = replay.movement(path, inputs)
            self.assertEqual(sum(row["n"] for a in data.values() for row in a), 840)
            for bad in [lines[1:], lines * 2, [lines[0].replace("2800", "1400")] + lines[1:],
                        [lines[0].replace(",7,", ",8,")] + lines[1:],
                        [lines[0].replace(",10,", ",inf,")] + lines[1:]]:
                path.write_text(header + "".join(bad), encoding="utf-8")
                with self.assertRaises(ValueError):
                    replay.movement(path, inputs)
            inputs[replay.FLIGHTS[0]]["m_mapWeaponInfos"]["primary"]["m_flBulletSpeed"] = math.nan
            with self.assertRaises(ValueError):
                replay.movement(path, inputs)


if __name__ == "__main__":
    unittest.main()
