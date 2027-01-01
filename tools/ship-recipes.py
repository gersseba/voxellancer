"""Faction recipes of the part kit: one shape language per faction, so a silhouette names its owner without its colors.

  fd_  Federation        smooth ovals carrying a hoop
  un_  Union             long needles, tall tail fins, round tanks
  sy_  Syndicate         faceted arrowheads with a cut-out tail
  rg_  Rogues            salvage: patched hulls and oversized guns, half of them lopsided
  kg_  Kingdom           armored warships: overlapping plates, heavy shoulders, long gun shields
  tf_  Trade Federation  a cab on a spine, loaded with shipping containers

(Alliance, Bounty Hunters and Ashen recipes live in ship-kit.py.) Loaded by tools/ship-kit.py, which injects its own
namespace with bind(). The conventions are those of ship-kit.py: `a` is the core half width that solve() searches.
"""

import math

M_HULL, M_SEC, M_ACC, M_DARK, M_GLASS = range(5)
kit = None


def bind(namespace):
    global kit
    kit = namespace


def paint_as(color):
    """A mark that paints a voxel in this color whatever the faction palette says."""
    return 0x1000000 | color


# --- shared parts --------------------------------------------------------------------------------------------------
def frame(b, L, engines=1, xmax=99):
    b.zend, b.engines, b.engine_xmax = L - 1, engines, xmax
    b.row_start, b.custom_weapons = 2, True
    return L


def loft(b, stations, p=2.0, xc=0, yc=0, mark=M_HULL, edge=None, belly=1.0):
    """A hull through (z, half width, half height) stations. p shapes the section: 1 diamond, 2 oval, 6 box.
    `edge` marks the widest line of the hull, `belly` < 1 flattens the underside."""
    for (z0, w0, h0), (z1, w1, h1) in zip(stations, stations[1:]):
        z0, z1 = int(round(z0)), int(round(z1))
        for z in range(z0, z1 + 1):
            t = (z - z0) / max(1, z1 - z0)
            half_w, half_h = w0 + (w1 - w0) * t + 0.35, h0 + (h1 - h0) * t + 0.35
            for y in range(-int(half_h * belly), int(half_h) + 1):
                reach = int(half_w * max(0.0, 1.0 - (abs(y) / half_h) ** p) ** (1.0 / p) + 1e-9)
                for dx in range(-reach, reach + 1):
                    b.put(xc + dx, yc + y, z, edge if edge is not None and y == 0 and abs(dx) == reach else mark)


def egg(b, z0, z1, w, h, front=0.45, back=0.35, tip=0.25, tail=0.55, **kwargs):
    """A smooth oval hull: elliptic bow, full middle, rounded stern."""
    stations = []
    for z in range(z0, z1 + 1):
        t = (z - z0) / max(1, z1 - z0)
        f = 1.0
        if t < front:
            f = tip + (1 - tip) * math.sqrt(1 - (1 - t / front) ** 2)
        elif t > 1 - back:
            f = tail + (1 - tail) * math.sqrt(1 - ((t - 1 + back) / back) ** 2)
        stations.append((z, w * f, h * f))
    loft(b, stations, **kwargs)


def sphere(b, xc, yc, zc, r, mark=M_HULL, band=None):
    for dz in range(-int(r), int(r) + 1):
        for dy in range(-int(r), int(r) + 1):
            for dx in range(-int(r), int(r) + 1):
                if dx * dx + dy * dy + dz * dz <= r * r + 0.6:
                    b.put(xc + dx, yc + dy, zc + dz, band if band is not None and dz == 0 else mark)


def block(b, x0, x1, y0, y1, z0, z1, mark=M_HULL):
    for z in range(int(z0), int(z1) + 1):
        for y in range(int(y0), int(y1) + 1):
            for x in range(int(x0), int(x1) + 1):
                b.put(x, y, z, mark)


def widest(b, side=1, **where):
    """The outermost |x| on one side over the cells that satisfy the filter."""
    test = where.get("test", lambda y, z: True)
    return max((c[0] * side for c in b.cells if c[0] * side >= 0 and test(c[1], c[2])), default=0)


class SideGuns:
    """Barrels on the flank, at (z of the muzzle, y) spots, each just outside whatever the hull reaches there."""

    def __init__(self, b, spots, sides=None):
        self.b, self.spots = b, [(int(z), int(y)) for z, y in spots]
        self.sides, self.capacity, self.count = sides, len(self.spots), 0

    def commit(self):
        b, side = self.b, (self.sides or (1,))[0]
        rows = {}   # measured before the first gun of a row, so two guns at one z stay level
        for z, y in self.spots[:self.count]:
            if z not in rows:
                rows[z] = widest(b, side, test=lambda _, zz: zz == z)
            x = max(rows[z], widest(b, side, test=lambda yy, zz: yy == y and zz < z)) + 1
            for zz in (z + 1, z + 2, z + 3):
                xx = x
                while xx >= 0 and (side * xx, y, zz) not in b.cells:
                    b.put(xx, y, zz, M_DARK)
                    xx -= 1
            b.hardpoint(x, y, z)


class Muzzle:
    """A short barrel straight out of the front of whatever stands at (x, y)."""

    def __init__(self, b, x, y, z):
        self.b, self.x, self.y, self.z = b, int(x), int(y), int(z)
        self.capacity, self.count = 1, 0

    def commit(self):
        if self.count:
            front = min(c[2] for c in self.b.cells if c[0] == self.x and c[1] == self.y)
            for z in range(self.z + 1, front):
                self.b.put(self.x, self.y, z, M_DARK)
            self.b.hardpoint(self.x, self.y, self.z)


class Cannon:
    """One oversized gun: a fat breech behind a long thin muzzle."""

    def __init__(self, b, x, y, tip, end, sides, bore=1):
        self.b, self.x, self.y, self.tip, self.end, self.sides, self.bore = b, x, y, int(tip), int(end), sides, bore
        self.capacity, self.count = 1, 0
        old, b.sides = b.sides, sides
        mid = self.tip + (self.end - self.tip) // 3
        block(b, x, x, y, y, self.tip + 1, mid, M_DARK)
        block(b, x - bore, x + bore, y - bore, y + bore, mid, self.end, M_DARK)
        block(b, x - bore, x + bore, y - bore, y + bore, mid, mid, M_ACC)
        b.sides = old

    def commit(self):
        if self.count:
            self.b.hardpoint(self.x, self.y, self.tip)


def one_sided(slot, sides):
    slot.sides = sides
    return slot


# --- federation: smooth ovals with a hoop --------------------------------------------------------------------------
def hoop(b, z0, z1, rx, ry, yc=0, mark=M_SEC, spokes=True):
    """A ring around the hull, tied to it by a cross of spokes."""
    for z in range(int(z0), int(z1) + 1):
        for y in range(-int(ry) - 1, int(ry) + 2):
            for x in range(0, int(rx) + 2):
                outer = (x / (rx + 0.5)) ** 2 + (y / (ry + 0.5)) ** 2 <= 1
                inner = (x / max(0.5, rx - 0.9)) ** 2 + (y / max(0.5, ry - 0.9)) ** 2 < 1
                if outer and not inner:
                    b.put(x, yc + y, z, M_ACC if x >= rx - 0.5 and z == int(z0) else mark)
        if spokes:
            for x in range(0, int(rx) + 1):
                b.put(x, yc, z, M_HULL)
            for y in range(-int(ry), int(ry) + 1):
                b.put(0, yc + y, z, M_HULL)


class HoopGuns:
    """Guns on the front face of a hoop, at the given heights near its widest point."""

    def __init__(self, b, z, ys):
        self.b, self.z, self.ys = b, int(z), ys
        self.capacity, self.count = len(ys), 0

    def commit(self):
        for y in self.ys[:self.count]:
            x = widest(self.b, test=lambda yy, zz: yy == y and zz == self.z)
            for z in (self.z - 1, self.z - 2):
                self.b.put(x, y, z, M_DARK)
            self.b.hardpoint(x, y, self.z - 3)


def fd_hull(b, a, ratio, h=0.75, engines=1, **kwargs):
    L = frame(b, b.L(a, ratio), engines, max(1, int(a * 0.6)))
    egg(b, 0, L - 1, a, a * h, **kwargs)
    return L


def ivory(b, z0, z1, hx):
    """A clean ivory panel laid into the deck."""
    for z in range(int(z0), int(z1) + 1):
        for x in range(0, hx + 1):
            y = b.top(x, z)
            if y is not None:
                b.put(x, y, z, M_SEC, over=True)


def fd_swift(b, a):
    """Patrol fighter: an oval pod, short swept wings and a hoop tail."""
    L = fd_hull(b, a, 2.1)
    b.canopy(int(L * 0.35), max(3, int(L * 0.25)), max(1, int(a * 0.5)))
    info = kit.wing2(b, int(a) + 4, int(L * 0.42), 0.6, max(2, int(L * 0.2)), y0=0)
    b.slots.append(kit.WingGuns(b, info, 1))
    hoop(b, L - 3, L - 2, a + 1, a + 1)


def fd_sparrow(b, a):
    """Interceptor: no wings at all, the guns ride on a hoop around the middle."""
    L = fd_hull(b, a, 2.5)
    b.canopy(int(L * 0.3), max(3, int(L * 0.25)), max(1, int(a * 0.5)))
    hoop(b, L * 0.58, L * 0.58 + 1, a + 3, a + 1.5)
    b.slots.append(HoopGuns(b, L * 0.58, [0]))
    b.fin(L * 0.75, L - 1, a * 0.9)


def fd_merlin(b, a):
    """Ace fighter: long swept wings through the hoop tail."""
    L = fd_hull(b, a, 2.1)
    b.canopy(int(L * 0.33), max(3, int(L * 0.25)), max(1, int(a * 0.5)))
    info = kit.wing2(b, int(a * 1.5) + 6, int(L * 0.35), 0.7, max(3, int(L * 0.24)), y0=0, taper=0.3)
    b.slots.append(kit.WingGuns(b, info, 2))
    hoop(b, L - 3, L - 2, a + 1, a + 1)


def fd_lance(b, a, guns=2):
    """Escort fighter: a broad oval, thick swept wings, a wide hoop at the stern and a raised bridge."""
    L = fd_hull(b, a, 2.1, engines=3)
    b.canopy(int(L * 0.3), max(4, int(L * 0.2)), max(1, int(a * 0.5)))
    info = kit.wing2(b, int(a) + (7 if guns == 2 else 10), int(L * 0.4), 0.6, max(3, int(L * 0.2)), y0=0, thick=2)
    b.slots.append(kit.WingGuns(b, info, guns))
    hoop(b, L - 4, L - 3, a + 2, a + 1.5)
    ivory(b, L * 0.48, L * 0.62, max(1, int(a * 0.4)))


def fd_pike(b, a):
    """Heavy escort: as the Lance with a second hoop ahead of the wings' trailing edge and three guns a side."""
    fd_lance(b, a, guns=3)
    L = b.zend + 1
    b.fin(L * 0.45, L * 0.75, a * 0.9)


def fd_bridge(b, L, a, z0=0.55, z1=0.72):
    """The raised bridge of the big ships: a small ivory oval on deck."""
    top = b.top(0, int(L * z0)) or 0
    egg(b, int(L * z0), int(L * z1), a * 0.35, a * 0.3, yc=top + 1, mark=M_SEC)
    for z in range(int(L * z0), int(L * z1) + 1, 2):
        b.put(0, b.top(0, z), z, M_GLASS, over=True)


def fd_guardian(b, a):
    """Patrol gunship: a full oval with one big hoop that carries the battery."""
    L = fd_hull(b, a, 2.3, engines=2)
    b.canopy(int(L * 0.25), max(4, int(L * 0.14)), max(1, int(a * 0.4)))
    rx, ry = a + 4, a * 0.75 + 3
    hoop(b, L * 0.52, L * 0.52 + 2, rx, ry)
    b.slots.append(HoopGuns(b, L * 0.52, [0, 3, -3]))
    ivory(b, L * 0.33, L * 0.46, int(a * 0.5))
    ivory(b, L * 0.66, L * 0.8, int(a * 0.5))


def fd_sentry(b, a):
    """Heavy gunship: the Guardian with a second, smaller hoop on the bow."""
    L = fd_hull(b, a, 2.7, engines=2)
    b.canopy(int(L * 0.2), max(4, int(L * 0.1)), max(1, int(a * 0.4)))
    ry = a * 0.75
    hoop(b, L * 0.34, L * 0.34 + 1, a + 2, ry + 2)
    hoop(b, L * 0.64, L * 0.64 + 2, a + 5, ry + 4)
    b.slots.append(HoopGuns(b, L * 0.64, [0, 3, -3]))
    b.slots.append(HoopGuns(b, L * 0.34, [0]))
    ivory(b, L * 0.42, L * 0.58, int(a * 0.5))
    fd_bridge(b, L, a, 0.72, 0.86)


def fd_warden(b, a):
    """Police corvette: a long oval, a hoop amidships, swept wings and a bridge."""
    L = fd_hull(b, a, 3.1, engines=3)
    b.canopy(int(L * 0.18), max(4, int(L * 0.08)), max(1, int(a * 0.35)))
    ry = a * 0.75
    hoop(b, L * 0.38, L * 0.38 + 2, a + 4, ry + 3)
    b.slots.append(HoopGuns(b, L * 0.38, [0, 3, -3]))
    info = kit.wing2(b, int(a) + 11, int(L * 0.55), 0.7, max(4, int(L * 0.16)), y0=0, thick=2, taper=0.3)
    b.slots.append(kit.WingGuns(b, info, 2))
    ivory(b, L * 0.24, L * 0.34, int(a * 0.5))
    fd_bridge(b, L, a, 0.46, 0.62)
    b.fin(L * 0.75, L - 1, a * 0.7)


def fd_shuttle(b, a):
    """Civil shuttle: a fat oval with a row of windows, stub wings and a hoop tail."""
    L = fd_hull(b, a, 2.1, h=0.9)
    b.canopy(int(L * 0.22), max(3, int(L * 0.15)), max(1, int(a * 0.5)))
    b.wing(int(L * 0.5), int(L * 0.72), int(a) + 3, 0.5)
    for z in range(int(L * 0.35), int(L * 0.75), 2):
        b.put(widest(b, test=lambda y, zz: y == 1 and zz == z), 1, z, M_GLASS, over=True)
    hoop(b, L - 3, L - 2, a + 1, a + 1)


def fd_atlas(b, a):
    """Freighter: an oval cab, then round tanks held around a spine by hoops."""
    L = frame(b, b.L(a, 3.0), 3, max(1, int(a * 0.5)))
    head = int(L * 0.27)
    egg(b, 0, head, a, a * 0.85, back=0.2, tail=0.8)
    loft(b, [(head, a * 0.5, a * 0.5), (L - 1, a * 0.5, a * 0.5)])
    b.canopy(int(head * 0.55), max(3, int(head * 0.4)), max(1, int(a * 0.5)))
    r, off = a * 0.5, int(round(a * 0.72))
    z0, z1 = head + 2, int(L * 0.88)
    for y in (off, -off):
        stations = [(z0, r * 0.6, r * 0.6), (z0 + 1, r, r), (z1 - 1, r, r), (z1, r * 0.6, r * 0.6)]
        loft(b, stations, xc=off, yc=y, mark=M_SEC)
    for f in (0.1, 0.5, 0.9):
        z = int(z0 + (z1 - z0) * f)
        hoop(b, z, z + 1, a * 1.45, a * 1.45, mark=M_HULL)
    b.slots.append(SideGuns(b, [(head * 0.55, 0)]))


def fd_capital(b, a):
    """Flagship: a long oval through two great hoops, a tall bridge and broadside guns on the bow."""
    L = fd_hull(b, a, 3.5, h=0.7, engines=5)
    b.canopy(int(L * 0.16), max(4, int(L * 0.06)), max(2, int(a * 0.3)))
    ry = a * 0.7
    hoop(b, L * 0.36, L * 0.36 + 2, a + 5, ry + 4)
    hoop(b, L * 0.64, L * 0.64 + 3, a + 8, ry + 7)
    b.slots.append(HoopGuns(b, L * 0.64, [0, 3, -3]))
    b.slots.append(HoopGuns(b, L * 0.36, [0, 3, -3]))
    b.slots.append(SideGuns(b, [(4 + 4 * i, 0) for i in range(4)]))
    for z0, z1 in ((0.22, 0.32), (0.74, 0.84)):
        ivory(b, L * z0, L * z1, int(a * 0.5))
    fd_bridge(b, L, a, 0.43, 0.6)
    b.fin(L * 0.82, L - 1, a * 0.8)


# --- union: needles, tail fins and round tanks -----------------------------------------------------------------------
def needle(b, L, w, h, xc=0, yc=0, z0=0, mark=M_HULL, shoulder=0.68):
    """A hull that is mostly nose, with a glowing line along each side."""
    n = L - 1 - z0
    loft(b, [(z0, 0, 0), (z0 + n * 0.4, w * 0.42, h * 0.45), (z0 + n * shoulder, w, h), (z0 + n, w * 0.7, h * 0.7)],
         xc=xc, yc=yc, mark=mark, edge=M_ACC)


def un_hull(b, a, ratio, h=0.85, engines=1, shoulder=0.68):
    L = frame(b, b.L(a, ratio), engines, max(1, int(a * 0.6)))
    needle(b, L, a, a * h, shoulder=shoulder)
    b.canopy(int(L * 0.52), max(3, int(L * 0.14)), max(1, int(a * 0.4)))
    return L


def tail(b, L, height, x=0, lean=0.0, z0=0.72, down=False):
    """A tall swept tail fin; `lean` tilts a pair outwards."""
    start = int(L * z0)
    for z in range(start, L):
        base = b.bottom(x, z) if down else b.top(x, z)
        if base is None:
            continue
        for k in range(1, int(height * (z - start + 1) / (L - start)) + 1):
            xx, last = x + int(round(lean * k)), x + int(round(lean * (k - 1)))
            for xs in range(last, xx + 1):
                b.put(xs, base - k if down else base + k, z, M_ACC if z == L - 1 else M_SEC)


def un_wing(b, L, span, guns, z0=0.68, y0=0, chord=0.16, sweep=0.5, thick=1):
    info = kit.wing2(b, span, int(L * z0), sweep, max(2, int(L * chord)), y0=y0, thick=thick)
    b.slots.append(kit.WingGuns(b, info, guns))


def un_glint(b, a):
    """Scout: a needle with one tall tail fin and short tail wings."""
    L = un_hull(b, a, 3.4)
    un_wing(b, L, int(a) + 3, 1)
    tail(b, L, a * 2.2)


def un_spark(b, a):
    """Interceptor: a needle with a V of two tail fins."""
    L = un_hull(b, a, 3.6)
    un_wing(b, L, int(a) + 3, 1, z0=0.6)
    tail(b, L, a * 1.9 + 1, x=1, lean=0.6)


def un_arc(b, a):
    """Strike fighter: a needle slung between two shorter needles."""
    L = un_hull(b, a, 3.5)
    off = int(a) + 4
    b.wing(int(L * 0.66), int(L * 0.84), off, 0.2)
    needle(b, int(L * 0.95), max(0.7, a * 0.4), max(0.7, a * 0.4), xc=off, z0=int(L * 0.45))
    b.slots.append(SideGuns(b, [(L * 0.52, 0), (L * 0.52 + 4, 0)]))
    tail(b, L, a * 1.6)


def un_prism(b, a):
    """Heavy fighter: a needle with a glowing dome, swept wings and a V tail."""
    L = un_hull(b, a, 3.2, engines=3)
    un_wing(b, L, int(a) + 7, 2, z0=0.55, thick=1)
    tail(b, L, a * 1.9, x=1, lean=0.5)
    sphere(b, 0, int(a * 0.9), int(L * 0.72), max(1.2, a * 0.5), M_ACC)


def un_beacon(b, a):
    """Sensor gunship: a needle that carries a great glowing globe, with a tall fin behind it."""
    L = un_hull(b, a, 3.3, engines=2, shoulder=0.6)
    sphere(b, 0, int(a * 0.9), int(L * 0.66), a * 0.85, M_ACC, band=M_SEC)
    un_wing(b, L, int(a) + 9, 3, z0=0.55, chord=0.14, thick=2)
    tail(b, L, a * 1.9, z0=0.8)
    tail(b, L, a * 0.9, z0=0.75, down=True)


def un_vigil(b, a):
    """Corvette: three needles abreast under a V tail."""
    L = un_hull(b, a, 3.9, engines=3)
    off = int(a * 1.9) + 2
    b.wing(int(L * 0.58), int(L * 0.8), off, 0.1, thick=2)
    needle(b, int(L * 0.97), a * 0.5, a * 0.5, xc=off, z0=int(L * 0.28))
    b.slots.append(SideGuns(b, [(L * 0.34 + 4 * i, 0) for i in range(3)]))
    info = kit.wing2(b, off + int(a * 0.5) + 8, int(L * 0.62), 0.4, max(4, int(L * 0.12)), y0=0, thick=1)
    b.slots.append(kit.WingGuns(b, info, 2))
    tail(b, L, a * 1.8, x=int(a * 0.4), lean=0.4, z0=0.75)
    sphere(b, 0, int(a * 0.9), int(L * 0.66), a * 0.45, M_ACC)


def un_tanks(b, L, a, centres, r, off):
    for z in centres:
        block(b, 0, off, 0, 0, int(z) - 1, int(z) + 1, M_SEC)
        sphere(b, off, 0, int(z), r, M_HULL, band=M_SEC)


def un_ferry(b, a):
    """Lab ferry: a needle with one round tank on each side."""
    L = un_hull(b, a, 3.2)
    un_tanks(b, L, a, [L * 0.66], a * 0.95, int(round(a * 1.9)))
    tail(b, L, a * 1.8, z0=0.78)


def un_packet(b, a):
    """Long courier: a needle with two round tanks on each side."""
    L = un_hull(b, a, 3.9)
    un_tanks(b, L, a, [L * 0.5, L * 0.5 + 2 * a + 1], a, int(round(a * 1.9)))
    b.slots.append(SideGuns(b, [(L * 0.3, 0)]))
    tail(b, L, a * 1.8, x=1, lean=0.5, z0=0.8)


def un_carrier(b, a):
    """Freighter: a needle threaded through three pairs of great tanks."""
    L = un_hull(b, a * 0.7, 6.0, engines=3, shoulder=0.35)
    r = a * 0.98
    first = L * 0.36
    step = (L * 0.84 - first) / 2
    un_tanks(b, L, a, [first + step * i for i in range(3)], r, int(round(a * 1.35)))
    b.canopy(int(L * 0.2), max(3, int(L * 0.08)), max(1, int(a * 0.3)))
    b.slots.append(SideGuns(b, [(L * 0.23, 0)]))
    tail(b, L, a * 1.9, z0=0.86)


def un_archive(b, a):
    """Flagship: a very long needle, a row of glowing domes, a V tail and two tiers of slim wings."""
    L = un_hull(b, a, 4.3, engines=5, shoulder=0.55)
    b.canopy(int(L * 0.34), max(4, int(L * 0.05)), max(2, int(a * 0.3)))
    for i, f in enumerate((0.48, 0.6, 0.72)):
        sphere(b, 0, int(a * 0.85), int(L * f), a * (0.42 + 0.06 * i), M_ACC, band=M_SEC)
    b.slots.append(SideGuns(b, [(L * 0.14 + 4 * i, 0) for i in range(3)]))
    kit.tiers(b, [(int(a) + 9, 3), (int(a) + 13, 4)], L * 0.44, max(4, int(L * 0.07)), 0.5, 1, [0, 0])
    tail(b, L, a * 2.0, x=int(a * 0.4), lean=0.4, z0=0.8)
    tail(b, L, a * 1.0, z0=0.8, down=True)


# --- syndicate: faceted arrowheads ------------------------------------------------------------------------------------
def arrowhead(b, a, ratio, w=1.9, h=0.75, notch=0.22, engines=2, z0=0):
    """A knife-edged wedge that widens all the way to a cut-out, swallow-tailed stern."""
    L = frame(b, b.L(a, ratio), engines)
    loft(b, [(z0, 0.2, 0.2), (L * 0.35, a * w * 0.33, a * h * 0.75), (L * 0.72, a * w * 0.72, a * h), (L - 1, a * w, a * h * 0.45)],
         p=1.0, edge=M_SEC)
    swallowtail(b, L, notch)
    chevrons(b)
    return L


def chevrons(b):
    """Swept steel facets on the black hull, so the planes read against dark space."""
    for (x, y, z), mark in list(b.ship.visuals.items()):
        if mark == M_HULL and (z - abs(x)) % 9 < 3:
            b.ship.visuals[x, y, z] = paint_as(0x363644)


def swallowtail(b, L, notch):
    """Cuts a V out of the stern."""
    depth = int(L * notch)
    half = max(1, widest(b, test=lambda _, z: z == L - 1))
    for cell in [c for c in b.cells if c[2] - (L - 1 - depth) > depth * abs(c[0]) / (half * 0.75)]:
        del b.cells[cell]
        b.ship.visuals.pop(cell, None)
    keep_core(b)
    for z in range(L - depth - 2, L):    # the cut glows
        for y in range(-9, 10):
            xs = [c[0] for c in b.cells if c[2] == z and c[1] == y and c[0] >= 0]
            if xs and min(xs) > 0:
                b.put(min(xs), y, z, M_SEC, over=True)


def keep_core(b):
    """Drops chips that a cut left hanging free."""
    seen, pending = set(), [min(b.cells, key=lambda c: c[2])]
    while pending:
        x, y, z = pending.pop()
        if (x, y, z) in b.cells and (x, y, z) not in seen:
            seen.add((x, y, z))
            pending += [(x + 1, y, z), (x - 1, y, z), (x, y + 1, z), (x, y - 1, z), (x, y, z + 1), (x, y, z - 1)]
    for cell in set(b.cells) - seen:
        del b.cells[cell]
        b.ship.visuals.pop(cell, None)


def visor(b, L, f, length, half_w):
    """A slit cockpit in a magenta frame."""
    b.canopy(int(L * f), max(3, int(length)), max(1, int(half_w)))


def edge_guns(b, L, first, count, step=4, y=0):
    b.slots.append(SideGuns(b, [(L * first + step * i, y) for i in range(count)]))


def fangs(b, a, x, z1, length, mark=M_ACC):
    """Two blades that reach ahead of the bow."""
    z0 = int(z1 - length)
    for z in range(z0, int(z1) + 1):
        r = 1 if z > z0 + length * 0.5 else 0
        block(b, x, x + r, 0, r, z, z, mark if r == 0 else M_HULL)


def sy_fins(b, L, a, height, x, lean=-0.5, z0=0.62):
    """A pair of fins that lean in over the hull."""
    start, end = int(L * z0), L - 2
    for z in range(start, end + 1):
        base = b.top(x, z)
        if base is None:
            continue
        for k in range(1, int(height * (z - start + 1) / (end - start + 1)) + 1):
            xx, last = (max(0, x + int(round(lean * n))) for n in (k, k - 1))
            for xs in range(min(xx, last), max(xx, last) + 1):
                b.put(xs, base + k, z, M_SEC if z >= end - 1 else M_HULL)


def sy_enforcer(b, a):
    """Stealth fighter: a bare flying arrowhead."""
    L = arrowhead(b, a, 2.0, w=2.5, h=1.0)
    visor(b, L, 0.42, L * 0.2, 1)
    edge_guns(b, L, 0.55, 1)


def sy_collector(b, a):
    """Heavy fighter: an arrowhead behind two chrome fangs, with leaning fins."""
    L = arrowhead(b, a, 2.1, w=2.3, h=0.9)
    visor(b, L, 0.42, L * 0.18, a * 0.4)
    edge_guns(b, L, 0.5, 2)
    sy_fins(b, L, a, a * 1.3, int(a * 1.1))


def sy_fixer(b, a):
    """Heavy fighter: a broad bat wing with a deep notch and three guns a side."""
    L = arrowhead(b, a, 1.7, w=3.0, h=1.0, notch=0.35)
    visor(b, L, 0.4, L * 0.18, a * 0.4)
    edge_guns(b, L, 0.3, 3, step=3)
    sy_fins(b, L, a, a * 0.9, int(a * 1.6), lean=0.5)


def sy_syndic(b, a):
    """Gunship: a long dagger with a raised second blade on its back."""
    L = arrowhead(b, a, 2.7, w=1.8, h=0.85)
    upper(b, L, a, 0.38, 0.86, 0.75, 0.55)
    visor(b, L, 0.52, L * 0.12, a * 0.3)
    edge_guns(b, L, 0.4, 3)


def upper(b, L, a, z0, z1, w, h, y=None):
    """A second, smaller arrowhead riding on the hull."""
    z0, z1 = int(L * z0), int(L * z1)
    base = b.top(0, (z0 + z1) // 2) or 0
    loft(b, [(z0, 0.2, 0.2), (z1, a * w, a * h)], p=1.0, yc=base - 1 if y is None else y, edge=M_SEC)


def sy_boss(b, a):
    """Heavy gunship: a broad arrowhead, fangs ahead of it and fins folded over the back."""
    L = arrowhead(b, a, 2.2, w=2.2, h=0.9, notch=0.28)
    upper(b, L, a, 0.35, 0.72, 0.8, 0.5)
    visor(b, L, 0.5, L * 0.12, a * 0.3)
    fangs(b, a, int(a * 0.6), L * 0.4, L * 0.36)
    edge_guns(b, L, 0.42, 4)
    sy_fins(b, L, a, a * 1.1, int(a * 1.4))


def sy_racketeer(b, a):
    """Corvette: a long dagger with a raised blade and leaning fins."""
    L = arrowhead(b, a, 3.2, w=2.0, h=0.85, engines=3)
    upper(b, L, a, 0.3, 0.78, 0.8, 0.6)
    visor(b, L, 0.45, L * 0.08, a * 0.3)
    edge_guns(b, L, 0.3, 5)
    sy_fins(b, L, a, a * 1.4, int(a * 1.3), z0=0.7)


def sy_smuggler(b, a):
    """Courier: a slim dagger that hides its hold inside; it looks like a yacht, not a hauler."""
    L = arrowhead(b, a, 3.1, w=1.4, h=1.0, notch=0.12)
    visor(b, L, 0.4, L * 0.2, a * 0.5)
    sy_fins(b, L, a, a * 1.0, int(a * 0.8), lean=0.4, z0=0.75)


def sy_consigliere(b, a):
    """Flagship: three stacked blades behind a forked bow."""
    L = arrowhead(b, a, 3.1, w=2.3, h=0.8, engines=4, notch=0.2)
    upper(b, L, a, 0.25, 0.82, 1.1, 0.5)
    upper(b, L, a, 0.45, 0.76, 0.6, 0.4)
    visor(b, L, 0.6, L * 0.05, a * 0.2)
    fangs(b, a, int(a * 0.5), L * 0.28, L * 0.25)
    edge_guns(b, L, 0.27, 10)
    sy_fins(b, L, a, a * 1.2, int(a * 1.5), z0=0.74)


# --- rogues: salvage -----------------------------------------------------------------------------------------------------
# About half of them are lopsided: those are built one side at a time. Right is +x (starboard), left is -x. The Scrapper
# is a stolen Alliance hull (lf_gull in ship-kit.py).
R, LEFT = (1,), (-1,)
# plating that was torn off other people's ships, faded by years of bad welding
LOOT = [paint_as(c) for c in (0x4A6288, 0x9C7E48, 0x8FA09A, 0x7C3A42, 0x9A7350)]


def rogue(b, L, engines=2, lopsided=True):
    if lopsided:
        b.sides, b.lopsided = R, True
    return frame(b, L, engines)


def hulk(b, xc, yc, z0, z1, w, h, p=4.0, mark=M_HULL, nose=0.6, back=0.9):
    z0, z1 = int(z0), int(z1)
    loft(b, [(z0, w * nose, h * nose), (z0 + (z1 - z0) * 0.25, w, h), (z0 + (z1 - z0) * 0.8, w, h), (z1, w * back, h * back)],
         p=p, xc=int(round(xc)), yc=int(round(yc)), mark=mark)


def rogue_wing(b, sides, span, z0, sweep, chord, guns, y0=0, dihedral=0.0, thick=1, curve=0.0):
    b.sides = sides
    info = kit.wing2(b, span, int(z0), sweep, max(2, int(chord)), y0=y0, dihedral=dihedral, thick=thick, curve=curve)
    b.sides = R
    if guns:
        b.slots.append(one_sided(kit.WingGuns(b, info, guns), sides))


def rogue_fin(b, x, z0, z1, height, mark=M_SEC):
    """A jagged fin standing on whatever is at x."""
    for z in range(int(z0), int(z1) + 1):
        base = b.top(x, z)
        if base is not None:
            jag = -1 if z % 3 == 0 else 0
            for k in range(1, max(1, int(height * (z - z0 + 1) / (z1 - z0 + 1)) + jag) + 1):
                b.put(x, base + k, z, mark)


def scab(b, x0, x1, z0, z1, mark):
    """Plates welded over the deck, one voxel proud of it."""
    for z in range(int(z0), int(z1) + 1):
        for x in range(int(x0), int(x1) + 1):
            y = b.top(x, z)
            if y is not None and (x, y + 1, z) not in b.cells:
                b.put(x, y + 1, z, mark)


def cab(b, x, z, half=1):
    """An off-centre cockpit: a glazed box on deck. The cockpit voxel itself goes on the centre line behind it."""
    y = b.top(x, z)
    block(b, x - half, x + half, y + 1, y + 1 + (half > 1), z - half, z + half + 1, M_SEC)
    for zz in (z - half, z):
        b.put(x, b.top(x, zz), zz, M_GLASS, over=True)
    b.zcockpit = z + half + 2


def loot_patches(b, step=5):
    """Repaints blocks of outer plating as loot from other factions."""
    for (x, y, z) in list(b.cells):
        key = ((x + 50) // 3 * 7 + (y + 50) // 3 * 13 + z // step * 29) % 17
        if key < 3 and b.ship.visuals[x, y, z] == M_HULL:
            b.ship.visuals[x, y, z] = LOOT[((x + 50) // 3 + z // step) % len(LOOT)]


def rg_needle(b, a):
    """A spearhead of welded pipes with one offset side pod and fins of different sizes."""
    L = rogue(b, b.L(a, 2.9), 1)
    loft(b, [(0, 0.4, 0.4), (L * 0.5, a * 0.8, a * 0.8), (L - 1, a, a)], p=2)
    b.zcockpit = int(L * 0.45)
    off = int(a * 2) + 2
    hulk(b, off, 0, L * 0.35, L * 0.9, a * 0.7, a * 0.7, p=2, mark=LOOT[0])
    block(b, 0, off, 0, 0, L * 0.6, L * 0.7, M_SEC)
    b.slots.append(Cannon(b, off, 0, L * 0.1, L * 0.5, R, bore=0))
    rogue_wing(b, LEFT, int(a) + 7, L * 0.55, 0.5, L * 0.2, 2)
    rogue_fin(b, 0, L * 0.6, L - 1, a * 2.0)
    rogue_fin(b, off, L * 0.6, L * 0.88, a * 1.0, M_ACC)
    loot_patches(b, 3)


def rg_cutthroat(b, a):
    """A raider with one long scythe wing forward on the left and a short claw on the right."""
    L = rogue(b, b.L(a, 1.9), 1)
    hulk(b, 0, 0, 0, L - 1, a, a * 0.8, p=3)
    cab(b, 1, int(L * 0.3))
    rogue_wing(b, LEFT, int(a) + 11, L * 0.6, 0.1, L * 0.25, 3, curve=-0.022)
    b.slots.append(Cannon(b, int(a) + 2, 0, -2, L * 0.8, R, bore=0))
    block(b, 0, int(a) + 3, -1, 1, L * 0.5, L * 0.8, M_SEC)
    rogue_fin(b, -1, L * 0.6, L - 1, a * 1.5)
    loot_patches(b, 3)


def rg_raider(b, a):
    """Heavy fighter: a stolen egg-shaped nose on a square engine block, an oversized cannon on each side."""
    L = rogue(b, b.L(a, 2.1), 3, lopsided=False)
    egg(b, 0, int(L * 0.55), a * 0.9, a * 0.8, mark=LOOT[0])
    hulk(b, 0, 0, L * 0.45, L - 1, a * 1.1, a * 0.9, p=6)
    b.canopy(int(L * 0.28), max(3, int(L * 0.2)), max(1, int(a * 0.5)))
    info = kit.wing2(b, int(a) + 9, int(L * 0.5), 0.3, max(3, int(L * 0.25)), y0=1, dihedral=0.3, thick=1)
    b.slots.append(kit.WingGuns(b, info, 1))
    x = int(a) + 3
    b.slots.append(Cannon(b, x, -1, L * 0.02, L * 0.85, (1, -1)))
    block(b, 0, x, -1, 0, L * 0.55, L * 0.72, M_SEC)
    rogue_fin(b, int(a * 0.7), L * 0.65, L - 1, a * 1.3)
    loot_patches(b, 4)


def rg_pillager(b, a):
    """Bomber: a slab with its bomb rack on one side only and a counterweight engine on the other."""
    L = rogue(b, b.L(a, 1.8), 2)
    hulk(b, 0, 0, 0, L - 1, a, a * 0.7, p=5)
    cab(b, -1, int(L * 0.25))
    off = int(a) + 4
    block(b, 0, off + 4, 0, 0, L * 0.45, L * 0.75, M_SEC)
    b.slots.append(Cannon(b, off, 0, L * 0.05, L * 0.9, R))
    b.slots.append(Cannon(b, off + 4, 0, L * 0.3, L * 0.9, R))
    b.sides = LEFT
    hulk(b, int(a) + 3, 0, L * 0.35, L - 1, a * 0.6, a * 0.6, p=2, mark=LOOT[1])
    block(b, 0, int(a) + 3, 0, 1, L * 0.5, L * 0.7, M_SEC)
    b.sides = R
    b.slots.append(one_sided(SideGuns(b, [(L * 0.4, 0)], LEFT), LEFT))
    rogue_fin(b, -2, L * 0.55, L - 1, a * 1.3)
    loot_patches(b, 4)


def rg_ransacker(b, a):
    """Heavy bomber: a slab hull carrying a rack of two unequal cannons on each side."""
    L = rogue(b, b.L(a, 1.9), 3, lopsided=False)
    hulk(b, 0, 0, 0, L - 1, a, a * 0.7, p=5)
    b.canopy(int(L * 0.25), max(3, int(L * 0.18)), max(1, int(a * 0.5)))
    x = int(a) + 3
    b.slots.append(Cannon(b, x, 0, -1, L * 0.9, (1, -1)))
    b.slots.append(Cannon(b, x + 4, -1, L * 0.3, L * 0.8, (1, -1), bore=0))
    block(b, 0, x + 4, 0, 0, L * 0.45, L * 0.75, M_SEC)
    rogue_fin(b, int(a * 0.6), L * 0.6, L - 1, a * 1.2)
    scab(b, 0, int(a * 0.6), L * 0.5, L * 0.75, LOOT[1])
    loot_patches(b, 4)


def rg_dray(b, a):
    """Courier: a stripped engine frame with crates lashed to both sides and one on top."""
    L = rogue(b, b.L(a, 2.8), 1, lopsided=False)
    hulk(b, 0, 0, 0, L - 1, a * 0.9, a * 0.8, p=3)
    b.canopy(int(L * 0.2), max(3, int(L * 0.16)), max(1, int(a * 0.5)))
    s = max(1, int(round(a * 0.55)))
    x = int(a) + s
    block(b, x - s, x + s, -s, s, L * 0.34, L * 0.56, LOOT[1])
    block(b, x - s, x + s - 1, -s, s, L * 0.64, L * 0.86, M_SEC)
    block(b, 0, x, 0, 0, L * 0.4, L * 0.8, M_DARK)
    top = int(a * 0.8)
    block(b, 0, s, top, top + s + 1, L * 0.5, L * 0.74, LOOT[3])
    loot_patches(b, 3)


def rg_cutlass(b, a):
    """Gunship: a boxy wreck, a battery of mismatched cannons to starboard and a curved blade of a wing to port."""
    L = rogue(b, b.L(a, 2.3), 3)
    hulk(b, 0, 0, 0, L - 1, a, a * 0.8, p=5, nose=0.7)
    cab(b, -int(a * 0.4), int(L * 0.25), 1)
    off = int(a) + 3
    b.slots.append(Cannon(b, off, 1, -2, L * 0.8, R))
    b.slots.append(Cannon(b, off + 4, -1, L * 0.2, L * 0.85, R))
    block(b, 0, off + 3, -1, 1, L * 0.5, L * 0.7, M_SEC)
    rogue_wing(b, LEFT, int(a) + 13, L * 0.68, 0.15, L * 0.18, 4, curve=-0.016, thick=2)
    scab(b, 0, int(a * 0.7), L * 0.45, L * 0.7, LOOT[1])
    rogue_fin(b, 2, L * 0.65, L - 1, a * 1.4)
    loot_patches(b)


def rg_marauder(b, a):
    """Corvette: an armored core behind two grappling prongs, a great cannon on each side and salvaged plates on deck."""
    L = rogue(b, b.L(a, 2.9), 3, lopsided=False)
    hulk(b, 0, 0, L * 0.1, L - 1, a, a * 0.75, p=5, nose=0.8)
    x = int(a * 0.5)
    block(b, x, x + 2, -1, 1, 0, L * 0.16, M_DARK)
    block(b, x - 1, x - 1, -1, 1, 0, 1, M_ACC)
    b.canopy(int(L * 0.24), max(4, int(L * 0.09)), max(1, int(a * 0.4)))
    off = int(a) + 3
    b.slots.append(Cannon(b, off, 0, L * 0.08, L * 0.56, (1, -1)))
    block(b, 0, off, -1, 1, L * 0.34, L * 0.48, M_SEC)
    info = kit.wing2(b, int(a) + 14, int(L * 0.62), 0.25, max(4, int(L * 0.14)), y0=2, thick=2)
    b.slots.append(kit.WingGuns(b, info, 4))
    scab(b, 0, int(a * 0.6), L * 0.42, L * 0.72, LOOT[1])
    scab(b, int(a * 0.3), int(a * 0.8), L * 0.5, L * 0.62, LOOT[0])
    rogue_fin(b, int(a * 0.5), L * 0.75, L - 1, a * 1.3)
    loot_patches(b)


def rg_warlord(b, a):
    """Flagship: two different wrecks welded together under a command block of stacked containers."""
    L = rogue(b, b.L(a, 3.3), 5)
    hulk(b, 0, 0, 0, L - 1, a, a * 0.75, p=5, nose=0.7)
    b.sides = LEFT                                                             # a captured oval cruiser
    egg(b, int(L * 0.22), int(L * 0.9), a * 0.95, a * 0.7, xc=int(a * 1.6), mark=LOOT[0])
    b.sides = R
    top = int(a * 0.75)
    for i, (x, z, mark) in enumerate(((0, 0.5, LOOT[1]), (-1, 0.5, M_SEC), (1, 0.52, LOOT[3]))):
        y = top + i * max(2, int(a * 0.35))
        block(b, x - int(a * 0.4), x + int(a * 0.4), y, y + max(2, int(a * 0.35)), L * z, L * (z + 0.14), mark)
    b.zcockpit = int(L * 0.53)
    b.slots.append(one_sided(SideGuns(b, [(L * 0.26 + 4 * i, (0, 2, -2)[i % 3]) for i in range(5)], LEFT), LEFT))
    rogue_wing(b, LEFT, int(a * 2.5) + 10, L * 0.76, 0.2, L * 0.08, 3, thick=2)
    off = int(a) + 4
    b.slots.append(Cannon(b, off, 0, -3, L * 0.34, R))
    block(b, 0, off, -1, 1, L * 0.16, L * 0.28, M_SEC)
    rogue_wing(b, R, int(a) + 15, L * 0.37, 0.1, L * 0.08, 4, thick=2, y0=2)
    rogue_wing(b, R, int(a) + 21, L * 0.66, 0.25, L * 0.08, 5, thick=2, y0=-2)
    b.slots.append(one_sided(SideGuns(b, [(6, 2), (10, -2)], LEFT), LEFT))
    scab(b, -int(a * 0.5), int(a * 0.8), L * 0.2, L * 0.38, LOOT[4])
    rogue_fin(b, int(a * 0.5), L * 0.78, L - 1, a * 1.6)
    rogue_fin(b, -int(a * 0.3), L * 0.85, L - 1, a * 0.9, M_ACC)
    rogue_fin(b, -int(a * 1.6), L * 0.66, L * 0.88, a * 0.8)
    loot_patches(b, 6)


# --- kingdom: armored warships -----------------------------------------------------------------------------------------
STEEL = paint_as(0x6C747E)


def armored(b, a, ratio, h=0.7, engines=2, band=5, prow=0.3):
    """A broad hull under overlapping armor plates, with a chisel prow and a crimson stripe edged in gold."""
    L = frame(b, b.L(a, ratio), engines, max(1, int(a * 0.8)))
    loft(b, [(0, a * 0.35, a * h * 0.35), (L * prow, a * 0.85, a * h * 0.85), (L * prow + 1, a, a * h),
             (L * 0.82, a, a * h), (L - 1, a * 0.8, a * h * 0.8)], p=3.2)
    plates(b, int(L * prow) + 1, int(L * 0.85), band)
    half = max(1, int(a * 0.3))
    for z in range(int(L * 0.1), int(L * 0.9)):
        for x in range(0, half + 1):
            y = b.top(x, z)
            if y is not None and b.ship.visuals[x, y, z] != STEEL:
                b.put(x, y, z, M_ACC if x == half and a > 4 else M_SEC, over=True)
    return L


def plates(b, z0, z1, band):
    """Armor in overlapping courses: each one stands a voxel proud and ends in a dark step."""
    shell = {}
    for (x, y, z) in b.cells:
        if z0 <= z <= z1 and x >= 0:
            shell[y, z] = max(shell.get((y, z), 0), x)
    for (y, z), x in shell.items():
        k = (z - z0) % band
        if k < band - 2:
            b.put(x + 1, y, z, STEEL if k == 0 else M_HULL)


def shoulder(b, span, z0, chord, guns, y0=0, droop=-0.3, sweep=0.35, thick=2):
    """A thick drooping shoulder plate with guns under its front edge."""
    info = kit.wing2(b, span, int(z0), sweep, max(3, int(chord)), y0=y0, dihedral=droop, thick=thick)
    b.slots.append(kit.WingGuns(b, info, guns))


def shield(b, x, half, z0, z1, ys, hull_y=0):
    """A long armor shield standing off the flank on struts, its front corners cut, its guns in the leading edge."""
    z0, z1, half = int(z0), int(z1), max(int(half), *(abs(y) for y in ys))
    for z in range(z0, z1 + 1):
        cut = max(0, 2 - (z - z0), (2 - (z1 - z)) )
        for y in range(-half + cut, half - cut + 1):
            b.put(x, y, z, M_ACC if z == z0 or abs(y) == half - cut and z % 4 == 0 else M_HULL)
            if abs(y) <= max(1, half // 3) and z0 + 2 < z < z1 - 1:
                b.put(x + 1, y, z, M_SEC)
            elif z0 + 1 < z < z1 and abs(y) < half - cut:
                b.put(x + 1, y, z, M_HULL)
    for zz in (z0 + 2, z0 + 3, z1 - 3, z1 - 2):
        block(b, 0, x, hull_y, hull_y + 1, zz, zz, M_DARK)
    for y in ys:
        b.slots.append(Muzzle(b, x, y, z0 - 3))


def superstructure(b, L, a, z0, z1, w, h):
    """A low sloped command deck; its windows face forward."""
    z0, z1 = int(L * z0), int(L * z1)
    base = b.top(0, (z0 + z1) // 2) or 0
    for k in range(1, max(2, int(round(a * h))) + 1):
        block(b, 0, max(1, int(a * w) - k // 2), base + k, base + k, z0 + k * 2, z1 - k // 2, M_HULL)
        block(b, 0, max(0, int(a * w) - k // 2 - 1), base + k, base + k, z0 + k * 2 - 1, z0 + k * 2 - 1, M_GLASS if k == 1 else M_SEC)


def keel(b, L, height, z0=0.5, down=False):
    b.fin(L * z0, L - 1, height, down=down)


def kg_knight(b, a):
    """Heavy fighter: a compact armored hull with broad drooping shoulders."""
    L = armored(b, a, 2.0, band=4)
    b.canopy(int(L * 0.36), max(3, int(L * 0.2)), max(1, int(a * 0.5)))
    shoulder(b, int(a) + 6, L * 0.45, L * 0.32, 2, y0=1)
    keel(b, L, a * 0.9, 0.62)


def kg_paladin(b, a):
    """Heavy fighter: two layers of shoulder plates, the upper one carrying most of the guns."""
    L = armored(b, a, 2.1, band=4)
    b.canopy(int(L * 0.34), max(3, int(L * 0.18)), max(1, int(a * 0.5)))
    shoulder(b, int(a) + 7, L * 0.5, L * 0.3, 2, y0=1, droop=-0.2)
    shoulder(b, int(a) + 4, L * 0.28, L * 0.18, 1, y0=-int(a * 0.3), droop=-0.3, thick=1)
    keel(b, L, a * 0.9, 0.62)


def kg_mace(b, a):
    """Bomber: a heavy-browed hull with one siege gun slung under each shoulder."""
    L = armored(b, a, 1.9, h=0.6, band=4, prow=0.2)
    b.canopy(int(L * 0.3), max(3, int(L * 0.18)), max(1, int(a * 0.4)))
    x = int(a) + 4
    b.wing(int(L * 0.42), int(L * 0.8), x + 1, 0.15, thick=2)
    b.slots.append(Cannon(b, x, -2, L * 0.12, L * 0.85, (1, -1)))
    keel(b, L, a * 0.8, 0.65)


def kg_flail(b, a):
    """Heavy bomber: siege guns close in and a second pair further out on a longer shoulder."""
    L = armored(b, a, 1.9, h=0.6, band=4, prow=0.2)
    b.canopy(int(L * 0.3), max(3, int(L * 0.18)), max(1, int(a * 0.4)))
    x = int(a) + 3
    b.wing(int(L * 0.42), int(L * 0.8), x + 5, 0.15, thick=2)
    b.slots.append(Cannon(b, x, -2, L * 0.08, L * 0.85, (1, -1)))
    b.slots.append(Cannon(b, x + 4, -1, L * 0.34, L * 0.85, (1, -1), bore=0))
    keel(b, L, a * 0.8, 0.65)


def kg_rook(b, a):
    """Gunship: an armored hull between two long gun shields."""
    L = armored(b, a, 2.4, h=0.7)
    b.canopy(int(L * 0.27), max(3, int(L * 0.1)), max(1, int(a * 0.4)))
    shield(b, int(a) + 3, max(4, a * 0.75), L * 0.34, L * 0.84, (0, 3, -3))
    superstructure(b, L, a, 0.45, 0.75, 0.5, 0.35)


def kg_bishop(b, a):
    """Heavy gunship: two staggered shields a side and a tall keel fin."""
    L = armored(b, a, 2.6, h=0.7)
    b.canopy(int(L * 0.25), max(3, int(L * 0.1)), max(1, int(a * 0.4)))
    shield(b, int(a) + 3, max(4, a * 0.6), L * 0.25, L * 0.52, (2, -2))
    shield(b, int(a) + 6, max(4, a * 0.75), L * 0.56, L * 0.88, (2, -2))
    superstructure(b, L, a, 0.42, 0.72, 0.5, 0.35)
    keel(b, L, a * 0.8, 0.74)


def kg_citadel(b, a):
    """Corvette: a long armored hull, shields fore and aft and a command deck."""
    L = armored(b, a, 3.1, h=0.65, engines=3, band=6)
    b.canopy(int(L * 0.22), max(3, int(L * 0.07)), max(1, int(a * 0.35)))
    shield(b, int(a) + 3, a * 0.6, L * 0.26, L * 0.5, (2, -2))
    shield(b, int(a) + 7, a * 0.75, L * 0.56, L * 0.88, (0, 3, -3))
    superstructure(b, L, a, 0.4, 0.7, 0.5, 0.45)
    keel(b, L, a * 0.8, 0.76)
    keel(b, L, a * 0.5, 0.7, down=True)


def kg_quarry(b, a):
    """Miner: an armored hull behind two heavy cutting jaws."""
    L = armored(b, a, 2.1, h=0.7, prow=0.2)
    b.canopy(int(L * 0.36), max(3, int(L * 0.14)), max(1, int(a * 0.4)))
    x, reach = int(a * 0.8), max(4, int(L * 0.25))
    block(b, x, x + 2, -1, 1, -reach, int(L * 0.4), M_DARK)
    block(b, x - 1, x + 2, -2, 2, int(L * 0.18), int(L * 0.5), M_HULL)
    for z in range(-reach, 0, 2):                                              # the teeth, facing inwards
        block(b, x - 1, x - 1, 0, 0, z, z, M_ACC)
    b.slots.append(SideGuns(b, [(L * 0.3, 0)]))
    shoulder(b, int(a) + 4, L * 0.55, L * 0.3, 0, y0=1)
    keel(b, L, a * 0.6, 0.65)


def kg_monarch(b, a):
    """Flagship: the heaviest armor in space: three courses of gun shields stepping out towards the stern."""
    L = armored(b, a, 3.3, h=0.6, engines=5, band=7, prow=0.24)
    b.canopy(int(L * 0.18), max(4, int(L * 0.05)), max(2, int(a * 0.3)))
    shield(b, int(a) + 3, a * 0.55, L * 0.2, L * 0.4, (0, 3, -3))
    shield(b, int(a) + 6, a * 0.65, L * 0.44, L * 0.64, (0, 3, -3))
    shield(b, int(a) + 9, a * 0.75, L * 0.68, L * 0.92, (-4, -1, 2, 5))
    superstructure(b, L, a, 0.36, 0.74, 0.55, 0.3)
    superstructure(b, L, a, 0.5, 0.7, 0.3, 0.25)
    keel(b, L, a * 0.7, 0.82)
    keel(b, L, a * 0.5, 0.75, down=True)


# --- trade federation: a cab and its containers -----------------------------------------------------------------------------
BOXES = (M_SEC, M_HULL, M_ACC, M_HULL)


def truck(b, L, head, a, h=0.9, engines=2, beam=0.35, beam_mark=M_DARK):
    """A blunt cab with a wide windscreen, a bare spine behind it and an engine block at the end."""
    frame(b, L, engines, max(1, int(a * 0.8)))
    w, hh = int(a), max(1, int(a * h))
    block(b, 0, max(1, w - 1), -hh, max(0, hh - 2), 0, 1)
    block(b, 0, w, -hh, hh, 2, head)
    block(b, 0, max(1, w - 1), hh - 1, hh - 1, 1, 1, M_GLASS)                  # windscreen
    for x in range(0, w + 1):
        b.put(x, hh - 1, 2, M_GLASS, over=True)
    block(b, w, w, -hh, -hh, 2, head, M_SEC)                                    # skirting
    s = max(1, int(a * beam))
    block(b, 0, s, -s, s, head, L - 1, beam_mark)
    tail_length = max(2, int(a * 0.8))
    block(b, 0, w, -max(1, hh - 1), max(1, hh - 1), L - tail_length, L - 1)
    b.zcockpit = max(3, head // 2)
    return s, hh, L - tail_length - 2


def box(b, x0, y0, z0, w, h, length, mark):
    """One shipping container with ribbed sides and dark corner posts."""
    x1, y1, z1 = x0 + w - 1, y0 + h - 1, z0 + length - 1
    for z in range(z0, z1 + 1):
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                post = z in (z0, z1) and x in (x0, x1) and y in (y0, y1)
                b.put(x, y, z, M_DARK if post else mark)


def stack(b, a, z0, z1, rows, high, s, wide=1, w=None):
    """Containers in `rows` rows along the spine, `wide` a side and `high` layers, in changing colors."""
    gap = 1
    length = max(3, (z1 - z0 + 1 - gap * (rows - 1)) // rows)
    w = w or max(3, int(a))
    h = max(3, int(a))
    for r in range(rows):
        z = z0 + r * (length + gap)
        for i in range(wide):
            for k in range(high):
                y = (k * (h + (1 if high > 1 else 0)) - (h // 2 if high == 1 else h))
                box(b, s + 1 + i * w, y, z, w, h, length, BOXES[(r + 2 * k + i) % len(BOXES)])
                if i == 0:                                                     # lashings, so no stack hangs free
                    for zz in (z + 1, z + length - 2):
                        block(b, 0, s + 1, min(y + 1, 0), max(y + 1, 0), zz, zz, M_DARK)
        if high > 1:
            for zz in (z + 1, z + length - 2):
                block(b, s + 1, s + w, 0, 0, zz, zz, M_DARK)
    return s + wide * w


def tf_runner(b, a):
    """Courier fighter: a little cab with a container under each arm."""
    L = b.L(a, 2.2)
    s, hh, z1 = truck(b, L, int(L * 0.42), a, engines=1)
    edge = stack(b, a, int(L * 0.46), z1, 1, 1, s)
    b.wing(int(L * 0.55), int(L * 0.72), edge + 3, 0.35, yoff=s + 1)
    for x in (int(a),):                                                        # twin tail fins
        b.fin(L - 4, L - 1, a + 1, x=x)
    b.slots.append(SideGuns(b, [(L * 0.34, 0)]))


def tf_parcel(b, a):
    """Small van: the cab and one big container on its back."""
    L = b.L(a, 2.3)
    s, hh, z1 = truck(b, L, int(L * 0.36), a, engines=1)
    z0 = int(L * 0.36) + 2
    w = int(a) + 1
    block(b, 0, w, -hh, hh + 1, z0, z1 + 1, M_SEC)
    for x in (w,):
        for y in (-hh, hh + 1):
            for z in (z0, z1 + 1):
                b.put(x, y, z, M_DARK, over=True)
    for z in range(z0 + 2, z1, 3):
        block(b, 0, w, hh + 2, hh + 2, z, z, M_ACC)


def tf_crate(b, a):
    """Delivery truck: two rows of single containers."""
    L = b.L(a, 2.9)
    s, hh, z1 = truck(b, L, int(L * 0.27), a)
    stack(b, a, int(L * 0.27) + 2, z1, 2, 1, s)
    b.slots.append(SideGuns(b, [(L * 0.16, 0)]))


def tf_van(b, a):
    """Express truck: two rows, stacked two high."""
    L = b.L(a, 3.0)
    s, hh, z1 = truck(b, L, int(L * 0.27), a)
    stack(b, a, int(L * 0.27) + 2, z1, 2, 2, s)
    b.slots.append(SideGuns(b, [(L * 0.16, 0)]))


def tf_hauler(b, a):
    """Container ship: three rows, two high."""
    L = b.L(a, 3.6)
    s, hh, z1 = truck(b, L, int(L * 0.2), a, engines=3)
    stack(b, a, int(L * 0.2) + 2, z1, 3, 2, s)
    b.slots.append(SideGuns(b, [(L * 0.1, 0)]))
    mast(b, hh, int(L * 0.14), int(a * 0.8))


def tf_barge(b, a):
    """Bulk carrier: four rows, two high and two abreast."""
    L = b.L(a, 4.2)
    s, hh, z1 = truck(b, L, int(L * 0.18), a, engines=3)
    stack(b, a, int(L * 0.18) + 2, z1, 4, 2, s, wide=2)
    b.slots.append(SideGuns(b, [(L * 0.06, 0), (L * 0.06 + 4, 0)]))
    mast(b, hh, int(L * 0.12), int(a * 0.8))


def mast(b, hh, z, height):
    """A signal mast with a lit crossbar."""
    block(b, 0, 0, hh + 1, hh + max(2, height), z, z, M_DARK)
    block(b, 0, 2, hh + max(2, height), hh + max(2, height), z, z, M_ACC)


def tf_rigger(b, a):
    """Miner: a truck with a gantry crane over its ore boxes and a cutting frame ahead."""
    L = b.L(a, 2.7)
    s, hh, z1 = truck(b, L, int(L * 0.34), a)
    edge = stack(b, a, int(L * 0.34) + 3, z1, 1, 1, s)
    za, zb = int(L * 0.34) + 4, z1 - 1
    for z in (za, zb):                                                         # the gantry
        block(b, edge, edge, 0, hh + 3, z, z, M_ACC)
        block(b, 0, edge, hh + 3, hh + 3, z, z, M_ACC)
    block(b, 0, 0, hh + 3, hh + 3, za, zb, M_ACC)
    block(b, 0, 0, hh, hh + 3, L - 2, L - 2, M_ACC)
    block(b, 0, 0, hh + 3, hh + 3, zb, L - 2, M_ACC)
    reach = max(4, int(L * 0.22))
    block(b, int(a), int(a) + 1, 0, 1, -reach, int(L * 0.3), M_DARK)
    block(b, int(a) - 1, int(a) + 2, -1, 2, -reach - 1, -reach, M_ACC)
    b.slots.append(SideGuns(b, [(L * 0.2, -2)]))


def gun_boxes(b, a, L, spots, w, h):
    """Containers bolted to the flank whose front door is a gun."""
    for z, length, x0, y0, mark in spots:
        box(b, x0, y0, int(z), w, h, int(length), mark)
        block(b, 0, x0, y0 + h // 2, y0 + h // 2, int(z) + 1, int(z) + 2, M_DARK)


def tf_escort(b, a):
    """Gunship: an armored truck whose containers open into gun ports."""
    L = b.L(a, 2.6)
    s, hh, z1 = truck(b, L, int(L * 0.36), a, beam=0.7, beam_mark=M_HULL)
    w = max(3, int(a * 0.9))
    first = int(L * 0.36) + 2
    length = max(4, (z1 - first) // 2)
    gun_boxes(b, a, L, [(first, length, s + 1, -w // 2, M_SEC), (first + length + 1, length, s + 2, -w // 2, M_ACC)], w, w)
    block(b, 0, int(a * 0.5), s, hh + 1, L * 0.45, L * 0.75, M_SEC)
    b.slots.append(SideGuns(b, [(first - 3, 0), (first + length - 2, 2), (L * 0.08, -1)]))
    mast(b, hh, int(L * 0.25), int(a * 0.8))


def tf_marshal(b, a):
    """Corvette: a convoy leader: a long armored cab, gun containers in three rows and a radar mast."""
    L = b.L(a, 3.1)
    s, hh, z1 = truck(b, L, int(L * 0.3), a, engines=3, beam=0.75, beam_mark=M_HULL)
    first, w = int(L * 0.3) + 2, max(3, int(a * 0.85))
    length = max(5, (z1 - first - 2) // 3)
    gun_boxes(b, a, L, [(first + i * (length + 1), length, s + 1 + i, -w // 2 - 1, BOXES[i]) for i in range(3)], w, w + 2)
    block(b, 0, int(a * 0.6), hh - 1, hh + int(a * 0.5), L * 0.4, L * 0.72, M_HULL)
    block(b, 0, int(a * 0.6), hh + int(a * 0.5), hh + int(a * 0.5), L * 0.42, L * 0.7, M_SEC)
    spots = [(first + i * (length + 1) - 2, y) for i, y in ((0, 2), (1, -1), (2, 3))]
    b.slots.append(SideGuns(b, spots + [(4, 0), (4, -3)]))
    mast(b, hh, int(L * 0.2), int(a))


RECIPES = {name: fn for name, fn in list(globals().items())
           if callable(fn) and name[:3] in ("fd_", "un_", "sy_", "rg_", "kg_", "tf_")
           and name not in ("fd_hull", "fd_bridge", "un_hull", "un_wing", "un_tanks", "sy_fins")}
