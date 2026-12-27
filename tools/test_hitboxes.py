"""The head hitbox pick and the table's text, on a small made-up model print."""
import unittest

import hitboxes

# Two MDAT blocks as `-b MDAT` prints them: only the first one counts.
MDAT = """\tResource Type: Model
{
\tm_hitboxsets =
\t[
\t\t{
\t\t\tkey = "default"
\t\t\tvalue =
\t\t\t{
\t\t\t\tm_name = "default"
\t\t\t\tm_HitBoxes =
\t\t\t\t[
\t\t\t\t\t{
\t\t\t\t\t\tm_name = "head_small"
\t\t\t\t\t\tm_sBoneName = "head"
\t\t\t\t\t\tm_vMinBounds = [ 0.0, 0.5, 0.0 ]
\t\t\t\t\t\tm_vMaxBounds = [ 3.0, 0.5, 0.0 ]
\t\t\t\t\t\tm_flShapeRadius = 5.0
\t\t\t\t\t\tm_nGroupId = 1
\t\t\t\t\t\tm_nShapeType = 2
\t\t\t\t\t\tm_bTranslationOnly = false
\t\t\t\t\t},
\t\t\t\t\t{
\t\t\t\t\t\tm_name = "chest"
\t\t\t\t\t\tm_sBoneName = "spine_2"
\t\t\t\t\t\tm_vMinBounds = [ 0.0, 0.0, 0.0 ]
\t\t\t\t\t\tm_vMaxBounds = [ 8.0, 0.0, 0.0 ]
\t\t\t\t\t\tm_flShapeRadius = 12.0
\t\t\t\t\t\tm_nGroupId = 2
\t\t\t\t\t\tm_nShapeType = 2
\t\t\t\t\t\tm_bTranslationOnly = false
\t\t\t\t\t},
\t\t\t\t\t{
\t\t\t\t\t\tm_name = "hat"
\t\t\t\t\t\tm_sBoneName = "head"
\t\t\t\t\t\tm_vMinBounds = [ 3.0, -12.0, -12.0 ]
\t\t\t\t\t\tm_vMaxBounds = [ 10.0, 12.0, 12.0 ]
\t\t\t\t\t\tm_flShapeRadius = 0.0
\t\t\t\t\t\tm_nGroupId = 1
\t\t\t\t\t\tm_nShapeType = 0
\t\t\t\t\t\tm_bTranslationOnly = false
\t\t\t\t\t},
\t\t\t\t\t{
\t\t\t\t\t\tm_name = "skull"
\t\t\t\t\t\tm_sBoneName = "head"
\t\t\t\t\t\tm_vMinBounds = [ 2.5, -0.5, -0.0 ]
\t\t\t\t\t\tm_vMaxBounds = [ 2.5, -0.5, -0.0 ]
\t\t\t\t\t\tm_flShapeRadius = 8.0
\t\t\t\t\t\tm_nGroupId = 19
\t\t\t\t\t\tm_nShapeType = 1
\t\t\t\t\t\tm_bTranslationOnly = false
\t\t\t\t\t},
\t\t\t\t\t{
\t\t\t\t\t\tm_name = "loose"
\t\t\t\t\t\tm_sBoneName = "head"
\t\t\t\t\t\tm_vMinBounds = [ 0.0, 0.0, 0.0 ]
\t\t\t\t\t\tm_vMaxBounds = [ 0.0, 0.0, 0.0 ]
\t\t\t\t\t\tm_flShapeRadius = 20.0
\t\t\t\t\t\tm_nGroupId = 1
\t\t\t\t\t\tm_nShapeType = 1
\t\t\t\t\t\tm_bTranslationOnly = true
\t\t\t\t\t},
\t\t\t\t]
\t\t\t}
\t\t},
\t\t{
\t\t\tkey = "fx"
\t\t\tvalue =
\t\t\t{
\t\t\t\tm_name = "fx"
\t\t\t\tm_HitBoxes = [  ]
\t\t\t}
\t\t},
\t]
}
{
\tm_hitboxsets =
\t[
\t\t{
\t\t\tkey = "other"
\t\t\tvalue =
\t\t\t{
\t\t\t\tm_name = "other"
\t\t\t\tm_HitBoxes = [  ]
\t\t\t}
\t\t},
\t]
}
"""

SUMMARY = """--- Resource Blocks: Count 4 ---
\t-- Block: MVTX  Size: 10 bytes [Offset: 1]
\t-- Block: CTRL  Size: 10 bytes [Offset: 2]
\t-- Block: MDAT  Size: 10 bytes [Offset: 3]
\t-- Block: MDAT  Size: 10 bytes [Offset: 4]
"""


class HitboxTests(unittest.TestCase):
    def test_the_first_block_and_its_sets_in_order(self):
        sets = hitboxes.hitbox_sets(hitboxes.first_block(MDAT))
        self.assertEqual([name for name, _ in sets], ["default", "fx"])
        self.assertEqual(len(sets[0][1]), 5)

    def test_the_roomiest_head_shape_wins(self):
        boxes = hitboxes.hitbox_sets(hitboxes.first_block(MDAT))[0][1]
        head = hitboxes.head_of(boxes)
        # The skull sphere (r 8, a head-no-resist group) beats the small capsule
        # (r 5) and the hat box (7 thick: room 3.5); the chest is no head and
        # a translation-only shape never counts.
        self.assertEqual(head["m_name"], "skull")
        self.assertEqual(hitboxes.room(boxes[2]), 3.5)
        self.assertIsNone(hitboxes.head_of([boxes[1]]))

    def test_mesh_zero_must_be_the_first_mdat(self):
        self.assertTrue(hitboxes.mesh0_is_first_mdat(SUMMARY, "m_nMeshIndex = 0\n\t\t\tm_nDataBlock = 2\n"))
        self.assertFalse(hitboxes.mesh0_is_first_mdat(SUMMARY, "m_nMeshIndex = 0\n\t\t\tm_nDataBlock = 3\n"))

    def test_a_table_line(self):
        boxes = hitboxes.hitbox_sets(hitboxes.first_block(MDAT))[0][1]
        text = hitboxes.table([hitboxes.line("models/x/x.vmdl", 0, boxes[3], ["x"])])
        self.assertIn('{"models/x/x.vmdl", "head", 0, Shape::Sphere, 19, {2.5f, -0.5f, 0.0f}, '
                      '{2.5f, -0.5f, 0.0f}, 8.0f},   // x: skull', text)
        boxes[2]["m_flShapeRadius"] = "3.0"
        self.assertIn("Shape::Box, 1, {3.0f, -12.0f, -12.0f}, {10.0f, 12.0f, 12.0f}, 0.0f}",
                      hitboxes.line("models/x/x.vmdl", 0, boxes[2], ["x"]))


if __name__ == "__main__":
    unittest.main()
