import importlib.util
import pathlib
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("ship_designs", ROOT / "tools/ship-designs.py")
ships = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(ships)


class ShipLayoutTest(unittest.TestCase):
    def setUp(self):
        self.voxels = {(x, y, z): 0x8899AA
                       for x in range(7) for y in range(4) for z in range(7)}
        self.voxels[0, 3, 0] = 0x000D00
        self.voxels[6, 3, 0] = 0x000D00
        self.voxels[3, 3, 3] = 0x000B00
        self.voxels[3, 2, 3] = 0x001000
        self.directions = {0: (0, 0, -1)}

    def check(self):
        ships.check_layout("fixture", self.voxels, self.directions)

    def test_valid_layout(self):
        self.check()

    def test_rejects_crowded_weapons(self):
        self.voxels[6, 3, 0] = 0x8899AA
        self.voxels[1, 3, 0] = 0x000D00
        with self.assertRaisesRegex(ValueError, "less than three"):
            self.check()

    def test_rejects_obstructed_firing_direction(self):
        self.voxels[0, 3, 0] = 0x8899AA
        self.voxels[0, 3, 3] = 0x000D00
        with self.assertRaisesRegex(ValueError, "blocked default firing direction"):
            self.check()

    def test_rejects_off_center_generators(self):
        self.voxels[3, 2, 3] = 0x8899AA
        self.voxels[0, 2, 3] = 0x001000
        with self.assertRaisesRegex(ValueError, "outside the central hull"):
            self.check()

    def test_all_proposals_obey_layout_rules(self):
        for name in ships.DESIGNS:
            with self.subTest(name=name):
                _, voxels = ships.read_cluster(ships.ship_csv(name))
                ships.check_layout(name, voxels, ships.weapon_directions(name), central=False)

    def test_functional_colors_are_distinct_per_type_and_ignore_visuals(self):
        colors = ships.functional_colors({
            (0, 0, 0): 0x000D00, (1, 0, 0): 0x000D01, (2, 0, 0): 0x000D06,
            (3, 0, 0): 0x123456, (4, 0, 0): 0x654321})
        self.assertEqual({colors[x, 0, 0] for x in range(3)}, {0xFFFF00})
        self.assertEqual(colors[3, 0, 0], colors[4, 0, 0])
        role_colors = [color for _, color in ships.ROLES.values()] + [ships.HULL_COLOR]
        self.assertEqual(len(set(role_colors)), len(role_colors))

    def test_typed_csv_round_trips_type_group_and_visual_color(self):
        import tempfile
        voxels = {(0, 0, 0): 0x000D03, (1, 0, 0): 0x000E01, (0, 1, 0): 0x000A00,
                  (1, 1, 0): 0x000D00}
        visuals = {(0, 0, 0): 0x223344, (1, 0, 0): 0x40A0FF, (0, 1, 0): 0x0A0B0C}
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory) / "typed.csv"
            ships.write_cluster(path, (2, 2, 1), voxels, visuals)
            self.assertTrue(path.read_text().startswith("2,2,1,typed\n"))
            self.assertIn("#43223344", path.read_text())
            _, loaded, loaded_visuals = ships.read_cluster(path, True)
        self.assertEqual(loaded, voxels)
        self.assertEqual(loaded_visuals, {**visuals, (1, 1, 0): 0xFFFF00})

    def test_migrates_legacy_csv_to_typed_vxl(self):
        import tempfile
        # Two layers, top first: a grouped mount, armor and suffixed hull tokens.
        legacy = "3,2,1\n#000D02FF,#00000000,#9CA21CFFL\n\n#000A00FF,#C00C00FF,#00000000\n\n"
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory) / "old.csv"
            path.write_text(legacy)
            target, count = ships.migrate(path)
            self.assertEqual(count, 4)
            self.assertEqual(path.read_text(), legacy)
            self.assertEqual(ships.decode_vxl(target.read_bytes()), [
                "3,2,1,typed", "#42FFFF00,#00000000,#009CA21C", "",
                "#10667788,#8000FFFF,#00000000", ""])
            with self.assertRaisesRegex(ValueError, "already exists"):
                ships.migrate(path)
            ships.migrate(path, force=True)

    def test_migrate_writes_nothing_for_an_unrepresentable_group(self):
        import tempfile
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory) / "old.csv"
            path.write_text("1,1,1\n#000D10FF\n")
            with self.assertRaisesRegex(ValueError, "group 16"):
                ships.migrate(path)
            self.assertFalse(path.with_suffix(".vxl").exists())

    def test_renders_are_not_mirrored(self):
        # Port is red, starboard (+x) is blue. Seen from the front, starboard is on the left.
        def mean_column(pixels, channel):
            columns = [i // 3 % 80 for i in range(0, len(pixels), 3)
                       if pixels[i + channel] > 100 and pixels[i + 2 - channel] == 0]
            return sum(columns) / len(columns)

        voxels = {(0, 0, 0): 0xFF0000, (4, 0, 0): 0x0000FF}
        front = ships.render(voxels, 80, 60, zoom=8)
        self.assertLess(mean_column(front, 2), mean_column(front, 0))
        top = ships.render(voxels, 80, 60, view="top", zoom=8)
        self.assertGreater(mean_column(top, 2), mean_column(top, 0))

    def test_rejects_nose_obstruction_even_when_mount_direction_is_clear(self):
        self.directions[0] = (0, 1, 0)
        self.voxels[0, 3, 0] = 0x8899AA
        self.voxels[0, 3, 3] = 0x000D00
        with self.assertRaisesRegex(ValueError, "blocked path toward the nose"):
            self.check()


if __name__ == "__main__":
    unittest.main()
