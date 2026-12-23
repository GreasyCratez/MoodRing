"""MoodRing's PEDAL / HIDDEN page as a stomp3d scene (0.4.0): the artwork, the hardware, in the flat page's own positions.
The lilac pedal and its plum hidden-options panel lie side by side on the desk. make_skin.py --scene exports it,
tools/stomp3d/bake.py bakes it into tools/chassis/. MIT, (c) 2026 GreasyCratez.
"""
import math
import os
import random
import sys

from PIL import Image, ImageChops, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "stomp3d"))
import stomp3d  # noqa: E402
import gc_mark  # noqa: E402
import skin  # noqa: E402

SEMI = os.path.join(HERE, "fonts", "BarlowSemiCondensed-SemiBold.ttf")

FACE = (10, 6, 612, 616)
HID = (658, 6, 612, 616)
STRIP = 204
K1Y, K2Y = 64, 232
KNOB, CLOCK_KNOB, RAMP_KNOB = 82, 70, 66
NAME_DY, WIN_DY = 51, 79                 # printed name / value window centres below a knob's centre
WIN_W, WIN_H = 108, 27
TOG_Y = 384
LEG_Y = 429                              # legends under the toggles
LET_Y0, LET_Y1 = 452, 498
LED_Y, FS_Y, FS = 520, 574, 72
PRE_Y = 568
RS_Y = 492                               # RAMP SPEED
KEY_Y = 552

LILAC, LILAC_LO = (205, 160, 204), (180, 132, 180)
PLUM = (62, 22, 70)
ART = (112, 60, 122)
CREAM = (255, 240, 250)
HID_C, HID_LO = (70, 36, 78), (46, 22, 54)
HTEXT = (250, 230, 247)
HLINE = (226, 184, 224)


def cx(panel, col):
    return panel[0] + STRIP // 2 + STRIP * col


def drop(d, x, y, s, fill):
    d.ellipse([x - s * .5, y - s * .1, x + s * .5, y + s * .9], fill=fill)
    d.polygon([(x - s * .47, y + s * .32), (x, y - s * .75), (x + s * .47, y + s * .32)], fill=fill)


def ring(d, x, y, s, fill, w=2.5):
    d.arc([x - s * .55, y - s * .55, x + s * .55, y + s * .55], 300, 230, fill=fill, width=w)


def wave(d, kind, x, y, w, h, fill, width=2.2):
    lv = [random.Random(3 + i).random() for i in range(6)]
    pts = []
    for i in range(61):
        t = i / 60
        k = min(4, int(t * 5))
        f = t * 5 - k
        v = (1 - abs(2 * ((2 * t) % 1) - 1), 1.0 if (2 * t) % 1 < .5 else 0.0, .5 - .5 * math.cos(4 * math.pi * t),
             lv[min(5, int(t * 6))], lv[k] + (lv[k + 1] - lv[k]) * (.5 - .5 * math.cos(math.pi * f)))[kind]
        if kind in (1, 3) and pts:
            pts.append((x + w * t, pts[-1][1]))
        pts.append((x + w * t, y + h * (1 - v)))
    d.line(pts, fill=fill, width=width)


def build(widgets):
    """widgets = make_skin.face_widgets(): every live control in flat positions."""
    sc = stomp3d.Scene(
        slabs=[dict(id="face", rect=list(FACE), height=.95, radius=30, color=LILAC, color2=LILAC_LO, finish="flake",
                    flake_color=(255, 236, 252), finish_opts=dict(flake_amount=.16),
                    jacks=[[-1, 330], [-1, 440], [1, 330], [1, 440]], dips=[[148, 300], [332, 484]]),
               dict(id="hidden", rect=list(HID), height=.42, radius=24, color=HID_C, color2=HID_LO, finish="satin", bevel=.07)],
        styles={"pearl": dict(shape="dome", height=.30, skirt=(206, 158, 200), cap_color=(232, 192, 228), cap=.76)})
    pr = sc.print
    # ---- the pedal: the big striped moon behind the letters
    mx, my, mr = FACE[0] + FACE[2] / 2, TOG_Y + 356, 306
    K = stomp3d.K
    clip = Image.new("L", pr.im.size, 0)
    ImageDraw.Draw(clip).rounded_rectangle([v * K for v in (FACE[0] + 9, FACE[1] + 9, FACE[0] + FACE[2] - 9, FACE[1] + FACE[3] - 9)], radius=24 * K, fill=255)
    with pr.layer(mask=clip) as d:
        d.ellipse([mx - mr, my - mr, mx + mr, my + mr], fill=ART + (255,))
    moon = Image.new("L", pr.im.size, 0)
    ImageDraw.Draw(moon).ellipse([v * K for v in (mx - mr, my - mr, mx + mr, my + mr)], fill=255)
    with pr.layer(opacity=.8, mask=ImageChops.multiply(moon, clip)) as d:       # halftone lines, thinning to the right
        for k in range(0, 40):
            y = my - mr + 8 * k + 4
            d.polygon([(mx - mr, y - 2.4), (mx + mr * .8, y - .2), (mx + mr * .8, y + .2), (mx - mr, y + 2.4)], fill=(150, 96, 158, 255))
    # M  O O  D
    m0 = cx(FACE, 0)
    d, lw = pr.d, 5
    d.line([(m0 - 26, LET_Y1), (m0 - 26, LET_Y0), (m0, LET_Y0 + 36), (m0 + 26, LET_Y0), (m0 + 26, LET_Y1)], fill=CREAM, width=lw)
    o = cx(FACE, 1)
    for dx in (-21, 21):
        d.ellipse([o + dx - 15, LET_Y0, o + dx + 15, LET_Y1], outline=CREAM, width=lw)
    dd = cx(FACE, 2) - 26
    d.pieslice([dd - 21, LET_Y0, dd + 51, LET_Y1], 270, 90, fill=ART)           # RING reads on plum, not on the moon's edge
    d.rectangle([dd, LET_Y0, dd + 15, LET_Y1], fill=ART)
    d.line([(dd, LET_Y1), (dd, LET_Y0), (dd + 14, LET_Y0)], fill=CREAM, width=lw)
    d.line([(dd, LET_Y1), (dd + 14, LET_Y1)], fill=CREAM, width=lw)
    d.arc([dd - 21, LET_Y0 - 2.5, dd + 51, LET_Y1 + 2.5], 270, 90, fill=CREAM, width=lw)
    pr.text((dd + 24, (LET_Y0 + LET_Y1) / 2), "RING", SEMI, 19, CREAM, track=.2)
    # channel frames and names
    for col in (0, 2):
        c = cx(FACE, col)
        d.rounded_rectangle([c - 90, 15, c + 90, 332], radius=26, outline=PLUM, width=2.4)
    for c, r, t in ((0, 0, "TIME"), (0, 1, "MODIFY"), (1, 0, "MIX (RAMP)"), (1, 1, "CLOCK"), (2, 0, "LENGTH"), (2, 1, "MODIFY")):
        pr.text((cx(FACE, c), (K1Y, K2Y)[r] + NAME_DY + (15 if t == "CLOCK" else 0)), t, SEMI, 23, PLUM, track=1.8)
    drop(d, cx(FACE, 0) - 56, K2Y + NAME_DY - 2, 13, PLUM)
    ring(d, cx(FACE, 2) - 60, K2Y + NAME_DY, 16, PLUM, 3)
    # clock scale: each name at the centre of its step's range
    for t, v in zip(("2k", "3k", "4k", "6k", "8k", "12k", "16k", "24k", "32k", "48k", "64k"), (2, 10, 22, 34.5, 47, 61.5, 76.5, 89.5, 102.5, 115.5, 124.5)):
        a = math.radians(-150 + 300 * v / 127)
        s, k = math.sin(a), -math.cos(a)
        pr.text((cx(FACE, 1) + s * (74 if k > .5 else 68), K2Y + k * 55), t, SEMI, 17.5, PLUM, track=.2)
    pr.text((cx(FACE, 1) - 1, 606), "PRESET", SEMI, 17.5, CREAM, track=2)
    drop(d, cx(FACE, 0) - 58, FS_Y + 22, 13, CREAM)
    ring(d, cx(FACE, 2) + 60, FS_Y + 24, 17, CREAM, 3)
    pr.mark(gc_mark, cx(FACE, 1) - 70, 594, 56, CREAM)
    # ---- the hidden panel, place for place like the pedal's hidden menu
    d.rounded_rectangle([HID[0] + 9, HID[1] + 9, HID[0] + HID[2] - 9, HID[1] + HID[3] - 9], radius=17, outline=HLINE + (255,), width=1.2)
    for c in (1, 2):
        for y in range(28, 600, 9):
            d.ellipse([HID[0] + STRIP * c - 1.1, y, HID[0] + STRIP * c + 1.1, y + 2.2], fill=(150, 104, 154))
    pr.text((HID[0] + 23, 530), "HIDDEN OPTIONS", SEMI, 17.5, HLINE, track=3.4, angle=90)
    for c, names in enumerate((("STEREO WIDTH", "TONE", "SYNC"), ("RAMP WAVE", "BALANCE", "SPREAD SOLO"), ("FADE", "DIRECT LOOP", "LOOP SIZE"))):
        x = cx(HID, c)
        pr.text((x, K1Y + NAME_DY), names[0], SEMI, 20, HTEXT, track=1.4)
        pr.text((x, K2Y + NAME_DY), names[1], SEMI, 20, HTEXT, track=1.4)
        pr.text((x, TOG_Y - 38), names[2], SEMI, 19, HTEXT, track=1.6)
    c0, c1, c2 = (cx(HID, c) for c in range(3))
    for n, s in ((1, -1), (3, 1)):                                       # stereo width: narrow .. wide
        for k in range(n):
            r = 5 + 5 * k
            d.arc([c0 + s * 55 - r, K1Y + 8 - r, c0 + s * 55 + r, K1Y + 8 + r], -55 if s > 0 else 125, 55 if s > 0 else 235, fill=HLINE, width=2.2)
    pr.text((c0 + 68, K2Y - 43), "DARKER", SEMI, 17.5, HLINE, track=.6)
    for k in range(8):                                                   # tone: a small sun at the bright end
        a = math.tau * k / 8
        d.line([(c0 - 58 + math.cos(a) * 5, K2Y + 30 + math.sin(a) * 5), (c0 - 58 + math.cos(a) * 9.5, K2Y + 30 + math.sin(a) * 9.5)], fill=HLINE, width=2.2)
    for k, (dx, dy) in enumerate(((-64, 28), (-67, -12), (0, 0), (67, -12), (64, 28))):
        if k != 2:
            wave(d, k, c1 + dx - 13, K1Y + dy - 8, 26, 15, HLINE)
            pr.note("ramp wave icon", (c1 + dx - 13, K1Y + dy - 8, c1 + dx + 13, K1Y + dy + 7))
    pr.text((c1, K2Y - 64), "EVEN", SEMI, 17.5, HLINE, track=.8)
    drop(d, c1 - 57, K2Y + 26, 12, HLINE)
    ring(d, c1 + 57, K2Y + 30, 16, HLINE, 2.6)
    for k in range(6):                                                   # fade: dots growing to infinity
        a = math.radians(-150 + 300 * k / 5)
        rr = 2 + k * .75
        if k not in (2, 3, 5):
            d.ellipse([c2 + math.sin(a) * 56 - rr, K1Y - math.cos(a) * 42 - rr, c2 + math.sin(a) * 56 + rr, K1Y - math.cos(a) * 42 + rr], fill=HLINE)
    pr.text((c2 + 74, K1Y + 32), "\u221e", SEMI, 27, HLINE)
    pr.text((c2 - 66, K2Y + 32), "NONE", SEMI, 17.5, HLINE, track=.6)
    pr.text((c2 + 66, K2Y + 32), "UNITY", SEMI, 17.5, HLINE, track=.6)
    pr.text((c0, KEY_Y - 62), "WET HOLD", SEMI, 18, HTEXT, track=1.6)
    pr.text((c2, KEY_Y - 62), "LOOP HOLD", SEMI, 18, HTEXT, track=1.6)
    pr.text((c1, RS_Y + 48), "RAMP SPEED", SEMI, 20, HTEXT, track=1.4)
    pr.text((c1, 599), "= MIX WHILE RAMPING", SEMI, 17.5, HLINE, track=.6)
    d.line([(c0, LEG_Y - 7), (c0, LEG_Y + 7)], fill=(150, 104, 154), width=1.6)       # keeps LOOP>WET and WET>LOOP apart
    # ---- hardware from the live table
    on_face = lambda w: w["cx"] < 640  # noqa: E731
    skin.scene(sc, widgets, SEMI, window=lambda w: (74, 34, 80) if on_face(w) else (24, 9, 30),
               rim=lambda w: (150, 100, 152) if on_face(w) else (112, 74, 118), key=(60, 30, 70))
    return sc
