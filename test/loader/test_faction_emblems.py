import importlib.util
import pathlib
import struct
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("faction_emblems", ROOT / "tools/faction-emblems.py")
emblems = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(emblems)


class FactionEmblemTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.palettes = emblems.palettes()
        cls.drawn = {key: emblems.draw(key, cls.palettes[key]) for key in emblems.ORDER}

    def test_every_emblem_is_64_pixels_with_hard_edges(self):
        for key, rows in self.drawn.items():
            self.assertEqual((len(rows), {len(row) for row in rows}), (64, {64}), key)
            self.assertEqual({pixel[3] for row in rows for pixel in row}, {0, 255}, key)

    def test_every_emblem_is_flat_and_shows_all_three_faction_colors(self):
        for key, rows in self.drawn.items():
            used = {pixel[:3] for row in rows for pixel in row if pixel[3]}
            for color in self.palettes[key]:
                # Steel may be lightened to stand out from the dark map.
                tints = {color, emblems.light(color), emblems.light(emblems.light(color))}
                self.assertEqual(len(tints & used), 1, f"{key} {color}")
            self.assertEqual(len(used), 3 if emblems.INK not in used else 4, key)

    def test_silhouettes_differ_without_color(self):
        masks = {key: {(x, y) for y, row in enumerate(rows) for x, pixel in enumerate(row) if pixel[3]}
                 for key, rows in self.drawn.items()}
        keys = list(masks)
        for i, a in enumerate(keys):
            for b in keys[i + 1:]:
                overlap = len(masks[a] & masks[b]) / len(masks[a] | masks[b])
                self.assertLess(overlap, 0.85, f"{a} and {b}")

    def test_committed_files_are_up_to_date(self):
        with tempfile.TemporaryDirectory() as directory:
            fresh = pathlib.Path(directory) / "fresh"
            emblems.write_dds(fresh, emblems.atlas(list(self.drawn.values())))
            self.assertEqual(fresh.read_bytes(), (emblems.OUTPUT / "emblems.dds").read_bytes())
        header = struct.unpack("<4s31I", (emblems.OUTPUT / "emblems.dds").read_bytes()[:128])
        self.assertEqual(header[3:5], (192, 192))
        for key in emblems.ORDER:
            self.assertTrue((emblems.OUTPUT / f"{key}.png").exists(), key)


if __name__ == "__main__":
    unittest.main()
