"""Generate MangoBook app icons without third-party dependencies.

Run: python scripts/make_icons.py
Outputs PNGs and a multi-size ICO into src-tauri/icons/.
"""

import math
import os
import struct
import zlib

OUT_DIR = os.path.join(os.path.dirname(__file__), "..", "src-tauri", "icons")

# Mango gradient endpoints in sRGB.
TOP = (250, 176, 84)
BOTTOM = (224, 108, 46)


def lerp(a, b, t):
    return a + (b - a) * t


def rounded_rect_coverage(x, y, size, radius):
    """Coverage in [0,1] for a rounded square covering the full image."""
    inset = 0.0
    left, top, right, bottom = inset, inset, size - inset, size - inset
    if x < left or x > right or y < top or y > bottom:
        return 0.0
    cx = min(max(x, left + radius), right - radius)
    cy = min(max(y, top + radius), bottom - radius)
    dist = math.hypot(x - cx, y - cy)
    return 1.0 if dist <= radius else 0.0


def glyph_coverage(x, y, size):
    """White bookmark ribbon coverage in [0,1]."""
    nx, ny = x / size, y / size
    if nx < 0.355 or nx > 0.645 or ny < 0.235 or ny > 0.765:
        return 0.0
    corner = 0.02
    # Rounded top corners of the ribbon.
    if ny < 0.235 + corner:
        cx = min(max(nx, 0.355 + corner), 0.645 - corner)
        if math.hypot(nx - cx, ny - (0.235 + corner)) > corner:
            return 0.0
    if ny > 0.6:
        half_cut = (ny - 0.6) * 0.64
        if abs(nx - 0.5) < half_cut:
            return 0.0
    return 1.0


def render(size, samples=4):
    pixels = bytearray(size * size * 4)
    radius = size * 0.22
    for py in range(size):
        for px in range(size):
            bg_cov = 0.0
            gl_cov = 0.0
            for sy in range(samples):
                for sx in range(samples):
                    x = px + (sx + 0.5) / samples
                    y = py + (sy + 0.5) / samples
                    bg_cov += rounded_rect_coverage(x, y, size, radius)
                    gl_cov += glyph_coverage(x, y, size)
            n = samples * samples
            bg_cov /= n
            gl_cov /= n
            t = (px + py) / (2 * size)
            r = lerp(TOP[0], BOTTOM[0], t)
            g = lerp(TOP[1], BOTTOM[1], t)
            b = lerp(TOP[2], BOTTOM[2], t)
            # Inner top-left highlight.
            if px < size * 0.5 and py < size * 0.5:
                hl = 0.18 * (1 - (px + py) / size)
                r, g, b = lerp(r, 255, hl), lerp(g, 255, hl), lerp(b, 255, hl)
            if gl_cov > 0:
                r = lerp(r, 255, gl_cov)
                g = lerp(g, 255, gl_cov)
                b = lerp(b, 255, gl_cov)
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

    names = {
        32: "32x32.png",
        128: "128x128.png",
        256: "128x128@2x.png",
    }
    for size, name in names.items():
        with open(os.path.join(OUT_DIR, name), "wb") as handle:
            handle.write(cache[size])

    ico_entries = [(size, cache[size]) for size in (16, 24, 32, 48, 64, 128, 256)]
    with open(os.path.join(OUT_DIR, "icon.ico"), "wb") as handle:
        handle.write(ico_bytes(ico_entries))

    print("icons written to", os.path.abspath(OUT_DIR))


if __name__ == "__main__":
    main()
