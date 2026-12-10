"""Generate Lumen app icons without third-party dependencies.

Mark: a geometric letter "L" in white on a deep indigo tile, with a soft cyan
glow in the top-right corner ("lumen" = light). Square bars keep it crisp at
16px, where a thin/detailed glyph would turn to mush.

Run: python scripts/make_icons.py
"""

import math
import os
import struct
import zlib

OUT_DIR = os.path.join(os.path.dirname(__file__), "..", "src-tauri", "icons")

BG_TOP = (40, 47, 78)
BG_BOTTOM = (11, 14, 26)
GLOW = (142, 210, 255)
LETTER = (248, 250, 255)

# Letter geometry in fractions of the tile (thickness = 0.085).
VERT_X0, VERT_X1 = 0.330, 0.415
VERT_Y0, VERT_Y1 = 0.240, 0.748
FOOT_X1 = 0.668
FOOT_Y0 = 0.663
CORNER = 0.012


def lerp(a, b, t):
    return a + (b - a) * t


def rounded_rect(x, y, x0, y0, x1, y1, radius):
    if x < x0 or x > x1 or y < y0 or y > y1:
        return False
    cx = min(max(x, x0 + radius), x1 - radius)
    cy = min(max(y, y0 + radius), y1 - radius)
    return math.hypot(x - cx, y - cy) <= radius


def render(size, samples=4):
    pixels = bytearray(size * size * 4)
    tile_radius = size * 0.235
    glow_x, glow_y, glow_radius = size * 0.80, size * 0.16, size * 0.85

    for py in range(size):
        for px in range(size):
            tile_hits = 0
            letter_hits = 0
            glow_sum = 0.0
            for sy in range(samples):
                for sx in range(samples):
                    x = px + (sx + 0.5) / samples
                    y = py + (sy + 0.5) / samples
                    if rounded_rect(x, y, 0, 0, size, size, tile_radius):
                        tile_hits += 1
                    fx, fy = x / size, y / size
                    if rounded_rect(fx, fy, VERT_X0, VERT_Y0, VERT_X1, VERT_Y1, CORNER) or \
                       rounded_rect(fx, fy, VERT_X0, FOOT_Y0, FOOT_X1, VERT_Y1, CORNER):
                        letter_hits += 1
                    dist = math.hypot(x - glow_x, y - glow_y) / glow_radius
                    if dist < 1.0:
                        glow_sum += (1.0 - dist) ** 2

            total = samples * samples
            tile = tile_hits / total
            if tile == 0:
                continue

            t = (px + py) / (2.0 * size)
            r = lerp(BG_TOP[0], BG_BOTTOM[0], t)
            g = lerp(BG_TOP[1], BG_BOTTOM[1], t)
            b = lerp(BG_TOP[2], BG_BOTTOM[2], t)

            # Soft corner light.
            glow = (glow_sum / total) * 0.42
            r, g, b = lerp(r, GLOW[0], glow), lerp(g, GLOW[1], glow), lerp(b, GLOW[2], glow)

            letter = letter_hits / total
            if letter > 0:
                r = lerp(r, LETTER[0], letter)
                g = lerp(g, LETTER[1], letter)
                b = lerp(b, LETTER[2], letter)

            i = (py * size + px) * 4
            pixels[i] = int(r)
            pixels[i + 1] = int(g)
            pixels[i + 2] = int(b)
            pixels[i + 3] = int(255 * tile)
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

    print("Lumen icons written to", os.path.abspath(OUT_DIR))


if __name__ == "__main__":
    main()
