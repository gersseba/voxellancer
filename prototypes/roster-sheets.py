#!/usr/bin/env python3
"""One overview sheet per faction of the ships currently saved in data/worldobjects/ships.

Each ship is rendered from its .vxl and labelled with its key, archetype and variant.
Usage: prototypes/roster-sheets.py [--out DIR]   (default: prototypes/rosters/<faction>.png)
"""

import argparse
import importlib.util
import pathlib

ROOT = pathlib.Path(__file__).resolve().parents[1]
_spec = importlib.util.spec_from_file_location("generate_ships", ROOT / "tools/generate-ships.py")
gen = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(gen)
designs = gen.designs

ORDER = ["Fighter", "HeavyFighter", "Bomber", "Courier", "Freighter", "Miner", "Gunship", "Corvette", "Battleship"]
PANEL_W, PANEL_H, LABEL_H, COLUMNS = 260, 200, 30, 5
GLYPHS = {  # 5x7, rows top to bottom
    "A": "01110 10001 10001 11111 10001 10001 10001", "B": "11110 10001 10001 11110 10001 10001 11110",
    "C": "01110 10001 10000 10000 10000 10001 01110", "D": "11110 10001 10001 10001 10001 10001 11110",
    "E": "11111 10000 10000 11110 10000 10000 11111", "F": "11111 10000 10000 11110 10000 10000 10000",
    "G": "01110 10001 10000 10111 10001 10001 01111", "H": "10001 10001 10001 11111 10001 10001 10001",
    "I": "01110 00100 00100 00100 00100 00100 01110", "J": "00111 00010 00010 00010 00010 10010 01100",
    "K": "10001 10010 10100 11000 10100 10010 10001", "L": "10000 10000 10000 10000 10000 10000 11111",
    "M": "10001 11011 10101 10101 10001 10001 10001", "N": "10001 11001 10101 10011 10001 10001 10001",
    "O": "01110 10001 10001 10001 10001 10001 01110", "P": "11110 10001 10001 11110 10000 10000 10000",
    "Q": "01110 10001 10001 10001 10101 10010 01101", "R": "11110 10001 10001 11110 10100 10010 10001",
    "S": "01111 10000 10000 01110 00001 00001 11110", "T": "11111 00100 00100 00100 00100 00100 00100",
    "U": "10001 10001 10001 10001 10001 10001 01110", "V": "10001 10001 10001 10001 10001 01010 00100",
    "W": "10001 10001 10001 10101 10101 11011 10001", "X": "10001 10001 01010 00100 01010 10001 10001",
    "Y": "10001 10001 01010 00100 00100 00100 00100", "Z": "11111 00001 00010 00100 01000 10000 11111",
    "0": "01110 10001 10011 10101 11001 10001 01110", "1": "00100 01100 00100 00100 00100 00100 01110",
    "2": "01110 10001 00001 00010 00100 01000 11111", "3": "11110 00001 00001 01110 00001 00001 11110",
    "4": "00010 00110 01010 10010 11111 00010 00010", "5": "11111 10000 11110 00001 00001 10001 01110",
    "6": "00110 01000 10000 11110 10001 10001 01110", "7": "11111 00001 00010 00100 01000 01000 01000",
    "8": "01110 10001 10001 01110 10001 10001 01110", "9": "01110 10001 10001 01111 00001 00010 01100",
    "-": "00000 00000 00000 11111 00000 00000 00000", "_": "00000 00000 00000 00000 00000 00000 11111",
    ".": "00000 00000 00000 00000 00000 01100 01100", ":": "00000 01100 01100 00000 01100 01100 00000",
    " ": "00000 00000 00000 00000 00000 00000 00000",
}


def label(panel, x, y, text, color):
    """Draws text (scale 2) into an RGB buffer of PANEL_W wide."""
    for i, char in enumerate(text.upper()):
        for row, bits in enumerate(GLYPHS.get(char, GLYPHS[" "]).split()):
            for col, bit in enumerate(bits):
                if bit == "1":
                    for dy in (0, 1):
                        for dx in (0, 1):
                            px, py = x + (i * 6 + col) * 2 + dx, y + row * 2 + dy
                            if 0 <= px < PANEL_W:
                                offset = (py * PANEL_W + px) * 3
                                panel[offset:offset + 3] = bytes(color)


def panel_for(hull):
    key = hull["key"]
    _, _, shown = designs.read_cluster(ROOT / "data/worldobjects/ships" / key / f"{key}.vxl", True)
    ship = designs.render(shown, PANEL_W, PANEL_H)
    strip = bytearray(bytes((13, 21, 31)) * PANEL_W * LABEL_H)
    variant = hull.get("conquest", {}).get("variant", "1")
    label(strip, 4, 2, key, (255, 255, 255))
    label(strip, 4, 16, f"{hull['class']} {variant}", (150, 190, 220))
    return bytes(ship) + bytes(strip)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", default=str(ROOT / "prototypes/rosters"))
    out = pathlib.Path(parser.parse_args().out)
    out.mkdir(parents=True, exist_ok=True)
    hulls = [gen.load_hull(k) for k in gen.roster_keys()]
    for faction in gen.read_ini(ROOT / "data/campaign/factions.ini").sections():
        mine = [h for h in hulls if h["faction"] == faction]
        mine.sort(key=lambda h: (ORDER.index(h["class"]), int(h.get("conquest", {}).get("variant", "1"))))
        panels = [panel_for(h) for h in mine]
        rows = [panels[i:i + COLUMNS] for i in range(0, len(panels), COLUMNS)]
        for row in rows:
            row.extend([bytes(bytes((13, 21, 31)) * PANEL_W * (PANEL_H + LABEL_H))] * (COLUMNS - len(row)))
        width, height, image = designs.compose(rows, PANEL_W, PANEL_H + LABEL_H)
        designs.write_png(out / f"{faction}.png", width, height, image)
        print(f"{faction}: {len(mine)} ships -> {out / (faction + '.png')}")


if __name__ == "__main__":
    main()
