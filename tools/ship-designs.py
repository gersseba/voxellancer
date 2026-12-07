#!/usr/bin/env python3
"""Generate original ship proposals and render voxel-model comparison PNGs.

Uses only Python's standard library. Old models supply counts and module
inventory, never geometry. Proposals remain separate from active ship assets.

Internally a voxel is a legacy code: hull voxels are their RGB, module voxels
are ``prefix << 8 | group``. Visual colors are tracked separately. Typed CSVs
(header ``w,h,d,typed``) store ``#TGRRGGBB``: type nibble, group nibble and the
visual RGB; type ids and functional colors come from data/voxels.ini.
"""

import argparse
import collections
import configparser
import math
import pathlib
import struct
import zlib


ROOT = pathlib.Path(__file__).resolve().parents[1]


def ship_csv(name):
    """Path of a ship's voxel model: the compact .vxl if present, else the CSV."""
    folder = ROOT / "data/worldobjects/ships" / name
    return folder / f"{name}.vxl" if (folder / f"{name}.vxl").exists() else folder / f"{name}.csv"


def ship_ini(name):
    return ROOT / "data/worldobjects/ships" / name / f"{name}.ini"
DESIGNS = {
    "lumen": ("normandy", (35, 13, 55), "LUMEN / SURVEY CRUISER"),
    "bastion": ("bc304", (43, 23, 65), "BASTION / ARMORED CRUISER"),
    "kestrel": ("f301", (9, 5, 13), "KESTREL / LIGHT FIGHTER"),
    "mistral": ("f302", (15, 7, 19), "MISTRAL / STRIKE FIGHTER"),
}


def voxel_roles():
    config = configparser.ConfigParser()
    config.read(ROOT / "data/voxels.ini")
    roles = {int(section["prefix"], 16): (int(section["type"], 16), int(section["color"], 16))
             for name, section in config.items() if "prefix" in section}
    return roles, int(config["default"]["color"], 16)


ROLES, HULL_COLOR = voxel_roles()
ROLE_PREFIXES = set(ROLES)
TYPE_PREFIXES = {kind: prefix for prefix, (kind, _) in ROLES.items()}
GROUPED_PREFIXES = {0x000D, 0x000E}  # hardpoint and engine-slot groups are meaningful
DIRECTIONS = ((1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0, 0, 1), (0, 0, -1))


VXL_MAGIC = b"VXL1"


def _put_varint(out, value):
    while value >= 128:
        out.append(value & 127 | 128)
        value >>= 7
    out.append(value)


def encode_vxl(csv_lines):
    """Pack CSV lines (as written by write_cluster) into the .vxl run-length format.

    Layout: magic "VXL1", u16 width/height/depth, u8 typed, varint palette size,
    u32 palette codes, then (varint palette index, varint run length) pairs over
    all cells in CSV order (top layer first, then z, then x). Code 0 is empty.
    """
    header = csv_lines[0].strip().split(",")
    width, height, depth = map(int, header[:3])
    typed = header[3:] == ["typed"]
    codes = []
    line = 1
    for _ in range(height):
        for _ in range(depth):
            codes += [int(t[1:9], 16) if typed else int(t[1:7], 16) for t in csv_lines[line].split(",")]
            line += 1
        line += 1
    palette = {0: 0}
    for code in codes:
        palette.setdefault(code, len(palette))
    out = bytearray(VXL_MAGIC + struct.pack("<HHHB", width, height, depth, typed))
    _put_varint(out, len(palette))
    for code in palette:
        out += struct.pack("<I", code)
    start = 0
    for end in range(1, len(codes) + 1):
        if end == len(codes) or codes[end] != codes[start]:
            _put_varint(out, palette[codes[start]])
            _put_varint(out, end - start)
            start = end
    return bytes(out)


def decode_vxl(data):
    if data[:4] != VXL_MAGIC:
        raise ValueError("not a .vxl file")
    width, height, depth, typed = struct.unpack_from("<HHHB", data, 4)
    pos = 11

    def varint():
        nonlocal pos
        value = shift = 0
        while True:
            byte = data[pos]
            pos += 1
            value |= (byte & 127) << shift
            if byte < 128:
                return value
            shift += 7

    palette = []
    for _ in range(varint()):
        palette.append(struct.unpack_from("<I", data, pos)[0])
        pos += 4
    codes = []
    while len(codes) < width * height * depth:
        index = varint()
        codes += [palette[index]] * varint()
    fmt = "#{:08X}" if typed else "#{:06X}00"
    tokens = [fmt.format(c) for c in codes]
    lines = [f"{width},{height},{depth}" + (",typed" if typed else "")]
    cell = 0
    for _ in range(height):
        for _ in range(depth):
            lines.append(",".join(tokens[cell:cell + width]))
            cell += width
        lines.append("")
    return lines


def cluster_lines(path):
    if path.suffix == ".vxl":
        return decode_vxl(path.read_bytes())
    return path.read_text().splitlines()


def read_cluster(path, with_visuals=False):
    """Return dimensions and legacy-coded voxels, plus visual colors on request."""
    lines = cluster_lines(path)
    header = lines[0].strip().split(",")
    dimensions = tuple(map(int, header[:3]))
    typed = header[3:] == ["typed"]
    if header[3:] and not typed:
        raise ValueError(f"{path}: unknown cluster format {header[3:]}")
    width, height, depth = dimensions
    voxels, visuals = {}, {}
    line = 1
    for y in reversed(range(height)):
        for z in range(depth):
            row = lines[line].split(",")
            if len(row) != width:
                raise ValueError(f"{path}: invalid row width")
            for x, token in enumerate(row):
                if typed:
                    code = int(token[1:9], 16)
                    if not code:
                        continue
                    kind, group, rgb = code >> 28, (code >> 24) & 15, code & 0xFFFFFF
                    if kind and kind not in TYPE_PREFIXES:
                        raise ValueError(f"{path}: unknown voxel type {kind}")
                    # Keep visual-only hull colors from aliasing a module code.
                    hull = rgb if rgb >> 8 not in ROLE_PREFIXES else 0x010101
                    voxels[x, y, z] = TYPE_PREFIXES[kind] << 8 | group if kind else hull
                    visuals[x, y, z] = rgb
                else:
                    color = int(token[1:7], 16)
                    if color:
                        voxels[x, y, z] = color
                        visuals[x, y, z] = ROLES[color >> 8][1] if color >> 8 in ROLES else color
            line += 1
        line += 1
    return (dimensions, voxels, visuals) if with_visuals else (dimensions, voxels)


def typed_token(code, visual=None):
    prefix = code >> 8
    if prefix not in ROLES:
        return f"#00{code if visual is None else visual:06X}"
    kind, functional = ROLES[prefix]
    group = code & 255
    if group > 15:
        if prefix in GROUPED_PREFIXES:
            raise ValueError(f"group {group} does not fit a typed CSV")
        group = 0
    return f"#{kind:X}{group:X}{functional if visual is None else visual:06X}"


def write_cluster(path, dimensions, voxels, visuals=None):
    """Write a typed CSV, or a .vxl by extension. Without visuals, modules keep their functional colors."""
    width, height, depth = dimensions
    visuals = visuals or {}
    lines = [f"{width},{height},{depth},typed"]
    for y in reversed(range(height)):
        for z in range(depth):
            lines.append(",".join(typed_token(voxels[x, y, z], visuals.get((x, y, z)))
                                  if (x, y, z) in voxels else "#00000000"
                                  for x in range(width)))
        lines.append("")
    if path.suffix == ".vxl":
        path.write_bytes(encode_vxl(lines))
    else:
        path.write_text("\n".join(lines) + "\n")


def neighbors(cell):
    return [tuple(a + b for a, b in zip(cell, direction)) for direction in DIRECTIONS]


def module_counts(voxels):
    """Count modules by role, and by group only where groups are meaningful."""
    return collections.Counter(
        color if color >> 8 in GROUPED_PREFIXES else color & ~255
        for color in voxels.values() if color >> 8 in ROLE_PREFIXES)


def shape_score(name, x, y, z):
    """Independent normalized constructive solids; smaller scores are interior."""
    if name == "lumen":
        # Broad faceted kite, tapering at both ends; recessed stern and dorsal spine.
        width = 2.5 + 13 * max(0, 1 - abs(z - 24) / 27)
        height = 2 + 2.4 * max(0, 1 - abs(z - 29) / 30)
        hull = (abs(x) / width) ** 1.25 + (abs(y) / height) ** 1.6
        ridge = max(abs(x) / 2.5, abs(y - 2) / 3.5, abs(z - 27) / 17)
        return min(max(hull, abs(z - 27) / 26), ridge)
    if name == "bastion":
        # Forked bow, hexagonal armored section, raised aft command block.
        width = 6 + 12 * min(1, max(0, (z + 2) / 24))
        height = 3 + 4 * min(1, max(0, z / 24))
        hull = max(abs(x) / width, abs(y) / height,
                   abs(x) / width * 0.6 + abs(y) / height * 0.65, abs(z - 32) / 30)
        if z < 20 and abs(x) < 3.5:
            hull = max(hull, 1.8)
        tower = max(abs(x) / 7, abs(y - 6) / 3, abs(z - 43) / 10)
        return min(hull, tower)
    if name == "kestrel":
        # Compact dorsal canopy on a narrow dart, with small aft stabilizers.
        body = max(abs(x) / 1.1, abs(y) / 1.7, abs(z - 6) / 5.5)
        canopy = max(abs(x) / 0.8, abs(y - 1) / 1.3, abs(z - 4.5) / 2.5)
        fins = max(abs(x) / 3.2, abs(y) / 0.4, abs(z - 8) / 1.4)
        return min(body, canopy, fins)
    if name == "mistral":
        # Blunt delta-wing strike craft; rear engine bar, raised central canopy.
        width = 0.8 + max(0, min(5.8, (z - 2) * 0.5))
        wing = max(abs(x) / width, abs(y) / 0.5, abs(z - 8.5) / 7.5)
        body = max(abs(x) / 1.6, abs(y) / 2.0, abs(z - 8) / 7)
        canopy = max(abs(x) / 1.1, abs(y - 1) / 1.5, abs(z - 6) / 3)
        return min(wing, body, canopy)
    raise ValueError(f"Unknown proposal: {name}")


def weapon_directions(definition):
    config = configparser.ConfigParser()
    if not config.read(ship_ini(definition)):
        raise ValueError(f"Missing ship definition: {definition}")
    return {
        int(section[len("hardpointGroup"):]): tuple(
            float(value) for value in config.get(section, "direction").split(","))
        for section in config.sections() if section.startswith("hardpointGroup")
    }


def clear_ray(cell, direction, occupied, extent):
    length = math.sqrt(sum(component * component for component in direction))
    if not length:
        raise ValueError("Weapon direction cannot be zero")
    for step in range(1, extent * 8 + 1):
        point = tuple(math.floor(cell[i] + direction[i] / length * step / 4 + 0.5)
                      for i in range(3))
        if point != cell and point in occupied:
            return False
    return True


def row_bounds(occupied):
    rows = collections.defaultdict(list)
    for x, _, z in occupied:
        rows[z].append(x)
    return {z: (min(xs), max(xs)) for z, xs in rows.items()}


def edge_mount(cell, occupied, rows):
    x, y, z = cell
    low, high = rows[z]
    return (x, y + 1, z) not in occupied and min(x - low, high - x) <= 1


def assign_modules(voxels, counts, directions):
    """Assign one exclusive role per cell, keeping generators in a surface cluster."""
    occupied = set(voxels)
    available = set(voxels)
    center = tuple(sum(c[i] for c in occupied) / len(occupied) for i in range(3))
    extent = max(max(c[i] for c in occupied) - min(c[i] for c in occupied)
                 for i in range(3)) + 2
    mirror_x = min(c[0] for c in occupied) + max(c[0] for c in occupied)
    rows = row_bounds(occupied)

    def distance(cell):
        return sum((cell[i] - center[i]) ** 2 for i in range(3))

    def place(color, count, score, eligible=None):
        candidates = available if eligible is None else available & eligible
        chosen = sorted(candidates, key=lambda c: (score(c), c))[:count]
        if len(chosen) != count:
            raise ValueError("Not enough distinct module positions")
        for cell in chosen:
            voxels[cell] = color
            available.remove(cell)

    surface = {c for c in occupied if any(n not in occupied for n in neighbors(c))}
    generator_colors = {color: count for color, count in counts.items() if color >> 8 == 0x000B}
    generator_count = sum(generator_colors.values())
    cluster = None
    for seed in sorted(surface, key=lambda c: (abs(c[2] - center[2]), -c[1], distance(c), c)):
        seen = {seed}
        queue = collections.deque([seed])
        while queue and len(seen) < generator_count:
            for n in neighbors(queue.popleft()):
                if n in surface and n not in seen:
                    seen.add(n)
                    queue.append(n)
                    if len(seen) == generator_count:
                        break
        if len(seen) == generator_count:
            cluster = seen
            break
    if generator_count and cluster is None:
        raise ValueError("No connected exposed generator cluster")
    for color, count in generator_colors.items():
        place(color, count, distance, cluster)
    for color, count in sorted(counts.items(), key=lambda item: (
            {0x0010: 0, 0xC00C: 1, 0x000C: 2, 0x000D: 3, 0x000E: 4}.get(item[0] >> 8, 5),
            item[0])):
        prefix = color >> 8
        if prefix == 0x000B:
            continue
        if prefix == 0xC00C:
            score = distance
        elif prefix == 0x000C:
            score = lambda c: abs(c[0] - center[0]) * 2 - c[1] * 2 + c[2] * 0.1
        elif prefix == 0x000D:
            group = color & 255
            direction = directions[group]
            candidates = [c for c in available if edge_mount(c, occupied, rows)
                          and clear_ray((c[0], c[1] + 1, c[2]), direction, occupied, extent)
                          and clear_ray((c[0], c[1] + 1, c[2]), (0, 0, -1), occupied, extent)]
            for _ in range(count):
                placed = [c for c, value in voxels.items() if value >> 8 == 0x000D]
                candidates = [c for c in candidates if c in available and all(
                    sum((c[i] - p[i]) ** 2 for i in range(3)) >= 9 for p in placed)]
                def unobstructed(candidate):
                    raised = [(p[0], p[1] + 1, p[2]) for p in placed + [candidate]]
                    geometry = occupied | set(raised)
                    groups = [voxels[p] & 255 for p in placed] + [group]
                    return all(
                        clear_ray(p, directions[g], geometry, extent)
                        and clear_ray(p, (0, 0, -1), geometry, extent)
                        for p, g in zip(raised, groups))
                candidates = [c for c in candidates if unobstructed(c)]
                if not candidates:
                    raise ValueError(f"No clear, separated edge mount for weapon group {group}")
                left = sum(c[0] < center[0] for c in placed)
                right = sum(c[0] > center[0] for c in placed)
                side = -1 if direction[0] < 0 else 1 if direction[0] > 0 else (
                    -1 if left <= right else 1)
                compatible = [
                    p for p in placed
                    if (voxels[p] == color or
                        directions[voxels[p] & 255][0] == -direction[0])
                    and (mirror_x - p[0], p[1], p[2]) not in placed
                ]
                mirrors = {(mirror_x - p[0], p[1], p[2]) for p in compatible}
                chosen = min(candidates, key=lambda c: (
                    0 if (c[0] - center[0]) * side > 0 else 1,
                    0 if c in mirrors else 1,
                    -min((sum((c[i] - p[i]) ** 2 for i in range(3))
                          for p in placed), default=0),
                    -abs(c[0] - center[0]), -c[1], c[2], c))
                voxels[chosen] = color
                available.remove(chosen)
            continue
        elif prefix == 0x000E:
            score = lambda c: -c[2] * 5 + abs(c[1] - center[1]) + abs(c[0] - center[0]) * 0.1
        else:
            score = distance
        place(color, count, score, surface if prefix in (0x000C, 0x000D, 0x000E) else None)


def make_design(name, dimensions, reference_count, counts, directions):
    width, height, depth = dimensions
    candidates = []
    for z in range(depth):
        for y in range(height):
            for x in range(width):
                score = shape_score(name, x - (width - 1) / 2, y - (height - 1) / 2, z)
                candidates.append((score, (x, y, z)))
    pairs = []
    for score, (x, y, z) in candidates:
        reflected = width - 1 - x
        if x <= reflected:
            pair = [(x, y, z)] if x == reflected else [(x, y, z), (reflected, y, z)]
            pairs.append((score, pair))
    cells = []
    for _, pair in sorted(pairs):
        if len(cells) + len(pair) <= reference_count:
            cells.extend(pair)
        if len(cells) == reference_count:
            break
    if len(cells) != reference_count:
        raise ValueError(f"{name}: unable to construct a symmetric hull")
    voxels = {}
    for x, y, z in cells:
        if name in ("lumen", "kestrel"):
            color = 0xCCD4DA if y >= height // 2 else 0x667782
            if name == "lumen":
                if y >= height // 2 and (z // 7) % 2:
                    color = 0xB6C4CE
                if abs(x - (width - 1) / 2) > 7 and height // 2 <= y < height // 2 + 2:
                    color = 0x304650
            if abs(x - (width - 1) / 2) < 1 and z > depth * 0.65:
                color = 0x329B9A
        else:
            color = 0x8E9AA4 if y >= height // 2 else 0x465561
            if name == "bastion":
                if y >= height // 2 and (z // 8) % 2:
                    color = 0x778994
                if abs(x - (width - 1) / 2) > 9 and abs(y - height // 2) < 2:
                    color = 0x253742
                if abs(x - (width - 1) / 2) < 3 and z > 38:
                    color = 0xC3934F
            if (x < 3 or x >= width - 3) and z > depth * 0.55:
                color = 0xC3934F
        voxels[x, y, z] = color
    assign_modules(voxels, counts, directions)
    raise_mounts(voxels, dimensions)
    return voxels


def connected(voxels):
    if not voxels:
        return False
    pending = [next(iter(voxels))]
    seen = set(pending)
    while pending:
        for n in neighbors(pending.pop()):
            if n in voxels and n not in seen:
                seen.add(n)
                pending.append(n)
    return len(seen) == len(voxels)


def raise_mounts(voxels, dimensions):
    """Build one-voxel-high mounts, reclaiming only nonstructural hull cells."""
    mounts = [c for c, color in voxels.items() if color >> 8 == 0x000D]
    if not mounts:
        return
    supports = set(mounts)
    for cell in mounts:
        raised = (cell[0], cell[1] + 1, cell[2])
        if raised in voxels or raised[1] >= dimensions[1]:
            raise ValueError(f"Cannot raise mount {cell} by one voxel")
        voxels[raised] = voxels[cell]
        voxels[cell] = 0x667782
    center = tuple(sum(c[i] for c in voxels) / len(voxels) for i in range(3))
    candidates = sorted(
        (c for c, color in voxels.items() if color >> 8 not in ROLE_PREFIXES
         and c not in supports),
        key=lambda c: (-sum((c[i] - center[i]) ** 2 for i in range(3)), c))
    remaining = len(mounts)
    for cell in candidates:
        if all(n in voxels for n in neighbors(cell)):
            continue
        color = voxels.pop(cell)
        if connected(voxels):
            remaining -= 1
            if not remaining:
                return
        else:
            voxels[cell] = color
    if remaining:
        raise ValueError("Cannot reclaim hull cells without disconnecting the ship")


def check_layout(name, voxels, directions):
    occupied = set(voxels)
    bounds = [(min(c[i] for c in occupied), max(c[i] for c in occupied))
              for i in range(3)]
    extent = max(high - low for low, high in bounds) + 2
    rows = row_bounds(occupied)
    weapons = [c for c, color in voxels.items() if color >> 8 == 0x000D]
    for cell in weapons:
        group = voxels[cell] & 255
        if not edge_mount(cell, occupied, rows):
            raise ValueError(f"{name}: weapon {cell} is not on an exposed edge")
        if not clear_ray(cell, directions[group], occupied, extent):
            raise ValueError(f"{name}: weapon {cell} has a blocked default firing direction")
        if not clear_ray(cell, (0, 0, -1), occupied, extent):
            raise ValueError(f"{name}: weapon {cell} has a blocked path toward the nose")
    for index, cell in enumerate(weapons):
        if any(sum((cell[i] - other[i]) ** 2 for i in range(3)) < 9
               for other in weapons[index + 1:]):
            raise ValueError(f"{name}: weapons are less than three voxels apart")
    for cell, color in voxels.items():
        if color >> 8 in (0x000B, 0x0010):
            for axis in (0, 2):
                low, high = bounds[axis]
                if abs(cell[axis] - (low + high) / 2) > max(2, (high - low) / 4):
                    raise ValueError(f"{name}: generator {cell} is outside the central hull")
    if name in ("kestrel", "mistral") and bounds[1][1] - bounds[1][0] + 1 < 4:
        raise ValueError(f"{name}: fighter hull is less than four voxels deep")


def generate():
    for name, (old, dimensions, _) in DESIGNS.items():
        _, reference = read_cluster(ship_csv(old))
        voxels = make_design(name, dimensions, len(reference), module_counts(reference),
                             weapon_directions(old))
        if not connected(voxels):
            raise ValueError(f"{name}: disconnected hull")
        check_layout(name, voxels, weapon_directions(old))
        ship_csv(name).parent.mkdir(parents=True, exist_ok=True)
        write_cluster(ship_csv(name), dimensions, voxels)
        config = configparser.ConfigParser()
        config.optionxform = str
        config.read(ship_ini(old))
        config["general"]["voxelcluster"] = f"{name}.csv"
        config["general"]["contactName"] = name.upper()
        with (ship_ini(name)).open("w") as stream:
            config.write(stream, space_around_delimiters=False)
        print(f"{old} -> {name}: {len(voxels)} voxels; {sum(module_counts(voxels).values())} module voxels")


def functional_colors(voxels):
    """One distinct color per voxel type, independent of the visual mapping."""
    return {cell: ROLES[color >> 8][1] if color >> 8 in ROLES else HULL_COLOR
            for cell, color in voxels.items()}


def write_png(path, width, height, pixels):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    rows = b"".join(b"\0" + bytes(pixels[y * width * 3:(y + 1) * width * 3]) for y in range(height))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" +
                     chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
                     chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def render(voxels, width=800, height=600, view="three-quarter", zoom=None):
    """Orthographic exposed-face render, depth sorted, without launching a window."""
    pixels = bytearray(bytes((13, 21, 31)) * width * height)
    faces = []
    if view == "top":
        right, up, towards = (1, 0, 0), (0, 0, -1), (0, 1, 0)
    else:
        # View from above, front and starboard; +depth means closer.
        towards = (0.5196152, 0.5, -0.6928203)
        right = (0.80, 0, 0.60)
        up = (-0.30, 0.8660254, 0.40)

    def dot(a, b):
        return sum(x * y for x, y in zip(a, b))

    corners = []
    for cell in voxels:
        for dx in (-0.5, 0.5):
            for dy in (-0.5, 0.5):
                for dz in (-0.5, 0.5):
                    p = (cell[0] + dx, cell[1] + dy, cell[2] + dz)
                    corners.append((dot(p, right), dot(p, up)))
    min_x, max_x = min(p[0] for p in corners), max(p[0] for p in corners)
    min_y, max_y = min(p[1] for p in corners), max(p[1] for p in corners)
    scale = zoom if zoom is not None else min((width - 100) / (max_x - min_x),
                                             (height - 100) / (max_y - min_y))
    center_x, center_y = (min_x + max_x) / 2, (min_y + max_y) / 2
    for cell, raw_color in voxels.items():
        color = raw_color
        for axis, side in ((0, -1), (0, 1), (1, -1), (1, 1), (2, -1), (2, 1)):
            n = [0, 0, 0]
            n[axis] = side
            if dot(n, towards) <= 0 or tuple(a + b for a, b in zip(cell, n)) in voxels:
                continue
            other = [i for i in range(3) if i != axis]
            vertices = []
            for a, b in ((-0.5, -0.5), (0.5, -0.5), (0.5, 0.5), (-0.5, 0.5)):
                p = list(cell)
                p[axis] += side * 0.5
                p[other[0]] += a
                p[other[1]] += b
                vertices.append(((dot(p, right) - center_x) * scale + width / 2,
                                 height / 2 - (dot(p, up) - center_y) * scale))
            intensity = {0: 0.65, 1: 1.0, 2: 0.80}[axis]
            rgb = tuple(int(((color >> shift) & 255) * intensity) for shift in (16, 8, 0))
            center = tuple(cell[i] + n[i] * 0.5 for i in range(3))
            faces.append((dot(center, towards), vertices, rgb))
    for _, polygon, rgb in sorted(faces):
        low = max(0, math.ceil(min(p[1] for p in polygon) - 0.5))
        high = min(height - 1, math.ceil(max(p[1] for p in polygon) - 0.5) - 1)
        for y in range(low, high + 1):
            crossings = []
            for a, b in zip(polygon, polygon[1:] + polygon[:1]):
                if min(a[1], b[1]) <= y + 0.5 < max(a[1], b[1]):
                    crossings.append(a[0] + (y + 0.5 - a[1]) * (b[0] - a[0]) / (b[1] - a[1]))
            if len(crossings) >= 2:
                left = max(0, math.ceil(min(crossings) - 0.5))
                right_edge = min(width - 1, math.ceil(max(crossings) - 0.5) - 1)
                if left <= right_edge:
                    start = (y * width + left) * 3
                    pixels[start:start + (right_edge - left + 1) * 3] = bytes(rgb) * (right_edge - left + 1)
    return pixels


def compose(rows, width=800, height=600, gap=8):
    """Tile equally sized RGB panels; rows is a list of lists of pixel buffers."""
    separator = bytes((46, 65, 81))
    columns = max(len(row) for row in rows)
    total_width = columns * width + (columns - 1) * gap
    image = bytearray()
    for index, row in enumerate(rows):
        if index:
            image.extend(separator * total_width * gap)
        for y in range(height):
            for column, panel in enumerate(row):
                if column:
                    image.extend(separator * gap)
                image.extend(panel[y * width * 3:(y + 1) * width * 3])
    return total_width, len(rows) * height + (len(rows) - 1) * gap, image


def previews(output):
    """Each image: functional (left) and visual (right); reference top, proposal bottom."""
    output.mkdir(parents=True, exist_ok=True)
    for name, (old, _, _) in DESIGNS.items():
        models = [read_cluster(ship_csv(ship), True)[1:]
                  for ship in (old, name)]
        for view in ("three-quarter", "top"):
            rows = [[render(functional_colors(voxels), view=view), render(visuals, view=view)]
                    for voxels, visuals in models]
            write_png(output / f"{old}-vs-{name}-{view}.png", *compose(rows))
        print(f"Rendered {old} (top) / {name} (bottom), functional left / visual right")


def check():
    for name, (old, _, _) in DESIGNS.items():
        _, reference = read_cluster(ship_csv(old))
        _, proposal = read_cluster(ship_csv(name))
        if len(proposal) != len(reference) or module_counts(proposal) != module_counts(reference):
            raise ValueError(f"{name}: voxel count or equipment-role inventory differs")
        if not connected(proposal):
            raise ValueError(f"{name}: disconnected hull")
        check_layout(name, proposal, weapon_directions(name))
        generators = {c: color for c, color in proposal.items() if color >> 8 == 0x000B}
        if not connected(generators) or any(
                all(n in proposal for n in neighbors(c)) for c in generators):
            raise ValueError(f"{name}: generators must form one exposed cluster")
        original_config, proposal_config = configparser.ConfigParser(), configparser.ConfigParser()
        original_config.optionxform = proposal_config.optionxform = str
        original_config.read(ship_ini(old))
        proposal_config.read(ship_ini(name))
        for field in ("voxelcluster", "contactName"):
            original_config["general"].pop(field, None)
            proposal_config["general"].pop(field, None)
        if {s: dict(original_config[s]) for s in original_config.sections()} != {
                s: dict(proposal_config[s]) for s in proposal_config.sections()}:
            raise ValueError(f"{name}: loadout or general properties differ")
        print(f"PASS {name}: count, connectivity, module inventory, loadout, mount clearance")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("generate", "render", "check", "convert", "pack", "unpack"))
    parser.add_argument("files", nargs="*", type=pathlib.Path,
                        help="convert: legacy CSVs to rewrite in the typed format; "
                             "pack: CSVs to write as .vxl; unpack: .vxl files to write as CSV")
    parser.add_argument("--output", type=pathlib.Path, help="Directory for rendered comparison PNGs")
    args = parser.parse_args()
    if args.command == "generate":
        generate()
    elif args.command == "check":
        check()
    elif args.command == "convert":
        for path in args.files:
            dimensions, voxels, visuals = read_cluster(path, True)
            write_cluster(path, dimensions, voxels, visuals)
            print(f"Converted {path} to the typed format")
    elif args.command in ("pack", "unpack"):
        for path in args.files:
            target = path.with_suffix(".vxl" if args.command == "pack" else ".csv")
            if args.command == "pack":
                target.write_bytes(encode_vxl(path.read_text().splitlines()))
            else:
                target.write_text("\n".join(decode_vxl(path.read_bytes())) + "\n")
            print(f"{path} -> {target} ({target.stat().st_size} bytes)")
    elif args.output:
        previews(args.output)
    else:
        parser.error("render requires --output")


if __name__ == "__main__":
    main()
