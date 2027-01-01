#!/usr/bin/env python3
"""Voxel-model tools: read/write clusters, check layouts, render PNGs, convert formats.

Uses only Python's standard library.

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
import sys
import zlib


ROOT = pathlib.Path(__file__).resolve().parents[1]


def ship_csv(name):
    """Path of a ship's voxel model: the compact .vxl if present, else the CSV."""
    folder = ROOT / "data/worldobjects/ships" / name
    return folder / f"{name}.vxl" if (folder / f"{name}.vxl").exists() else folder / f"{name}.csv"


def ship_ini(name):
    return ROOT / "data/worldobjects/ships" / name / f"{name}.ini"
# Ships whose layout rules are validated by test/loader/test_ship_designs.py.
DESIGNS = ("bolt", "swift", "marauder", "bulwark", "capital")


def voxel_roles():
    config = configparser.ConfigParser()
    config.read(ROOT / "data/voxels.ini")
    roles = {int(section["prefix"], 16): (int(section["type"], 16), int(section["color"], 16))
             for name, section in config.items() if "prefix" in section}
    return roles, int(config["default"]["color"], 16)


ROLES, HULL_COLOR = voxel_roles()
ROLE_PREFIXES = set(ROLES)
TYPE_PREFIXES = {kind: prefix for prefix, (kind, _) in ROLES.items()}
GROUPED_PREFIXES = {0x000D, 0x000E, 0xC00C}  # hardpoint and engine-slot groups and crew roles are meaningful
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


def cluster_text(dimensions, voxels, visuals=None):
    """Typed CSV lines. Without visuals, modules keep their functional colors."""
    width, height, depth = dimensions
    visuals = visuals or {}
    lines = [f"{width},{height},{depth},typed"]
    for y in reversed(range(height)):
        for z in range(depth):
            lines.append(",".join(typed_token(voxels[x, y, z], visuals.get((x, y, z)))
                                  if (x, y, z) in voxels else "#00000000"
                                  for x in range(width)))
        lines.append("")
    return lines


def write_cluster(path, dimensions, voxels, visuals=None):
    """Write a typed CSV, or a .vxl by extension. Without visuals, modules keep their functional colors."""
    lines = cluster_text(dimensions, voxels, visuals)
    if path.suffix == ".vxl":
        path.write_bytes(encode_vxl(lines))
    else:
        path.write_text("\n".join(lines) + "\n")


def migrate(path, force=False):
    """Write a legacy (or typed) CSV as a typed .vxl next to it and return (target, voxel count).

    Module voxels get their type, group and functional color, matching how the
    game draws legacy files. The source is kept. The result is decoded and
    compared with the source before anything is written.
    """
    if path.suffix.lower() != ".csv":
        raise ValueError(f"{path}: expected a .csv file")
    target = path.with_suffix(".vxl")
    if target.exists() and not force:
        raise ValueError(f"{target} already exists, use --force to replace it")
    dimensions, voxels, visuals = read_cluster(path, True)
    lines = cluster_text(dimensions, voxels, visuals)
    data = encode_vxl(lines)
    if decode_vxl(data) != lines:
        raise ValueError(f"{path}: .vxl verification failed")
    target.write_bytes(data)
    return target, len(voxels)


def neighbors(cell):
    return [tuple(a + b for a, b in zip(cell, direction)) for direction in DIRECTIONS]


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


def check_layout(name, voxels, directions, central=True):
    """`central` keeps shield and energy modules near the middle; generated ships instead keep them inside."""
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
        if central and color >> 8 in (0x000B, 0x0010):
            for axis in (0, 2):
                low, high = bounds[axis]
                if abs(cell[axis] - (low + high) / 2) > max(2, (high - low) / 4):
                    raise ValueError(f"{name}: generator {cell} is outside the central hull")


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
        right = (-0.80, 0, -0.60)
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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("migrate", "convert", "pack", "unpack"))
    parser.add_argument("files", nargs="*", type=pathlib.Path,
                        help="migrate: legacy CSVs to write as typed .vxl, keeping the CSV; "
                             "convert: legacy CSVs to rewrite in the typed format; "
                             "pack: CSVs to write as .vxl; unpack: .vxl files to write as CSV")
    parser.add_argument("--force", action="store_true",
                        help="migrate: replace existing .vxl files")
    args = parser.parse_args()
    if args.command == "migrate":
        failed = False
        for path in args.files:
            try:
                target, count = migrate(path, args.force)
            except (OSError, ValueError, IndexError) as error:
                print(f"Failed: {path}: {error}", file=sys.stderr)
                failed = True
            else:
                print(f"{path} -> {target} ({count} voxels, {path.stat().st_size} -> {target.stat().st_size} bytes)")
        if failed:
            sys.exit(1)
    elif args.command == "convert":
        for path in args.files:
            dimensions, voxels, visuals = read_cluster(path, True)
            write_cluster(path, dimensions, voxels, visuals)
            print(f"Converted {path} to the typed format")
    else:
        for path in args.files:
            target = path.with_suffix(".vxl" if args.command == "pack" else ".csv")
            if args.command == "pack":
                target.write_bytes(encode_vxl(path.read_text().splitlines()))
            else:
                target.write_text("\n".join(decode_vxl(path.read_bytes())) + "\n")
            print(f"{path} -> {target} ({target.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
