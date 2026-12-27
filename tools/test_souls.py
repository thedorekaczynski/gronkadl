"""tools/souls.py's string and lea search and the table's text, on made-up bytes."""
import struct
import unittest

import souls


class Search(unittest.TestCase):
    def test_whole_strings_only(self):
        data = b"\0xparticles/a.vpcf\0particles/a.vpcf\0"
        self.assertEqual(souls.string_at(data, "particles/a.vpcf"), data.index(b"\0particles/a.vpcf") + 1)
        self.assertEqual(souls.string_at(data, "particles/b.vpcf"), -1)

    def test_rip_relative_leas(self):
        # lea rdx, [rip+d] at 0x10 and lea r8, [rip+d] at 0x20, both to 0x80; a lea elsewhere at 0x30.
        data = bytearray(0x100)
        for at, prefix, target in ((0x10, b"\x48\x8D\x15", 0x80), (0x20, b"\x4C\x8D\x05", 0x80), (0x30, b"\x48\x8D\x0D", 0x90)):
            data[at:at + 3] = prefix
            struct.pack_into("<i", data, at + 3, target - (at + 7))
        self.assertEqual(souls.leas_to(bytes(data), (0, 0x60), 0x80), [0x10, 0x20])


class Table(unittest.TestCase):
    def test_text(self):
        text = souls.table({"range": (0.0, 2000.0, 1.0, 5.0), "drop_min": 50, "drop_per_minute": 5, "bag_radius": 7.0})
        self.assertIn("kPileLo = 0.0f, kPileHi = 2000.0f;", text)
        self.assertIn("kPointLo = 1.0f, kPointHi = 5.0f;", text)
        self.assertIn("kDropMin = 50, kDropPerMinute = 5;", text)
        self.assertIn("kBagRadius = 7.0f;", text)
        self.assertIn(f'"{souls.CARRY}"', text)
        self.assertTrue(text.endswith("\n"))


if __name__ == "__main__":
    unittest.main()
