"""Generate Beacon app icons without third-party dependencies.

Glyph: a beacon pulse -- an amber core with concentric rings -- on a deep indigo
gradient tile. Reads as "signal / launch point" and stays legible at 16px.

Run: python scripts/make_icons.py
"""

import math
import os
import struct
import zlib

OUT_DIR = os.path.join(os.path.dirname(__file__), "..", "src-tauri", "icons")

# Tile gradient (deep indigo), top-left highlight, amber core, white rings.
BG_TOP = (62, 52, 108)
BG_BOTTOM = (28, 23, 48)
CORE = (255, 183, 94)
RINGS = [(0.155, 0.190, 0.95), (0.265, 0.298, 0.55), (0.375, 0.400, 0.24)]
CORE_RADIUS = 0.072


def lerp(a, b, t):
    return a + (b - a) * t


def rounded_rect(x, y, size, radius):
    inset = 0.0
    left, top, right, bottom = inset, inset, size - inset, size - inset
    if x < left or x > right or y < top or y > bottom:
        return False
    cx = min(max(x, left + radius), right - radius)
    cy = min(max(y, top + radius), bottom - radius)
    return math.hypot(x - cx, y - cy) <= radius


def render(size, samples=4):
    pixels = bytearray(size * size * 4)
    radius = size * 0.235
    centre = size / 2.0

    for py in range(size):
        for px in range(size):
            bg_hits = 0
            core_hits = 0
            ring_hits = [0] * len(RINGS)
            for sy in range(samples):
                for sx in range(samples):
                    x = px + (sx + 0.5) / samples
                    y = py + (sy + 0.5) / samples
                    if rounded_rect(x, y, size, radius):
                        bg_hits += 1
                    dist = math.hypot(x - centre, y - centre) / size
                    if dist <= CORE_RADIUS:
                        core_hits += 1
                    for index, (inner, outer, _alpha) in enumerate(RINGS):
                        if inner <= dist <= outer:
                            ring_hits[index] += 1

            total = samples * samples
            bg_cov = bg_hits / total
            if bg_cov == 0:
                continue

            t = (px + py) / (2.0 * size)
            r = lerp(BG_TOP[0], BG_BOTTOM[0], t)
            g = lerp(BG_TOP[1], BG_BOTTOM[1], t)
            b = lerp(BG_TOP[2], BG_BOTTOM[2], t)

            # Soft light from the top-left keeps the flat tile from looking dull.
            highlight = 0.16 * max(0.0, 1.0 - (px + py) / (1.4 * size))
            r, g, b = lerp(r, 255, highlight), lerp(g, 255, highlight), lerp(b, 255, highlight)

            # Rings paint white with decreasing opacity, outermost first.
            for index in reversed(range(len(RINGS))):
                alpha = (ring_hits[index] / total) * RINGS[index][2]
                if alpha > 0:
                    r = lerp(r, 255, alpha)
                    g = lerp(g, 255, alpha)
                    b = lerp(b, 255, alpha)

            # Amber core on top.
            core = core_hits / total
            if core > 0:
                r = lerp(r, CORE[0], core)
                g = lerp(g, CORE[1], core)
                b = lerp(b, CORE[2], core)

            i = (py * size + px) * 4
            pixels[i] = int(r)
            pixels[i + 1] = int(g)
            pixels[i + 2] = int(b)
            pixels[i + 3] = int(255 * bg_cov)
    return bytes(pixels)


def png_bytes(size, rgba):
    raw = b"".join(
        b"\x00" + rgba[y * size * 4 : (y + 1) * size * 4] for y in range(size)
    )

    def chunk(tag, data):
        body = tag + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)
    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", ihdr)
        + chunk(b"IDAT", zlib.compress(raw, 9))
        + chunk(b"IEND", b"")
    )


def ico_bytes(entries):
    header = struct.pack("<HHH", 0, 1, len(entries))
    offset = 6 + 16 * len(entries)
    directory = b""
    blob = b""
    for size, data in entries:
        dimension = 0 if size >= 256 else size
        directory += struct.pack("<BBBBHHII", dimension, dimension, 0, 0, 1, 32, len(data), offset)
        offset += len(data)
        blob += data
    return header + directory + blob


def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    cache = {}
    for size in (16, 24, 32, 48, 64, 128, 256):
        cache[size] = png_bytes(size, render(size))

    for size, name in {32: "32x32.png", 128: "128x128.png", 256: "128x128@2x.png"}.items():
        with open(os.path.join(OUT_DIR, name), "wb") as handle:
            handle.write(cache[size])

    with open(os.path.join(OUT_DIR, "icon.ico"), "wb") as handle:
        handle.write(ico_bytes([(size, cache[size]) for size in (16, 24, 32, 48, 64, 128, 256)]))

    print("Beacon icons written to", os.path.abspath(OUT_DIR))


if __name__ == "__main__":
    main()
