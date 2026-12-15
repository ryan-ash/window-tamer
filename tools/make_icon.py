"""Generates res/WindowTamer.ico: dark glossy square split into 4 by light lines, with 1px strokes.
Run: python tools/make_icon.py   (only needed if you change the design)"""
import struct, pathlib

def lerp(a, b, t):
    return tuple(int(round(x + (y - x) * t)) for x, y in zip(a, b))

def pixel(x, y, n):
    """RGBA for pixel (x, y), y = 0 at the top."""
    t = y / (n - 1)
    line = max(1, round(n / 14))            # divider thickness
    mid = n / 2
    on_v = abs(x + 0.5 - mid) <= line / 2
    on_h = abs(y + 0.5 - mid) <= line / 2
    near_v = abs(x + 0.5 - mid) <= line / 2 + 1
    near_h = abs(y + 0.5 - mid) <= line / 2 + 1

    if x == 0 or y == 0 or x == n - 1 or y == n - 1:          # 1px dark outer stroke
        return (10, 10, 12, 255)
    if (x == 1 or y == 1 or x == n - 2) and n >= 20:           # 1px inner highlight (top + sides)
        return lerp((120, 120, 128), (60, 60, 66), t) + (255,)
    if on_v or on_h:                                           # light dividers, soft gradient
        return lerp((205, 205, 212), (150, 150, 158), t) + (255,)
    if (near_v or near_h) and n >= 24:                         # 1px dark stroke around dividers
        return (14, 14, 16, 255)

    base = lerp((62, 62, 70), (20, 20, 24), t)                 # body gradient
    gloss_edge = 0.42 * n + 0.08 * n * ((x - n / 2) / (n / 2)) ** 2   # curved gloss boundary
    if y < gloss_edge:                                         # gloss on the upper part
        g = 0.16 * (1 - y / gloss_edge)
        base = lerp(base, (255, 255, 255), g)
    return base + (255,)

def image(n):
    rows = []
    for y in range(n - 1, -1, -1):                             # BMP rows go bottom-up
        row = bytearray()
        for x in range(n):
            r, g, b, a = pixel(x, y, n)
            row += bytes((b, g, r, a))                         # BGRA
        rows.append(bytes(row))
    pixels = b"".join(rows)
    mask = b"\0" * (((n + 31) // 32) * 4 * n)                  # AND mask: all opaque
    header = struct.pack("<IiiHHIIiiII", 40, n, n * 2, 1, 32, 0, len(pixels) + len(mask), 0, 0, 0, 0)
    return header + pixels + mask

sizes = [16, 20, 24, 32, 48, 64]
blobs = [image(n) for n in sizes]
out = struct.pack("<HHH", 0, 1, len(sizes))
offset = 6 + 16 * len(sizes)
for n, b in zip(sizes, blobs):
    out += struct.pack("<BBBBHHII", n % 256, n % 256, 0, 0, 1, 32, len(b), offset)
    offset += len(b)
out += b"".join(blobs)
p = pathlib.Path(__file__).resolve().parent.parent / "res" / "WindowTamer.ico"
p.parent.mkdir(exist_ok=True)
p.write_bytes(out)
print(p, len(out), "bytes")
