"""Generates res/WindowTamer.ico: black square split into 4 by white lines.
Run: python tools/make_icon.py   (only needed if you change the design)"""
import struct, pathlib

def image(n):
    line = max(1, n // 16)             # white line thickness
    border = max(1, n // 32)           # thin white outline
    mid = n // 2
    rows = []
    for y in range(n - 1, -1, -1):     # BMP rows go bottom-up
        row = b""
        for x in range(n):
            white = (abs(x - mid + 0.5) < line / 2 + 0.5 or abs(y - mid + 0.5) < line / 2 + 0.5
                     or x < border or y < border or x >= n - border or y >= n - border)
            row += bytes((255, 255, 255, 255) if white else (0, 0, 0, 255))   # BGRA
        rows.append(row)
    pixels = b"".join(rows)
    mask = b"\0" * (((n + 31) // 32) * 4 * n)   # AND mask: all opaque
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
