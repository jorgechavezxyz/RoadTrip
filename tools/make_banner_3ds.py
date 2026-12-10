#!/usr/bin/env python3
"""Draws the 3DS HOME Menu banner for the .cia (256x128 PNG) and its short
chime (WAV): the same road and striped sunset as the icon
(tools/make_icon_3ds.py), wider, with ROADTRIP in pixel letters above.
Original art and sound, made here sample by sample.

    python3 tools/make_banner_3ds.py [assets/banner_3ds.png] [assets/banner_3ds.wav]
"""
import math
import os
import struct
import sys
import wave
import zlib

W, H = 256, 128
OUT = sys.argv[1] if len(sys.argv) > 1 else "assets/banner_3ds.png"
WAV = sys.argv[2] if len(sys.argv) > 2 else "assets/banner_3ds.wav"
HORIZON = 76
px = [[(0, 0, 0)] * W for _ in range(H)]


def put(x, y, c):
    if 0 <= x < W and 0 <= y < H:
        px[y][x] = c


def mix(a, b, t):
    t = max(0.0, min(1.0, t))
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


# sky
for y in range(HORIZON):
    c = mix((22, 16, 52), (210, 60, 130), (y / HORIZON) ** 1.6)
    for x in range(W):
        put(x, y, c)
for i in range(40):
    x, y = (i * 97 + 13) % W, (i * 53 + 7) % 46
    put(x, y, (255, 240, 220) if i % 3 else (180, 170, 220))

# striped sun
cx, r = W // 2, 34
for y in range(HORIZON - r, HORIZON):
    for x in range(cx - r, cx + r + 1):
        if (x - cx) ** 2 + (y - HORIZON) ** 2 <= r * r:
            d = HORIZON - y
            if d < 20 and d % 6 in (2, 3):
                continue
            put(x, y, mix((255, 220, 90), (255, 110, 60), 1 - d / r))

# ground grid
for y in range(HORIZON, H):
    for x in range(W):
        put(x, y, (24, 14, 40))
for k in range(-16, 17):
    for y in range(HORIZON, H):
        t = (y - HORIZON) / (H - HORIZON)
        put(int(cx + k * 6 + k * 22 * t), y, (90, 40, 120))
y, step = HORIZON + 1, 2
while y < H:
    for x in range(W):
        put(x, y, (90, 40, 120))
    y += step
    step += 2

# road
for y in range(HORIZON, H):
    t = (y - HORIZON) / (H - HORIZON)
    half = 2 + t * 60
    for x in range(int(cx - half), int(cx + half) + 1):
        put(x, y, (46, 44, 62))
    for e in (int(cx - half), int(cx + half)):
        put(e, y, (240, 240, 250))
        put(e + (1 if e < cx else -1), y, (240, 240, 250))
    if int((t ** .6) * 9) % 2 == 0:
        w = max(1, int(t * 7))
        for x in range(cx - w // 2, cx - w // 2 + w):
            put(x, y, (255, 210, 70))

# ROADTRIP in 5x7 pixel letters, scaled, with a drop shadow
FONT = {
    "R": ["1111.", "1...1", "1...1", "1111.", "1.1..", "1..1.", "1...1"],
    "O": [".111.", "1...1", "1...1", "1...1", "1...1", "1...1", ".111."],
    "A": [".111.", "1...1", "1...1", "11111", "1...1", "1...1", "1...1"],
    "D": ["1111.", "1...1", "1...1", "1...1", "1...1", "1...1", "1111."],
    "T": ["11111", "..1..", "..1..", "..1..", "..1..", "..1..", "..1.."],
    "I": ["11111", "..1..", "..1..", "..1..", "..1..", "..1..", "11111"],
    "P": ["1111.", "1...1", "1...1", "1111.", "1....", "1....", "1...."],
}
TEXT, S, GAP = "ROADTRIP", 4, 1
width = len(TEXT) * (5 + GAP) * S - GAP * S
x0, y0 = (W - width) // 2, 8
for dx, dy, shadow in ((3, 3, True), (0, 0, False)):
    for n, ch in enumerate(TEXT):
        for row, bits in enumerate(FONT[ch]):
            for col, b in enumerate(bits):
                if b != "1":
                    continue
                for yy in range(S):
                    for xx in range(S):
                        X = x0 + (n * (5 + GAP) + col) * S + xx + dx
                        Y = y0 + row * S + yy + dy
                        if shadow:
                            put(X, Y, (30, 10, 40))
                        else:
                            put(X, Y, mix((255, 250, 235), (255, 190, 90), (row * S + yy) / (7 * S)))

raw = b"".join(b"\0" + bytes(v for p in row for v in p) for row in px)


def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)


os.makedirs(os.path.dirname(OUT) or ".", exist_ok=True)
with open(OUT, "wb") as f:
    f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))
print("wrote", OUT)

# chime: a rising major arpeggio with soft bell partials, under 3 seconds
RATE, LENGTH = 32000, 2.4
notes = [(0.00, 523.25), (0.16, 659.25), (0.32, 783.99), (0.48, 1046.50)]
frames = bytearray()
for i in range(int(RATE * LENGTH)):
    t = i / RATE
    v = 0.0
    for start, f in notes:
        if t >= start:
            u = t - start
            env = math.exp(-u * 2.6) * min(1.0, u * 200)
            v += env * (math.sin(2 * math.pi * f * u) + 0.35 * math.sin(2 * math.pi * f * 2.01 * u) * math.exp(-u * 4))
    v *= 0.22 * min(1.0, (LENGTH - t) * 4)
    frames += struct.pack("<h", int(max(-1.0, min(1.0, v)) * 32767))
with wave.open(WAV, "wb") as w:
    w.setnchannels(1)
    w.setsampwidth(2)
    w.setframerate(RATE)
    w.writeframes(bytes(frames))
print("wrote", WAV)
