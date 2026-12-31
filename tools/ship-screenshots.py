#!/usr/bin/env python3
"""Renders a screenshot of every ship model next to its data: data/worldobjects/ships/<key>/<key>.png.

Usage: tools/ship-screenshots.py [--only key,key] [--width 640] [--height 400] [--view three-quarter|top]

The renderer is the software one of tools/ship-designs.py (no window or GPU needed). Voxels are drawn in their
visual colors, lit from above. Works for every ship folder with a .vxl or .csv model, roster or not.
"""

import argparse
import importlib.util
import pathlib

ROOT = pathlib.Path(__file__).resolve().parents[1]
_spec = importlib.util.spec_from_file_location("ship_designs", ROOT / "tools/ship-designs.py")
designs = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(designs)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--only", default="")
    parser.add_argument("--width", type=int, default=640)
    parser.add_argument("--height", type=int, default=400)
    parser.add_argument("--view", default="three-quarter", choices=("three-quarter", "top"))
    args = parser.parse_args()
    only = set(filter(None, args.only.split(",")))
    folders = sorted(path for path in (ROOT / "data/worldobjects/ships").iterdir() if path.is_dir())
    for folder in folders:
        key = folder.name
        if only and key not in only:
            continue
        model = designs.ship_csv(key)
        if not model.exists():
            continue
        _, voxels, visuals = designs.read_cluster(model, True)
        pixels = designs.render(visuals, args.width, args.height, args.view)
        designs.write_png(folder / f"{key}.png", args.width, args.height, pixels)
        print(f"{key}: {len(voxels)} voxels")


if __name__ == "__main__":
    main()
