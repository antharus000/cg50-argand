#!/usr/bin/env python3
"""Generate assets/selected.bmp and assets/unselected.bmp for the add-in menu.

Usage: python gen_icons.py [png_preview_directory]

Each icon is a 92x64, 24-bit, uncompressed, bottom-up BMP with a 54-byte header,
the same layout as the SDK example icons and the Binomial icons, whose style this
follows: a rounded panel with the name "Argand" in a band along the bottom. The
picture shows axes, a circle and a labelled point. Glyphs come from src/font9x15.h,
so run gen_font.py first. Standard library only.
"""
import math
import os
import re
import struct
import sys
import zlib

W, H = 92, 64
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")

# (red, green, blue)
THEMES = {
    "unselected": dict(
        outside=(255, 255, 255), border=(150, 170, 200), fill=(238, 244, 252),
        axis=(20, 40, 80), circle=(31, 95, 191), tint=(200, 220, 246), point=(200, 40, 40),
        band=(214, 226, 243), label=(20, 40, 80),
    ),
    "selected": dict(
        outside=(255, 255, 255), border=(12, 60, 140), fill=(31, 95, 191),
        axis=(255, 255, 255), circle=(255, 225, 130), tint=(70, 125, 208), point=(255, 150, 130),
        band=(12, 60, 140), label=(255, 255, 255),
    ),
}

BAND_TOP = 44  # first row of the name band
CORNER = 7

# The picture, in pixels of the icon.
ORIGIN = (30.5, 27.5)
CENTRE = (51.0, 21.0)
RADIUS = 13.5
POINT = (CENTRE[0] + RADIUS * math.cos(math.pi / 4), CENTRE[1] - RADIUS * math.sin(math.pi / 4))
POINT_R = 2.6
LINE_W = 1.3
SUB = 4  # samples per pixel on each axis


def load_font():
    path = os.path.join(ROOT, "src", "font9x15.h")
    with open(path, "r", encoding="ascii") as f:
        text = f.read()
    glyphs = {}
    for m in re.finditer(r"\{([^{}]*)\}, /\* byte 0x([0-9A-F]{2})", text):
        glyphs[int(m.group(2), 16)] = [int(v, 16) for v in m.group(1).split(",")]
    return glyphs


def text_ink(font, text):
    """The set of (x, y) inked by text at 1:1."""
    points = set()
    for i, ch in enumerate(text):
        for gy, row in enumerate(font[ord(ch)]):
            for gx in range(9):
                if row & (1 << (15 - gx)):
                    points.add((i * 9 + gx, gy))
    return points


def draw_label(pixels, font, text, color, top):
    points = text_ink(font, text)
    x0 = min(p[0] for p in points)
    x1 = max(p[0] for p in points) + 1
    y0 = min(p[1] for p in points)
    left = (W - (x1 - x0)) // 2
    for x, y in points:
        pixels[top + y - y0][left + x - x0] = color


def label_height(font, text):
    ys = [p[1] for p in text_ink(font, text)]
    return max(ys) + 1 - min(ys)


def in_round_rect(x, y):
    """True if (x, y) lies inside the 92x64 rounded rectangle."""
    r = CORNER
    cx = min(max(x, r), W - 1 - r)
    cy = min(max(y, r), H - 1 - r)
    return (x - cx) ** 2 + (y - cy) ** 2 <= r * r


def mix(under, over, a):
    return tuple(round(under[c] * (1 - a) + over[c] * a) for c in range(3))


def coverage(test, x, y):
    """The fraction of pixel (x, y) where test(px, py) holds."""
    hits = 0
    for sy in range(SUB):
        for sx in range(SUB):
            if test(x + (sx + 0.5) / SUB, y + (sy + 0.5) / SUB):
                hits += 1
    return hits / (SUB * SUB)


def dist_to_centre(px, py):
    return math.hypot(px - CENTRE[0], py - CENTRE[1])


def segment_distance(px, py, a, b):
    vx, vy = b[0] - a[0], b[1] - a[1]
    t = ((px - a[0]) * vx + (py - a[1]) * vy) / (vx * vx + vy * vy)
    t = max(0.0, min(1.0, t))
    return math.hypot(px - a[0] - t * vx, py - a[1] - t * vy)


def draw_picture(pixels, theme):
    """The disc, then the axes, then the circle, line and point, all antialiased."""
    layers = [
        (theme["tint"], lambda px, py: dist_to_centre(px, py) <= RADIUS),
        (theme["axis"], lambda px, py: abs(py - ORIGIN[1]) <= 0.5 and 6 <= px <= 86),
        (theme["axis"], lambda px, py: abs(px - ORIGIN[0]) <= 0.5 and 3 <= py <= 41),
        (theme["circle"], lambda px, py: abs(dist_to_centre(px, py) - RADIUS) <= LINE_W * 0.75),
        (theme["point"], lambda px, py: segment_distance(px, py, ORIGIN, POINT) <= LINE_W / 2),
        (theme["point"], lambda px, py: math.hypot(px - POINT[0], py - POINT[1]) <= POINT_R),
    ]
    for color, test in layers:
        for y in range(1, BAND_TOP):
            for x in range(1, W - 1):
                a = coverage(test, x, y)
                if a > 0:
                    pixels[y][x] = mix(pixels[y][x], color, a)


def make_icon(font, theme):
    pixels = [[theme["outside"]] * W for _ in range(H)]
    for y in range(H):
        for x in range(W):
            if not in_round_rect(x, y):
                continue
            edge = not all(
                0 <= x + dx < W and 0 <= y + dy < H and in_round_rect(x + dx, y + dy)
                for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1))
            )
            if edge:
                pixels[y][x] = theme["border"]
            elif y >= BAND_TOP:
                pixels[y][x] = theme["band"]
            else:
                pixels[y][x] = theme["fill"]

    draw_picture(pixels, theme)

    # The name in the band.
    lh = label_height(font, "Argand")
    draw_label(pixels, font, "Argand", theme["label"], BAND_TOP + (H - 1 - BAND_TOP - lh) // 2)
    return pixels


def write_bmp(path, pixels):
    stride = W * 3  # 276 is already a multiple of 4
    size = stride * H
    header = b"BM" + struct.pack("<IHHI", 54 + size, 0, 0, 54)
    header += struct.pack("<IiiHHIIiiII", 40, W, H, 1, 24, 0, size, 0, 0, 0, 0)
    body = bytearray()
    for row in reversed(pixels):
        for r, g, b in row:
            body += bytes((b, g, r))
    with open(path, "wb") as f:
        f.write(header + body)


def png_chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))


def write_png(path, pixels, scale=3):
    raw = bytearray()
    for row in pixels:
        for _ in range(scale):
            raw.append(0)
            for r, g, b in row:
                raw += bytes((r, g, b)) * scale
    ihdr = struct.pack(">IIBBBBB", W * scale, H * scale, 8, 2, 0, 0, 0)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + png_chunk(b"IHDR", ihdr)
                + png_chunk(b"IDAT", zlib.compress(bytes(raw))) + png_chunk(b"IEND", b""))


def main():
    font = load_font()
    out_dir = os.path.join(ROOT, "assets")
    os.makedirs(out_dir, exist_ok=True)
    for name, theme in THEMES.items():
        pixels = make_icon(font, theme)
        write_bmp(os.path.join(out_dir, name + ".bmp"), pixels)
        if len(sys.argv) > 1:
            write_png(os.path.join(sys.argv[1], name + ".png"), pixels)
        print("wrote", name + ".bmp")


if __name__ == "__main__":
    main()
