#!/usr/bin/env python3
"""Previews the blueprint designs of a faction without touching data/.

Builds every roster ship of the faction from tools/ship-blueprints.ini (the same code path as
tools/generate-ships.py, but nothing is written to data/worldobjects), renders each as <key>.png and
<key>_functional.png (every special voxel type in its own color), and writes sheet.png and a roster.md that lists
the check result of each ship. Use it to try a new recipe, look or faction blueprint before generating the ships.

Usage: prototypes/ship-prototypes.py --faction federation [--out DIR] [--only key,key]
       (default output: prototypes/factions/<faction>/; the approved Federation prototypes are in prototypes/ships/)
"""

import argparse
import importlib.util
import pathlib

ROOT = pathlib.Path(__file__).resolve().parents[1]
_spec = importlib.util.spec_from_file_location("generate_ships", ROOT / "tools/generate-ships.py")
gen = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(gen)
designs, kit = gen.designs, gen.kit


def render(ship, width, height, functional):
    voxels = dict(ship.cells)
    colors = designs.functional_colors(voxels) if functional else dict(ship.visuals)
    return designs.render(colors, width, height)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--faction", required=True)
    parser.add_argument("--out", default="")
    parser.add_argument("--only", default="")
    args = parser.parse_args()
    factions = gen.read_ini(ROOT / "data/campaign/factions.ini")
    raw = factions[args.faction]
    palette = {name: gen.rgb(raw[name]) for name in ("hull", "secondary", "accent")}
    out = pathlib.Path(args.out) if args.out else ROOT / "prototypes/factions" / args.faction
    out.mkdir(parents=True, exist_ok=True)
    only = set(filter(None, args.only.split(",")))
    hulls = [h for h in (gen.load_hull(k) for k in gen.roster_keys()) if h["faction"] == args.faction]
    rows, sheet = ["| ship | class | recipe | voxels | result |", "|---|---|---|---|---|"], []
    for hull in hulls:
        key = hull["key"]
        if only and key not in only:
            continue
        blueprint = kit.recipe_for(hull)
        result = "generic hull (no blueprint)"
        ship = None
        if blueprint:
            try:
                ship = kit.solve(hull, palette, *blueprint)
                notes = kit.check(hull, ship)
            except (ValueError, AssertionError) as error:
                ship, notes = None, [str(error)]
            result = "; ".join(notes) or "ok"
        if ship is None:
            ship, _ = gen.solve_generic(hull, palette)
            result = "generic fallback: " + result
        recipe = blueprint[0] if blueprint else "-"
        rows.append(f"| {key} | {hull['class']} {hull.get('conquest', {}).get('variant', '1')} | {recipe} "
                    f"| {len(ship.cells)} / {hull['voxels']} | {result} |")
        print(rows[-1])
        for functional in (False, True):
            designs.write_png(out / f"{key}{'_functional' if functional else ''}.png", 640, 400,
                              render(ship, 640, 400, functional))
        sheet.append(render(ship, 260, 200, False))
    if sheet:
        width, height, image = designs.compose([sheet[i:i + 6] for i in range(0, len(sheet), 6)], 260, 200)
        designs.write_png(out / "sheet.png", width, height, image)
    (out / "roster.md").write_text("\n".join(rows) + "\n")


if __name__ == "__main__":
    main()
