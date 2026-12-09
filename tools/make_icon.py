#!/usr/bin/env python3
"""Draws the EBOOT's XMB icon (ICON0.PNG, 144x80): a road running towards a
striped retro sunset under the name in pixel letters. Original art, made
here pixel by pixel.

    python3 tools/make_icon.py [assets/ICON0.PNG]
"""
import os
import struct
import sys
import zlib

W, H = 144, 80
OUT = sys.argv[1] if len(sys.argv) > 1 else "assets/ICON0.PNG"
HORIZON = 47

px = [[(0, 0, 0, 255)] * W for _ in range(H)]


def put(x, y, c):
    if 0 <= x < W and 0 <= y < H:
        px[y][x] = c if len(c) == 4 else (*c, 255)


def mix(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


# sky: deep indigo to magenta at the horizon
for y in range(HORIZON):
    c = mix((22, 16, 52), (210, 60, 130), (y / HORIZON) ** 1.6)
    for x in range(W):
        put(x, y, c)

# a few stars high up
for x, y in [(12, 24), (27, 31), (118, 25), (133, 33), (104, 30), (40, 27), (6, 36), (139, 22)]:
    put(x, y, (255, 240, 220))

# the sun: a half disc, gold to orange, with retro gaps cut across its lower half
cx, r = 72, 21
for y in range(HORIZON - r, HORIZON):
    for x in range(cx - r, cx + r + 1):
        if (x - cx) ** 2 + (y - HORIZON) ** 2 <= r * r:
            d = HORIZON - y
            if d < 12 and d % 4 == 1:
                continue  # stripe
            put(x, y, mix((255, 220, 90), (255, 110, 60), 1 - d / r))

# ground: dark purple, with a faint grid of lines running to the horizon
for y in range(HORIZON, H):
    for x in range(W):
        put(x, y, (24, 14, 40))
for k in range(-9, 10):
    for y in range(HORIZON, H):
        t = (y - HORIZON) / (H - HORIZON)
        x = int(cx + k * 3 + k * 16 * t)
        put(x, y, (90, 40, 120))
for y in (48, 50, 53, 57, 63, 71):
    for x in range(W):
        put(x, y, (90, 40, 120))

# the road: asphalt narrowing to the sun, white edges, a dashed yellow middle
for y in range(HORIZON, H):
    t = (y - HORIZON) / (H - HORIZON)
    half = 2 + t * 34
    for x in range(int(cx - half), int(cx + half) + 1):
        put(x, y, (46, 44, 62))
    put(int(cx - half), y, (240, 240, 250))
    put(int(cx + half), y, (240, 240, 250))
    if int((t ** .6) * 9) % 2 == 0:
        w = max(1, int(t * 3))
        for x in range(cx - w // 2, cx - w // 2 + w):
            put(x, y, (255, 210, 70))

# the name, in 5x7 pixel letters at twice size, with a shadow
FONT = {
    "R": ["11110", "10001", "10001", "11110", "10100", "10010", "10001"],
    "O": ["01110", "10001", "10001", "10001", "10001", "10001", "01110"],
    "A": ["01110", "10001", "10001", "11111", "10001", "10001", "10001"],
    "D": ["11110", "10001", "10001", "10001", "10001", "10001", "11110"],
    "T": ["11111", "00100", "00100", "00100", "00100", "00100", "00100"],
    "I": ["11111", "00100", "00100", "00100", "00100", "00100", "11111"],
    "P": ["11110", "10001", "10001", "11110", "10000", "10000", "10000"],
}
text, s = "ROADTRIP", 2
total = len(text) * 6 * s - s
ox, oy = (W - total) // 2, 6
for shadow, colour in ((True, (120, 20, 70)), (False, (255, 250, 240))):
    d = 2 if shadow else 0
    for i, ch in enumerate(text):
        for r, row in enumerate(FONT[ch]):
            for c, bit in enumerate(row):
                if bit == "1":
                    for yy in range(s):
                        for xx in range(s):
                            put(ox + i * 6 * s + c * s + xx + d, oy + r * s + yy + d, colour)

# rounded corners
R = 5
for y in range(H):
    for x in range(W):
        dx = R - x if x < R else x - (W - 1 - R) if x > W - 1 - R else 0
        dy = R - y if y < R else y - (H - 1 - R) if y > H - 1 - R else 0
        if dx > 0 and dy > 0 and dx * dx + dy * dy > R * R:
            px[y][x] = (0, 0, 0, 0)


def png(path):
    raw = b"".join(b"\0" + bytes(v for p in row for v in p) for row in px)

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 6, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


png(OUT)
print("wrote", OUT)
