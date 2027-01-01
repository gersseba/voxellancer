"""The part kit of the ship generator: recipes that build a ship silhouette from reusable parts.

Loaded by tools/generate-ships.py, which injects its own helpers with bind(). Which recipe builds which ship is data,
not code: tools/ship-blueprints.ini maps (faction, class, variant) to a recipe and gives every faction a look
(proportions). The design rules behind the recipes are in doc/12_ship_design_patterns.md.

Coordinates: x across (mirrored about 0), y up, z from the nose (low) to the tail (high).
Every recipe builds the whole hull for a core half width `a`; solve() searches `a` until the voxel budget is met.
Hardpoints are single voxels at the tip of a visible barrel, so a gun is always readable as a gun; arm() distributes
the ship's mounts over the gun slots a recipe offers (a nose gun for an odd count, then one pair per step).
"""

import importlib.util
import math
import pathlib
import random
import types

gen = None  # the module namespace of generate-ships.py, set by bind()
M_HULL, M_SEC, M_ACC, M_DARK, M_GLASS = range(5)  # what a voxel is painted with
DARK, GLASS_COLOR = 0x3A4048, 0x0E141C
DEFAULT_LOOK = {"length": 1.0, "aspect": 1.0, "boxy": 1.0, "span": 1.0}


def bind(namespace):
    global gen
    gen = types.SimpleNamespace(**namespace)


class Builder:
    """Part-kit primitives on top of the generator's Ship."""

    def __init__(self, ship, look):
        self.ship, self.look = ship, look
        self.cells = ship.cells
        self.engines = 1
        self.engine_xmax = 99
        self.zend = 0
        self.zcockpit = 0
        self.row_start = 2
        self.custom_weapons = False
        self.slots = []
        self.groups = 0
        self.sides = (1, -1)     # which sides put() and hardpoint() build; one side only for a lopsided ship
        self.lopsided = False    # guns are handed out one by one instead of in mirrored pairs

    def L(self, a, ratio):
        return int(round(ratio * self.look["length"] * (2 * a + 1)))

    def put(self, x, y, z, mark=M_HULL, over=False):
        for sign in (self.sides if x else (1,)):
            cell = (sign * x, y, z)
            if over or cell not in self.cells:
                self.ship.put(cell, gen.HULL, mark)

    def top(self, x, z):
        ys = [c[1] for c in self.cells if c[0] == x and c[2] == z]
        return max(ys) if ys else None

    def bottom(self, x, z):
        ys = [c[1] for c in self.cells if c[0] == x and c[2] == z]
        return min(ys) if ys else None

    # --- primitives -------------------------------------------------------------------------------------------
    def box(self, hx, y0, y1, z0, z1, mark=M_HULL, x0=0):
        for z in range(z0, z1 + 1):
            for y in range(y0, y1 + 1):
                for x in range(x0, hx + 1):
                    self.put(x, y, z, mark)

    def body(self, z0, z1, a, aspect, p, nose, nose_min, tail, mark=M_HULL, yc=0):
        aspect, p = aspect * self.look["aspect"], p * self.look["boxy"]
        for z in range(z0, z1 + 1):
            t = (z - z0) / max(1, z1 - z0)
            f = nose_min + (1 - nose_min) * (t / nose) ** 0.8 if t < nose else 1.0
            if t > 0.8:
                f *= 1 - (1 - tail) * (t - 0.8) / 0.2
            half_w, half_h = a * f + 0.35, a * aspect * f + 0.35
            for y in range(-int(half_h), int(half_h) + 1):
                reach = half_w * max(0.0, 1.0 - (abs(y) / half_h) ** p) ** (1.0 / p)
                for x in range(0, int(reach + 1e-9) + 1):
                    self.put(x, y + yc, z, mark)

    def spike(self, z0, z1, radius, xc=0, yc=0, mark=M_HULL):
        for z in range(z0, z1 + 1):
            r = radius * (z - z0) / max(1, z1 - z0)
            for y in range(-int(r), int(r) + 1):
                for x in range(-int(r), int(r) + 1):
                    if x * x + y * y <= r * r + 0.3:
                        self.put(abs(xc + x) if xc + x >= 0 or xc == 0 else abs(xc + x), yc + y, z, mark)

    def cylinder(self, xc, yc, radius, z0, z1, mark=M_HULL, taper=0.0):
        for z in range(z0, z1 + 1):
            r = radius * (1 - taper * (z - z0) / max(1, z1 - z0))
            for dy in range(-int(r), int(r) + 1):
                for dx in range(-int(r), int(r) + 1):
                    if dx * dx + dy * dy <= r * r + 0.5:
                        self.put(xc + dx, yc + dy, z, mark)

    def strut(self, x1, y, z0, z1, mark=M_SEC):
        for z in range(z0, z1 + 1):
            for x in range(0, x1 + 1):
                self.put(x, y, z, mark)

    def nacelle(self, xc, yc, radius, z0, z1, mark=M_HULL, strut=True):
        self.cylinder(xc, yc, radius, z0, z1, mark)
        self.cylinder(xc, yc, max(0.5, radius * 0.5), z1, z1 + 2, M_ACC)
        if strut:
            mid = (z0 + z1) // 2
            self.strut(xc, yc, mid - 1, mid + 1)

    def pod(self, xc, yc, hw, hh, z0, z1, mark=M_HULL, strut=True):
        self.box(xc + hw, yc - hh, yc + hh, z0, z1, mark, x0=max(0, xc - hw))
        if strut and xc - hw > 1:
            mid = (z0 + z1) // 2
            self.strut(xc - hw, yc, mid - 1, mid + 1)

    def wing(self, z_lead, z_trail, span, sweep, trail_sweep=0.0, thick=1, yoff=0, dihedral=0.0, tip=True, lead_mark=M_SEC):
        for x in range(1, int(span) + 1):
            lead = z_lead + int(sweep * x)
            trail = z_trail + int(trail_sweep * x)
            if lead > trail:
                break
            y = yoff + int(round(dihedral * x))
            for z in range(lead, trail + 1):
                for t in range(thick):
                    mark = M_ACC if tip and x >= span - 1 else (lead_mark if z == lead else M_HULL)
                    self.put(x, y + t, z, mark)

    def fin(self, z_lead, z_trail, height, sweep=0.5, down=False, x=0, thick=0, mark=M_HULL):
        for z in range(int(z_lead), int(z_trail) + 1):
            base = self.bottom(x, z) if down else self.top(x, z)
            if base is None:
                base = self.bottom(0, z) if down else self.top(0, z)
            if base is None:
                continue
            h = int(height * min(1.0, (z - z_lead) / max(1, (z_trail - z_lead) * 0.6) + 0.25))
            for k in range(1, h + 1):
                for dx in range(0, thick + 1):
                    self.put(x + dx, base - k if down else base + k, z, M_SEC if k == h else mark)

    def ridge(self, z0, z1, hx, height, mark=M_SEC, taper_ends=True):
        for z in range(int(z0), int(z1) + 1):
            h = height
            if taper_ends:
                h = max(1, min(height, int(min(z - z0 + 1, z1 - z + 1) * 1.2)))
            for x in range(0, hx + 1):
                base = self.top(x, z)
                if base is None:
                    base = self.top(0, z)
                if base is None:
                    continue
                for k in range(1, h + 1):
                    self.put(x, base + k, z, mark)

    def tailfan(self, angles, length, r0, r1, thick=1):
        zend = self.zend
        for angle in angles:
            sx, sy = math.sin(math.radians(angle)), math.cos(math.radians(angle))
            for k in range(-2, length + 1):
                r = (r0 + (r1 - r0) * k / max(1, length)) * (1 if k >= 0 else 0.5)
                for w in range(thick):
                    cx, cy = int(round((r + w) * sx)), int(round((r + w) * sy))
                    self.put(cx, cy, zend + k, M_ACC if k >= length - 1 else M_HULL)
                    self.put(cx, cy + 1, zend + k, M_HULL)
                    self.put(cx + 1, cy, zend + k, M_HULL)
                    self.put(cx + 1, cy + 1, zend + k, M_HULL)

    def canopy(self, zc, length, half_w, mark=M_GLASS):
        z0, z1 = zc - length // 2, zc + (length + 1) // 2
        for z in range(z0, z1 + 1):
            for x in range(0, half_w + 1):
                y = self.top(x, z)
                if y is None:
                    continue
                edge = z in (z0, z1) or x == half_w or (z - z0) % 4 == 0
                self.put(x, y, z, M_SEC if edge else mark, over=True)
        self.zcockpit = zc

    def carve(self, z0, z1, y_below):
        for cell in [c for c in self.cells if z0 <= c[2] <= z1 and c[1] < y_below]:
            del self.cells[cell]
            self.ship.visuals.pop(cell, None)

    def hardpoint(self, x, y, z):
        """A mirrored pair of hardpoints; every hardpoint gets its own group, as in the legacy generator."""
        for sign in (self.sides if x else (1,)):
            self.ship.put((sign * x, y, z), gen.HARDPOINT | self.groups % 16, gen.GUNMETAL)
            self.groups += 1


# --- gun slots: where a recipe can carry weapons -----------------------------------------------------------------
class WingGuns:
    """Barrels under the front edge of a wing, outermost first. Each inner barrel is two voxels longer, so every
    tip is the widest voxel of its row (the layout check wants guns on an exposed edge)."""

    def __init__(self, b, info, capacity):
        self.b, self.info = b, info
        columns = list(range(max(info), 1, -3))
        self.capacity, self.columns, self.count = min(capacity, len(columns)), columns, 0

    def commit(self):
        for k in range(self.count):
            lead, y = self.info[self.columns[k]]
            barrel(self.b, self.columns[k], y - 1, lead - 3 - 2 * k, lead)


class PodGuns:
    """A 2x2 weapon pod hanging under a wing. The first gun is the lone front voxel on one diagonal; the second sits
    three voxels further back on the opposite diagonal (guns must be three voxels apart). Nothing else on the pod fires."""

    def __init__(self, b, px, y0, tip, z_end, capacity):
        self.b, self.px, self.y0, self.tip, self.z_end = b, px, y0, tip, z_end
        self.capacity, self.count = capacity, 0

    def commit(self):
        b, px, y0, tip = self.b, self.px, self.y0, self.tip
        two = self.count > 1
        for z in range(tip + 1, tip + 3):
            b.put(px, y0, z, M_DARK)
        for z in range(tip + 3, self.z_end + 1):
            for x in (px, px + 1):
                for y in (y0, y0 + 1):
                    if not (two and z == tip + 3 and (x, y) == (px + 1, y0 + 1)):
                        b.put(x, y, z, M_DARK)
        spots = [(px, y0, tip), (px + 1, y0 + 1, tip + 3)]
        for x, y, z in spots[:self.count]:
            b.hardpoint(x, y, z)


def barrel(b, x, y, tip, lead, housing=True):
    for z in range(tip + 1, lead + 1):
        b.put(x, y, z, M_DARK)
    if housing:
        for dz in range(1, 4):
            b.put(x, y, lead + dz, M_DARK)
            b.put(x, y - 1, lead + dz, M_DARK)
            if x > 1:
                b.put(x - 1, y - 1, lead + dz, M_DARK)
                b.put(x - 1, y, lead + dz, M_DARK)
    b.hardpoint(x, y, tip)


def arm(b, mounts):
    """Distributes the mounts over the gun slots: a nose gun for an odd count, then pairs round robin."""
    if not b.custom_weapons:
        return
    pairs, nose = (mounts, 0) if b.lopsided else divmod(mounts, 2)
    if nose:
        z = min(c[2] for c in b.cells if c[0] == 0)
        if getattr(b, "flush_nose", False):  # the nose voxel itself fires, no barrel ahead of the hull
            b.hardpoint(0, 0, z)
        else:
            barrel(b, 0, 0, z - 3, z, housing=False)
    while pairs:
        placed = False
        for slot in b.slots:
            if pairs and slot.count < slot.capacity:
                slot.count += 1
                pairs -= 1
                placed = True
        if not placed:
            raise ValueError(f"no room for {mounts} mounts (slots: {[s.capacity for s in b.slots]})")
    for slot in b.slots:
        b.sides = getattr(slot, "sides", None) or (1, -1)
        slot.commit()


# --- gun wings and pods ------------------------------------------------------------------------------------------
def wing2(b, span, z0, sweep, chord, y0=0, dihedral=0.0, curve=0.0, thick=1, taper=0.0, root=1):
    """A wing that returns {x: (leading edge z, y)} so guns can hang under its front edge."""
    span = max(3, int(round(span * b.look["span"])))
    info, prev, zr = {}, y0, None
    for x in range(root, span + 1):
        lead = int(round(z0 + sweep * x + curve * x * x))
        c = max(2, int(round(chord * (1 - taper * x / span))))
        y = int(round(y0 + dihedral * x))
        lo, hi = lead, lead + c - 1
        if zr and hi < zr[0]:
            hi = zr[0]
        elif zr and lo > zr[1]:
            lo = zr[1]
        zr = (lo, hi)
        for yy in range(min(prev, y), max(prev, y) + 1):
            for t in range(thick):
                for z in range(lo, hi + 1):
                    mark = M_ACC if x >= span - 1 else (M_SEC if z == lead else M_HULL)
                    b.put(x, yy + t, z, mark)
        info[x] = (lead, y)
        prev = y
    return info


def tiers(b, plan, z_first, chord, sweep, thick, y_levels):
    """Wing tiers stacked along the hull. plan is a list of (span, gun pairs per side the tier can carry). The next
    tier starts behind this one, far enough that its longest barrel never sits beside a wider wing."""
    z = int(z_first)
    for i, (span, count) in enumerate(plan):
        info = wing2(b, span, z, sweep, chord, y0=y_levels[i % len(y_levels)], thick=thick)
        b.slots.append(WingGuns(b, info, count))
        z += int(sweep * max(info)) + chord + 4 + (2 * (plan[i + 1][1] - 1) if i + 1 < len(plan) else 0)


def fighter_body(b, a, ratio, nose=0.4, nose_min=0.45, tail=0.7):
    L = b.L(a, ratio)
    b.body(0, L - 1, a, 0.9, 2.3, nose, nose_min, tail)
    b.zend, b.engines, b.row_start = L - 1, 1, 2
    b.canopy(int(L * 0.34), max(4, int(L * 0.38)), max(1, int(a * 0.65)))
    b.custom_weapons = True
    b.engine_xmax = max(1, int(a * 0.8))
    return L


def pod_body(b, a, ratio, aspect, nose=0.4, nose_min=0.4, tail=0.8, p=2.4):
    L = b.L(a, ratio)
    b.body(0, L - 1, a, aspect, p, nose, nose_min, tail)
    b.zend, b.engines, b.row_start = L - 1, 2, 2
    b.custom_weapons = True
    b.engine_xmax = max(1, int(a * 0.8))
    return L


# --- recipes: fighters -------------------------------------------------------------------------------------------
def lf_crescent(b, a):
    """Forward-curving crescent wings, guns on the tips."""
    L = fighter_body(b, a, 1.5)
    span = int(a * 2.6) + 3
    info = wing2(b, span, int(L * 0.62), 0.0, max(3, int(L * 0.28)), curve=-0.5 * L / span ** 2, y0=-1)
    b.slots.append(WingGuns(b, info, 1))


def lf_gull(b, a):
    """Back-swept wings angled steeply up, guns on the tips."""
    L = fighter_body(b, a, 1.6)
    span = int(a * 2.4) + 3
    info = wing2(b, span, int(L * 0.3), 0.55, max(3, int(L * 0.3)), dihedral=0.8, y0=-1, taper=0.3)
    b.slots.append(WingGuns(b, info, 2))
    b.fin(L * 0.7, L - 1, a * 0.9, x=0)


def lf_x(b, a):
    """Two wing pairs: forward-curving ones angled up, back-swept ones angled down."""
    L = fighter_body(b, a, 1.6)
    span = int(a * 2.4) + 3
    up = wing2(b, span, int(L * 0.7), 0.0, max(3, int(L * 0.26)), dihedral=0.7, curve=-0.6 * L / span ** 2, y0=0)
    down = wing2(b, span, int(L * 0.5), 0.5, max(3, int(L * 0.26)), dihedral=-0.7, y0=0, taper=0.2)
    b.slots.append(WingGuns(b, up, 1))
    b.slots.append(WingGuns(b, down, 2))


def hf_pod(b, a):
    """Egg pod with one swept wing pair at the stern; two barrels per wing and one in the nose."""
    L = pod_body(b, a, 1.7, 0.85)
    b.canopy(int(L * 0.3), max(4, int(L * 0.25)), max(1, int(a * 0.5)))
    b.engines = 3
    tiers(b, [(int(a) + 7, 2)], L * 0.45, max(4, int(L * 0.3)), 0.5, 2, [0])
    b.fin(L * 0.6, L - 1, a * 1.0, x=0)


def hf_double(b, a):
    """Egg pod with a long swept stern wing (two barrels) and a short forward canard wing (one barrel)."""
    L = pod_body(b, a, 1.8, 0.85)
    b.canopy(int(L * 0.3), max(4, int(L * 0.22)), max(1, int(a * 0.5)))
    b.engines = 3
    canard = wing2(b, int(a) + 4, int(L * 0.18), 0.2, 4, y0=-int(a * 0.4), thick=1)
    main = wing2(b, int(a) + 8, int(L * 0.5), 0.5, max(4, int(L * 0.3)), y0=int(a * 0.3), thick=2)
    b.slots.append(WingGuns(b, main, 2))
    b.slots.append(WingGuns(b, canard, 1))
    b.fin(L * 0.65, L - 1, a * 1.0, x=0)


# --- recipes: bombers, couriers, freighters, miners --------------------------------------------------------------
def bomber(b, a, outer=False):
    """Blunt hull with a belly bay, one broad wing, and 2x2 weapon pods under the wings. Engines sit on the hull."""
    L = b.L(a, 1.5)
    b.body(0, L - 1, a, 0.5, 3.6, 0.25, 0.6, 1.0)
    b.zend, b.engines, b.row_start = L - 1, 3, 2
    b.custom_weapons = True
    b.engine_xmax = max(2, int(a * 0.8))
    for z in range(int(L * 0.35), int(L * 0.7)):
        for x in range(0, max(1, int(a * 0.55)) + 1):
            y = b.bottom(x, z)
            if y is not None:
                b.put(x, y, z, M_DARK, over=True)
    b.canopy(int(L * 0.25), max(3, int(L * 0.2)), max(1, int(a * 0.4)))
    span = int(a * (3.0 if outer else 2.4)) + 3
    z0 = int(L * 0.45)
    b.wing(z0, int(L * 0.9), span, 0.3, yoff=0, thick=2)
    px = int(a * 1.5) + 1
    b.slots.append(PodGuns(b, px, -2, z0 - 2, int(L * 0.86), 2))
    if outer:
        b.slots.append(PodGuns(b, px + 4, -2, z0 + 2, int(L * 0.86), 1))
    return L


def bomber_2(b, a):
    L = bomber(b, a, outer=True)
    b.fin(L * 0.7, L - 1, a * 0.9, x=0)
    b.wing(int(L * 0.7), L - 1, int(a * 1.6), 0.4, yoff=int(a * 0.4) + 1)


def courier(b, a):
    L = b.L(a, 1.9)
    b.body(0, L - 1, a, 0.85, 2.2, 0.5, 0.4, 0.65)
    b.zend, b.engines, b.row_start = L - 1, 1, 2
    b.canopy(int(L * 0.28), max(4, int(L * 0.35)), max(1, int(a * 0.7)))
    b.tailfan([50, 130], max(2, int(L * 0.3)), a * 0.5, a * 1.3)


def courier_2(b, a):
    courier(b, a)
    L = b.zend + 1
    b.pod(int(a * 1.5) + 1, 0, max(1, int(a * 0.5)), max(1, int(a * 0.5)), int(L * 0.3), int(L * 0.85))


def courier_3(b, a):
    courier(b, a)
    L = b.zend + 1
    for z0, z1 in ((0.2, 0.48), (0.54, 0.9)):
        b.pod(int(a * 1.5) + 1, 0, max(1, int(a * 0.5)), max(1, int(a * 0.5)), int(L * z0), int(L * z1))
    b.wing(int(L * 0.5), int(L * 0.75), int(a * 3.0), 0.3, yoff=int(a * 0.5) + 1)


def freighter(b, a, pods=2, wings=3):
    L = b.L(a, 3.0)
    head = int(L * 0.2)
    b.body(0, head, a, 0.8, 3.0, 0.5, 0.2, 1.0)
    b.body(head + 1, L - 1, a * 0.6, 1.0, 2.6, 0.01, 1.0, 0.9)
    b.zend, b.engines, b.row_start = L - 1, 3, 2
    b.canopy(int(head * 0.55), max(3, int(head * 0.5)), max(1, int(a * 0.5)))
    span = (0.9 - 0.25) / pods
    for i in range(pods):
        z0 = int(L * (0.25 + i * span))
        z1 = int(L * (0.25 + (i + 1) * span)) - 2
        b.pod(int(a * 1.45), 0, max(1, int(a * 0.8)), max(1, int(a * 0.75)), z0, z1)
    for i in range(wings):
        z0 = int(L * (0.3 + 0.5 * i / max(1, wings)))
        b.wing(z0, z0 + int(L * 0.07), int(a * 2.4), 0.6, yoff=int(a * 0.8) + 1, thick=1)
    b.fin(L * 0.78, L - 1, a * 0.9, x=0)


def freighter_2(b, a):
    freighter(b, a, pods=3, wings=4)


def miner(b, a):
    L = b.L(a, 2.4)
    nose = int(L * 0.18)
    b.body(nose, L - 1, a, 0.7, 3.0, 0.3, 0.7, 0.9)
    b.spike(0, nose, max(1.0, a * 0.35), xc=int(a * 0.55))
    b.zend, b.engines, b.row_start = L - 1, 2, nose + 1
    for z in range(0, nose + 1):
        b.put(0, 0, z, M_DARK)
    b.canopy(int(L * 0.4), max(4, int(L * 0.25)), max(1, int(a * 0.5)))
    arm_x = int(a * 1.5) + 1
    b.box(arm_x + 1, -1, 0, 0, int(L * 0.5), M_DARK, x0=arm_x)
    b.strut(arm_x, 0, int(L * 0.45), int(L * 0.5))
    b.box(arm_x + 2, -2, 1, 0, 1, M_ACC, x0=arm_x - 1)
    b.nacelle(int(a * 1.3), 0, max(1, int(a * 0.35)), int(L * 0.55), L - 1)
    b.wing(int(L * 0.55), L - 1, int(a * 2.2), 0.5, yoff=int(a * 0.5) + 1)


# --- recipes: gunships, corvettes, battleships -------------------------------------------------------------------
def gunship(b, a, wings=2, turrets=None):
    L = b.L(a, 2.4)
    prow = 3
    b.body(prow, L - 1, a, 0.75, 4.0, 0.12, 0.72, 0.85)
    b.box(max(1, int(a * 0.6)), -1, 1, 0, prow, M_DARK)
    b.zend, b.engines, b.row_start = L - 1, 2, prow + 2
    b.carve(prow + 1, int(L * 0.26), -int(a * 0.75 * 0.45))
    b.canopy(int(L * 0.32), max(4, int(L * 0.14)), max(1, int(a * 0.5)))
    count = turrets if turrets is not None else b.ship.mounts // 2
    for i in range(count):
        z = int(L * 0.42) + i * 4
        if z + 2 < L - 2:
            b.box(max(1, int(a * 0.3)), 1, 2, z, z + 2, M_DARK, x0=0)
            b.ridge(z, z + 2, max(1, int(a * 0.3)), 2, M_DARK, taper_ends=False)
    zr = prow + 2 + 3 * (b.ship.pairs + 1)
    for i in range(wings):
        z0 = max(zr + i * int(L * 0.14), int(L * 0.45))
        b.wing(z0, min(L - 1, z0 + int(L * 0.28)), int(a * (2.4 - 0.4 * i)), 0.5, yoff=int(a * 0.35 * (1 - 2 * i)), thick=2)
    b.fin(L * 0.7, L - 1, a * 0.9, x=0)


def gunship_2(b, a):
    gunship(b, a, wings=3, turrets=None)
    L = b.zend + 1
    for z0, z1 in ((0.3, 0.6), (0.62, 0.9)):
        b.pod(int(a * 1.5) + 1, -1, 1, 1, int(L * z0), int(L * z1), M_DARK)


def corvette_pod(b, a):
    """A long pod; two stacked wing tiers at the stern carry five barrels per side."""
    L = pod_body(b, a, 2.7, 0.7, nose=0.3, p=2.6)
    b.canopy(int(L * 0.25), max(4, int(L * 0.1)), max(1, int(a * 0.3)))
    b.engines = 3
    b.ridge(int(L * 0.15), int(L * 0.8), max(1, int(a * 0.25)), max(2, int(a * 0.3)))
    h = int(a * 0.35)
    tiers(b, [(int(a) + 5, 2), (int(a) + 8, 3)], L * 0.34, 4, 0.2, 2, [h, -h])
    b.fin(L * 0.75, L - 1, a * 0.9, x=int(a * 0.5))
    b.fin(L * 0.75, L - 1, a * 0.9, x=0, down=True)


def battleship_pod(b, a):
    """A big pod; four wing tiers stepping out towards the stern, ten barrels per side."""
    L = pod_body(b, a, 3.2, 0.55, nose=0.18, nose_min=0.35, p=2.8)
    b.engines = 5
    b.canopy(int(L * 0.22), max(4, int(L * 0.06)), max(2, int(a * 0.25)))
    b.ridge(int(L * 0.12), int(L * 0.8), int(a * 0.5), max(2, int(a * 0.25)), M_SEC)
    b.ridge(int(L * 0.25), int(L * 0.38), int(a * 0.3), max(3, int(a * 0.55)), M_HULL)
    h = max(2, int(a * 0.3))
    plan = [(int(a) + 7, 3), (int(a) + 9, 3), (int(a) + 11, 2), (int(a) + 13, 2)]
    tiers(b, plan, L * 0.3, 3, 0.15, 2, [h, -h])
    b.fin(L * 0.8, L - 1, a * 0.8, x=int(a * 0.7))
    b.fin(L * 0.85, L - 1, a * 0.9, x=0)


# --- bounty hunters: the vertical design --------------------------------------------------------------------------
# A narrow, tall spine with a swept dorsal blade, a ventral blade or keel, a dark tail barrel around the engines, guns
# on forward lances or under a flat delta wing, and a gondola slung under the hull.
def spine(b, a, ratio, aspect=1.3, nose=0.45, nose_min=0.35, tail=0.9, p=2.3, canopy=0.3, engines=1, guns=True):
    """The narrow, tall core every hunter is built on."""
    L = b.L(a, ratio)
    b.body(0, L - 1, a, aspect, p, nose, nose_min, tail)
    b.zend, b.engines, b.row_start = L - 1, engines, 2
    b.canopy(int(L * canopy), max(4, int(L * 0.28)), max(1, int(a * 0.5)))
    b.custom_weapons = guns
    b.engine_xmax = max(1, int(a * 0.8))
    return L


def barrel_tail(b, L, radius, z0=0.68):
    """The dark engine barrel around the thrusters."""
    b.cylinder(0, 0, radius, int(L * z0), L - 1, M_DARK)


def blade(b, L, height, z0=0.35, down=False, x=0, thick=0):
    b.fin(L * z0, L - 1, height, x=x, down=down, thick=thick)


def delta(b, span, z_trail, tip=4, y0=0, dihedral=0.0, sweep=0.7, thick=1):
    """A flat delta wing: swept leading edge, straight trailing edge at z_trail. Returns the info for gun barrels."""
    scaled = max(3, int(round(span * b.look["span"])))
    root = sweep * scaled + tip
    taper = sweep * scaled / root
    return wing2(b, span, int(z_trail - root), sweep, int(round(root)), y0=y0, dihedral=dihedral, taper=taper,
                     thick=thick)


def rails(b, span, z0, y0=-1, count=1):
    """Thin forward lances beside the hull that carry guns."""
    info = wing2(b, span, z0, 0.0, 2, y0=y0)
    b.slots.append(WingGuns(b, info, count))


def gondola(b, z0, z1, drop, radius, mark=M_SEC):
    """A pod under the spine on a vertical strut."""
    zm = (z0 + z1) // 2
    top = b.bottom(0, zm)
    if top is None:
        return
    for y in range(-drop, top):
        for z in (zm - 1, zm, zm + 1):
            b.put(0, y, z, M_HULL)
    b.cylinder(0, -drop, radius, z0, z1, mark)


def ring(b, info, drop, z_span=2, mark=M_SEC):
    """A frame that runs from a wing, down at the wing tip, and in along the keel to the gondola."""
    x = max(info) - 1
    lead, y = info[x]
    z0 = lead + 1
    for y2 in range(-drop, y):
        for z in range(z0, z0 + z_span):
            b.put(x, y2, z, mark)
    for xx in range(0, x + 1):
        for z in range(z0, z0 + z_span):
            b.put(xx, -drop, z, mark)


def turtle_drums(b, a, L, z0, z1, radius):
    """Side drums riding on the flanks."""
    b.cylinder(int(a * 0.9) + 1, int(a * 0.55) + 1, radius, int(L * z0), int(L * z1), M_SEC)


def bh_needle(b, a):
    """Needle: a tall dorsal blade, a ventral blade, a tail barrel and two forward lances."""
    L = spine(b, a, 1.7, aspect=1.35)
    barrel_tail(b, L, max(1.5, a * 0.9))
    blade(b, L, a * 2.0)
    blade(b, L, a * 1.1, down=True, z0=0.5)
    rails(b, int(a) + 4, int(L * 0.42), y0=-int(a * 0.5))


def bh_delta(b, a):
    """Delta: a flat arrow wing with a dorsal blade and a gondola slung under the tail."""
    L = spine(b, a, 1.6, aspect=1.2)
    barrel_tail(b, L, max(1.5, a * 0.8), 0.75)
    info = delta(b, int(a * 2.6) + 3, int(L * 0.9), y0=-1)
    b.slots.append(WingGuns(b, info, 2))
    blade(b, L, a * 1.7)
    gondola(b, int(L * 0.55), L - 1, int(a * 1.2) + 2, max(1.0, a * 0.5))


def bh_ring(b, a):
    """Ring: the delta wing tips are tied to the gondola by a frame, a closed loop under the ship."""
    L = spine(b, a, 1.7, aspect=1.2)
    barrel_tail(b, L, max(1.5, a * 0.8), 0.75)
    info = delta(b, int(a * 2.6) + 3, int(L * 0.85), y0=0)
    b.slots.append(WingGuns(b, info, 2))
    drop = int(a * 1.3) + 2
    gondola(b, int(L * 0.45), L - 1, drop, max(1.0, a * 0.55))
    ring(b, info, drop)
    blade(b, L, a * 1.8)


def bh_hawk(b, a):
    """Hawk: a broader core, delta wings, twin dorsal blades and a ventral keel."""
    L = spine(b, a, 1.7, aspect=1.15, engines=3)
    barrel_tail(b, L, max(2.0, a * 1.0))
    info = delta(b, int(a * 2.2) + 5, int(L * 0.85), y0=-1, thick=2)
    b.slots.append(WingGuns(b, info, 2))
    for x in (0, int(a * 0.6)):
        blade(b, L, a * 1.5, x=x)
    blade(b, L, a * 1.0, down=True, z0=0.45)


def bh_talon(b, a):
    """Talon: a swept forward pair of lances in front of a deep delta wing, a hanging gondola."""
    L = spine(b, a, 1.8, aspect=1.15, engines=3)
    barrel_tail(b, L, max(2.0, a * 1.0))
    info = delta(b, int(a * 2.4) + 5, int(L * 0.9), y0=-1, thick=2)
    b.slots.append(WingGuns(b, info, 2))
    rails(b, int(a) + 3, int(L * 0.2), y0=int(a * 0.5) + 1)
    blade(b, L, a * 1.8)
    gondola(b, int(L * 0.5), L - 1, int(a * 1.2) + 3, max(1.0, a * 0.5))


def bh_hammer(b, a):
    """Hammer: a deep delta with three gun pairs whose tips are tied to the gondola by a frame."""
    L = spine(b, a, 1.8, aspect=1.15, engines=3)
    barrel_tail(b, L, max(2.0, a * 1.0))
    info = delta(b, int(a * 2.4) + 5, int(L * 0.9), y0=-1, thick=2)
    b.slots.append(WingGuns(b, info, 3))
    drop = int(a * 1.3) + 3
    gondola(b, int(L * 0.45), L - 1, drop, max(1.0, a * 0.55))
    ring(b, info, drop)
    blade(b, L, a * 1.8)
    blade(b, L, a * 1.0, z0=0.6, down=True)


def bh_turtle(b, a, outer=False):
    """Turtle: a broad flat shell, side drums, a dorsal blade and 2x2 gun pods under short wings."""
    L = b.L(a, 1.5)
    b.body(0, L - 1, a, 0.55, 3.2, 0.25, 0.6, 1.0)
    b.zend, b.engines, b.row_start = L - 1, 3, 2
    b.custom_weapons = True
    b.engine_xmax = max(2, int(a * 0.8))
    b.canopy(int(L * 0.25), max(3, int(L * 0.2)), max(1, int(a * 0.4)))
    span = int(a * (3.0 if outer else 2.4)) + 3
    z0 = int(L * 0.45)
    b.wing(z0, int(L * 0.9), span, 0.4, yoff=0, thick=2)
    px = int(a * 1.5) + 1
    b.slots.append(PodGuns(b, px, -2, z0 - 2, int(L * 0.86), 2))
    if outer:
        b.slots.append(PodGuns(b, px + 4, -2, z0 + 2, int(L * 0.86), 1))
    turtle_drums(b, a, L, 0.62, 0.92, max(1.0, a * 0.35))
    blade(b, L, a * 1.6, z0=0.4)
    return L


def bh_lancer(b, a, deep=False):
    """Lancer: a delta wing above and below the spine, a gun on each, blades fore and aft."""
    L = spine(b, a, 2.4, aspect=1.2, nose=0.3, nose_min=0.5, tail=0.85, canopy=0.3, engines=2)
    barrel_tail(b, L, max(2.0, a * 0.9))
    up = delta(b, int(a * 2.0) + 6, int(L * 0.9), y0=int(a * 0.6), thick=2)
    down = delta(b, int(a * 2.0) + 6, int(L * 0.9), y0=-int(a * 0.6), thick=2)
    b.slots.append(WingGuns(b, up, 2 if not deep else 3))
    b.slots.append(WingGuns(b, down, 2 if not deep else 3))
    blade(b, L, a * 1.8, z0=0.3)
    blade(b, L, a * 1.2, z0=0.5, down=True)
    return L


def bh_lancer_2(b, a):
    L = bh_lancer(b, a, deep=True)
    gondola(b, int(L * 0.55), L - 1, int(a * 1.5) + 3, max(1.5, a * 0.6))


# --- parts ---------------------------------------------------------------------------------------------------------
def bell(b, zo, length, radius, aspect, flat, rib=5, yc=0, z_first=0):
    """A dome with its nose at zo, flattened below; the cross section is an ellipse. Returns the ellipse height."""
    for z in range(z_first, length + 1):
        s = z / length
        r = max(0.6, radius * (1 - (1 - s) ** 2.2) ** 0.5)
        ry = max(0.6, r * aspect)
        ymin, ymax = -int(ry * flat), int(ry)
        for y in range(ymin, ymax + 1):
            t = 1 - (y / ry) ** 2
            if t < 0:
                continue
            reach = int(r * math.sqrt(t) + 1e-9)
            for x in range(reach + 1):
                edge = x == reach or y in (ymin, ymax)
                b.put(x, y + yc, zo + z, M_SEC if z % rib == 0 and z > 0 and edge else M_HULL)
    return radius * aspect


def skirt(b, z, radius, aspect, flat, yc=0):
    """Two thin rings behind the dome: the rim the tentacles hang from."""
    ry = radius * aspect
    for dz, (lo, hi) in ((1, (0.82, 1.18)), (2, (0.9, 1.08))):
        for y in range(-int(ry * flat), int(ry * 1.2) + 2):
            for x in range(int(radius * 1.2) + 2):
                norm = math.hypot(x / max(radius, 1), y / max(ry, 1))
                if lo <= norm <= hi:
                    b.put(x, y + yc, z + dz, M_SEC if dz == 2 else M_HULL)


def stamp(b, x, y, z, thick, mark):
    for dx in range(thick):
        for dy in range(thick):
            b.put(x + dx - thick // 2, y + dy - thick // 2, z, mark)


def tentacle(b, x0, y0, z0, length, thick, amp, phase, spread=(0.0, 0.0), straight=False, branch=0):
    """One trailing arm: sways while it spreads outward, tapers, and ends in an ember tip. `straight` keeps the
    tip on the y=0 plane with its last cells level, so a thruster fits there."""
    px, py = x0, y0
    stamp(b, px, py, z0, thick, M_HULL)
    held = None
    for k in range(1, length + 1):
        z, t, s = z0 + k, k / length, min(1.0, k / 4)
        fx = x0 + spread[0] * k + amp * s * math.sin(phase + 0.45 * k)
        fy = 0.0 if straight else y0 + spread[1] * k + amp * s * math.cos(phase * 1.3 + 0.37 * k)
        if straight and k > length - 3:
            held = fx if held is None else held
            fx = held
        nx, ny = int(round(fx)), int(round(fy))
        th = max(1, int(round(thick * (1 - 0.7 * t))))
        mark = M_ACC if k >= length - 1 else (M_SEC if k % 6 == 0 else M_HULL)
        while px != nx:  # a steep sway still moves one cell at a time, so the arm stays connected
            px += 1 if nx > px else -1
            stamp(b, px, py, z - 1, th, mark)
        while py != ny:
            py += 1 if ny > py else -1
            stamp(b, px, py, z - 1, th, mark)
        stamp(b, px, py, z, th, mark)
        if branch and k == length // 2:
            side = 1 if x0 >= 0 else -1
            tentacle(b, px, py, z, max(3, length // 2), 1, amp * 0.7, phase + 1.7,
                     (0.35 * side, -0.1), branch=branch - 1)


def tentacle_ring(b, z0, radius, aspect, flat, angles, length, thick, amp, spread, yc=0, trunk=True, branch=0,
                  bias=0.0):
    """Roots the arms on the skirt. Returns how many thrusters the straight arms carry."""
    engines = 0
    factors = [0.82, 0.62, 0.72, 0.5]
    rho, ry = radius * 0.62, radius * aspect * 0.62
    ymin = -int(radius * aspect * flat) + 1
    if trunk:
        tentacle(b, 0, yc, z0, length, thick, 0, 0, straight=True, branch=0)
        engines += 1
    for i, angle in enumerate(angles):
        sin, cos = math.sin(math.radians(angle)), math.cos(math.radians(angle))
        x0, y0 = int(round(rho * sin)), max(ymin, int(round(ry * cos)))
        if angle == 90:
            tentacle(b, x0, yc, z0, length, thick, amp * 0.8, 0.3, (spread * 0.6, 0), straight=True, branch=branch)
            engines += 2
        else:
            n = max(3, int(length * factors[i % len(factors)]))
            tentacle(b, x0, y0 + yc, z0, n, thick, amp, i * 1.3, (spread * sin, spread * cos * 0.8 + bias), branch=branch)
    return engines


def dorsal(b, zo, length, hx, count):
    """Spines rising from the top of the dome (backwards from the nose, never ahead of it)."""
    for i in range(count):
        z = zo + int(length * (0.25 + 0.5 * i / max(1, count - 1)))
        for x in sorted({0, hx}):
            top = b.top(x, z)
            for k in range(1, 4):
                if top is not None:
                    b.put(x, top + k, z, M_ACC if k == 3 else M_SEC)


def pores(b, length, radius, step, depth, phase=0):
    """Pits in the top of the dome, alternating along the centre line and the shoulders."""
    for i, z in enumerate(range(int(length * 0.15) + phase, int(length * 0.85), step)):
        x = 0 if i % 2 == 0 else max(1, int(radius * 0.45))
        top = b.top(x, z)
        if top is None:
            continue
        for y in range(top, top - depth, -1):
            for sign in (1, -1):
                b.cells.pop((sign * x, y, z), None)
                b.ship.visuals.pop((sign * x, y, z), None)


def fins(b, z0, z1, span, y=0):
    """Thin side plates at the rear of the dome that taper to nothing."""
    for z in range(z0, z1 + 1):
        reach = max((x for (x, yy, zz) in b.cells if zz == z and yy == y), default=None)
        if reach is None:
            continue
        for x in range(reach + 1, reach + 1 + int(span * (1 - (z - z0) / (z1 - z0 + 1)) + 0.99)):
            b.put(x, y, z, M_SEC if x == reach + 1 else M_HULL)


def side_arms(b, length, radius, specs, amp):
    """Short arms from the flanks that sweep outwards and back."""
    for k, (zf, factor, thick, y) in enumerate(specs):
        z = int(length * zf)
        reach = max((x for (x, yy, zz) in b.cells if zz == z and yy == y), default=1)
        tentacle(b, max(0, reach - 1), y, z, max(3, int(radius * factor)), thick, amp, 0.8 + k * 1.1,
                 spread=(0.6, 0.0))


def sacs(b, zo, length, radius, aspect, flat, count, size):
    """Bulbs on thin stalks under the dome."""
    ybase = -int(radius * aspect * flat)
    for i in range(count):
        z = zo + int(length * (0.35 + 0.5 * i / max(1, count - 1)))
        for x in ((0,) if i % 2 == 0 else (int(radius * 0.4),)):
            base = b.bottom(x, z)
            if base is None:
                continue
            yc = base - size - 2
            for y in range(yc + size, base):
                b.put(x, y, z, M_SEC)
            for dz in range(-size, size + 1):
                for dy in range(-size, size + 1):
                    for dx in range(-size, size + 1):
                        if dx * dx + dy * dy + dz * dz <= size * size + 1:
                            b.put(x + dx, yc + dy, z + dz, M_SEC if dy + dz == size else M_HULL)


class FlankGuns:
    """Guns flush with the dome: surface voxels on the widest edge of their row with nothing in front of them and
    nothing above, picked front to back at least three voxels apart. No barrel sticks out ahead of the hull."""

    def __init__(self, b, z_min):
        cells = b.cells
        rows = {}
        for x, _, z in cells:
            rows[z] = max(rows.get(z, 0), x)
        picked = []
        for z in sorted(rows):
            if z < z_min:
                continue
            for x, y in sorted(((x, y) for (x, y, zz) in cells if zz == z and x >= max(2, rows[z] - 1)),
                               key=lambda c: (-c[0], -c[1])):
                if (x, y + 1, z) in cells or any((x, y, k) in cells for k in range(z)):
                    continue
                if all((x - px) ** 2 + (y - py) ** 2 + (z - pz) ** 2 >= 9 and (2 * x) ** 2 >= 9
                       for px, py, pz in picked):
                    picked.append((x, y, z))
                    break
        self.b, self.picked = b, picked
        self.capacity, self.count = len(picked), 0

    def commit(self):
        for x, y, z in self.picked[:self.count]:
            self.b.hardpoint(x, y, z)


def ashen(b, a, ratio=1.1, aspect=0.85, flat=0.55, angles=(50, 130), tlen=2.2, thick=1, amp=0.3, spread=0.12,
          dorsal_count=0, sac_count=0, pore=None, fin=(), side=(), dfin=0, second=False, branch=0, mantle_ridge=False, rib=5, bias=0.0):
    mounts = int(b.ship.hull["mounts"])
    pairs = mounts // 2
    length = max(int(ratio * a), 3 * pairs + 5)
    radius = a
    bell(b, 0, length, radius, aspect, flat, rib)
    if mantle_ridge:
        b.ridge(length * 0.25, length * 0.85, int(radius * 0.45), 3)
    if pore:
        pores(b, length, radius, *pore)
    skirt(b, length, radius, aspect, flat)
    if dfin:
        b.fin(length * 0.45, length, dfin)
    for z0, z1, span, y in fin:
        fins(b, int(length * z0), int(length * z1), int(span * radius) or 1, y)
    side_arms(b, length, radius, side, amp * radius)
    if dorsal_count:
        dorsal(b, 0, length, max(1, int(radius * 0.4)), dorsal_count)
    if sac_count:
        sacs(b, 0, length, radius, aspect, flat, sac_count, max(1, int(a * 0.28)))
    arm_len = max(4, int(tlen * radius))
    engines = tentacle_ring(b, length + 1, radius, aspect, flat, angles, arm_len, thick, amp * radius, spread,
                            branch=branch, bias=bias)
    if second:
        r2, l2 = radius * 0.62, int(length * 0.75)
        yc = int(radius * aspect * 0.85)
        z2 = int(length * 0.3)
        bell(b, z2, l2, r2, aspect, flat, rib, yc=yc, z_first=2)
        skirt(b, z2 + l2, r2, aspect, flat, yc=yc)
        tentacle_ring(b, z2 + l2 + 1, r2, aspect, flat, (60, 120), int(arm_len * 0.55), 1, amp * r2, spread, yc=yc,
                      trunk=False)
    b.zend = length + 1 + arm_len
    b.engines, b.engine_xmax = engines, 99
    b.zcockpit = int(length * 0.35)
    b.row_start, b.custom_weapons, b.flush_nose = 2, True, True
    if pairs:
        b.slots.append(FlankGuns(b, 3))


def as_drone(b, a):
    ashen(b, a, ratio=0.9, aspect=0.8, angles=(30, 65, 90, 125, 155), tlen=3.2, thick=1, amp=0.25, spread=0.1, rib=3,
          pore=(3, 1), side=((0.7, 1.3, 1, -1),), dfin=2)


def as_swarmer(b, a):
    ashen(b, a, ratio=0.9, aspect=0.75, flat=0.5, angles=(0, 45, 90, 135, 180), tlen=3.0, thick=1, amp=0.4,
          spread=0.18, rib=3, pore=(2, 1), fin=((0.45, 0.95, 0.9, 0), (0.6, 1.0, 0.6, 1)))


def as_spiker(b, a):
    ashen(b, a, ratio=1.1, aspect=1.1, angles=(40, 90, 140), tlen=2.6, thick=1, dorsal_count=3, amp=0.25, rib=4,
          fin=((0.6, 1.0, 0.5, 0),), side=((0.62, 1.5, 1, 2), (0.75, 1.2, 1, -2)))


def as_spore(b, a):
    ashen(b, a, ratio=0.85, aspect=1.05, flat=0.6, angles=(25, 55, 85, 115, 145), tlen=1.1, thick=1, sac_count=3,
          amp=0.35, spread=0.25, rib=3, pore=(3, 1), side=((0.7, 0.9, 2, 0),))


def as_brood(b, a):
    ashen(b, a, ratio=0.85, aspect=0.9, angles=(25, 60, 90, 120, 155), tlen=2.4, thick=2, second=True, amp=0.3, rib=4,
          pore=(4, 1), side=((0.7, 1.3, 1, 1), (0.8, 1.0, 1, -2)), fin=((0.55, 1.0, 0.4, 0),))


def as_hive(b, a):
    ashen(b, a, ratio=1.0, aspect=0.95, flat=0.5, angles=(25, 55, 90, 125, 155), tlen=2.8, thick=2, amp=0.4,
          spread=0.25, mantle_ridge=True, rib=5, pore=(4, 2), side=((0.65, 1.2, 2, 0), (0.78, 1.0, 2, 2)),
          fin=((0.55, 0.95, 0.35, -1),))


def as_leviathan(b, a):
    ashen(b, a, ratio=1.1, aspect=0.9, flat=0.5, angles=(25, 55, 90, 125, 155), tlen=2.8, thick=3, amp=0.45,
          spread=0.3, branch=1, mantle_ridge=True, dorsal_count=4, rib=6, pore=(5, 3),
          side=((0.62, 1.1, 2, 0), (0.74, 0.9, 2, 3), (0.84, 0.8, 2, -3)), fin=((0.5, 0.95, 0.3, 0),))


RECIPES = {fn.__name__: fn for fn in (
    lf_crescent, lf_gull, lf_x, hf_pod, hf_double, bomber, bomber_2, courier, courier_2, courier_3, freighter,
    freighter_2, miner, gunship, gunship_2, corvette_pod, battleship_pod,
    bh_needle, bh_delta, bh_ring, bh_hawk, bh_talon, bh_hammer, bh_turtle, bh_lancer, bh_lancer_2,
    as_drone, as_swarmer, as_spiker, as_spore, as_brood, as_hive, as_leviathan)}

# the other factions' designs live in their own file and use the parts above
_spec = importlib.util.spec_from_file_location("ship_recipes", pathlib.Path(__file__).with_name("ship-recipes.py"))
recipes = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(recipes)
recipes.bind(types.SimpleNamespace(wing2=wing2, tiers=tiers, WingGuns=WingGuns))
RECIPES.update(recipes.RECIPES)


# --- blueprints ---------------------------------------------------------------------------------------------------
_blueprints = None


def blueprints():
    global _blueprints
    if _blueprints is None:
        _blueprints = gen.read_ini(gen.ROOT / "tools/ship-blueprints.ini")
    return _blueprints


def recipe_for(hull):
    """(recipe name, look) of a hull from tools/ship-blueprints.ini, or None when its faction has no blueprint for it."""
    sections = blueprints()
    faction = hull["faction"]
    if faction not in sections:
        return None
    section = sections[faction]
    variant = hull.get("conquest", {}).get("variant", "1")
    name = section.get(f"{hull['class']}.{variant}") or section.get(f"{hull['class']}.1")
    if not name:
        return None
    if name not in RECIPES:
        raise SystemExit(f"ship-blueprints.ini: unknown recipe {name} for {faction}")
    look = {key: float(section.get(key, default)) for key, default in DEFAULT_LOOK.items()}
    return name, look


# --- building ----------------------------------------------------------------------------------------------------
def build(hull, palette, recipe, look, a):
    ship = gen.Ship(hull, palette, gen.STYLES[hull["faction"]], random.Random(hull["key"]))
    b = Builder(ship, look)
    RECIPES[recipe](b, a)
    arm(b, int(hull["mounts"]))
    return b


def finish(b, palette):
    ship, cells = b.ship, b.cells
    ship.row_start = b.row_start
    if not b.custom_weapons:
        gen.place_weapons(ship, b.zend + 1)
    gen.place_special(ship)
    top = b.top(0, b.zcockpit)
    if top is not None:
        ship.put((0, top, b.zcockpit), gen.COCKPIT, gen.GLASS)
    row = sorted(x for (x, y, z), code in cells.items() if z == b.zend and y == 0 and code == gen.HULL and abs(x) <= b.engine_xmax)
    if row:
        step = max(2, int(2 * max(row) * 0.7 / max(1, b.engines - 1))) if b.engines > 1 else 0
        for i in range(b.engines):
            want = (i - (b.engines - 1) / 2) * step
            if not row:
                break
            x = min(row, key=lambda v: abs(v - want))
            row.remove(x)
            ship.put((x, 0, b.zend), gen.ENGINE, palette["accent"])
    gen.add_engines(ship, palette["accent"], gen.engine_target(len(ship.cells)))
    paint(b, palette)


def paint(b, palette):
    ship = b.ship
    ys = [c[1] for c in ship.cells]
    ylow, yhigh = min(ys), max(ys)
    tops = {}
    for (x, y, z) in ship.cells:
        tops[x, z] = max(tops.get((x, z), -99), y)
    big = len(ship.cells) > 1500
    for cell, code in list(ship.cells.items()):
        if code != gen.HULL:
            continue
        x, y, z = cell
        mark = ship.visuals[cell]
        color = mark & 0xFFFFFF if mark > 0xFFFFFF else {
            M_HULL: palette["hull"], M_SEC: palette["secondary"], M_ACC: palette["accent"],
            M_DARK: DARK, M_GLASS: GLASS_COLOR}[mark]
        if mark == M_HULL:
            if z <= 0 or z >= b.zend:
                color = palette["accent"]
            elif y == tops[abs(x) if (abs(x), z) in tops else 0, z]:
                period = 12 if big else 6
                if z % period == 0 or (abs(x) % period == period - 1):
                    color = gen.shade(color, 0.78)
                elif big and ((z // 6 + abs(x) // 6) % 2):
                    color = gen.shade(color, 0.93)
        light = 0.82 + 0.18 * (y - ylow) / max(1, yhigh - ylow)
        ship.visuals[cell] = gen.shade(color, light) if mark != M_GLASS else color
    for cell, code in ship.cells.items():
        if code & 0xFF00 == gen.HARDPOINT:
            ship.visuals[cell] = gen.GUNMETAL


def solve(hull, palette, recipe, look):
    """Finds the core width at which the model has the target number of voxels, then places everything."""
    target = int(hull["voxels"])
    best, low, high = None, 1.5, 40.0
    for _ in range(18):
        mid = (low + high) / 2
        error = len(build(hull, palette, recipe, look, mid).cells) - target
        if best is None or abs(error) < abs(best[0]):
            best = (error, mid)
        if error > 0:
            high = mid
        else:
            low = mid
    b = build(hull, palette, recipe, look, best[1])
    finish(b, palette)
    return b.ship


def check(hull, ship):
    """Problems of a finished ship, as a list of strings (empty when it satisfies the generator's checks)."""
    voxels = dict(ship.cells)
    notes = []
    if not gen.designs.connected(voxels):
        notes.append("not connected")
    hardpoints = sum(1 for code in voxels.values() if code >> 8 == 0x0D)
    if hardpoints != int(hull["mounts"]):
        notes.append(f"{hardpoints}/{hull['mounts']} hardpoints")
    for name, prefix in (("energy", 0x10), ("shield", 0x0B), ("cargo", 0x11)):
        built = sum(1 for code in voxels.values() if code >> 8 == prefix)
        if built != hull["modules"][name]:
            notes.append(f"{built}/{hull['modules'][name]} {name}")
    try:
        gen.designs.check_layout(hull["key"], voxels, {g: (0, 0, -1) for g in range(16)}, central=False)
    except ValueError as error:
        notes.append(str(error).split(": ", 1)[-1])
    return notes
