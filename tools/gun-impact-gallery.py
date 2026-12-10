#!/usr/bin/env python3
"""Render the VL_GUN_GALLERY dump of all_tests as PNG panels.

Usage: VL_GUN_GALLERY=/tmp/gallery.txt build/macos/all_tests --only="fires each gun config"
       python3 tools/gun-impact-gallery.py /tmp/gallery.txt /tmp/gallery/g-total
       (VL_GUN_GALLERY_CORE=240 renders the same-core-damage variant for comparison)
Each panel shows a cross-section through the shot (left) and the destroyed voxels in 3D (right):
red = destroyed, orange = damaged, pale = intact.
"""
import math
import struct
import sys
import zlib

FONT = {
    'A': "01110 10001 10001 11111 10001 10001 10001", 'B': "11110 10001 11110 10001 10001 10001 11110",
    'C': "01110 10001 10000 10000 10000 10001 01110", 'D': "11110 10001 10001 10001 10001 10001 11110",
    'E': "11111 10000 11110 10000 10000 10000 11111", 'F': "11111 10000 11110 10000 10000 10000 10000",
    'G': "01110 10001 10000 10111 10001 10001 01110", 'H': "10001 10001 11111 10001 10001 10001 10001",
    'I': "01110 00100 00100 00100 00100 00100 01110", 'J': "00111 00010 00010 00010 00010 10010 01100",
    'K': "10001 10010 11100 10010 10001 10001 10001", 'L': "10000 10000 10000 10000 10000 10000 11111",
    'M': "10001 11011 10101 10101 10001 10001 10001", 'N': "10001 11001 10101 10011 10001 10001 10001",
    'O': "01110 10001 10001 10001 10001 10001 01110", 'P': "11110 10001 10001 11110 10000 10000 10000",
    'Q': "01110 10001 10001 10001 10101 10010 01101", 'R': "11110 10001 10001 11110 10010 10001 10001",
    'S': "01111 10000 01110 00001 00001 10001 01110", 'T': "11111 00100 00100 00100 00100 00100 00100",
    'U': "10001 10001 10001 10001 10001 10001 01110", 'V': "10001 10001 10001 10001 01010 01010 00100",
    'W': "10001 10001 10001 10101 10101 11011 10001", 'X': "10001 01010 00100 00100 01010 10001 10001",
    'Y': "10001 10001 01010 00100 00100 00100 00100", 'Z': "11111 00001 00010 00100 01000 10000 11111",
    '0': "01110 10011 10101 10101 11001 10001 01110", '1': "00100 01100 00100 00100 00100 00100 01110",
    '2': "01110 10001 00001 00110 01000 10000 11111", '3': "11110 00001 00001 01110 00001 00001 11110",
    '4': "00010 00110 01010 10010 11111 00010 00010", '5': "11111 10000 11110 00001 00001 10001 01110",
    '6': "00110 01000 10000 11110 10001 10001 01110", '7': "11111 00001 00010 00100 01000 01000 01000",
    '8': "01110 10001 10001 01110 10001 10001 01110", '9': "01110 10001 10001 01111 00001 00010 01100",
    '.': "00000 00000 00000 00000 00000 01100 01100", ':': "00000 01100 01100 00000 01100 01100 00000",
    '-': "00000 00000 00000 11111 00000 00000 00000", '/': "00001 00001 00010 00100 01000 10000 10000",
    ' ': "00000 00000 00000 00000 00000 00000 00000", '=': "00000 00000 11111 00000 11111 00000 00000",
    '|': "00100 00100 00100 00100 00100 00100 00100",
}


class Canvas:
    def __init__(self, width, height, background=(18, 20, 26)):
        self.w, self.h = width, height
        self.px = [[background] * width for _ in range(height)]

    def rect(self, x, y, w, h, color, alpha=1.0):
        for yy in range(max(0, int(y)), min(self.h, int(y + h))):
            row = self.px[yy]
            for xx in range(max(0, int(x)), min(self.w, int(x + w))):
                if alpha >= 1.0:
                    row[xx] = color
                else:
                    old = row[xx]
                    row[xx] = tuple(int(o * (1 - alpha) + c * alpha) for o, c in zip(old, color))

    def line(self, x0, y0, x1, y1, color):
        steps = int(max(abs(x1 - x0), abs(y1 - y0))) + 1
        for i in range(steps + 1):
            t = i / steps
            self.rect(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, 1, 1, color)

    def text(self, x, y, message, color=(220, 225, 235), scale=2):
        for ch in message.upper():
            rows = FONT.get(ch, FONT[' ']).split()
            for ry, bits in enumerate(rows):
                for rx, bit in enumerate(bits):
                    if bit == '1':
                        self.rect(x + rx * scale, y + ry * scale, scale, scale, color)
            x += 6 * scale

    def save(self, path):
        raw = b''.join(b'\x00' + bytes(c for p in row for c in p) for row in self.px)
        def chunk(tag, data):
            body = tag + data
            return struct.pack('>I', len(data)) + body + struct.pack('>I', zlib.crc32(body) & 0xffffffff)
        with open(path, 'wb') as f:
            f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', self.w, self.h, 8, 2, 0, 0, 0))
                    + chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))


def parse(path):
    cases = []
    for line in open(path):
        parts = line.split()
        if line.startswith('CASE'):
            fields = [f.strip() for f in line[5:].split('|')]
            cases.append({'label': fields[0], 'angle': float(fields[1]), 'damage': float(fields[2]),
                          'radius': float(fields[3]), 'cone': float(fields[4]), 'carry': float(fields[5]),
                          'edge': int(fields[6]), 'core': float(fields[7]) if len(fields) > 7 else 0, 'dead': set(), 'hurt': {}})
        elif parts and parts[0] == 'D':
            cases[-1]['dead'].add(tuple(map(int, parts[1:4])))
        elif parts and parts[0] == 'H':
            cases[-1]['hurt'][tuple(map(int, parts[1:4]))] = float(parts[4])
    return cases


PANEL_W, PANEL_H = 600, 380


def panel(canvas, ox, case):
    n = case['edge']
    canvas.text(ox + 10, 8, "%s  %d DEG" % (case['label'], case['angle']), (255, 230, 120))
    canvas.text(ox + 10, 28, "TOTAL %d CORE %d  RADIUS %g  CONE %g  PENETRATION %g" % (case['damage'], case['core'], case['radius'], case['cone'], case['carry']),
                (170, 180, 200), 1)
    destroyed = len(case['dead'])
    canvas.text(ox + 10, 42, "DESTROYED %d  DAMAGED %d" % (destroyed, len(case['hurt'])), (255, 120, 110), 1)

    # Cross-section through the middle row: x across, z up (the shooter comes from the top).
    cell, sx, sy, mid = 16, ox + 20, 70, n // 2
    for z in range(n):
        for x in range(n):
            px, py = sx + x * cell, sy + (n - 1 - z) * cell
            key = (x, mid, z)
            if key in case['dead']:
                canvas.rect(px, py, cell - 1, cell - 1, (230, 40, 40))
            elif key in case['hurt']:
                lost = 1 - case['hurt'][key] / 50.0
                canvas.rect(px, py, cell - 1, cell - 1, (240, 150, 40), 0.35 + 0.6 * lost)
            else:
                canvas.rect(px, py, cell - 1, cell - 1, (110, 150, 210), 0.25)
    theta = math.radians(case['angle'])
    ex, ey = sx + (n / 2) * cell, sy
    canvas.line(ex - math.sin(theta) * 50 - 0, ey - math.cos(theta) * 50, ex, ey, (255, 255, 255))
    canvas.text(sx, sy + n * cell + 6, "SECTION AT MID ROW  ARROW = SHOT", (140, 150, 170), 1)

    # Destroyed voxels in 3D (isometric, back to front), cube outline for reference.
    s = 11
    cx, cy = ox + 400, 215
    def project(x, y, z):
        return cx + (x - z) * s * 0.866, cy + (x + z) * s * 0.5 - y * s
    edges = [((0, 0, 0), (n, 0, 0)), ((0, 0, 0), (0, n, 0)), ((0, 0, 0), (0, 0, n)), ((n, 0, 0), (n, n, 0)),
             ((n, 0, 0), (n, 0, n)), ((0, n, 0), (n, n, 0)), ((0, n, 0), (0, n, n)), ((0, 0, n), (n, 0, n)),
             ((0, 0, n), (0, n, n)), ((n, n, 0), (n, n, n)), ((n, 0, n), (n, n, n)), ((0, n, n), (n, n, n))]
    for a, b in edges:
        (x0, y0), (x1, y1) = project(*a), project(*b)
        canvas.line(x0, y0, x1, y1, (90, 110, 150))
    # The shooter looks at the +z face, so draw far (small z) voxels first.
    for key in sorted(case['dead'] | set(case['hurt']), key=lambda k: (k[2], k[0], -k[1])):
        x, y, z = key
        x0, y0 = project(x + 0.5, y + 0.5, z + 0.5)
        color = (230, 40, 40) if key in case['dead'] else (240, 150, 40)
        canvas.rect(x0 - s * 0.45, y0 - s * 0.45, s * 0.9, s * 0.9, color, 0.9 if key in case['dead'] else 0.55)


def main():
    cases = parse(sys.argv[1])
    out = sys.argv[2]
    by_label = {}
    for case in cases:
        by_label.setdefault(case['label'], []).append(case)
    for i, (label, pair) in enumerate(by_label.items()):
        canvas = Canvas(PANEL_W * len(pair), PANEL_H)
        for j, case in enumerate(pair):
            panel(canvas, j * PANEL_W, case)
        canvas.save("%s-%d.png" % (out, i))
        print("%s-%d.png" % (out, i), label, [len(c['dead']) for c in pair])


if __name__ == '__main__':
    main()
