#!/usr/bin/env python3
"""Synthesises the game sound clips: pieces on boards, cards, chips and the
arena games' hits. Every sound is original, made here from noise bursts
ringing through tuned resonators (the way a knock on wood or slate rings)
and simple tones.

    python3 tools/make_sounds.py [src/audio_data]

Writes 22050 Hz mono G.711 mu-law (.ulaw), the format src/audio.c plays.
"""
import math
import os
import random
import sys

RATE = 22050
OUT = sys.argv[1] if len(sys.argv) > 1 else "src/audio_data"


def silence(seconds):
    return [0.0] * int(seconds * RATE)


def noise(n, seed):
    rng = random.Random(seed)
    return [rng.uniform(-1, 1) for _ in range(n)]


def resonator(x, freq, q, gain=1.0):
    """RBJ band-pass (0 dB peak): a mode that rings when struck."""
    w = 2 * math.pi * freq / RATE
    alpha = math.sin(w) / (2 * q)
    b0, b2 = alpha, -alpha
    a0, a1, a2 = 1 + alpha, -2 * math.cos(w), 1 - alpha
    b0, b2, a1, a2 = b0 / a0, b2 / a0, a1 / a0, a2 / a0
    y, x1, x2, y1, y2 = [], 0.0, 0.0, 0.0, 0.0
    for s in x:
        out = b0 * s + b2 * x2 - a1 * y1 - a2 * y2
        x2, x1, y2, y1 = x1, s, y1, out
        y.append(out * gain)
    return y


def lowpass(x, freq):
    k = 1 - math.exp(-2 * math.pi * freq / RATE)
    y, last = [], 0.0
    for s in x:
        last += k * (s - last)
        y.append(last)
    return y


def highpass(x, freq):
    low = lowpass(x, freq)
    return [a - b for a, b in zip(x, low)]


def envelope(x, attack, decay):
    """Linear attack (s), then exponential decay with time constant (s)."""
    a = max(1, int(attack * RATE))
    return [s * (i / a if i < a else math.exp(-(i - a) / (decay * RATE))) for i, s in enumerate(x)]


def add(*tracks, at=None):
    at = at or [0] * len(tracks)
    n = max(int(t * RATE) + len(x) for x, t in zip(tracks, at))
    out = [0.0] * n
    for x, t in zip(tracks, at):
        o = int(t * RATE)
        for i, s in enumerate(x):
            out[o + i] += s
    return out


def scale(x, k):
    return [s * k for s in x]


def tone(seconds, f0, f1=None, harmonics=(1.0,), decay=0.1, attack=0.002):
    f1 = f0 if f1 is None else f1
    n = int(seconds * RATE)
    out, phase = [], 0.0
    for i in range(n):
        f = f0 + (f1 - f0) * i / n
        phase += 2 * math.pi * f / RATE
        out.append(sum(h * math.sin(phase * (k + 1)) for k, h in enumerate(harmonics)))
    return envelope(out, attack, decay)


def strike(modes, seconds, burst=0.003, seed=1, body=None):
    """A short noise burst exciting a set of (freq, q, gain) modes."""
    n = int(seconds * RATE)
    hit = envelope(noise(int(burst * RATE), seed), 0.0003, burst / 3) + [0.0] * (n - int(burst * RATE))
    out = [0.0] * n
    for freq, q, gain in modes:
        ring = resonator(hit, freq, q, gain)
        for i in range(n):
            out[i] += ring[i]
    if body:
        thump = tone(seconds, body[0], body[1], decay=body[2])
        out = [a + b * body[3] for a, b in zip(out, thump)]
    # end every clip on silence
    fade = int(0.012 * RATE)
    for i in range(fade):
        out[n - 1 - i] *= i / fade
    return out


def normalise(x, peak):
    top = max(abs(s) for s in x) or 1
    return [s * peak / top for s in x]


def ulaw(sample):
    sign = 0x80 if sample < 0 else 0
    sample = min(abs(int(sample)), 32635) + 0x84
    exponent, mask = 7, 0x4000
    while exponent and not sample & mask:
        exponent -= 1
        mask >>= 1
    mantissa = (sample >> (exponent + 3)) & 0x0F
    return ~(sign | exponent << 4 | mantissa) & 0xFF


def save(name, x, peak=2300):
    x = normalise(x, peak)
    with open(os.path.join(OUT, name + ".ulaw"), "wb") as f:
        f.write(bytes(ulaw(s) for s in x))


# ---- board games ----

def chess_move(seed=3):
    # a felted wooden piece set down on a wooden board: a dull thump and a knock
    return strike([(190, 5, 1.0), (440, 9, .55), (1010, 13, .32), (2350, 9, .12)], .2, .004, seed,
                  body=(110, 70, .035, .9))


def chess_take():
    knock = strike([(640, 12, 1.0), (1480, 16, .6), (2950, 12, .3)], .14, .002, 11)
    return add(scale(knock, .8), chess_move(5), at=[0, .045])


def checker_move(seed=7):
    # a hard disc tapped down
    return strike([(1150, 18, 1.0), (2650, 22, .55), (4300, 15, .25)], .12, .002, seed,
                  body=(300, 220, .02, .5))


def checker_take():
    return add(checker_move(8), scale(checker_move(9), .85), at=[0, .085])


def go_place():
    # slate on a thick wooden board: a bright, clean click with the board below
    return strike([(1950, 28, 1.0), (3150, 32, .7), (5250, 22, .35), (340, 7, .5)], .22, .001, 13,
                  body=(180, 150, .03, .35))


def go_capture():
    clicks, times, rng = [], [], random.Random(5)
    t = 0.0
    for k in range(6):
        f = 2300 + rng.uniform(-400, 600)
        clicks.append(scale(strike([(f, 26, 1.0), (f * 1.62, 30, .5)], .08, .001, 20 + k), .45 + .1 * rng.random()))
        times.append(t)
        t += .035 + rng.random() * .05
    return add(go_place(), *clicks, at=[0] + [.12 + x for x in times])


def reversi_place():
    # a plastic disc pressed down, then its outflanked neighbours ticking over
    snap = strike([(1500, 12, 1.0), (3300, 10, .45)], .12, .002, 17, body=(210, 160, .025, .6))
    ticks = [scale(strike([(2400 + 180 * k, 20, 1.0), (4800, 18, .3)], .05, .001, 30 + k), .45)
             for k in range(4)]
    return add(snap, *ticks, at=[0, .07, .12, .17, .22])


def shogi_move(seed=19):
    # a sharp wooden snap
    return strike([(1250, 15, 1.0), (2900, 18, .55), (620, 7, .5)], .16, .0015, seed,
                  body=(240, 180, .025, .45))


def shogi_take():
    lift = scale(strike([(1800, 14, 1.0)], .05, .001, 21), .3)
    return add(lift, shogi_move(23), at=[0, .05])


def xiangqi_move(seed=25):
    # a thick wooden disc on the board
    return strike([(700, 10, 1.0), (1520, 12, .55), (320, 6, .6)], .2, .003, seed,
                  body=(150, 110, .035, .55))


def xiangqi_take():
    clack = strike([(900, 14, 1.0), (2100, 16, .55), (3700, 14, .25)], .12, .002, 27)
    return add(scale(clack, .9), xiangqi_move(29), at=[0, .04])


def lift():
    # a piece picked up: a light tock and a breath of air
    tock = scale(strike([(1350, 9, 1.0), (2700, 10, .3)], .07, .001, 31), .7)
    air = envelope(highpass(noise(int(.09 * RATE), 33), 2500), .03, .025)
    return add(tock, scale(air, .25))


# ---- cards ----

def card_deal():
    # a flick through the air and a light landing
    n = int(.07 * RATE)
    swish = envelope(resonator(noise(n, 41), 4200, 1.4), .012, .018)
    land = strike([(900, 3, 1.0), (2600, 3, .4)], .05, .003, 43)
    return add(scale(swish, 1.0), scale(land, .35), at=[0, .03])


def card_play():
    # a card slapped down on felt
    n = int(.09 * RATE)
    slap = envelope(lowpass(noise(n, 45), 3500), .001, .014)
    thump = tone(.08, 150, 90, decay=.02)
    return add(slap, scale(thump, .5))


def card_shuffle():
    # a riffle: many card edges slapping, quick then slower
    clips, times, t, rng = [], [], 0.0, random.Random(47)
    for k in range(28):
        f = 3300 + rng.uniform(-600, 600)
        clips.append(scale(strike([(f, 4, 1.0)], .012, .0008, 50 + k), .5 + .5 * rng.random()))
        times.append(t)
        t += .011 + .0005 * k
    bridge = envelope(resonator(noise(int(.18 * RATE), 49), 2600, 1.2), .06, .05)
    return add(*clips, scale(bridge, .5), at=times + [t + .02])


def chips():
    # ceramic chips knocking together
    def clink(seed, k):
        return strike([(2950 * k, 40, 1.0), (4380 * k, 45, .6), (6150 * k, 38, .35)], .14, .0008, seed)
    return add(clink(61, 1.0), scale(clink(63, 1.06), .7), scale(clink(65, .97), .45), at=[0, .05, .085])


def note(freq, seconds, harmonics=(1, .45, .2, .1), decay=.09):
    return tone(seconds, freq, harmonics=harmonics, decay=decay)


def call_out():
    # a bright rising call for the last card
    notes = [note(784, .12), note(988, .12), note(1175, .12), note(1568, .3, decay=.14)]
    return add(*notes, at=[0, .06, .12, .18])


def challenge():
    # two heavy hits: someone is called out
    def hit(f):
        return add(note(f, .3, (1, .7, .5, .35, .2), .08), scale(strike([(180, 4, 1.0)], .2, .004, 67), .5))
    return add(hit(110), scale(hit(104), 1.1), at=[0, .18])


def cascade():
    # the foundations complete: a run of chimes falling
    freqs = [2093, 1760, 1568, 1319, 1175, 1047, 880, 784, 659, 523]
    return add(*[scale(note(f, .5, (1, .3, .12), .16), .7 + .03 * i) for i, f in enumerate(freqs)],
               at=[i * .07 for i in range(len(freqs))])


# ---- arena games ----

def slurp():
    # a little blip as a glowing orb is eaten
    return tone(.07, 520, 1240, harmonics=(1, .25), decay=.02)


def gulp():
    # a soft, wet swallow
    n = int(.16 * RATE)
    body = tone(.16, 330, 110, harmonics=(1, .3), decay=.05)
    wobble = [s * (1 + .5 * math.sin(2 * math.pi * 28 * i / RATE)) for i, s in enumerate(body)]
    bubble = scale(tone(.05, 900, 1500, decay=.012), .35)
    return add(wobble[:n], bubble, at=[0, .09])


def shot():
    # a cannon: a punchy low kick and a crack
    kick = tone(.1, 190, 55, harmonics=(1, .3), decay=.03, attack=.001)
    crack = envelope(highpass(noise(int(.05 * RATE), 71), 1800), .0005, .008)
    return add(kick, scale(crack, .55))


def hit():
    # a bullet striking armour
    crunch = envelope(resonator(noise(int(.09 * RATE), 73), 900, 2.2), .001, .02)
    ping = tone(.09, 1400, 1100, harmonics=(1, .4), decay=.018)
    return add(crunch, scale(ping, .35))


def shatter():
    # a shape breaking into pieces
    rng = random.Random(75)
    pings = [scale(strike([(rng.uniform(2200, 5200), 30, 1.0)], .12, .001, 80 + k), .4 + .4 * rng.random())
             for k in range(7)]
    crash = envelope(highpass(noise(int(.16 * RATE), 77), 1200), .001, .035)
    return add(crash, *pings, at=[0] + [rng.uniform(0, .09) for _ in pings])


def card_flip():
    # a card snapped face up
    snap = envelope(resonator(noise(int(.04 * RATE), 91), 3000, 1.8), .001, .01)
    tick = tone(.05, 1900, 1500, decay=.012)
    return add(snap, scale(tick, .3))


def foundation():
    # a card settling home: a bright tick and a high ping
    return add(card_play(), scale(note(2093, .25, (1, .3), .08), .45), at=[0, .03])


def book():
    # four of a kind laid down
    return add(*[note(f, .35, (1, .4, .15), .12) for f in (659, 831, 988, 1319)], at=[0, .07, .14, .21])


def bust():
    # over twenty-one: a sagging buzz
    return add(tone(.38, 330, 150, harmonics=(1, .6, .4, .3), decay=.2),
               scale(tone(.38, 312, 140, harmonics=(1, .5, .3), decay=.2), .7))


def action():
    # a skip, reverse or draw card: a quick zap
    return add(tone(.16, 600, 1800, harmonics=(1, .4, .2), decay=.07),
               scale(envelope(highpass(noise(int(.06 * RATE), 93), 2500), .001, .02), .4))


def your_turn():
    # a soft two-note prompt
    return add(note(880, .22, (1, .2), .09), note(1175, .3, (1, .2), .12), at=[0, .09])


def trophy():
    # an achievement: a rising sparkle of bells over a warm chord
    chord = add(*[scale(note(f, .9, (1, .3, .1), .35), .5) for f in (523, 659, 784)])
    bells = add(*[note(f, .45, (1, .5, .2), .14) for f in (1047, 1319, 1568, 2093)], at=[0, .07, .14, .21])
    return add(chord, bells, at=[0, .02])


def confetti():
    # a party popper: a pop, a paper hiss, and a scatter of tiny ticks
    pop = add(tone(.08, 220, 90, harmonics=(1, .4), decay=.025, attack=.001),
              scale(envelope(highpass(noise(int(.03 * RATE), 97), 900), .0005, .008), .8))
    hiss = scale(envelope(highpass(noise(int(.5 * RATE), 98), 4000), .01, .18), .3)
    rng = random.Random(99)
    ticks = [scale(strike([(rng.uniform(3000, 6500), 25, 1.0)], .05, .001, 120 + k), .25) for k in range(10)]
    return add(pop, hiss, *ticks, at=[0, .02] + [.05 + rng.uniform(0, .45) for _ in ticks])


def sad_horn():
    # losing: a muted trumpet sighing down four notes, "wah, wah, wah,
    # waaah", the last one long, wobbling and sagging flat. Each note is a
    # brassy stack of harmonics whose brightness swells and closes like a
    # plunger mute opening and shutting over the bell.
    notes = [(392.0, .40, False), (370.0, .40, False), (349.2, .40, False), (329.6, 1.35, True)]
    out, at, t0 = [], [], 0.0
    for k, (f, length, last) in enumerate(notes):
        n = int(length * RATE)
        x, phase = [], 0.0
        for i in range(n):
            t = i / RATE
            u = i / n
            freq = f
            if last:
                # vibrato that widens, and the pitch sagging down at the end
                freq *= 1 + .012 * min(1, t / .3) * math.sin(2 * math.pi * 5.5 * t) - .035 * max(0, u - .6) ** 2
            phase += 2 * math.pi * freq / RATE
            # the mute: closed, opening, then closing again ("wah")
            wah = math.sin(math.pi * min(1, u * (1.6 if not last else 1.0))) ** .8
            if last:
                wah = .55 + .45 * math.sin(math.pi * min(1, t / .5)) * (1 - .5 * u)
            bright = .25 + .5 * wah
            v = 0.0
            for h in range(1, 11):
                v += bright ** (h - 1) * math.sin(phase * h) / h ** .3
            # tongued attack and a soft release
            a = min(1, t / .025) * min(1, (n - i) / (.06 * RATE))
            if last:
                a *= 1 - .55 * u
            x.append(v * a)
        breath = scale(envelope(lowpass(noise(n, 300 + k), 1800), .02, length * .6), .04)
        out.append(add(x, breath))
        at.append(t0)
        t0 += length + .03
    return lowpass(add(*out, at=at), 3200)


def denied():
    # a dull wooden knock
    return strike([(180, 8, 1.0), (420, 10, .4)], .12, .002, 95)


SOUNDS = {
    "chess_move": (chess_move(), 2300), "chess_take": (chess_take(), 2500),
    "checker_move": (checker_move(), 2100), "checker_take": (checker_take(), 2300),
    "go_place": (go_place(), 2300), "go_capture": (go_capture(), 2400),
    "reversi_place": (reversi_place(), 2200),
    "shogi_move": (shogi_move(), 2300), "shogi_take": (shogi_take(), 2400),
    "xiangqi_move": (xiangqi_move(), 2300), "xiangqi_take": (xiangqi_take(), 2500),
    "lift": (lift(), 1300),
    "card_deal": (card_deal(), 1500), "card_play": (card_play(), 2100),
    "card_shuffle": (card_shuffle(), 1800), "chips": (chips(), 1700),
    "call_out": (call_out(), 1900), "challenge": (challenge(), 2400), "cascade": (cascade(), 1700),
    "slurp": (slurp(), 900), "gulp": (gulp(), 2000), "shot": (shot(), 2300),
    "hit": (hit(), 2000), "shatter": (shatter(), 2100),
    "card_flip": (card_flip(), 1500), "foundation": (foundation(), 1900), "book": (book(), 1700),
    "bust": (bust(), 1800), "action": (action(), 1600), "your_turn": (your_turn(), 1200),
    "knock": (denied(), 1600), "trophy": (trophy(), 1900),
    "confetti": (confetti(), 2000), "sad_horn": (sad_horn(), 2100),
}

os.makedirs(OUT, exist_ok=True)
for name, (samples, peak) in SOUNDS.items():
    save(name, samples, peak)
print("wrote %d sounds to %s" % (len(SOUNDS), OUT))
