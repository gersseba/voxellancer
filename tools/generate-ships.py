#!/usr/bin/env python3
"""Generates ships: the voxel model with its special voxels, the screenshot next to it and, for new ships, the INI.

Usage:
  tools/generate-ships.py                       every ship in data/campaign/roster.txt
  tools/generate-ships.py --only key,key        these ships (any ship with an entry in tools/ship-targets.ini)
  tools/generate-ships.py --create key --faction F --class C --speed N --turn N --energy N --mounts N --voxels N
                          --shield N --cargo N  write the configuration of a new ship, then generate it
  tools/generate-ships.py --refit key,key       keep the saved model and only re-place the special voxels
                                                (after reshaping a ship by hand, or after changing its stats)
  tools/generate-ships.py --crew key,key        keep the saved model and only re-place the crew stations
  --write-config                                also rewrite the ship INI (otherwise an existing one is kept)

Configuration: the ship INI (data/worldobjects/ships/<key>/<key>.ini) gives faction, class, speed and turn;
tools/ship-targets.ini gives the development-only mount count, voxel budget, shield, energy and cargo. A conquest.ini beside the ship (and the key in roster.txt) is only needed for the Conquest mode and
is written by hand. data/campaign/factions.ini gives the palette.

Required special voxels follow from the configuration: energy = capacity / 20, shield = rating / 20, cargo = hold
size (VOXEL_ENERGY and VOXEL_SHIELD below); they are placed in clusters inside the hull, cargo moving to the outside
if the interior is full. Every run checks the layout, the voxel counts and connectedness and saves <key>.png.
Ships are built from the part-kit designs of tools/ship-kit.py and ship-recipes.py, assigned per faction, class and variant in
tools/ship-blueprints.ini (see doc/12_ship_design_patterns.md). A ship without a blueprint, or one the blueprint
cannot carry, falls back to the extruded hull whose faction silhouette is defined in STYLES below. Generation is
deterministic.
"""

import argparse
import collections
import configparser
import importlib.util
import math
import pathlib
import random

ROOT = pathlib.Path(__file__).resolve().parents[1]
_spec = importlib.util.spec_from_file_location("ship_designs", ROOT / "tools/ship-designs.py")
designs = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(designs)
_spec = importlib.util.spec_from_file_location("ship_kit", ROOT / "tools/ship-kit.py")
kit = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(kit)

HULL = 0x010101  # a plain hull voxel; its visible color comes from the visuals
ARMOR, SHIELD, COCKPIT, HARDPOINT, ENGINE, FUEL, GENERATOR, CARGO = 0x0A00, 0x0B00, 0x0C00, 0x0D00, 0x0E00, 0x0F00, 0x1000, 0x1100
NEIGHBORS = ((1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0, 0, 1), (0, 0, -1))
# Base stat of one module voxel at Mk I (data/equipment/shield.ini and energy.ini [base]).
VOXEL_ENERGY, VOXEL_SHIELD = 20, 20
CREW = 0xC00C00  # the group is the role
CAPTAIN, GUNNER, ENGINEER, NAVIGATOR, TACTICIAN = range(5)
# Crew besides the captain, as crewRequired() in src/campaign/conquest/conquestcrew.cpp has it; a test compares them.
CREW_ROLES = {"Gunship": (GUNNER,), "Freighter": (ENGINEER,), "Corvette": (GUNNER, ENGINEER, NAVIGATOR),
              "Battleship": (GUNNER,) * 3 + (ENGINEER,) * 2 + (NAVIGATOR, TACTICIAN)}
GLASS = 0x66CCFF
GUNMETAL = 0x30343A

# length / width of the hull per class
RATIO = {"Fighter": 2.4, "HeavyFighter": 2.5, "Bomber": 2.0, "Courier": 2.6, "Freighter": 3.0, "Miner": 2.4,
         "Gunship": 3.0, "Corvette": 3.3, "Battleship": 3.6}
FIGHTER_TYPES = {"Fighter", "HeavyFighter", "Bomber"}

# p: cross-section exponent (2 oval, 4 boxy, 1.2 diamond); aspect: height / width; nose: fraction of the length that
# grows from the tip to full width; tail: width at the rear relative to the widest; wings: span relative to the body
Style = collections.namedtuple("Style", "p aspect nose tail wings")
STYLES = {
    "federation": Style(2.2, 0.55, 0.35, 0.75, 1.7),
    "alliance": Style(4.0, 0.65, 0.20, 1.0, 0.0),
    "union": Style(2.0, 0.35, 0.50, 0.55, 1.4),
    "kingdom": Style(3.0, 0.75, 0.25, 0.95, 0.0),
    "trade_federation": Style(3.2, 0.85, 0.15, 1.0, 0.0),
    "bounty_hunters": Style(2.0, 1.7, 0.40, 0.65, 0.0),
    "rogues": Style(3.0, 0.6, 0.25, 0.85, 1.4),
    "syndicate": Style(1.3, 0.45, 0.40, 0.6, 2.0),
    "ashen": Style(2.0, 0.6, 0.45, 0.4, 0.0),
}


def rgb(text):
    return int(text, 16)


def shade(color, factor):
    channels = [min(255, int(((color >> shift) & 255) * factor)) for shift in (16, 8, 0)]
    return channels[0] << 16 | channels[1] << 8 | channels[2]


def read_ini(path):
    config = configparser.ConfigParser(interpolation=None)
    config.optionxform = str  # keys are case sensitive
    config.read(path)
    return config


def roster_keys():
    lines = (ROOT / "data/campaign/roster.txt").read_text().splitlines()
    return [line.split("#")[0].strip() for line in lines if line.split("#")[0].strip()]


def modules(general, target, conquest):
    """Module voxels a hull needs: stats are the voxel count times the Mk I base stat of one voxel.
    Shield and cargo are inputs of the generator only, from the ship's entry in ship-targets.ini: the game derives
    them from the voxels afterwards."""
    shield = target.get("shield", "0")
    cargo = target.get("cargo", "0")
    return {"energy": math.ceil(float(target["energy"]) / VOXEL_ENERGY),
            "shield": math.ceil(float(shield) / VOXEL_SHIELD), "cargo": int(cargo)}


def load_hull(key):
    """The generator's view of a ship: its INI, its conquest.ini if any, and the development-only targets."""
    folder = ROOT / "data/worldobjects/ships" / key
    general = read_ini(folder / f"{key}.ini")["general"]
    target = read_ini(ROOT / "tools/ship-targets.ini")[key]
    conquest_path = folder / "conquest.ini"
    conquest = dict(read_ini(conquest_path)["conquest"]) if conquest_path.exists() else {}
    return {"key": key, "faction": general["faction"], "class": general["archetype"], "speed": general["maxSpeed"],
            "turn": general["turnRate"], "energy": target["energy"], "mounts": target["mounts"],
            "voxels": target["targetVoxels"], "modules": modules(general, target, conquest), "conquest": conquest}


def create_config(args):
    """Writes the configuration of a new ship: its target entry and, below, its INI from write_ship."""
    key = args.create
    folder = ROOT / "data/worldobjects/ships" / key
    if (folder / f"{key}.ini").exists():
        raise SystemExit(f"{key} already exists; edit its configuration by hand or use --refit")
    folder.mkdir(exist_ok=True)
    (folder / f"{key}.ini").write_text("\n".join([
        "[general]", f"faction={args.faction}", f"archetype={args.klass}", f"maxSpeed={args.speed}",
        f"turnRate={args.turn}", ""]))
    targets = ROOT / "tools/ship-targets.ini"
    targets.write_text(targets.read_text().rstrip("\n") + f"\n\n[{key}]\nmounts={args.mounts}\n"
                       f"targetVoxels={args.voxels}\nshield={args.shield}\ncargo={args.cargo}\nenergy={args.energy}\n")


class Ship:
    """One model under construction: voxel codes and visual colors in free integer coordinates."""

    def __init__(self, hull, palette, style, rng):
        self.hull, self.palette, self.style, self.rng = hull, palette, style, rng
        self.cells = {}
        self.visuals = {}
        self.klass = hull["class"]
        self.mounts = int(hull["mounts"])
        self.pairs = self.mounts // 2
        self.centre = self.mounts % 2

    def put(self, cell, code, color):
        self.cells[cell] = code
        self.visuals[cell] = color

    def edge(self, y, z, sign):
        xs = [x * sign for (x, yy, zz) in self.cells if yy == y and zz == z and x * sign >= 0]
        return max(xs) if xs else None


def row_widths(a, length, style):
    """Half width factor of every row: from the nose tip, full width, then the tail."""
    widths = []
    for z in range(length):
        t = (z + 0.5) / length
        if t < style.nose:
            f = max(1.0 / a, 0.14 + 0.86 * (t / style.nose) ** 0.8)
        elif t < 0.8:
            f = 1.0
        else:
            f = 1.0 - (1.0 - style.tail) * (t - 0.8) / 0.2
        widths.append(min(1.0, f))
    return widths


def body(ship, a, length):
    style = ship.style
    for z, f in enumerate(row_widths(a, length, style)):
        half_w = a * f + 0.35
        half_h = a * style.aspect * f + 0.35
        top = int(half_h)
        for y in range(-top, top + 1):
            reach = half_w * max(0.0, 1.0 - (abs(y) / half_h) ** style.p) ** (1.0 / style.p)
            for x in range(0, int(reach + 1e-9) + 1):
                for sign in ((1, -1) if x else (1,)):
                    ship.put((sign * x, y, z), HULL, 0)


def weapon_rows(ship, length):
    first = getattr(ship, "row_start", None)
    first = (first + (3 if ship.centre else 0)) if first is not None else (3 if ship.centre else 2)
    return [first + 3 * i for i in range(ship.pairs)]


def min_length(ship):
    rows = weapon_rows(ship, 0)
    return max(12, int(math.ceil((rows[-1] + 3) / 0.6)) if rows else 12)


def add_features(ship, a, length):
    """Fins, wings, pods and other silhouette features of the faction."""
    rng, style, key = ship.rng, ship.style, ship.hull["faction"]
    top = {}
    bottom = {}
    for (x, y, z) in ship.cells:
        if x == 0:
            top[z] = max(top.get(z, -99), y)
            bottom[z] = min(bottom.get(z, 99), y)
    big = ship.klass in ("Freighter", "Corvette", "Battleship", "Gunship")

    def fin(z0, z1, height, down=False):
        for z in range(int(z0), int(z1)):
            if z not in top:
                continue
            reach = (z - z0) / max(1, z1 - z0)
            for h in range(1, max(1, int(height * (0.4 + 0.6 * reach))) + 1):
                y = bottom[z] - h if down else top[z] + h
                ship.put((0, y, z), HULL, 0)

    def wing(z0, z1, span):
        for z in range(int(z0), int(z1)):
            edge = ship.edge(0, z, 1)
            if edge is None:
                continue
            # swept back: the tip grows from the root toward the tail
            reach = int(min(span, (z - z0) / 0.9 + 1))
            for x in range(1, reach + 1):
                for sign in (1, -1):
                    ship.put((sign * (edge + x), 0, z), HULL, 0)

    def pods(z0, z1, count, width, height):
        step = max(1, (z1 - z0) // max(1, count))
        for i in range(count):
            za = z0 + i * step
            for z in range(za, min(z1, za + step - 1)):
                for y in range(-height, height + 1):
                    edge = ship.edge(y, z, 1)
                    if edge is None:
                        continue
                    for w in range(1, width + 1):
                        for sign in (1, -1):
                            ship.put((sign * (edge + w), y, z), HULL, 1 + i % 2)

    if key == "federation":
        if style.wings and not big:
            wing(length * 0.62, length * 0.95, a * 0.7)
        fin(length * 0.75, length * 0.98, max(1, a * 0.4))
    elif key == "alliance":
        pods(int(length * 0.25), int(length * 0.8), 1 + length // 30, 1, max(1, int(a * 0.3)))
    elif key == "union":
        fin(length * 0.7, length * 0.99, a * 0.9)
        wing(length * 0.7, length * 0.95, a * 0.5)
    elif key == "kingdom":
        fin(length * 0.4, length * 0.75, max(1, a * 0.25))
        pods(int(length * 0.3), int(length * 0.7), 1, 1, max(1, int(a * 0.25)))
    elif key == "trade_federation":
        if ship.klass in ("Courier", "Freighter", "Miner"):
            pods(int(length * 0.2), int(length * 0.88), 2 + length // 18, max(1, int(a * 0.5)), max(1, int(a * 0.35)))
        else:
            pods(int(length * 0.3), int(length * 0.8), 1, 1, max(1, int(a * 0.3)))
    elif key == "bounty_hunters":
        fin(length * 0.45, length * 0.98, max(2, a * 0.8))
        fin(length * 0.55, length * 0.98, max(2, a * 0.6), down=True)
    elif key == "syndicate":
        wing(length * 0.55, length * 0.95, a * 1.1)
        fin(length * 0.8, length * 0.99, max(1, a * 0.5))
    elif key == "rogues":
        for _ in range(3 + length // 8):
            side = rng.choice((1, -1))
            z = rng.randrange(2, length - 1)
            y = rng.randrange(-int(a * ship.style.aspect), int(a * ship.style.aspect) + 1)
            edge = ship.edge(y, z, side)
            if edge is None:
                continue
            for dx in range(1, rng.randint(1, 3) + 1):
                for dz in range(rng.randint(1, 3)):
                    ship.put((side * (edge + dx), y, min(length - 1, z + dz)), HULL, 1 + rng.randint(0, 1))
        if style.wings:
            wing(length * 0.65, length * 0.95, a * 0.5)
    elif key == "ashen":
        for _ in range(4 + length // 6):
            side = rng.choice((1, -1))
            z = rng.randrange(3, length - 1)
            y = rng.randrange(-int(a * ship.style.aspect), int(a * ship.style.aspect) + 1)
            edge = ship.edge(y, z, side)
            if edge is None:
                continue
            for dx in range(1, rng.randint(1, 2 + int(a / 6)) + 1):
                ship.put((side * (edge + dx), y, z), HULL, 2)
        for z in range(int(length * 0.3), int(length * 0.95), 3):
            if z in top:
                for h in range(1, 1 + rng.randint(1, 2 + int(a / 8))):
                    ship.put((0, top[z] + h, z), HULL, 2)
        # asymmetric: one flank grows an extra ridge
        side = rng.choice((1, -1))
        for z in range(int(length * 0.35), int(length * 0.7)):
            edge = ship.edge(0, z, side)
            if edge is not None:
                ship.put((side * (edge + 1), 0, z), HULL, 1)


def place_weapons(ship, length):
    """Hardpoints on pylons beside the hull. Each one sees clear space ahead and above."""
    taken = {}  # (side, y) -> farthest pylon so far, so a later one never fires into an earlier one
    levels = (0, 1, -1) if ship.klass not in FIGHTER_TYPES else (0, 1)
    group = 0
    rows = weapon_rows(ship, length)
    if ship.centre:
        z = 0
        column = [y for (x, y, zz) in ship.cells if x == 0 and zz == z]
        y = max(column)
        ship.put((0, y, z), HARDPOINT | group % 16, 0)
        group += 1
    row_max = {1: collections.defaultdict(int), -1: collections.defaultdict(int)}
    for (x, _, z) in ship.cells:
        side = 1 if x >= 0 else -1
        row_max[side][z] = max(row_max[side][z], abs(x))
    for index, z in enumerate(rows):
        y = levels[index % len(levels)]
        for side in (1, -1):
            reach = max(row_max[side][zz] for zz in range(0, z + 1))
            xe = max(reach, taken.get((side, y), 0)) + 1
            for x in range(0, xe + 1):
                if (side * x, y, z) not in ship.cells:
                    ship.put((side * x, y, z), HULL, 3)
            ship.put((side * xe, y, z), HARDPOINT | group % 16, 0)
            taken[side, y] = xe
            group += 1


def interior_of(cells):
    return {c for c, code in cells.items() if code == HULL and all(
        (c[0] + dx, c[1] + dy, c[2] + dz) in cells for dx, dy, dz in NEIGHBORS)}


def place_crew(ship, color=None):
    """A station for everyone besides the captain, apart from each other so that one hit does not take two: gunners
    along the sides, engineers aft, the navigator forward, the tactician behind the captain. Returns the cells."""
    cells = ship.cells
    free = interior_of(cells) or {c for c, code in cells.items() if code == HULL}
    low, high = ([pick(c[i] for c in cells) for i in range(3)] for pick in (min, max))
    size = [high[i] - low[i] for i in range(3)]
    taken = [c for c, code in cells.items() if code >> 8 == CREW >> 8]
    placed = []
    roles = CREW_ROLES.get(ship.klass, ())
    for role in sorted(set(roles)):
        count = roles.count(role)
        for index in range(count):
            spread = index - (count - 1) / 2
            side = 0 if count == 1 else 0.2 * (1 if index % 2 else -1)
            along = {GUNNER: -0.15 + 0.2 * (spread + (count > 1)), ENGINEER: 0.28, NAVIGATOR: -0.32, TACTICIAN: 0.14}[role]
            want = ((low[0] + high[0]) / 2 + side * size[0], (low[1] + high[1]) / 2,
                    (low[2] + high[2]) / 2 + along * size[2])

            def distance(a, b):
                return sum((a[i] - b[i]) ** 2 for i in range(3))

            apart = next(pool for gap in (16, 9, 4, 1, 0) for pool in
                         [[c for c in free if all(distance(c, t) >= gap for t in taken)]] if pool)
            cell = min(apart, key=lambda c: (distance(c, want), c))
            free.discard(cell)
            taken.append(cell)
            placed.append(cell)
            ship.put(cell, CREW | role, ship.visuals[cell] if color is None else color)
    return placed


def place_special(ship):
    """The special voxels of the configuration: crew, energy, shield, fuel and cargo, in clusters inside the hull."""
    cells = ship.cells
    xs = [x for x, _, _ in cells]
    zs = [z for _, _, z in cells]
    xc, zc = (min(xs) + max(xs)) / 2, (min(zs) + max(zs)) / 2
    interior = interior_of(cells)
    secondary = shade(ship.palette["secondary"], 0.8)

    def grow(free, count, key, code, color):
        """Place `count` voxels in clusters: a block grown from the preferred free cell, then the next block."""
        placed = 0
        while placed < count and free:
            seed = min(free, key=key)
            queue = [(0, seed)]
            seen = {seed}
            while queue and placed < count:
                queue.sort(key=lambda item: (item[0], item[1]))
                _, cell = queue.pop(0)
                free.discard(cell)
                ship.put(cell, code, color)
                placed += 1
                for dx, dy, dz in NEIGHBORS:
                    nxt = (cell[0] + dx, cell[1] + dy, cell[2] + dz)
                    if nxt in free and nxt not in seen:
                        seen.add(nxt)
                        queue.append(((nxt[0] - seed[0]) ** 2 + (nxt[1] - seed[1]) ** 2 + (nxt[2] - seed[2]) ** 2, nxt))
        return placed

    free = set(interior)
    core = min(free or interior, key=lambda c: (abs(c[0] - xc) + abs(c[1]) * 1.5 + abs(c[2] - zc) * 0.6, c))
    free.discard(core)
    ship.put(core, CREW | CAPTAIN, secondary)
    free.difference_update(place_crew(ship, secondary))
    need = ship.hull["modules"]
    # generators sit aft, shields forward, cargo and fuel in between; each as a few big blocks
    grow(free, need["energy"], lambda c: (-c[2], abs(c[0]), c[1]), GENERATOR, secondary)
    grow(free, need["shield"], lambda c: (c[2], abs(c[0]), c[1]), SHIELD, secondary)
    grow(free, 1 + ship.mounts // 4, lambda c: (abs(c[2] - zc), abs(c[0]), c[1]), FUEL, secondary)
    left = need["cargo"] - grow(free, need["cargo"], lambda c: (abs(c[2] - zc), -abs(c[0]), c[1]), CARGO, secondary)
    if left:  # the interior is full: the rest of the hold goes on the outside
        outside = {c for c, code in cells.items() if code == HULL and c not in interior}
        grow(outside, left, lambda c: (abs(c[2] - zc), -abs(c[0]), c[1]), CARGO, secondary)
        ship.outside_cargo = left
    free.clear()


def place_modules(ship, length):
    cells = ship.cells
    zs = [z for _, _, z in cells]
    place_special(ship)

    # the cockpit: the topmost hull voxel of the spine, a quarter of the way back
    zc = int(length * 0.28)
    spine = [y for (x, y, z), code in cells.items() if x == 0 and z == zc and code == HULL]
    ship.put((0, max(spine), zc), COCKPIT, GLASS)

    # engines on the aft face
    zmax = max(zs)
    count = 1 + (ship.mounts >= 6) + (ship.mounts >= 10) + (ship.mounts >= 20)
    row = sorted(x for (x, y, z), code in cells.items() if z == zmax and y == 0 and code == HULL)
    step = max(2, int(2 * (max(row) if row else 0) * 0.7 / max(1, count - 1))) if count > 1 else 0
    for i in range(count):
        want = (i - (count - 1) / 2) * step
        if not row:
            break
        x = min(row, key=lambda v: abs(v - want))
        row.remove(x)
        ship.put((x, 0, zmax), ENGINE, ship.palette["accent"])
    add_engines(ship, ship.palette["accent"], engine_target(len(ship.cells)))


def engine_target(voxels):
    """Guideline: one engine voxel per 100 hull voxels (rounded), so no single hit takes the drive out."""
    return max(1, round(voxels / 100))


def add_engines(ship, accent, target):
    """Tops up the engines to `target` on the rear-facing hull voxels near the tail, mirrored and spread out."""
    cells = ship.cells
    have = sum(1 for code in cells.values() if code == ENGINE)
    if have >= target:
        return
    zmax = max(z for _, _, z in cells)
    guns = {(x, y + 1, z) for (x, y, z), code in cells.items() if code >> 8 == 0x0D}
    def candidates(depth):
        return [(x, y, z) for (x, y, z), code in cells.items()
                if code == HULL and x >= 0 and z >= zmax - depth and (x, y, z + 1) not in cells and (x, y, z) not in guns
                and cells.get((-x, y, z)) == HULL]
    depth = 4
    pool = candidates(depth)
    while len(pool) * 2 < target - have and depth < 60:   # tentacled tails reach the rear with few cells
        depth += 4
        pool = candidates(depth)
    chosen = [c for c in cells if cells[c] == ENGINE]
    while have < target and pool:
        def spread(c):
            near = min((abs(c[0] - e[0]) + abs(c[1] - e[1]) for e in chosen), default=99)
            return (min(near, 6), c[2], -abs(c[0]))
        pick = max(pool, key=spread)
        pool.remove(pick)
        x, y, z = pick
        mirror = {(x, y, z), (-x, y, z)}
        if have + len(mirror) > target:
            continue
        for cell in mirror:
            ship.put(cell, ENGINE, accent)
            chosen.append(cell)
        have += len(mirror)


def paint(ship):
    palette = ship.palette
    ys = [y for _, y, _ in ship.cells]
    ylow, yhigh = min(ys), max(ys)
    zs = [z for _, _, z in ship.cells]
    zmax = max(zs)
    for cell, code in list(ship.cells.items()):
        if code != HULL:
            continue
        x, y, z = cell
        marker = ship.visuals[cell]
        color = palette["hull"]
        if marker == 1:
            color = palette["secondary"]
        elif marker == 2:
            color = palette["accent"]
        elif marker == 3:
            color = shade(palette["secondary"], 0.9)
        elif y >= yhigh - 1 and abs(x) <= 1 and z % 7 < 4:
            color = palette["secondary"]
        elif z >= zmax - 1:
            color = shade(palette["accent"], 0.8)
        elif z <= 1:
            color = palette["accent"]
        key = ship.hull["faction"]
        if key == "rogues" and ship.rng.random() < 0.18:
            color = ship.rng.choice((palette["secondary"], shade(palette["hull"], 1.3), palette["accent"]))
        if key == "ashen" and (x + z) % 9 == 0:
            color = palette["secondary"]
        if key == "syndicate" and abs(x) == 2 and z % 5 < 2:
            color = palette["secondary"]
        light = 0.82 + 0.18 * (y - ylow) / max(1, yhigh - ylow)
        ship.visuals[cell] = shade(color, light)
    for cell, code in ship.cells.items():
        if code & 0xFF00 == HARDPOINT:
            ship.visuals[cell] = GUNMETAL


def build(hull, palette, a):
    rng = random.Random(hull["key"])
    style = STYLES[hull["faction"]]
    ship = Ship(hull, palette, style, rng)
    length = max(int(round(RATIO[ship.klass] * (2 * a + 1))), min_length(ship))
    body(ship, a, length)
    add_features(ship, a, length)
    # the tail must hold the engines even on a pinched hull
    place_weapons(ship, length)
    place_modules(ship, length)
    paint(ship)
    return ship, length


def solve(hull, palette):
    """The blueprint design of the ship (tools/ship-blueprints.ini) or, when it has none or cannot carry the
    mounts, the generic extruded hull."""
    blueprint = kit.recipe_for(hull)
    if blueprint:
        try:
            ship = kit.solve(hull, palette, *blueprint)
            notes = kit.check(hull, ship)
        except (ValueError, AssertionError) as error:
            notes = [str(error)]
        if not notes:
            return ship, 0
        print(f"  note: {hull['key']}: blueprint {blueprint[0]} unusable ({'; '.join(notes)}), generic hull used")
    return solve_generic(hull, palette)


def solve_generic(hull, palette):
    """Finds the width at which the model has the target number of voxels."""
    target = int(hull["voxels"])
    low, high = 1.5, 40.0
    best = None
    for _ in range(16):
        mid = (low + high) / 2
        ship, length = build(hull, palette, mid)
        error = len(ship.cells) - target
        if best is None or abs(error) < abs(best[0]):
            best = (error, ship, length)
        if error > 0:
            high = mid
        else:
            low = mid
    return best[1], best[2]


def write_ship(hull, ship, write_config=False):
    key = hull["key"]
    folder = ROOT / "data/worldobjects/ships" / key
    folder.mkdir(exist_ok=True)
    xs = [c[0] for c in ship.cells]
    ys = [c[1] for c in ship.cells]
    zs = [c[2] for c in ship.cells]
    ox, oy, oz = min(xs), min(ys), min(zs)
    dimensions = (max(xs) - ox + 1, max(ys) - oy + 1, max(zs) - oz + 1)
    voxels = {(x - ox, y - oy, z - oz): code for (x, y, z), code in ship.cells.items()}
    visuals = {(x - ox, y - oy, z - oz): color for (x, y, z), color in ship.visuals.items()}
    designs.write_cluster(folder / f"{key}.vxl", dimensions, voxels, visuals)
    ini = folder / f"{key}.ini"
    if ini.exists() and "[hardpointGroup0]" in ini.read_text() and not write_config:
        return voxels, dimensions, visuals   # the configuration stays as it is unless asked for
    mounts = int(hull["mounts"])
    big = hull["class"] not in FIGHTER_TYPES
    lines = [
        "[general]", "type=ship", f"faction={hull['faction']}", f"archetype={hull['class']}",
        f"maxSpeed={hull['speed']}", f"turnRate={hull['turn']}",
        "shield_type=SPHERE", f"voxelcluster={key}.vxl",
        f"contactName={key.upper()}", "",
    ]
    for group in range(min(mounts, 16)):
        lines += [f"[hardpointGroup{group}]",
                  "direction=0.0,0.0,-1.0", f"fieldOfAim={70 if big else 90} DEG", ""]
    lines += ["[engineslotGroup0]", "direction=0.0,0.0,1.0", ""]
    ini.write_text("\n".join(lines))
    return voxels, dimensions, visuals


def refit(hull, palette):
    """Takes the saved model of a ship and re-places its special voxels for its configuration, leaving the
    hull, cockpit, engines and weapons as they are. Use it after reshaping a ship by hand."""
    key = hull["key"]
    _, voxels, visuals = designs.read_cluster(ROOT / "data/worldobjects/ships" / key / f"{key}.vxl", True)
    ship = Ship(hull, palette, STYLES[hull["faction"]], random.Random(key))
    module_prefixes = {SHIELD >> 8, GENERATOR >> 8, FUEL >> 8, CARGO >> 8, CREW >> 8}
    for cell, code in voxels.items():
        if code >> 8 in module_prefixes or code >> 8 not in designs.ROLE_PREFIXES:
            ship.put(cell, HULL, visuals[cell] if code >> 8 not in module_prefixes else palette["hull"])
        else:
            ship.put(cell, code, visuals[cell])
    place_special(ship)
    return ship


def station_crew(hull, palette):
    """Gives the saved model of a ship its crew stations and leaves everything else, paint included, as it is."""
    key = hull["key"]
    path = ROOT / "data/worldobjects/ships" / key / f"{key}.vxl"
    dimensions, voxels, visuals = designs.read_cluster(path, True)
    ship = Ship(hull, palette, STYLES[hull["faction"]], random.Random(key))
    for cell, code in voxels.items():
        crew = code >> 8 == CREW >> 8 and code != CREW | CAPTAIN
        ship.put(cell, HULL if crew or code >> 8 not in designs.ROLE_PREFIXES else code, visuals[cell])
    place_crew(ship)
    designs.write_cluster(path, dimensions, ship.cells, ship.visuals)
    return ship


def check_ship(hull, voxels, ship):
    key = hull["key"]
    designs.check_layout(key, voxels, designs.weapon_directions(key), central=False)
    assert designs.connected(voxels), f"{key}: hull is not connected"
    hardpoints = sum(1 for code in voxels.values() if code >> 8 == 0x0D)
    assert hardpoints == int(hull["mounts"]), f"{key}: {hardpoints} hardpoints"
    crew = sorted(code & 255 for code in voxels.values() if code >> 8 == CREW >> 8)
    assert crew == sorted((CAPTAIN, *CREW_ROLES.get(hull["class"], ()))), f"{key}: crew stations {crew}"
    for name, prefix in (("energy", 0x10), ("shield", 0x0B), ("cargo", 0x11)):
        built = sum(1 for code in voxels.values() if code >> 8 == prefix)
        assert built == hull["modules"][name], f"{key}: {built} {name} voxels, wanted {hull['modules'][name]}"
    if getattr(ship, "outside_cargo", 0):
        print(f"  note: {key} keeps {ship.outside_cargo} cargo voxels on the outside")


kit.bind(globals())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--only", default="", help="ship keys to generate; default is the whole roster")
    parser.add_argument("--refit", default="", help="keys of ships whose special voxels are re-placed in their saved model")
    parser.add_argument("--crew", default="", help="keys of ships whose crew stations are re-placed in their saved model")
    parser.add_argument("--write-config", action="store_true", help="rewrite the ship INI too")
    parser.add_argument("--sheet", default="")
    parser.add_argument("--create", default="", help="key of a new ship to configure and generate")
    for name, default in (("faction", "federation"), ("klass", "Fighter"), ("speed", "110"), ("turn", "150"),
                          ("energy", "300"), ("mounts", "3"), ("voxels", "300"), ("shield", "200"), ("cargo", "6")):
        parser.add_argument("--" + name.replace("klass", "class"), dest=name, default=default)
    args = parser.parse_args()
    factions = read_ini(ROOT / "data/campaign/factions.ini")
    if args.create:
        create_config(args)
        args.only, args.write_config = args.create, True
    refits = set(filter(None, args.refit.split(",")))
    only = set(filter(None, args.only.split(","))) | refits
    for key in filter(None, args.crew.split(",")):
        hull = load_hull(key)
        palette = {name: rgb(factions[hull["faction"]][name]) for name in ("hull", "secondary", "accent")}
        ship = station_crew(hull, palette)
        check_ship(hull, ship.cells, ship)
        print(f"{key:12} {hull['class']:13} crew {1 + len(CREW_ROLES.get(hull['class'], ()))}")
    if args.crew and not only:
        return
    sheet = []
    for key in sorted(only) if only else roster_keys():
        hull = load_hull(key)
        raw = factions[hull["faction"]]
        palette = {name: rgb(raw[name]) for name in ("hull", "secondary", "accent")}
        if key in refits:
            ship = refit(hull, palette)
        else:
            ship, _ = solve(hull, palette)
        voxels, dimensions, visuals = write_ship(hull, ship, args.write_config)
        check_ship(hull, voxels, ship)
        # every ship gets its screenshot next to the model
        _, _, shown = designs.read_cluster(ROOT / "data/worldobjects/ships" / key / f"{key}.vxl", True)
        designs.write_png(ROOT / "data/worldobjects/ships" / key / f"{key}.png", 640, 400,
                          designs.render(shown, 640, 400))
        print(f"{key:12} {hull['faction']:17} {hull['class']:13} voxels {len(voxels):5} / {hull['voxels']:>5} dims {dimensions}")
        if args.sheet:
            sheet.append(designs.render(shown, 260, 200))
    if args.sheet and sheet:
        width, height, image = designs.compose([sheet[i:i + 6] for i in range(0, len(sheet), 6)], 260, 200)
        designs.write_png(pathlib.Path(args.sheet), width, height, image)


if __name__ == "__main__":
    main()
