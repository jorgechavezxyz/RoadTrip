#!/usr/bin/env python3
"""Draws the 3DS icon (48x48, for the .3dsx/.cia SMDH): the same road and
striped sunset as the PSP icon (tools/make_icon.py), without the name, which
the Home Menu shows beside it. Original art, made here pixel by pixel.

    python3 tools/make_icon_3ds.py [assets/icon_3ds.png]
"""
import os
import struct
import sys
import zlib

W = H = 48
OUT = sys.argv[1] if len(sys.argv) > 1 else "assets/icon_3ds.png"
HORIZON = 26
px = [[(0, 0, 0, 255)] * W for _ in range(H)]


def put(x, y, c):
    if 0 <= x < W and 0 <= y < H:
        px[y][x] = c if len(c) == 4 else (*c, 255)


def mix(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


for y in range(HORIZON):
    c = mix((22, 16, 52), (210, 60, 130), (y / HORIZON) ** 1.6)
    for x in range(W):
        put(x, y, c)
for x, y in [(5, 6), (12, 11), (39, 5), (43, 13), (33, 9), (20, 4)]:
    put(x, y, (255, 240, 220))

cx, r = 24, 13
for y in range(HORIZON - r, HORIZON):
    for x in range(cx - r, cx + r + 1):
        if (x - cx) ** 2 + (y - HORIZON) ** 2 <= r * r:
            d = HORIZON - y
            if d < 8 and d % 3 == 1:
                continue  # stripe
            put(x, y, mix((255, 220, 90), (255, 110, 60), 1 - d / r))

for y in range(HORIZON, H):
    for x in range(W):
        put(x, y, (24, 14, 40))
for k in range(-6, 7):
    for y in range(HORIZON, H):
        t = (y - HORIZON) / (H - HORIZON)
        put(int(cx + k * 2 + k * 9 * t), y, (90, 40, 120))
for y in (27, 29, 32, 36, 42):
    for x in range(W):
        put(x, y, (90, 40, 120))

for y in range(HORIZON, H):
    t = (y - HORIZON) / (H - HORIZON)
    half = 1 + t * 15
    for x in range(int(cx - half), int(cx + half) + 1):
        put(x, y, (46, 44, 62))
    put(int(cx - half), y, (240, 240, 250))
    put(int(cx + half), y, (240, 240, 250))
    if int((t ** .6) * 7) % 2 == 0:
        w = max(1, int(t * 3))
        for x in range(cx - w // 2, cx - w // 2 + w):
            put(x, y, (255, 210, 70))

R = 4
for y in range(H):
    for x in range(W):
        dx = R - x if x < R else x - (W - 1 - R) if x > W - 1 - R else 0
        dy = R - y if y < R else y - (H - 1 - R) if y > H - 1 - R else 0
        if dx > 0 and dy > 0 and dx * dx + dy * dy > R * R:
            px[y][x] = (0, 0, 0, 0)

raw = b"".join(b"\0" + bytes(v for p in row for v in p) for row in px)


def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)


os.makedirs(os.path.dirname(OUT) or ".", exist_ok=True)
with open(OUT, "wb") as f:
    f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))
print("wrote", OUT)
