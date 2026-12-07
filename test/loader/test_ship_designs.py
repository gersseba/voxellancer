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
                ships.check_layout(name, voxels, ships.weapon_directions(name))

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

    def test_raised_mount_preserves_count_roles_and_support(self):
        before_count = len(self.voxels)
        before_roles = ships.module_counts(self.voxels)
        ships.raise_mounts(self.voxels, (7, 5, 7))
        self.assertEqual(len(self.voxels), before_count)
        self.assertEqual(ships.module_counts(self.voxels), before_roles)
        self.assertTrue(ships.connected(self.voxels))
        for x in (0, 6):
            self.assertEqual(self.voxels[x, 4, 0], 0x000D00)
            self.assertNotIn(self.voxels[x, 3, 0] >> 8, ships.ROLE_PREFIXES)
        self.check()

    def test_rejects_nose_obstruction_even_when_mount_direction_is_clear(self):
        self.directions[0] = (0, 1, 0)
        self.voxels[0, 3, 0] = 0x8899AA
        self.voxels[0, 3, 3] = 0x000D00
        with self.assertRaisesRegex(ValueError, "blocked path toward the nose"):
            self.check()


if __name__ == "__main__":
    unittest.main()
