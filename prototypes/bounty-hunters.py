#!/usr/bin/env python3
"""Prototype roster of the Bounty Hunters: the vertical design with more variety. Nothing in data/ is written.

Design language (derived from the reference images):
  small ships   a narrow, tall spine with a swept dorsal blade, a ventral blade or keel and a dark tail barrel
                around the engines. Guns sit on thin forward rails or under the front edge of a flat delta wing.
                Variants add a ventral gondola on a strut, or a ring frame joining the wing tips to the gondola.
  larger ships  the same parts in more numbers and sizes: wide delta wing tiers, twin blades, keels, gondola
                clusters, ring frames around the hold, side drums (the turtle).

Usage: prototypes/bounty-hunters.py [--out DIR] [--only key,key]   (default: prototypes/bounty_hunters/)
"""

import argparse
import importlib.util
import pathlib

ROOT = pathlib.Path(__file__).resolve().parents[1]
_spec = importlib.util.spec_from_file_location("generate_ships", ROOT / "tools/generate-ships.py")
gen = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(gen)
designs, kit = gen.designs, gen.kit
M_HULL, M_SEC, M_ACC, M_DARK, M_GLASS = kit.M_HULL, kit.M_SEC, kit.M_ACC, kit.M_DARK, kit.M_GLASS

# key, class, variant, speed, turn, mounts, voxels, shield, cargo, energy, recipe
ROSTER = [
    ("light_fighter_1", "Fighter", 1, 116, 157, 3, 300, 200, 6, 300, "bh_needle"),
    ("light_fighter_2", "Fighter", 2, 121, 169, 3, 340, 250, 8, 380, "bh_delta"),
    ("light_fighter_3", "Fighter", 3, 110, 152, 4, 420, 300, 10, 460, "bh_ring"),
    ("heavy_fighter_1", "HeavyFighter", 1, 92, 106, 5, 650, 450, 10, 600, "bh_hawk"),
    ("heavy_fighter_2", "HeavyFighter", 2, 94, 101, 6, 760, 550, 12, 750, "bh_talon"),
    ("heavy_fighter_3", "HeavyFighter", 3, 90, 96, 6, 900, 700, 14, 900, "bh_hammer"),
    ("bomber_1", "Bomber", 1, 98, 120, 4, 520, 300, 12, 500, "bh_turtle"),
    ("bomber_2", "Bomber", 2, 88, 100, 6, 800, 450, 16, 760, "bh_turtle_2"),
    ("cargo_ship_1", "Courier", 1, 90, 85, 1, 400, 250, 20, 250, "bh_ferry"),
    ("cargo_ship_2", "Courier", 2, 85, 78, 2, 600, 350, 40, 330, "bh_ferry_2"),
    ("cargo_ship_3", "Courier", 3, 80, 70, 2, 900, 450, 70, 450, "bh_ferry_3"),
    ("freighter_1", "Freighter", 1, 50, 34, 3, 2200, 900, 150, 800, "bh_hauler"),
    ("freighter_2", "Freighter", 2, 46, 30, 4, 3400, 1200, 260, 1200, "bh_hauler_2"),
    ("miner_1", "Miner", 1, 62, 50, 2, 1500, 500, 60, 600, "bh_borer"),
    ("gunship_1", "Gunship", 1, 74, 64, 6, 1700, 800, 20, 1000, "bh_lancer"),
    ("gunship_2", "Gunship", 2, 69, 53, 8, 2400, 1300, 24, 1500, "bh_lancer_2"),
    ("corvette_1", "Corvette", 1, 55, 40, 10, 4200, 1800, 40, 2000, "bh_corvette"),
    ("battleship_1", "Battleship", 1, 40, 20, 20, 9000, 3000, 80, 4000, "bh_battleship"),
]
LOOK = {"length": 1.0, "aspect": 1.0, "boxy": 1.0, "span": 1.0}


spine, barrel_tail, blade, delta, rails, gondola, ring = (kit.spine, kit.barrel_tail, kit.blade, kit.delta, kit.rails,
                                                          kit.gondola, kit.ring)
bh_needle, bh_delta, bh_ring, bh_hawk, bh_talon, bh_turtle, bh_lancer = (
    kit.bh_needle, kit.bh_delta, kit.bh_ring, kit.bh_hawk, kit.bh_talon, kit.bh_turtle, kit.bh_lancer)


# --- parts (not yet used by a Bounty Hunters ship) -------------------------------------------------------------------------------------------------------
def frame(b, z, hx, hy, thick=2, mark=M_SEC):
    """A rectangular loop around the hold, tied to the spine by a strut above and below."""
    for dz in range(thick):
        for y in range(-hy, hy + 1):
            b.put(hx, y, z + dz, mark)
        for x in range(0, hx + 1):
            b.put(x, hy, z + dz, mark)
            b.put(x, -hy, z + dz, mark)
        for y in range(-hy, hy + 1):
            b.put(0, y, z + dz, M_HULL)


# --- small ships ------------------------------------------------------------------------------------------------
# --- heavy fighters ---------------------------------------------------------------------------------------------
# --- bombers ----------------------------------------------------------------------------------------------------
def bh_turtle_2(b, a):
    L = bh_turtle(b, a, outer=True)
    gondola(b, int(L * 0.3), int(L * 0.7), int(a * 0.9) + 2, max(1.0, a * 0.4))
    blade(b, L, a * 1.0, down=True, z0=0.7)


# --- couriers, freighters, miner --------------------------------------------------------------------------------
def bh_ferry(b, a):
    """Ferry: the spine with a ventral cargo gondola and a dorsal blade."""
    L = spine(b, a, 1.9, aspect=1.25, nose=0.5, nose_min=0.4, tail=0.7, guns=False)
    barrel_tail(b, L, max(1.5, a * 0.8))
    blade(b, L, a * 1.5)
    gondola(b, int(L * 0.3), int(L * 0.85), int(a * 1.0) + 2, max(1.0, a * 0.6))


def bh_ferry_2(b, a):
    L = spine(b, a, 1.9, aspect=1.25, nose=0.5, nose_min=0.4, tail=0.7, guns=False)
    barrel_tail(b, L, max(1.5, a * 0.8))
    blade(b, L, a * 1.5)
    gondola(b, int(L * 0.2), int(L * 0.55), int(a * 1.0) + 2, max(1.0, a * 0.55))
    gondola(b, int(L * 0.58), int(L * 0.95), int(a * 1.0) + 2, max(1.0, a * 0.55))
    b.fin(L * 0.2, L * 0.6, 0, x=0)


def bh_ferry_3(b, a):
    """Ferry 3: ring frames carry two cargo gondolas either side of the keel."""
    L = spine(b, a, 1.9, aspect=1.2, nose=0.5, nose_min=0.4, tail=0.7, guns=False)
    barrel_tail(b, L, max(1.5, a * 0.8))
    blade(b, L, a * 1.6)
    hx, hy = int(a * 1.6) + 2, int(a * 1.3) + 2
    for z in (0.35, 0.7):
        frame(b, int(L * z), hx, hy)
    for sx in (1,):
        b.cylinder(hx - 1, 0, max(1.0, a * 0.5), int(L * 0.2), int(L * 0.85), M_SEC)
    b.canopy(int(L * 0.3), max(4, int(L * 0.28)), max(1, int(a * 0.5)))


def bh_hauler(b, a, loops=3):
    """Hauler: a long spine with ring frames around the hold and cargo gondolas slung underneath."""
    L = spine(b, a, 3.0, aspect=1.2, nose=0.2, nose_min=0.4, tail=0.85, canopy=0.12, engines=3, guns=False)
    barrel_tail(b, L, max(2.0, a * 0.9), 0.78)
    blade(b, L, a * 1.4, z0=0.7)
    hx, hy = int(a * 1.7) + 2, int(a * 1.4) + 2
    step = (L * 0.7) / loops
    for i in range(loops):
        z = int(L * 0.22 + i * step)
        frame(b, z, hx, hy)
        b.cylinder(hx - 1, -hy + 1, max(1.0, a * 0.5), z - 1, z + int(step) - 3, M_SEC)
    gondola(b, int(L * 0.25), int(L * 0.7), hy + 2, max(1.0, a * 0.7))


def bh_hauler_2(b, a):
    bh_hauler(b, a, loops=4)


def bh_borer(b, a):
    """Borer: two forward grapple arms, a gondola ore bin and a dorsal blade."""
    L = spine(b, a, 2.4, aspect=1.2, nose=0.3, nose_min=0.6, tail=0.8, canopy=0.4, engines=2, guns=False)
    barrel_tail(b, L, max(1.5, a * 0.9), 0.7)
    blade(b, L, a * 1.4)
    arm_x = int(a * 1.5) + 1
    b.box(arm_x + 1, -1, 0, 0, int(L * 0.5), M_DARK, x0=arm_x)
    b.strut(arm_x, 0, int(L * 0.45), int(L * 0.5))
    b.box(arm_x + 2, -2, 1, 0, 1, M_ACC, x0=arm_x - 1)
    gondola(b, int(L * 0.4), int(L * 0.9), int(a * 1.2) + 2, max(1.0, a * 0.7))
    b.row_start = 2


# --- gunships, corvette, battleship ----------------------------------------------------------------------------
def bh_corvette(b, a):
    """Corvette: a long spine under a tall sail, two wing tiers, a keel and a hanging gondola."""
    L = spine(b, a, 2.7, aspect=0.9, nose=0.3, nose_min=0.4, tail=0.8, canopy=0.25, engines=3)
    barrel_tail(b, L, max(2.5, a * 0.9))
    h = int(a * 0.35)
    kit.tiers(b, [(int(a) + 6, 2), (int(a) + 9, 3)], L * 0.3, 4, 0.5, 2, [h, -h])
    blade(b, L, a * 1.6, z0=0.25)
    blade(b, L, a * 1.0, z0=0.5, down=True)
    gondola(b, int(L * 0.55), L - 1, int(a * 1.0) + 3, max(1.5, a * 0.5))


def bh_battleship(b, a):
    """Battleship: four wing tiers stepping outward, a sail, a keel with a gondola cluster, ring frames."""
    L = spine(b, a, 3.2, aspect=0.75, nose=0.18, nose_min=0.35, tail=0.85, p=2.6, canopy=0.22, engines=5)
    barrel_tail(b, L, max(3.0, a * 0.9), 0.75)
    h = max(2, int(a * 0.3))
    plan = [(int(a) + 8, 3), (int(a) + 10, 3), (int(a) + 12, 2), (int(a) + 14, 2)]
    kit.tiers(b, plan, L * 0.2, 3, 0.15, 2, [h, -h])
    blade(b, L, a * 1.3, z0=0.2)
    blade(b, L, a * 1.0, z0=0.4, down=True)
    gondola(b, int(L * 0.4), int(L * 0.95), int(a * 0.9) + 3, max(2.0, a * 0.5))


NEW = (bh_turtle_2, bh_ferry, bh_ferry_2, bh_ferry_3,
       bh_hauler, bh_hauler_2, bh_borer, bh_corvette, bh_battleship)
kit.RECIPES.update({fn.__name__: fn for fn in NEW})


def hull_of(entry):
    key, klass, variant, speed, turn, mounts, voxels, shield, cargo, energy, _ = entry
    general = {"faction": "bounty_hunters", "archetype": klass, "maxSpeed": str(speed), "turnRate": str(turn)}
    target = {"energy": str(energy), "mounts": str(mounts), "targetVoxels": str(voxels), "shield": str(shield),
              "cargo": str(cargo)}
    return {"key": key, "faction": "bounty_hunters", "class": klass, "speed": speed, "turn": turn,
            "energy": str(energy), "mounts": str(mounts), "voxels": str(voxels),
            "modules": gen.modules(general, target, {}), "conquest": {"variant": str(variant)}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", default=str(ROOT / "prototypes/bounty_hunters"))
    parser.add_argument("--only", default="")
    args = parser.parse_args()
    raw = gen.read_ini(ROOT / "data/campaign/factions.ini")["bounty_hunters"]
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
        sheet.append(designs.render(dict(ship.visuals), 260, 200))
    if sheet:
        blank = bytes((13, 21, 31)) * 260 * 200
        sheet += [blank] * (-len(sheet) % 6)  # compose needs full rows
        width, height, image = designs.compose([sheet[i:i + 6] for i in range(0, len(sheet), 6)], 260, 200)
        designs.write_png(out / "sheet.png", width, height, image)
    (out / "roster.md").write_text("\n".join(rows) + "\n")


if __name__ == "__main__":
    main()
