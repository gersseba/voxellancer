#!/usr/bin/env python3
"""Convert PNG images to single-mip DXT1 DDS files without third-party packages.

Usage: pngtodds.py input.png output.dds
Uses macOS `sips` to decode the PNG to BMP, then encodes DXT1 with a simple
luminance min/max endpoint search, which suits flat-shaded pixel art.
"""
import struct
import subprocess
import sys
import tempfile
import os


def read_bmp(path):
    data = open(path, "rb").read()
    offset = struct.unpack_from("<I", data, 10)[0]
    width, height, _, bits = struct.unpack_from("<iiHH", data, 18)
    bytes_per_pixel = bits // 8
    flipped = height > 0
    height = abs(height)
    stride = (width * bytes_per_pixel + 3) & ~3
    rows = []
    for y in range(height):
        start = offset + y * stride
        row = []
        for x in range(width):
            b, g, r = data[start + x * bytes_per_pixel:start + x * bytes_per_pixel + 3]
            row.append((r, g, b))
        rows.append(row)
    if flipped:
        rows.reverse()
    return width, height, rows


def to565(c):
    return ((c[0] >> 3) << 11) | ((c[1] >> 2) << 5) | (c[2] >> 3)


def from565(v):
    r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
    return ((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))


def encode_block(pixels):
    luma = [p[0] * 3 + p[1] * 6 + p[2] for p in pixels]
    hi = pixels[luma.index(max(luma))]
    lo = pixels[luma.index(min(luma))]
    c0, c1 = to565(hi), to565(lo)
    if c0 < c1:
        c0, c1 = c1, c0
    if c0 == c1:
        return struct.pack("<HHI", c0, c1, 0)
    a, b = from565(c0), from565(c1)
    palette = [a, b,
               tuple((2 * a[i] + b[i]) // 3 for i in range(3)),
               tuple((a[i] + 2 * b[i]) // 3 for i in range(3))]
    bits = 0
    for i, p in enumerate(pixels):
        best = min(range(4), key=lambda k: sum((p[j] - palette[k][j]) ** 2 for j in range(3)))
        bits |= best << (2 * i)
    return struct.pack("<HHI", c0, c1, bits)


def main(source, target):
    with tempfile.TemporaryDirectory() as temp:
        bmp = os.path.join(temp, "image.bmp")
        subprocess.check_call(["sips", "-s", "format", "bmp", source, "--out", bmp],
                              stdout=subprocess.DEVNULL)
        width, height, rows = read_bmp(bmp)
    if width % 4 or height % 4:
        sys.exit("width and height must be multiples of 4")
    blocks = bytearray()
    for by in range(0, height, 4):
        for bx in range(0, width, 4):
            blocks += encode_block([rows[by + y][bx + x] for y in range(4) for x in range(4)])
    header = struct.pack("<4s31I", b"DDS ", 124, 0x81007, height, width, len(blocks), 0, 1,
                         *([0] * 11), 32, 4, 0x31545844, 0, 0, 0, 0, 0, 0x1000, 0, 0, 0, 0)
    open(target, "wb").write(header + blocks)


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(sys.argv[1], sys.argv[2])
