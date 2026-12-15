"""Generates res/WindowTamer.ico: a square rotated 45 deg (rhombus). Four dark glossy sections
sit inside a neon-green frame + cross, so the green lines wrap around the box.
Thin 1px dark strokes outline everything. Run: python tools/make_icon.py"""
import struct, pathlib, math

ACCENT_TOP = (120, 255, 90)     # #39ff14 family (overlay's active edge colour), lighter at the top
ACCENT_BOT = (40, 200, 10)
DARK_TOP = (66, 66, 74)
DARK_BOT = (18, 18, 22)
STROKE = (8, 8, 10)
SS = 4                          # supersampling per axis

def lerp(a, b, t):
    return tuple(x + (y - x) * t for x, y in zip(a, b))

def sample(px, py, n):
    """(r, g, b, a) at a sub-pixel point; y = 0 at the top."""
    c = n / 2
    k = 1 / math.sqrt(2)
    u = ((px - c) + (py - c)) * k            # rotated coordinates
    v = ((px - c) - (py - c)) * k
    line = max(1.0, n / 13)                  # green line width (frame + cross)
    stroke = max(0.8, n / 40)                # thin dark stroke
    s = (n / 2 - 0.3) * k - stroke           # half side of the rotated square: corners touch the edges
    t = py / n

    au, av = abs(u), abs(v)
    m = max(au, av)
    if m > s + stroke:
        return (0, 0, 0, 0)                  # outside
    if m > s:
        return STROKE + (255,)               # outer stroke
    inner = s - line                         # where the dark sections end
    half = line / 2
    if half <= au <= inner and half <= av <= inner:
        # dark section, with 1px stroke along its edges
        if (au - half < stroke or av - half < stroke or inner - au < stroke or inner - av < stroke) and n >= 20:
            return STROKE + (255,)
        col = lerp(DARK_TOP, DARK_BOT, t)
        gloss_edge = 0.45 * n
        if py < gloss_edge:
            col = lerp(col, (255, 255, 255), 0.18 * (1 - py / gloss_edge))
        return col + (255,)
    return lerp(ACCENT_TOP, ACCENT_BOT, t) + (255,)   # green frame / cross

def image(n):
    rows = []
    for y in range(n - 1, -1, -1):           # BMP rows go bottom-up
        row = bytearray()
        for x in range(n):
            acc = [0.0, 0.0, 0.0, 0.0]
            for sy in range(SS):
                for sx in range(SS):
                    r, g, b, a = sample(x + (sx + 0.5) / SS, y + (sy + 0.5) / SS, n)
                    acc[0] += r * a; acc[1] += g * a; acc[2] += b * a; acc[3] += a
            a = acc[3] / (SS * SS)
            if acc[3]:
                r, g, b = (acc[i] / acc[3] for i in range(3))
            else:
                r = g = b = 0
            # premultiplied-free BGRA
            row += bytes((int(b + .5), int(g + .5), int(r + .5), int(a + .5)))
        rows.append(bytes(row))
    pixels = b"".join(rows)
    mask = b"\0" * (((n + 31) // 32) * 4 * n)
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
