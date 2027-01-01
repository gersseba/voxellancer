#!/usr/bin/env python3
"""Draw the faction emblems: 64x64 flat marks in the ship palette of each faction.

Usage: faction-emblems.py [--sheet SHEET.png]

Writes data/ui/emblems/<faction>.png and the atlas data/ui/emblems/emblems.dds the game loads.
The colors come from data/campaign/factions.ini, so an emblem always matches the faction's ships.
--sheet also writes a review sheet with every emblem large and at the sizes the map uses.
"""
import argparse
import configparser
import math
import struct
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / "data/ui/emblems"
SIZE = 64
# Empty border, so smaller mipmaps of neighbouring atlas cells do not bleed into each other.
MARGIN = 2
# Atlas cells in reading order; src/campaign/conquest/ui/factionemblems.cpp uses the same order.
ORDER = ("federation", "alliance", "union", "kingdom", "trade_federation", "bounty_hunters",
         "rogues", "syndicate", "ashen")
COLUMNS = 3
INK = (9, 12, 20)


def mix(a, b, amount):
    return tuple(round(x + (y - x) * amount) for x, y in zip(a, b))


def light(color):
    return mix(color, (255, 255, 255), 0.38)


# Shapes are sets of pixels. Coordinates run from 0 to 64 with the middle at 32.
def shape(inside):
    return {(x, y) for x in range(SIZE) for y in range(SIZE) if inside(x + 0.5, y + 0.5)}


def ellipse(cx, cy, rx, ry=None):
    ry = rx if ry is None else ry
    return shape(lambda x, y: ((x - cx) / rx) ** 2 + ((y - cy) / ry) ** 2 <= 1)


def box(x0, y0, x1, y1):
    return shape(lambda x, y: x0 <= x < x1 and y0 <= y < y1)


def polygon(*points):
    def inside(x, y):
        result = False
        for (ax, ay), (bx, by) in zip(points, points[1:] + points[:1]):
            if (ay > y) != (by > y) and x < (bx - ax) * (y - ay) / (by - ay) + ax:
                result = not result
        return result
    return shape(inside)


def stroke(width, *points):
    """A line through the points; `width` may be a (start, end) pair for a taper."""
    first, last = width if isinstance(width, tuple) else (width, width)
    segments = list(zip(points, points[1:]))

    def inside(x, y):
        for index, ((ax, ay), (bx, by)) in enumerate(segments):
            dx, dy = bx - ax, by - ay
            along = min(1, max(0, ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy)))
            reach = first + (last - first) * (index + along) / len(segments)
            if math.hypot(x - ax - dx * along, y - ay - dy * along) <= reach / 2:
                return True
        return False
    return shape(inside)


def mirror(pixels):
    return pixels | {(SIZE - 1 - x, y) for x, y in pixels}


def around(pixel):
    return [(pixel[0] + dx, pixel[1] + dy) for dx in (-1, 0, 1) for dy in (-1, 0, 1)]


def grow(pixels):
    return pixels | {neighbor for pixel in pixels for neighbor in around(pixel)}


class Emblem:
    """A free-standing mark of a few flat parts in the three faction colors."""

    def __init__(self, palette):
        self.hull, self.secondary, self.accent = palette
        self.pixels = {}

    def paint(self, pixels, color):
        for pixel in pixels:
            self.pixels[pixel] = color

    def part(self, pixels, color, edge=INK):
        """A part with a dark edge, which separates it from other parts and from a bright planet behind it."""
        self.paint(grow(pixels) - pixels, edge)
        self.paint(pixels, color)

    def finish(self):
        for x, y in self.pixels:
            if not (MARGIN <= x < SIZE - MARGIN and MARGIN <= y < SIZE - MARGIN):
                raise ValueError(f"pixel {x},{y} is in the empty border")
        # Transparent pixels keep the outline color, so filtering never adds a bright fringe.
        return [[(*self.pixels[x, y], 255) if (x, y) in self.pixels else (*INK, 0) for x in range(SIZE)]
                for y in range(SIZE)]


def federation(e):
    """A compass star breaking through a hoop."""
    star = lambda r, w: polygon((32, 32 - r), (32 + w, 32 - w), (32 + r, 32), (32 + w, 32 + w),
                                (32, 32 + r), (32 - w, 32 + w), (32 - r, 32), (32 - w, 32 - w))
    e.part(ellipse(32, 32, 23) - ellipse(32, 32, 16) - grow(grow(star(29, 7))), e.hull)
    e.part(star(29, 7), e.accent)
    e.paint(star(9, 4), e.secondary)


def alliance(e):
    """A miner's pick."""
    e.part(box(28, 24, 36, 61), e.accent)
    e.part(mirror(polygon((32, 10), (44, 13), (54, 22), (60, 38), (46, 27), (32, 24))), e.hull)
    e.part(box(26, 5, 38, 28), light(e.secondary))


def union(e):
    """A ring molecule, open at three corners, around its core."""
    ring = lambda r: polygon(*((32 + r * math.sin(math.pi * i / 3), 32 - r * math.cos(math.pi * i / 3)) for i in range(6)))
    cuts = set()
    for turn in range(3):
        angle = math.tau * turn / 3
        cuts |= stroke(6, (32, 32), (32 + 32 * math.sin(angle), 32 - 32 * math.cos(angle)))
    e.part(ring(29) - ring(20.5) - cuts, e.secondary)
    e.part(ellipse(32, 32, 12), e.hull)
    e.part(ellipse(32, 32, 7.5), e.accent, e.accent)


def kingdom(e):
    """Three crown points over two chevrons of armour."""
    e.part(mirror(polygon((32, 4), (40, 16), (53, 7), (49, 25), (32, 25))), e.accent)
    for top, color in ((29, e.hull), (43, e.secondary)):
        e.part(polygon((8, top - 1), (32, top + 9), (56, top - 1), (56, top + 7), (32, top + 17), (8, top + 7)), color)


def trade_federation(e):
    """Three stacked containers, each with its door bar."""
    for x, y, color in ((19, 8, e.accent), (5, 34, e.hull), (33, 34, e.secondary)):
        e.part(box(x, y, x + 26, y + 23), color)
        e.paint(box(x + 12, y + 5, x + 14, y + 18), INK)


def bounty_hunters(e):
    """A blade through a gun sight."""
    ring = ellipse(32, 32, 24) - ellipse(32, 32, 17.5)
    e.part((ring | box(5, 29, 20, 35) | box(44, 29, 59, 35)) - box(22, 0, 42, 64), e.secondary)
    e.part(polygon((32, 3), (40, 24), (32, 61), (24, 24)), e.accent)
    e.paint(polygon((32, 15), (35.5, 25), (32, 46), (28.5, 25)), e.hull)


def rogues(e):
    """A skull, half bone and half plating, with a violet eye."""
    skull = ellipse(32, 27, 26, 23) | box(18, 40, 46, 60)
    e.part(skull, light(light(e.secondary)))
    e.paint(skull & box(32, 0, 64, 64), e.hull)
    e.paint(ellipse(21, 30, 7), INK)
    e.part(ellipse(43, 30, 6), e.accent)
    e.paint(polygon((32, 37), (36, 44), (28, 44)), INK)
    for x in (24, 31, 38):
        e.paint(box(x, 51, x + 2, 61), INK)


def syndicate(e):
    """Two fangs under narrowed eyes, with nothing around them."""
    for part, color in ((polygon((36, 23), (60, 8), (55, 24), (39, 30)), e.secondary),
                        (polygon((35, 33), (55, 33), (41, 60)), e.accent)):
        e.part(grow(mirror(part)), e.hull)
        e.paint(mirror(part), color)


def ashen(e):
    """Abstract: three embers turning around nothing."""
    for turn in range(3):
        angle = math.tau * turn / 3 - 0.5
        arc = lambda *steps: [(32 + r * math.cos(angle + sweep), 32 + r * math.sin(angle + sweep)) for r, sweep in steps]
        e.part(stroke((4, 2), *arc((27, 0.45), (27.5, 0.7), (27.5, 0.95), (27, 1.25))), e.hull)
        e.part(stroke((11, 3), *arc((8, 0), (14, 0.35), (18.5, 0.85), (20.5, 1.35), (20, 1.75))), e.secondary)
        e.part(ellipse(*arc((23, -0.05))[0], 4.6), e.accent)


DESIGNS = {f.__name__: f for f in (federation, alliance, union, kingdom, trade_federation, bounty_hunters,
                                   rogues, syndicate, ashen)}


def palettes():
    config = configparser.ConfigParser()
    config.read(ROOT / "data/campaign/factions.ini")
    return {key: tuple(tuple(bytes.fromhex(config[key][part])) for part in ("hull", "secondary", "accent"))
            for key in ORDER}


def draw(key, palette):
    emblem = Emblem(palette)
    DESIGNS[key](emblem)
    return emblem.finish()


def write_png(path, rows):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    raw = b"".join(b"\0" + bytes(value for pixel in row for value in pixel) for row in rows)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" +
                     chunk(b"IHDR", struct.pack(">IIBBBBB", len(rows[0]), len(rows), 8, 6, 0, 0, 0)) +
                     chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def write_dds(path, rows):
    """Uncompressed RGBA with one level, which DdsTexture::loadImage2d reads; block compression smears pixel art."""
    height, width = len(rows), len(rows[0])
    header = struct.pack("<4s31I", b"DDS ", 124, 0x100F, height, width, width * 4, 0, 1, *([0] * 11),
                         32, 0x41, 0, 32, 0xFF, 0xFF00, 0xFF0000, 0xFF000000, 0x1000, 0, 0, 0, 0)
    path.write_bytes(header + bytes(value for row in rows for pixel in row for value in pixel))


def atlas(emblems):
    rows = []
    for start in range(0, len(emblems), COLUMNS):
        line = emblems[start:start + COLUMNS]
        rows += [[pixel for emblem in line for pixel in emblem[y]] for y in range(SIZE)]
    return rows


def halve(rows):
    """One mipmap step, averaged the way the graphics card does it."""
    return [[tuple(sum(rows[y + dy][x + dx][i] for dx in (0, 1) for dy in (0, 1)) // 4 for i in range(4))
             for x in range(0, len(rows[0]), 2)] for y in range(0, len(rows), 2)]


def sheet(emblems):
    """Every emblem at 3x, 64, 32 and 16 pixels (the small ones doubled as well) on the map's dark blue."""
    ground, cell = (13, 21, 31), (216, 290)
    canvas = [[(*ground, 255)] * (cell[0] * len(emblems)) for _ in range(cell[1])]

    def paste(rows, left, top, scale):
        for y, row in enumerate(rows):
            for x, pixel in enumerate(row):
                color = (*mix(ground, pixel[:3], pixel[3] / 255), 255)
                for dy in range(scale):
                    for dx in range(scale):
                        canvas[top + y * scale + dy][left + x * scale + dx] = color
    for index, emblem in enumerate(emblems):
        left = index * cell[0] + 12
        half = halve(emblem)
        quarter = halve(half)
        paste(emblem, left, 12, 3)
        paste(emblem, left, 214, 1)
        paste(half, left + 74, 214, 1)
        paste(quarter, left + 116, 214, 1)
        paste(quarter, left + 142, 214, 2)
    return canvas


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--sheet", type=Path)
    options = parser.parse_args()
    colors = palettes()
    emblems = [draw(key, colors[key]) for key in ORDER]
    OUTPUT.mkdir(parents=True, exist_ok=True)
    for key, emblem in zip(ORDER, emblems):
        write_png(OUTPUT / f"{key}.png", emblem)
    write_dds(OUTPUT / "emblems.dds", atlas(emblems))
    if options.sheet:
        write_png(options.sheet, sheet(emblems))


if __name__ == "__main__":
    main()
