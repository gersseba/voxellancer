#!/usr/bin/env python3
"""Prototype roster of the Ashen: grown, not built. Jellyfish (small, mid) and octopus (large). Nothing in data/ is written.

Design language:
  bell      a solid dome at the nose, flattened underneath, ribbed with ember seams, ending in a thin skirt.
  tentacles 1-3 voxel chains rooted on the skirt that sway as they trail back. The longest ones run straight at the
            tip and carry the thrusters, so the engines sit at the tentacle ends.
  guns      flush with the dome: surface voxels on its widest edge, front to back, nothing sticks out ahead.
            The nose gun is the nose voxel itself.
  extras    dorsal spines (spiker), hanging sacs (spore), a fused second bell (brood), branching arms and a ridged
            mantle (the octopi: hive, leviathan).

Usage: prototypes/ashen.py [--out DIR] [--only key,key]   (default: prototypes/ashen/)
"""

import argparse
import importlib.util
import pathlib

ROOT = pathlib.Path(__file__).resolve().parents[1]
_spec = importlib.util.spec_from_file_location("generate_ships", ROOT / "tools/generate-ships.py")
gen = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(gen)
designs, kit = gen.designs, gen.kit

# key, class, variant, speed, turn, mounts, voxels, shield, cargo, energy, recipe
ROSTER = [
    ("light_fighter_1", "Fighter", 1, 116, 157, 3, 300, 200, 6, 300, "as_drone"),
    ("light_fighter_2", "Fighter", 2, 121, 169, 3, 340, 250, 8, 380, "as_swarmer"),
    ("heavy_fighter_1", "HeavyFighter", 1, 92, 106, 5, 650, 450, 10, 600, "as_spiker"),
    ("bomber_1", "Bomber", 1, 82, 76, 3, 600, 400, 14, 500, "as_spore"),
    ("gunship_1", "Gunship", 1, 74, 64, 6, 1700, 800, 20, 1000, "as_brood"),
    ("corvette_1", "Corvette", 1, 55, 40, 10, 4200, 1800, 40, 2000, "as_hive"),
    ("battleship_1", "Battleship", 1, 40, 20, 20, 9000, 3000, 80, 4000, "as_leviathan"),
]
LOOK = {"length": 1.0, "aspect": 1.0, "boxy": 1.0, "span": 1.0}


def hull_of(entry):
    key, klass, variant, speed, turn, mounts, voxels, shield, cargo, energy, _ = entry
    general = {"faction": "ashen", "archetype": klass, "maxSpeed": str(speed), "turnRate": str(turn)}
    target = {"energy": str(energy), "mounts": str(mounts), "targetVoxels": str(voxels), "shield": str(shield),
              "cargo": str(cargo)}
    return {"key": key, "faction": "ashen", "class": klass, "speed": speed, "turn": turn,
            "energy": str(energy), "mounts": str(mounts), "voxels": str(voxels),
            "modules": gen.modules(general, target, {}), "conquest": {"variant": str(variant)}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", default=str(ROOT / "prototypes/ashen"))
    parser.add_argument("--only", default="")
    args = parser.parse_args()
    raw = gen.read_ini(ROOT / "data/campaign/factions.ini")["ashen"]
    palette = {name: gen.rgb(raw[name]) for name in ("hull", "secondary", "accent")}
    out = pathlib.Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    only = set(filter(None, args.only.split(",")))
    rows, sheet = ["| ship | class | recipe | voxels | result |", "|---|---|---|---|---|"], []
    for entry in ROSTER:
        if only and entry[0] not in only:
            continue
        hull = hull_of(entry)
        try:
            ship = kit.solve(hull, palette, entry[-1], LOOK)
            notes = kit.check(hull, ship)
        except (ValueError, AssertionError) as error:
            ship, notes = None, [str(error)]
        result = "; ".join(notes) or "ok"
        print(f"{entry[0]:16} {entry[-1]:14} {result}")
        rows.append(f"| {entry[0]} | {entry[1]} {entry[2]} | {entry[-1]} | "
                    f"{len(ship.cells) if ship else '-'} / {entry[6]} | {result} |")
        if ship is None:
            continue
        for functional in (False, True):
            colors = designs.functional_colors(dict(ship.cells)) if functional else dict(ship.visuals)
            designs.write_png(out / f"{entry[0]}{'_functional' if functional else ''}.png", 640, 400,
                              designs.render(colors, 640, 400))
        designs.write_png(out / f"{entry[0]}_top.png", 640, 400, designs.render(dict(ship.visuals), 640, 400, view="top"))
        sheet.append(designs.render(dict(ship.visuals), 260, 200))
    if sheet:
        blank = bytes((13, 21, 31)) * 260 * 200
        sheet += [blank] * (-len(sheet) % 4)  # compose needs full rows
        width, height, image = designs.compose([sheet[i:i + 4] for i in range(0, len(sheet), 4)], 260, 200)
        designs.write_png(out / "sheet.png", width, height, image)
    (out / "roster.md").write_text("\n".join(rows) + "\n")


if __name__ == "__main__":
    main()
