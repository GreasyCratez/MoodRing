#!/usr/bin/env python3
"""MoodRing skin: writes Plugin Skins (TUI.json, Q-Links.json, every PNG) from code, plus screen previews.

Four tabs (function keys):
  PEDAL   the pedal face as three vertical strips, like the real enclosure: wet channel (TIME, MODIFY,
          REVERB/DELAY/SLIP, footswitch), centre (MIX, CLOCK, routing, preset toggle), micro-looper (LENGTH,
          MODIFY, ENV/TAPE/STRETCH, footswitch). Each strip is one Q-Link bank (a column of four).
          To its right the HIDDEN OPTIONS panel, drawn in the same place-for-place layout as the pedal's hidden menu.
  HIDDEN  the same screen; the Q-Links now drive the three hidden columns (one bank each).
  DIPS    the two red dip switch banks (CUSTOMIZE, CONTROL), laid out like the pedal's top edge: touch switches,
          and four Q-Link banks of four adjacent switches.
  MIDI    clock division, expression, MIDI channel (one Q-Link row), tap tempo, MIDI clock, preset save, CC chart.

One layout table (WIDGETS) drives both the TUI.json and the preview renders, so the previews show exactly the
geometry the MPC gets (text is approximate: the MPC draws labels in Titillium Web).

Usage:  make_skin.py <build/params.json> <out skins dir> [--preview <dir>]
"""
import argparse
import json
import math
import os
import shutil
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.environ.get("MPC_SDK") or os.path.join(HERE, "..", "..", ".."), "tools"))
from gen_ui import (Obj, obj, dump_json, entry, component_definition, action, knob_filmstrip_data,  # noqa: E402
                    button_data, knob_overlay_data, menu_overlay_data, overlay_component)
import bent_board  # noqa: E402  the BENT page (0.2.0), shared look across the GreasyCratez family
import bent_spec   # noqa: E402
import face3d      # noqa: E402  the PEDAL / HIDDEN page as a 3D scene (tools/stomp3d)
import stomp3d     # noqa: E402
import skin        # noqa: E402  (tools/stomp3d/skin.py)

CHASSIS = os.path.join(HERE, "chassis")
CH = None           # stomp3d.Chassis, loaded in main()

FONT_SEMI = os.path.join(HERE, "fonts", "BarlowSemiCondensed-SemiBold.ttf")
FONT_MED = os.path.join(HERE, "fonts", "BarlowSemiCondensed-Medium.ttf")

# ------------------------------------------------------------------------------------------------------------------
# Parameters: a mirror of src/mood_params.h (checked against build/params.json)
# ------------------------------------------------------------------------------------------------------------------
PARAMS = ["Time", "Modify Wet", "Wet Mode", "Wet On", "Mix", "Clock", "Routing", "Preset",
          "Length", "Modify Loop", "Loop Mode", "Loop On",
          "Width", "Tone", "Sync", "Freeze", "Ramp Wave", "Balance", "Spread Solo", "Ramp Speed",
          "Fade", "Direct Loop", "Loop Size", "Overdub",
          "Ramp Time", "Ramp Mod W", "Ramp Clock", "Ramp Mod L", "Ramp Length", "Bounce", "Sweep", "Polarity",
          "Classic", "Miso", "Spread", "Dry Kill", "Trails", "Latch", "No Dub", "Smooth",
          "MIDI Clock", "Ramping", "Clk Div Wet", "Clk Div Loop", "Tap", "Expression", "Exp Active", "MIDI Ch",
          "Save Left", "Save Right", "Wet LED", "Loop LED",
          "Xtal", "Finger", "Bit Rot", "Addr Skip", "Starve", "Cross Clk", "Pins", "Bend"]
P = {n: i for i, n in enumerate(PARAMS)}
CC = [14, 17, 21, 103, 15, 18, 22, -1, 16, 19, 23, 102, 24, 27, 31, 105, 25, 28, 32, 20, 26, 29, 33, 106,
      61, 62, 63, 64, 65, 66, 67, 68, 71, 72, 73, 74, 75, 76, 77, 78, 51, 52, 53, 54, 93, 100, -1, -1, -1, -1, -1, -1,
      -1, -1, -1, -1, -1, -1, -1, -1]
CHOICES = {"Wet Mode": ["Reverb", "Delay", "Slip"], "Routing": ["In", "Loop+In", "Loop"], "Preset": ["Left", "Live", "Right"],
           "Loop Mode": ["Env", "Tape", "Stretch"], "Sync": ["Loop>Wet", "Off", "Wet>Loop"],
           "Spread Solo": ["Wet", "Both", "Loop"], "Loop Size": ["Half", "Full"], "Sweep": ["Bottom", "Top"],
           "Polarity": ["Fwd", "Rev"], "MIDI Clock": ["Ignore", "Follow"], "Ramping": ["Stop", "Run"],
           "Clk Div Wet": ["1/32", "1/16", "1/8T", "1/8", "1/8D", "1/4", "1/2", "1/1"],
           "Clk Div Loop": ["1/32", "1/16", "1/8T", "1/8", "1/8D", "1/4", "1/2", "1/1"],
           "Wet LED": ["Off", "On", "Freeze"], "Loop LED": ["Off", "Listen", "Play", "Dub"], "Pins": ["LSB", "MID", "MSB"]}
BOOLS = ["Wet On", "Loop On", "Freeze", "Overdub", "Ramp Time", "Ramp Mod W", "Ramp Clock", "Ramp Mod L", "Ramp Length",
         "Bounce", "Classic", "Miso", "Spread", "Dry Kill", "Trails", "Latch", "No Dub", "Smooth", "Tap", "Exp Active",
         "Save Left", "Save Right", "Bend"]


def H(name):
    return "Parameter %d" % P[name]


# ------------------------------------------------------------------------------------------------------------------
# Palette (sampled from photos of the pedal)
# ------------------------------------------------------------------------------------------------------------------
BODY = (207, 162, 204)        # lilac enclosure
BODY_HI = (222, 184, 219)
BODY_LO = (186, 140, 184)
PRINT = (106, 59, 110)        # plum print
PRINT_SOFT = (118, 68, 120)
CAP = (226, 180, 216)         # knob cap
CAP_HI = (247, 236, 245)
CAP_LO = (176, 130, 170)
ART = (142, 92, 147)          # logo circle
ART_STRIPE = (166, 116, 168)
PINK = (246, 201, 223)
LETTER = (247, 226, 240)
HID_BG_TOP, HID_BG_BOT = (74, 40, 80), (52, 27, 58)
HID_LINE = (205, 160, 202)
HID_TEXT = (240, 214, 236)
DIP_RED = (204, 52, 46)
DIP_RED_HI = (226, 82, 72)
DIP_RED_LO = (150, 30, 30)
SIDE = (163, 115, 163)        # enclosure side (DIP and MIDI tabs)
RED_LED = (255, 70, 60)
W, HT = 1280, 628
SS = 4

FACE_X, HID_X, STRIP = face3d.FACE[0], face3d.HID[0], face3d.STRIP
TOG_Y, LED_Y, FS_Y, FS = face3d.TOG_Y, face3d.LED_Y, face3d.FS_Y, face3d.FS
PILL_DY = 22


def cx_of(panel_x, col):
    return panel_x + STRIP // 2 + STRIP * col


def font(path, size):
    return ImageFont.truetype(path, size)


def rgba(rgb, a=255):
    return tuple(rgb) + (a,)


def argb(rgb, a=255):
    return "%02x%02x%02x%02x" % (a, rgb[0], rgb[1], rgb[2])


def mix(c1, c2, t):
    return tuple(int(round(c1[i] + (c2[i] - c1[i]) * t)) for i in range(3))


def tracked(d, xy, text, fnt, fill, track=1.5, anchor="mm"):
    """Text with letter spacing. anchor 'mm' = centred on xy."""
    widths = [d.textlength(ch, font=fnt) for ch in text]
    total = sum(widths) + track * (len(text) - 1)
    x = xy[0] - total / 2 if anchor[0] == "m" else (xy[0] - total if anchor[0] == "r" else xy[0])
    asc, desc = fnt.getmetrics()
    y = xy[1] - (asc + desc) / 2 + desc * 0.35 if anchor[1] == "m" else xy[1]
    for ch, w_ in zip(text, widths):
        d.text((x, y), ch, font=fnt, fill=fill)
        x += w_ + track
    return total


def rotated_text(text, fnt, fill, track=1.5, pad=4):
    """Text rotated 90 degrees counter-clockwise (reads bottom to top), as an RGBA image."""
    tmp = ImageDraw.Draw(Image.new("RGBA", (4, 4)))
    widths = [tmp.textlength(ch, font=fnt) for ch in text]
    total = int(sum(widths) + track * (len(text) - 1)) + 2 * pad
    asc, desc = fnt.getmetrics()
    im = Image.new("RGBA", (total, asc + desc + 2 * pad), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    tracked(d, (pad, pad), text, fnt, fill, track, anchor="lt")
    return im.rotate(90, expand=True, resample=Image.BICUBIC)


def downsample(im, w, h):
    return im.resize((w, h), Image.LANCZOS)


def radial(size, inner, outer, centre=(0.5, 0.5), power=1.0):
    """RGB radial gradient image (size x size)."""
    im = Image.new("RGB", (size, size))
    px = im.load()
    cx, cy = centre[0] * size, centre[1] * size
    r = size / 2
    for y in range(size):
        for x in range(size):
            t = min(1.0, math.hypot(x - cx, y - cy) / r) ** power
            px[x, y] = mix(inner, outer, t)
    return im


def linear(w, h, c1, c2, angle_deg=90):
    """Linear gradient; angle 90 = top to bottom, 0 = left to right, 45 = top-left to bottom-right."""
    im = Image.new("RGB", (w, h))
    px = im.load()
    a = math.radians(angle_deg)
    dx, dy = math.cos(a), math.sin(a)
    proj = [x * dx + y * dy for x, y in ((0, 0), (w, 0), (0, h), (w, h))]
    lo, hi = min(proj), max(proj)
    for y in range(h):
        for x in range(w):
            px[x, y] = mix(c1, c2, (x * dx + y * dy - lo) / (hi - lo))
    return im


def circle_mask(size, r, cx=None, cy=None):
    m = Image.new("L", (size, size), 0)
    cx = size / 2 if cx is None else cx
    cy = size / 2 if cy is None else cy
    ImageDraw.Draw(m).ellipse([cx - r, cy - r, cx + r, cy + r], fill=255)
    return m


# ------------------------------------------------------------------------------------------------------------------
# Hardware pieces
# ------------------------------------------------------------------------------------------------------------------
def knob_strip(size, frames=127, dark=False, sweep=300.0):
    """The pedal's knob: a lilac cap with a lighter top and a white pointer line, fixed top-left lighting."""
    big = size * SS
    base = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    # shadow
    sh = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    ImageDraw.Draw(sh).ellipse([big * 0.06, big * 0.10, big * 0.96, big * 1.0], fill=(40, 10, 40, 120 if not dark else 170))
    base = Image.alpha_composite(base, sh.filter(ImageFilter.GaussianBlur(big * 0.035)))
    # skirt / rim: metallic gradient, light top-left
    rim_r = big * 0.46
    rim = linear(big, big, mix(CAP_HI, CAP, 0.35), CAP_LO, 55)
    base.paste(rim, (0, 0), circle_mask(big, rim_r, big / 2, big * 0.48))
    d = ImageDraw.Draw(base)
    c, cy = big / 2, big * 0.48
    d.ellipse([c - rim_r, cy - rim_r, c + rim_r, cy + rim_r], outline=rgba(mix(CAP_LO, PRINT, 0.4), 220), width=int(SS * 1.2))
    # fine knurl ticks on the rim
    for k in range(48):
        a = 2 * math.pi * k / 48
        r0, r1 = rim_r * 0.86, rim_r * 0.985
        col = (255, 255, 255, 40) if math.cos(a + 0.8) > 0 else (60, 20, 60, 40)
        d.line([(c + math.cos(a) * r0, cy + math.sin(a) * r0), (c + math.cos(a) * r1, cy + math.sin(a) * r1)], fill=col, width=SS)
    # top face
    top_r = big * 0.355
    top = radial(big, CAP_HI, CAP, centre=(0.40, 0.36), power=0.9)
    base.paste(top, (0, 0), circle_mask(big, top_r, c, cy))
    d = ImageDraw.Draw(base)
    d.ellipse([c - top_r, cy - top_r, c + top_r, cy + top_r], outline=rgba(CAP_LO, 160), width=int(SS * 1.0))
    # soft bevel ring
    d.arc([c - top_r - SS * 2, cy - top_r - SS * 2, c + top_r + SS * 2, cy + top_r + SS * 2], 200, 340, fill=(255, 255, 255, 110), width=SS * 2)
    strip = Image.new("RGBA", (size, size * frames), (0, 0, 0, 0))
    for fi in range(frames):
        v = fi / (frames - 1)
        ang = math.radians(-90 - sweep / 2 + sweep * v)   # 0 = 3 o'clock; -90 = 12 o'clock
        im = base.copy()
        dd = ImageDraw.Draw(im)
        p0 = (c + math.cos(ang) * top_r * 0.18, cy + math.sin(ang) * top_r * 0.18)
        p1 = (c + math.cos(ang) * top_r * 0.93, cy + math.sin(ang) * top_r * 0.93)
        w_ = int(big * 0.042)
        dd.line([(p0[0] + SS, p0[1] + SS), (p1[0] + SS, p1[1] + SS)], fill=(90, 40, 90, 90), width=w_)
        dd.line([p0, p1], fill=(255, 255, 255, 255), width=w_)
        for p in (p0, p1):
            dd.ellipse([p[0] - w_ / 2, p[1] - w_ / 2, p[0] + w_ / 2, p[1] + w_ / 2], fill=(255, 255, 255, 255))
        strip.paste(downsample(im, size, size), (0, fi * size))
    return strip


def chrome(big, r, cx, cy, light=(245, 245, 248), dark=(120, 118, 124)):
    """A chrome disc as an RGBA layer."""
    layer = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    g = linear(big, big, light, dark, 60)
    layer.paste(g, (0, 0), circle_mask(big, r, cx, cy))
    return layer


def hex_points(cx, cy, r, rot=0.0):
    return [(cx + r * math.cos(math.radians(60 * k + rot)), cy + r * math.sin(math.radians(60 * k + rot))) for k in range(6)]


def toggle_strip(size, positions):
    """Mini bat toggle seen from above. positions: list of lever directions per frame: -1 left, 0 centre, 1 right."""
    big = size * SS
    c = big / 2
    base = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    sh = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    ImageDraw.Draw(sh).polygon(hex_points(c + SS * 2, c + SS * 4, big * 0.34, 30), fill=(40, 10, 40, 110))
    base = Image.alpha_composite(base, sh.filter(ImageFilter.GaussianBlur(SS * 3)))
    d = ImageDraw.Draw(base)
    # hex nut
    nut = linear(big, big, (232, 232, 236), (122, 120, 128), 50)
    m = Image.new("L", (big, big), 0)
    ImageDraw.Draw(m).polygon(hex_points(c, c, big * 0.34, 30), fill=255)
    base.paste(nut, (0, 0), m)
    d = ImageDraw.Draw(base)
    d.polygon(hex_points(c, c, big * 0.34, 30), outline=(90, 88, 96, 255), width=SS)
    # collar
    base = Image.alpha_composite(base, chrome(big, big * 0.21, c, c, (210, 210, 216), (90, 88, 96)))
    d = ImageDraw.Draw(base)
    d.ellipse([c - big * 0.13, c - big * 0.13, c + big * 0.13, c + big * 0.13], fill=(40, 36, 44, 255))
    strip = Image.new("RGBA", (size, size * len(positions)), (0, 0, 0, 0))
    for fi, pos in enumerate(positions):
        im = base.copy()
        dd = ImageDraw.Draw(im)
        tip = (c + pos * big * 0.30, c - (0.0 if pos else 0.0))
        if pos:
            # lever: a tapered chrome rod from the collar to the tip
            for k in range(14, 0, -1):
                t = k / 14
                w_ = big * (0.075 + 0.04 * (1 - t))
                px_ = c + (tip[0] - c) * t
                col = mix((250, 250, 252), (130, 128, 136), 0.25 + 0.5 * (1 - t))
                dd.ellipse([px_ - w_, c - w_, px_ + w_, c + w_], fill=rgba(col))
            dd.ellipse([tip[0] - big * 0.10, tip[1] - big * 0.10, tip[0] + big * 0.10, tip[1] + big * 0.10], fill=(236, 236, 240, 255),
                       outline=(110, 108, 116, 255), width=SS)
            dd.ellipse([tip[0] - big * 0.05, tip[1] - big * 0.07, tip[0] + big * 0.02, tip[1] - big * 0.01], fill=(255, 255, 255, 200))
        else:
            # pointing at the viewer: just the ball tip
            im = Image.alpha_composite(im, chrome(big, big * 0.12, c, c, (255, 255, 255), (130, 128, 136)))
            dd = ImageDraw.Draw(im)
            dd.ellipse([c - big * 0.12, c - big * 0.12, c + big * 0.12, c + big * 0.12], outline=(100, 98, 106, 255), width=SS)
            dd.ellipse([c - big * 0.06, c - big * 0.08, c + big * 0.01, c - big * 0.02], fill=(255, 255, 255, 220))
        strip.paste(downsample(im, size, size), (0, fi * size))
    return strip


def stomp(size, pressed=False):
    """3PDT footswitch from above: dark hex nut, chrome ring, domed chrome cap."""
    big = size * SS
    c = big / 2
    im = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    sh = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    ImageDraw.Draw(sh).ellipse([big * 0.04, big * 0.08, big * 0.98, big * 1.0], fill=(40, 10, 40, 140))
    im = Image.alpha_composite(im, sh.filter(ImageFilter.GaussianBlur(big * 0.03)))
    d = ImageDraw.Draw(im)
    d.ellipse([big * 0.03, big * 0.03, big * 0.97, big * 0.97], fill=(28, 26, 30, 255))
    im = Image.alpha_composite(im, chrome(big, big * 0.40, c, c, (238, 238, 242), (96, 94, 102)))
    d = ImageDraw.Draw(im)
    d.ellipse([c - big * 0.40, c - big * 0.40, c + big * 0.40, c + big * 0.40], outline=(70, 68, 76, 255), width=SS)
    capr = big * (0.27 if not pressed else 0.255)
    im = Image.alpha_composite(im, chrome(big, capr, c, c + (SS * 2 if pressed else 0), (252, 252, 254), (140, 138, 146)))
    d = ImageDraw.Draw(im)
    for k, a in enumerate((0.22, 0.16)):
        d.ellipse([c - big * a, c - big * a, c + big * a, c + big * a], outline=(150, 148, 156, 160 - 40 * k), width=SS)
    d.ellipse([c - big * 0.15, c - big * 0.20, c - big * 0.02, c - big * 0.10], fill=(255, 255, 255, 170))
    return downsample(im, size, size)


def led_strip(size, colours):
    """LED: chrome bezel and a lens per frame (None = dark)."""
    big = size * SS
    c = big / 2
    strip = Image.new("RGBA", (size, size * len(colours)), (0, 0, 0, 0))
    for fi, col in enumerate(colours):
        im = Image.new("RGBA", (big, big), (0, 0, 0, 0))
        if col:
            glow = Image.new("RGBA", (big, big), (0, 0, 0, 0))
            ImageDraw.Draw(glow).ellipse([c - big * 0.48, c - big * 0.48, c + big * 0.48, c + big * 0.48], fill=rgba(col, 150))
            im = Image.alpha_composite(im, glow.filter(ImageFilter.GaussianBlur(big * 0.10)))
        im = Image.alpha_composite(im, chrome(big, big * 0.27, c, c, (240, 240, 244), (100, 98, 106)))
        d = ImageDraw.Draw(im)
        lens = col if col else (70, 40, 60)
        d.ellipse([c - big * 0.17, c - big * 0.17, c + big * 0.17, c + big * 0.17], fill=rgba(lens))
        if col:
            d.ellipse([c - big * 0.09, c - big * 0.09, c + big * 0.09, c + big * 0.09], fill=rgba(mix(col, (255, 255, 255), 0.6)))
        d.ellipse([c - big * 0.10, c - big * 0.13, c - big * 0.01, c - big * 0.06], fill=(255, 255, 255, 150))
        strip.paste(downsample(im, size, size), (0, fi * size))
    return strip


def label_button(text, on, w, h, rotated, colours, size=17):
    """A printed legend that lights up when its position is selected (touch to select)."""
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    fg, hi_bg = colours
    fnt = font(FONT_SEMI, size)
    if on:
        d = ImageDraw.Draw(im)
        d.rounded_rectangle([1, 1, w - 2, h - 2], radius=min(w, h) // 2 - 1, fill=rgba(hi_bg, 235))
        col = (255, 255, 255, 255)
    else:
        col = rgba(fg, 255)
    if rotated:
        t = rotated_text(text, fnt, col, track=1.6)
        im.alpha_composite(t, ((w - t.width) // 2, (h - t.height) // 2))
    else:
        d = ImageDraw.Draw(im)
        tracked(d, (w / 2, h / 2), text, fnt, col, track=1.2)
    return im


def round_button(size, label, on, colour, ring=(205, 160, 202), off_fill=(40, 20, 46), off_text=None):
    """Hidden-panel hold buttons (FREEZE, OVERDUB) and the MIDI page buttons."""
    big = size * SS
    c = big / 2
    im = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    if on:
        glow = Image.new("RGBA", (big, big), (0, 0, 0, 0))
        ImageDraw.Draw(glow).ellipse([big * 0.02, big * 0.02, big * 0.98, big * 0.98], fill=rgba(colour, 150))
        im = Image.alpha_composite(im, glow.filter(ImageFilter.GaussianBlur(big * 0.06)))
    d = ImageDraw.Draw(im)
    d.ellipse([big * 0.08, big * 0.08, big * 0.92, big * 0.92], fill=rgba(colour) if on else rgba(off_fill),
              outline=rgba(ring), width=int(SS * 2.5))
    fnt = font(FONT_SEMI, int(big * 0.17))
    tracked(d, (c, c), label, fnt, (40, 14, 44, 255) if on else rgba(off_text or ring), track=SS)
    return downsample(im, size, size)


def pill_button(text, on, w, h, colour):
    big = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(big)
    d.rounded_rectangle([SS, SS, w * SS - SS, h * SS - SS], radius=h * SS / 2 - SS,
                        fill=rgba(colour) if on else (255, 255, 255, 60), outline=rgba(colour), width=int(SS * 2))
    tracked(d, (w * SS / 2, h * SS / 2), text, font(FONT_SEMI, int(h * SS * 0.46)),
            (255, 255, 255, 255) if on else rgba(colour), track=SS * 1.2)
    return downsample(big, w, h)


def dip_switch(on, w, h):
    """One slot of a red dip switch bank: a dark recess with a white slider (ON = slider down, as on the pedal)."""
    big = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(big)
    bw, bh = w * SS, h * SS
    d.rounded_rectangle([0, 0, bw - 1, bh - 1], radius=SS * 4, fill=rgba(DIP_RED_LO))
    d.rounded_rectangle([SS * 2, SS * 2, bw - SS * 2, bh - SS * 2], radius=SS * 3, fill=(110, 18, 20, 255))
    sh = int(bh * 0.46)
    y0 = bh - SS * 3 - sh if on else SS * 3
    d.rounded_rectangle([SS * 4, y0 + SS * 2, bw - SS * 4, y0 + sh + SS * 2], radius=SS * 3, fill=(60, 8, 10, 160))
    d.rounded_rectangle([SS * 4, y0, bw - SS * 4, y0 + sh], radius=SS * 3, fill=(248, 246, 244, 255))
    for k in range(3):
        yy = y0 + sh * (0.35 + 0.15 * k)
        d.line([(SS * 8, yy), (bw - SS * 8, yy)], fill=(200, 196, 196, 255), width=SS)
    return downsample(big, w, h)


# ------------------------------------------------------------------------------------------------------------------
# Small vector icons (wet = drop, loop = ring)
# ------------------------------------------------------------------------------------------------------------------
def draw_drop(d, cx, cy, s, fill):
    d.ellipse([cx - s * 0.5, cy - s * 0.1, cx + s * 0.5, cy + s * 0.9], fill=fill)
    d.polygon([(cx - s * 0.47, cy + s * 0.32), (cx, cy - s * 0.75), (cx + s * 0.47, cy + s * 0.32)], fill=fill)


def draw_ring(d, cx, cy, s, fill, width=3):
    d.arc([cx - s * 0.55, cy - s * 0.55, cx + s * 0.55, cy + s * 0.55], 300, 230, fill=fill, width=width)


def draw_wave(d, kind, x, y, w, h, fill, width=3):
    pts = []
    import random
    rnd = random.Random(3)
    lv = [rnd.random() for _ in range(6)]
    for i in range(41):
        t = i / 40
        if kind == 0:
            v = 1 - abs(2 * ((2 * t) % 1) - 1)
        elif kind == 1:
            v = 1.0 if (2 * t) % 1 < 0.5 else 0.0
        elif kind == 2:
            v = 0.5 - 0.5 * math.cos(4 * math.pi * t)
        elif kind == 3:
            v = lv[min(5, int(t * 6))]
        else:
            k = min(4, int(t * 5)); f = t * 5 - k
            v = lv[k] + (lv[k + 1] - lv[k]) * (0.5 - 0.5 * math.cos(math.pi * f))
        pts.append((x + w * t, y + h * (1 - v)))
    if kind in (1, 3):
        stp = []
        for i, p in enumerate(pts):
            if i:
                stp.append((p[0], pts[i - 1][1]))
            stp.append(p)
        pts = stp
    d.line(pts, fill=fill, width=width, joint="curve")


# ------------------------------------------------------------------------------------------------------------------
# Backgrounds
# ------------------------------------------------------------------------------------------------------------------
def enclosure(im, x0, y0, w, h, top, bot, outline, radius=30):
    """Rounded enclosure with a soft drop shadow and an edge highlight."""
    sh = Image.new("RGBA", im.size, (0, 0, 0, 0))
    ImageDraw.Draw(sh).rounded_rectangle([x0 + 3, y0 + 6, x0 + w + 3, y0 + h + 6], radius=radius, fill=(0, 0, 0, 120))
    im.alpha_composite(sh.filter(ImageFilter.GaussianBlur(7)))
    body = linear(w, h, top, bot, 90).convert("RGBA")
    m = Image.new("L", (w, h), 0)
    ImageDraw.Draw(m).rounded_rectangle([0, 0, w - 1, h - 1], radius=radius, fill=255)
    im.paste(body, (x0, y0), m)
    d = ImageDraw.Draw(im, "RGBA")
    d.rounded_rectangle([x0, y0, x0 + w - 1, y0 + h - 1], radius=radius, outline=rgba(outline, 200), width=2)
    d.rounded_rectangle([x0 + 3, y0 + 3, x0 + w - 4, y0 + h - 4], radius=radius - 3, outline=(255, 255, 255, 40), width=1)
    return m


def draw_pedal_tab():
    return CH.background()


# --- DIPS ---------------------------------------------------------------------------------------------------------
DIP_W, DIP_H, DIP_PITCH = 50, 104, 60
DIP_Y = 250
# as on the photo of the pedal's top edge: left block CUSTOMIZE, right block CONTROL, switch 8 .. 1 left to right
DIP_BANKS = [
    ("CUSTOMIZE", ["Smooth", "No Dub", "Latch", "Trails", "Dry Kill", "Spread", "Miso", "Classic"],
     ["SMOOTH", "NO DUB", "LATCH", "TRAILS", "DRY KILL", "SPREAD", "MISO", "CLASSIC"]),
    ("CONTROL", ["Polarity", "Sweep", "Bounce", "Ramp Length", "Ramp Mod L", "Ramp Clock", "Ramp Mod W", "Ramp Time"],
     ["POLARITY", "SWEEP", "BOUNCE", "LENGTH", "MODIFY", "CLOCK", "MODIFY", "TIME"]),
]
BLOCK_W = 8 * DIP_PITCH + 22
BLOCK_X = [(W - 2 * BLOCK_W - 56) // 2, (W - 2 * BLOCK_W - 56) // 2 + BLOCK_W + 56]


def dip_x(bank, k):
    return BLOCK_X[bank] + 11 + k * DIP_PITCH + (DIP_PITCH - DIP_W) // 2


DIP_NOTES = [
    ("CLASSIC", "MKI sound: noisy clock, worn loops, ringy reverb, bendy delay"),
    ("MISO", "Mono in, stereo out"),
    ("SPREAD", "Stereo effect per mode (ping-pong, scattered taps, pans)"),
    ("DRY KILL", "No dry signal, even when bypassed"),
    ("TRAILS", "Wet effects ring out after bypass"),
    ("LATCH", "Hold functions latch (FREEZE / OVERDUB here always latch)"),
    ("NO DUB", "Loop feedback 0 while overdubbing: a pseudo-live looper"),
    ("SMOOTH", "CLOCK sweeps smoothly instead of harmonised steps"),
    ("TIME ... LENGTH", "Knobs that ramp / follow expression (MIX becomes RAMP SPEED)"),
    ("BOUNCE", "On: continuous motion. Off: one ramp when the pedal turns on"),
    ("SWEEP", "B: knob sets the top of the range.  T: knob sets the bottom"),
    ("POLARITY", "Expression direction (F forward, R reverse)"),
]


def draw_dips_tab():
    im = Image.new("RGBA", (W, HT), (0, 0, 0, 255))
    im.alpha_composite(linear(W, HT, mix(SIDE, (0, 0, 0), 0.05), mix(SIDE, (0, 0, 0), 0.35), 90).convert("RGBA"))
    d = ImageDraw.Draw(im, "RGBA")
    # subtle brushed lines
    tracked(d, (W / 2, 28), "DIP SWITCHES", font(FONT_SEMI, 24), (255, 240, 248, 255), track=4)
    tracked(d, (W / 2, 52), "THE PEDAL'S TOP EDGE  -  SAVED WITH EACH PRESET", font(FONT_MED, 14), (255, 230, 244, 190), track=2)
    lab = font(FONT_SEMI, 17)
    for b, (bank, _, legends) in enumerate(DIP_BANKS):
        bx = BLOCK_X[b]
        # block shadow + body
        sh = Image.new("RGBA", im.size, (0, 0, 0, 0))
        ImageDraw.Draw(sh).rounded_rectangle([bx + 4, DIP_Y - 18 + 8, bx + BLOCK_W + 4, DIP_Y + DIP_H + 40 + 8], radius=8, fill=(30, 0, 0, 140))
        im.alpha_composite(sh.filter(ImageFilter.GaussianBlur(6)))
        body = linear(BLOCK_W, DIP_H + 58, DIP_RED_HI, DIP_RED, 90).convert("RGBA")
        m = Image.new("L", body.size, 0)
        ImageDraw.Draw(m).rounded_rectangle([0, 0, body.size[0] - 1, body.size[1] - 1], radius=8, fill=255)
        im.paste(body, (bx, DIP_Y - 18), m)
        d = ImageDraw.Draw(im, "RGBA")
        d.rounded_rectangle([bx, DIP_Y - 18, bx + BLOCK_W - 1, DIP_Y + DIP_H + 39], radius=8, outline=rgba(DIP_RED_LO), width=2)
        for k in range(8):
            x = dip_x(b, k)
            tracked(d, (x + DIP_W / 2, DIP_Y - 8), str(8 - k), font(FONT_SEMI, 14), (255, 225, 220, 230), track=0)
            # legend above, rotated like the pedal's print
            col = (255, 176, 214) if legends[k] == "CLASSIC" else (255, 246, 250)
            t = rotated_text(legends[k], lab, rgba(col), track=1.4)
            im.alpha_composite(t, (int(x + DIP_W / 2 - t.width / 2), DIP_Y - 26 - t.height))
            if bank == "CONTROL" and legends[k] in ("MODIFY", "LENGTH"):
                icon_y = DIP_Y - 30 - t.height - 14
                if k == 6:
                    draw_drop(d, x + DIP_W / 2, icon_y, 11, (255, 246, 250, 255))
                else:
                    draw_ring(d, x + DIP_W / 2, icon_y, 14, (255, 246, 250, 255), 2)
        tracked(d, (bx + BLOCK_W / 2, DIP_Y + DIP_H + 22), "ON", font(FONT_SEMI, 13), (255, 225, 220, 220), track=3)
        d.text((bx - 40, DIP_Y + 4), "OFF", font=font(FONT_SEMI, 15), fill=(255, 240, 248, 255))
        d.text((bx - 34, DIP_Y + DIP_H - 22), "ON", font=font(FONT_SEMI, 15), fill=(255, 240, 248, 255))
        # bank caption with a bracket
        yy = DIP_Y + DIP_H + 58
        d.line([(bx + 10, yy), (bx + BLOCK_W - 10, yy)], fill=(255, 240, 248, 200), width=2)
        tracked(d, (bx + BLOCK_W / 2, yy + 18), bank, font(FONT_SEMI, 18), (255, 240, 248, 255), track=4)
        if bank == "CONTROL":
            for k, txt in ((1, "B / T"), (0, "F / R")):
                tracked(d, (dip_x(b, k) + DIP_W / 2, DIP_Y + DIP_H + 44), txt, font(FONT_SEMI, 12), (255, 225, 220, 255), track=1)
    # notes
    nf, bf = font(FONT_MED, 15), font(FONT_SEMI, 15)
    y0 = DIP_Y + DIP_H + 104
    for i, (k, txt) in enumerate(DIP_NOTES):
        col, row = i // 6, i % 6
        x = 40 + col * 624
        y = y0 + row * 21
        d.text((x, y), k, font=bf, fill=(255, 240, 248, 255))
        d.text((x + 118, y), txt, font=nf, fill=(255, 236, 246, 220))
    return im


# --- MIDI ---------------------------------------------------------------------------------------------------------
MIDI_ROW_Y = 150                          # knob centres
MIDI_X = [116, 290, 464, 638]
MIDI_KNOB = 84


def draw_midi_tab():
    im = Image.new("RGBA", (W, HT), (0, 0, 0, 255))
    im.alpha_composite(linear(W, HT, (40, 22, 46), (18, 10, 22), 90).convert("RGBA"))
    enclosure(im, 10, 6, 740, HT - 12, BODY_HI, BODY_LO, PRINT_SOFT)
    enclosure(im, 768, 6, 502, HT - 12, HID_BG_TOP, HID_BG_BOT, HID_LINE)
    d = ImageDraw.Draw(im, "RGBA")
    tracked(d, (380, 30), "MIDI  &  SYNC", font(FONT_SEMI, 22), rgba(PRINT), track=4)
    lab = font(FONT_SEMI, 18)
    for x, n in zip(MIDI_X, ("CLK DIV", "CLK DIV", "EXPRESSION", "MIDI CH")):
        tracked(d, (x, MIDI_ROW_Y + 54), n, lab, rgba(PRINT), track=1.5)
    draw_drop(d, MIDI_X[0] + 46, MIDI_ROW_Y + 53, 10, rgba(PRINT))
    draw_ring(d, MIDI_X[1] + 46, MIDI_ROW_Y + 54, 13, rgba(PRINT), 2)
    d.rounded_rectangle([24, 92, 736, 264], radius=22, outline=rgba(PRINT_SOFT, 200), width=2)
    # button captions
    cap = font(FONT_SEMI, 16)
    for (x, y, t) in ((150, 300, "MIDI CLOCK (MPC TEMPO)"), (150, 380, "RAMPING"), (150, 460, "EXPRESSION SOURCE"),
                      (520, 300, "TAP TEMPO"), (520, 452, "SAVE PRESET SLOT")):
        tracked(d, (x, y), t, cap, rgba(PRINT), track=2)
    tiny = font(FONT_MED, 13)
    notes = ["Follow: TIME (Delay) and Tape LENGTH lock to the MPC tempo, using CLK DIV as the beat.",
             "Stop freezes the ramp where it is.  Exp On: EXPRESSION moves the CONTROL-dip knobs.",
             "Save stores the current settings in the preset toggle's L or R slot (the toggle recalls them)."]
    for i, t in enumerate(notes):
        d.text((26, 556 + i * 19), t, font=tiny, fill=rgba(PRINT))
    # CC chart
    tracked(d, (1019, 30), "MOOD MKII  CC MAP", font(FONT_SEMI, 20), rgba(HID_TEXT), track=3)
    tracked(d, (1019, 50), "MIDI CH 2 BY DEFAULT  -  VALUE = PLUGIN VALUE", font(FONT_MED, 12), rgba(HID_LINE, 200), track=1.5)
    rows = [("14", "TIME"), ("15", "MIX"), ("16", "LENGTH"), ("17", "MODIFY wet"), ("18", "CLOCK"), ("19", "MODIFY loop"),
            ("20", "RAMP SPEED"), ("21", "WET MODE 0/2/3+"), ("22", "ROUTING 0/2/3+"), ("23", "LOOP MODE 0/2/3+"),
            ("24", "STEREO WIDTH"), ("25", "RAMP WAVE"), ("26", "FADE"), ("27", "TONE"), ("28", "LEVEL BALANCE"),
            ("29", "DIRECT LOOP"), ("31", "SYNC 0/2/3+"), ("32", "SPREAD SOLO 0/2/3+"), ("33", "LOOP SIZE 0-1/2+"),
            ("51", "MIDI CLOCK"), ("52", "RAMPING"), ("53", "CLK DIV wet 0-7"), ("54", "CLK DIV loop 0-7"),
            ("61-68", "CONTROL dips"), ("71-78", "CUSTOMIZE dips"), ("93", "TAP (or 107)"), ("100", "EXPRESSION"),
            ("102", "LOOP footswitch"), ("103", "WET footswitch"), ("105", "FREEZE"), ("106", "OVERDUB"), ("PC", "1 = R, 2 = L slot")]
    cf, nf = font(FONT_SEMI, 15), font(FONT_MED, 15)
    for i, (c, n) in enumerate(rows):
        col, row = i // 16, i % 16
        x = 786 + col * 244
        y = 72 + row * 33
        d.rounded_rectangle([x, y, x + 50, y + 24], radius=6, fill=rgba(HID_LINE, 40))
        tracked(d, (x + 25, y + 12), c, cf, rgba(HID_TEXT), track=0.5)
        d.text((x + 58, y + 3), n, font=nf, fill=rgba(HID_TEXT, 230))
    return im


# ------------------------------------------------------------------------------------------------------------------
# Layout table: every live control, shared by TUI.json and the previews
# ------------------------------------------------------------------------------------------------------------------
TOG = 66        # toggle image size
LEGEND_ROT = (26, 92)


def face_widgets():
    """PEDAL / HIDDEN tabs (same screen), in FLAT page positions: tools/face3d.py builds the 3D scene from this table
    and placed() moves every control to where it landed on the baked page."""
    F, wg = face3d, []
    face_knobs = (("Time", "Modify Wet"), ("Mix", "Clock"), ("Length", "Modify Loop"))
    hid_knobs = (("Width", "Tone"), ("Ramp Wave", "Balance"), ("Fade", "Direct Loop"))
    for col in range(3):
        for r, ky in enumerate((F.K1Y, F.K2Y)):
            for px_, names in ((FACE_X, face_knobs), (HID_X, hid_knobs)):
                p = names[col][r]
                wg.append(dict(kind="knob", param=p, cx=cx_of(px_, col), cy=ky, wy=ky + F.WIN_DY + (15 if p == "Clock" else 0), size=F.CLOCK_KNOB if p == "Clock" else F.KNOB, style="pearl", ww=F.WIN_W, wh=F.WIN_H))
    wg.append(dict(kind="knob", param="Ramp Speed", cx=cx_of(HID_X, 1), cy=F.RS_Y, wy=F.RS_Y + 74, size=F.RAMP_KNOB, style="pearl", ww=F.WIN_W, wh=F.WIN_H))
    wet, mid, loop = (cx_of(FACE_X, c) for c in range(3))

    def toggle(param, x, y, texts, pos=(-1, 0, 1), s=1.0):
        wg.append(dict(kind="lever", param=param, cx=x, cy=y, pos=pos, s=s, frames=len(texts)))

    def legend(param, k, n, img, text, x, y, w, h, fg, hi, rotated=False, size=18):
        wg.append(dict(kind="legend", param=param, idx=k, n=n, x=int(x), y=int(y), w=w, h=h, img=img, text=text, rotated=rotated, fg=fg, hi=hi, size=size, track=0.4 if ">" in text else 1.2))

    toggle("Wet Mode", wet - 44, TOG_Y, (0, 1, 2))
    for k, t in enumerate(("REVERB", "DELAY", "SLIP")):
        legend("Wet Mode", k, 3, "lg_wet_%d" % k, t, wet + 2 + k * 30, TOG_Y - 46, 28, 94, F.PLUM, F.PLUM, True, size=19)
    toggle("Loop Mode", loop - 44, TOG_Y, (0, 1, 2), pos=(1, 0, -1))
    for k, t in enumerate(("STRETCH", "TAPE", "ENV")):
        legend("Loop Mode", 2 - k, 3, "lg_loop_%d" % (2 - k), t, loop + 2 + k * 30, TOG_Y - 46, 28, 94, F.PLUM, F.PLUM, True, size=19)
    toggle("Routing", mid, TOG_Y, (0, 1, 2))
    for k, (t, x, w) in enumerate((("IN", -92, 44), ("LOOP+IN", -44, 88), ("LOOP", 48, 52))):
        legend("Routing", k, 3, "lg_route_%d" % k, t, mid + x, F.LEG_Y - 14, w, 28, F.PLUM, F.PLUM)
    toggle("Preset", mid, F.PRE_Y, (0, 1, 2), s=0.8)
    for k, (t, x, y, w) in enumerate((("L", -72, F.PRE_Y - 14, 36), ("LIVE", -30, F.PRE_Y - 57, 60), ("R", 36, F.PRE_Y - 14, 36))):
        legend("Preset", k, 3, "lg_preset_%d" % k, t, mid + x, y, w, 28, F.CREAM, F.PLUM)
    # LEDs follow the footswitch parameters; the freeze / overdub colour is a second image shown while both switches are on
    for col, p, hold, colors, strip, over in ((0, "Wet On", "Freeze", [RED_LED, (170, 205, 255)], "led_wet.png", "led_freeze.png"),
                                              (2, "Loop On", "Overdub", [RED_LED, (255, 160, 40)], "led_loop.png", "led_dub.png")):
        x = cx_of(FACE_X, col)
        wg.append(dict(kind="led", param=p, cx=x, cy=LED_Y, colors=colors, strip=strip, frames=2))
        wg.append(dict(kind="ledover", param=hold, also=p, base=p, cx=x, cy=LED_Y, img=over))
        wg.append(dict(kind="stomp", param=p, cx=x, cy=FS_Y, size=FS))
    for col, (p, legends) in enumerate((("Sync", (("LOOP>WET", -88, 83), ("OFF", -24, 48), ("WET>LOOP", 8, 83))),
                                        ("Spread Solo", (("WET", -82, 48), ("BOTH", -28, 56), ("LOOP", 32, 54))),
                                        ("Loop Size", (("HALF", -72, 60), ("FULL", 12, 60))))):
        x, n = cx_of(HID_X, col), len(legends)
        toggle(p, x, TOG_Y, legends, (-1, 0, 1) if n == 3 else (-1, 1))
        for k, (t, dx, w) in enumerate(legends):
            legend(p, k, n, "lg_h%d_%d" % (col, k), t, x + dx, F.LEG_Y - 14 + (28 if col == 0 and k == 1 else 0), w, 28, F.HLINE, (150, 84, 156), size=17 if ">" in t else 18)
    wg.append(dict(kind="button", param="Freeze", cx=cx_of(HID_X, 0), cy=F.KEY_Y, size=104, sizes=[16.5], text="FREEZE", lit=(150, 196, 255), ink=F.HTEXT, ink_on=(40, 14, 44), on="btn_freeze_on.png", off="btn_freeze_off.png"))
    wg.append(dict(kind="button", param="Overdub", cx=cx_of(HID_X, 2), cy=F.KEY_Y, size=104, sizes=[16.5], text="OVERDUB", lit=(255, 150, 50), ink=F.HTEXT, ink_on=(40, 14, 44), on="btn_dub_on.png", off="btn_dub_off.png"))
    return wg


def dips_widgets():
    wg = []
    for b, (_, params, _) in enumerate(DIP_BANKS):
        for k, p in enumerate(params):
            wg.append(dict(kind="dip", param=p, x=dip_x(b, k), y=DIP_Y, w=DIP_W, h=DIP_H))
    return wg


def midi_widgets():
    wg = []
    for x, p in zip(MIDI_X, ("Clk Div Wet", "Clk Div Loop", "Expression", "MIDI Ch")):
        wg.append(dict(kind="knob", param=p, cx=x, cy=MIDI_ROW_Y, size=MIDI_KNOB, strip="knob_mid.png", pill=PILL_DY + 14,
                       vcol=PRINT, vbg=(255, 255, 255, 90)))
    for p, y, labels in (("MIDI Clock", 322, ("IGNORE", "FOLLOW")), ("Ramping", 402, ("STOP", "RUN"))):
        for k, t in enumerate(labels):
            wg.append(dict(kind="pill", param=p, idx=k, n=2, x=40 + k * 112, y=y, w=104, h=40, img="pill_%s_%d" % (p.split()[0].lower(), k), text=t))
    wg.append(dict(kind="pill", param="Exp Active", idx=1, n=1, x=96, y=482, w=104, h=40, img="pill_exp", text="EXP ON"))
    wg.append(dict(kind="button", param="Tap", cx=520, cy=376, size=110, on="btn_tap_on.png", off="btn_tap_off.png"))
    wg.append(dict(kind="pill", param="Save Left", idx=1, n=1, x=420, y=474, w=96, h=44, img="pill_savel", text="SAVE L"))
    wg.append(dict(kind="pill", param="Save Right", idx=1, n=1, x=526, y=474, w=96, h=44, img="pill_saver", text="SAVE R"))
    return wg


# ------------------------------------------------------------------------------------------------------------------
# TUI
# ------------------------------------------------------------------------------------------------------------------
FONT_NAME = "Titillium Web"


def label(kind, colour, height, just="horizontallyCentred verticallyCentred", style="SemiBold", text=None, handle="Data"):
    pairs = [("version", 1),
             ("textStyle", obj(("version", 1),
                               ("font", obj(("version", 1), ("name", FONT_NAME), ("style", style), ("height", float(height)))),
                               ("colour", colour), ("justification", just), ("case", "Original"))),
             ("type", kind), ("handleName", handle)]
    if text is not None:
        pairs.append(("text", text))
    return Obj(pairs)


def focus_child(w, h, accent=(255, 255, 255)):
    return entry("focus", "Focus", obj(("version", 1), ("backgroundColour", "18ffffff"), ("outlineColour", argb(accent)),
                                       ("backgroundInset", 2.0), ("outlineThickness", 1.0)),
                 "0 0 %d %d" % (w, h), "No", "Show", "WhenFocussed")


def acts(overlay, qlink=True, double_click=True):
    a = []
    if qlink:
        a.append(action("Mouse Down", "Q-Link", "Data", ""))
    if double_click:
        a.append(action("Double Click", "Show Overlay", "Data", overlay))
    a.append(action("Enter Pressed", "Show Overlay", "Data", overlay))
    return a


VAL_H = 22
VALUE_COL = (255, 238, 250)


def knob_cell_def(strip, size, vcol, vbg_png, pill_dy):
    """Knob + value readout. The cell is the knob plus a strip below it (the printed name is in the background)."""
    w = max(size + 40, 150)
    h = size + pill_dy + VAL_H
    kx = (w - size) // 2
    children = [focus_child(w, h),
                entry("knob", "Knob", knob_filmstrip_data(strip, 127), "%d 0 %d %d" % (kx, size, size), "No", "Show", "Always"),
                entry("value", "Label", label("Value", argb(vcol), 21.0), "%d %d %d %d" % ((w - 96) // 2, size + pill_dy - 1, 96, VAL_H),
                      "No", "Show", "Always")]
    return component_definition(acts("knob overlay"), children, "00000000"), w, h


def lever_def(strip, size, frames):
    children = [focus_child(size, size),
                entry("lever", "Knob", knob_filmstrip_data(strip, frames, drag="Horizontal"), "0 0 %d %d" % (size, size),
                      "No", "Show", "Always")]
    return component_definition(acts("menu overlay"), children, "00000000")


def build_tui(widgets_by_tab, bgs, cell_defs):
    defs = list(cell_defs.items())
    bgc = "ff1c0f20"
    defs.append(("knob overlay", overlay_component("KnobOverlay", knob_overlay_data(False), bgc)))
    defs.append(("menu overlay", overlay_component("MenuOverlay", menu_overlay_data(), bgc)))

    def children_for(widgets):
        ch = []
        for i, wd in enumerate(widgets):
            p = wd["param"]
            remap = [("Data", H(p))]
            k = wd["kind"]
            if skin.baked(wd):
                ch.append(skin.entry_for(wd, H, remap))
            elif k == "knob":
                name = cell_name(wd)
                cw, chh = cell_defs_size[name]
                ch.append(entry(p, name, obj(("version", 1), ("handleName", "Data")),
                                "%d %d %d %d" % (wd["cx"] - cw // 2, wd["cy"] - wd["size"] // 2, cw, chh), "Yes", "Hide", "Always", remap=remap))
            elif k == "lever":
                size = wd.get("size", TOG)
                name = "lever_%s" % wd["strip"].split(".")[0]
                ch.append(entry(p + " lever", name, obj(("version", 1), ("handleName", "Data")),
                                "%d %d %d %d" % (wd["cx"] - size // 2, wd["cy"] - size // 2, size, size), "Yes", "Hide", "Always", remap=remap))
            elif k in ("legend", "pill"):
                bid, n = (wd["idx"], wd["n"]) if wd["n"] > 1 else (1, 1)
                ch.append(entry("%s %d" % (p, wd["idx"]), "Button", button_data(wd["img"] + "_on.png", wd["img"] + "_off.png", bid, n),
                                "%d %d %d %d" % (wd["x"], wd["y"], wd["w"], wd["h"]), "No", "Hide", "Always", remap=remap))
            elif k in ("stomp", "button"):
                s = wd["size"]
                on, off = (("stomp_on.png", "stomp_off.png") if k == "stomp" else (wd["on"], wd["off"]))
                ch.append(entry(p, "Button", button_data(on, off, 1, 1),
                                "%d %d %d %d" % (wd["cx"] - s // 2, wd["cy"] - s // 2, s, s), "No", "Hide", "Always", remap=remap))
            elif k == "led":
                s = wd["size"]
                strip = obj(("version", 2), ("imageType", "FilmStrip"), ("colour", "0"), ("image", wd["strip"]),
                            ("numFrames", wd["frames"]), ("handleName", "Data"))
                ch.append(entry(p, "Image", strip, "%d %d %d %d" % (wd["cx"] - s // 2, wd["cy"] - s // 2, s, s), "No", "Hide", "Always", remap=remap))
            elif k == "ledover":
                s = wd["size"]
                img = obj(("version", 2), ("imageType", "Regular"), ("colour", "0"), ("image", wd["img"]))
                ch.append(entry(p + " led", "Image", img, "%d %d %d %d" % (wd["cx"] - s // 2, wd["cy"] - s // 2, s, s), "No", "Show", "Always",
                                invalidating=["IndexedEnabling/1/2/%s" % H(p), "IndexedEnabling/1/2/%s" % H(wd["also"])]))
            elif k == "dip":
                ch.append(entry(p, "Button", button_data("dip_on.png", "dip_off.png", 1, 1),
                                "%d %d %d %d" % (wd["x"], wd["y"], wd["w"], wd["h"]), "No", "Hide", "Always", remap=remap))
        return ch

    tabs = []
    specs = [("PEDAL", 0, "bg_pedal.png", widgets_by_tab["face"], [skin.qrect(widgets_by_tab["face"], c, ch=CH) for c in FACE_COLS]),
             ("HIDDEN", 1, "bg_pedal.png", widgets_by_tab["face"], [skin.qrect(widgets_by_tab["face"], c, ch=CH) for c in HID_COLS]),
             ("DIPS", 2, "bg_dips.png", widgets_by_tab["dips"], [dip_qrect(g) for g in range(4)]),
             ("MIDI", 3, "bg_midi.png", widgets_by_tab["midi"], [midi_qrect()])]
    for name, fk, bg, widgets, rects in specs:
        tabs.append(obj(("version", 1), ("tabName", name), ("fnKeyIndex", fk), ("fnKeySubIndex", 0),
                        ("componentDefinition", component_definition([], children_for(widgets), "ff1c0f20", bg_image=bg)),
                        ("qlinkBoundsData", rects)))
    bdefs, bchildren, brects = bent_board.tui_page(bent_spec.SPEC, H)
    defs.extend(bdefs.items())
    tabs.append(obj(("version", 1), ("tabName", "BENT"), ("fnKeyIndex", 4), ("fnKeySubIndex", 0),
                    ("componentDefinition", component_definition([], bchildren, "ff1c0f20", bg_image="bg_bent.png")),
                    ("qlinkBoundsData", brects)))
    replacements = []
    for n, ch in CHOICES.items():
        replacements.append(obj(("key", H(n)), ("value", list(ch))))
    for n in BOOLS:
        replacements.append(obj(("key", H(n)), ("value", ["Off", "On"])))
    page = obj(("version", 1),
               ("componentDefinitions", obj(("version", 2), ("importFiles", []),
                                            ("localComponentDefinitions", [obj(("key", k), ("value", v)) for k, v in defs]))),
               ("replacementStrings", replacements),
               ("info", obj(("version", 1), ("type", "CompleteDescription"))),
               ("tabs", tabs))
    return obj(("pageData", page))


cell_defs_size = {}


def cell_name(wd):
    return "knob_%s_%d_%d" % (wd["strip"].split(".")[0], wd["size"], wd["pill"]) + ("_dark" if wd["vcol"] == HID_TEXT else "")


FACE_COLS = [["Time", "Modify Wet", "Wet Mode", "Wet On"], ["Mix", "Clock", "Routing", "Preset"],
             ["Length", "Modify Loop", "Loop Mode", "Loop On"]]
HID_COLS = [["Width", "Tone", "Sync", "Freeze"], ["Ramp Wave", "Balance", "Spread Solo", "Ramp Speed"],
            ["Fade", "Direct Loop", "Loop Size", "Overdub"]]


def dip_qrect(g):
    b, k0 = g // 2, (g % 2) * 4
    x0 = dip_x(b, k0) - 6
    x1 = dip_x(b, k0 + 3) + DIP_W + 6
    return "%d %d %d %d" % (x0, DIP_Y - 6, x1 - x0, DIP_H + 12)


def midi_qrect():
    return "%d %d %d %d" % (MIDI_X[0] - 84, MIDI_ROW_Y - 52, MIDI_X[3] - MIDI_X[0] + 168, 160)


def build_qlinks():
    def qmap_cols(cols):
        m = {}
        for c, params in enumerate(cols):
            for r, p in enumerate(params):
                m[13 + c - 4 * r] = P[p]
        return Obj(("Q-Link %d" % q, m.get(q, -1)) for q in range(1, 17))

    def qmap_rows(rows):
        m = {}
        for r, params in enumerate(rows):
            for c, p in enumerate(params):
                m[13 + c - 4 * r] = P[p]
        return Obj(("Q-Link %d" % q, m.get(q, -1)) for q in range(1, 17))

    dips = [DIP_BANKS[0][1][0:4], DIP_BANKS[0][1][4:8], DIP_BANKS[1][1][0:4], DIP_BANKS[1][1][4:8]]
    entries = [obj(("Tab", 1), ("SubTab", 1), ("Bank Direction", "Column"), ("Q-Links", qmap_cols(FACE_COLS))),
               obj(("Tab", 2), ("SubTab", 1), ("Bank Direction", "Column"), ("Q-Links", qmap_cols(HID_COLS))),
               obj(("Tab", 3), ("SubTab", 1), ("Bank Direction", "RowTopDown"), ("Q-Links", qmap_rows(dips))),
               obj(("Tab", 4), ("SubTab", 1), ("Bank Direction", "RowTopDown"),
                   ("Q-Links", qmap_rows([["Clk Div Wet", "Clk Div Loop", "Expression", "MIDI Ch"]]))),
               obj(("Tab", 5), ("SubTab", 1), ("Bank Direction", "RowTopDown"),
                   ("Q-Links", qmap_rows(bent_board.qlink_rows(bent_spec.SPEC))))]
    prog = qmap_rows([["Time", "Modify Wet", "Mix", "Clock"], ["Length", "Modify Loop", "Tone", "Width"],
                      ["Balance", "Fade", "Direct Loop", "Ramp Speed"], ["Ramp Wave", "Expression", "Wet On", "Loop On"]])
    return obj(("version", 4), ("info", obj(("version", 1), ("type", "CompleteDescription"))),
               ("Screen Mode Q-Links", obj(("version", 4), ("map", entries))),
               ("Program Mode Q-Links", prog))


# ------------------------------------------------------------------------------------------------------------------
# Previews
# ------------------------------------------------------------------------------------------------------------------
DEMO = {"Time": 70, "Modify Wet": 80, "Wet Mode": 0, "Wet On": 1, "Mix": 64, "Clock": 60, "Routing": 1, "Preset": 1,
        "Length": 127, "Modify Loop": 91, "Loop Mode": 1, "Loop On": 1, "Width": 127, "Tone": 20, "Sync": 1, "Freeze": 0,
        "Ramp Wave": 0, "Balance": 64, "Spread Solo": 1, "Ramp Speed": 64, "Fade": 127, "Direct Loop": 0, "Loop Size": 1,
        "Overdub": 0, "Ramp Clock": 1, "Bounce": 1, "Spread": 1, "Trails": 1, "MIDI Clock": 0, "Ramping": 1,
        "Clk Div Wet": 5, "Clk Div Loop": 5, "Expression": 0, "Exp Active": 0, "MIDI Ch": 2}
KNOB_RANGE = {"MIDI Ch": (1, 16), "Clk Div Wet": (0, 7), "Clk Div Loop": (0, 7)}
DEMO_TEXT = {"Time": "70", "Modify Wet": "80", "Mix": "64", "Clock": "12k", "Length": "127", "Modify Loop": "1x Fwd",
             "Width": "127", "Tone": "20", "Ramp Wave": "Triangle", "Balance": "Even", "Fade": "Infinite", "Direct Loop": "None",
             "Ramp Speed": "1.4 s", "Clk Div Wet": "1/4", "Clk Div Loop": "1/4", "Expression": "0", "MIDI Ch": "2"}


def norm_of(p):
    v = DEMO.get(p, 0)
    if p in CHOICES:
        return v / max(1, len(CHOICES[p]) - 1)
    lo, hi = KNOB_RANGE.get(p, (0, 127))
    if p in BOOLS:
        return float(v)
    return (v - lo) / (hi - lo)


def frame(img, k, frames):
    hh = img.height // frames
    return img.crop((0, k * hh, img.width, (k + 1) * hh))


def render_preview(bg, widgets, assets, qrect=None):
    im = bg.copy()
    d = ImageDraw.Draw(im, "RGBA")
    vf = font(FONT_SEMI, 17)
    for wd in widgets:
        p, k = wd["param"], wd["kind"]
        if skin.baked(wd):
            skin.preview(im, wd, assets, norm_of, DEMO_TEXT.get(p, str(DEMO.get(p, ""))), font(FONT_SEMI, 21), VALUE_COL)
        elif k == "knob":
            s = wd["size"]
            fi = int(round(norm_of(p) * 126))
            im.alpha_composite(frame(assets[wd["strip"]], fi, 127), (wd["cx"] - s // 2, wd["cy"] - s // 2))
            py_ = wd["cy"] - s // 2 + s + wd["pill"]   # the pill itself is in the background
            tracked(d, (wd["cx"], py_ + VAL_H / 2), DEMO_TEXT.get(p, str(DEMO.get(p, ""))), vf, rgba(wd["vcol"]), track=0.5)
        elif k == "lever":
            s = wd.get("size", TOG)
            n = wd["frames"]
            fi = int(round(norm_of(p) * (n - 1)))
            im.alpha_composite(frame(assets[wd["strip"]], fi, n), (wd["cx"] - s // 2, wd["cy"] - s // 2))
        elif k in ("legend", "pill"):
            if wd["n"] > 1:
                on = int(round(norm_of(p) * (wd["n"] - 1))) == wd["idx"]
            else:
                on = norm_of(p) >= 0.5
            im.alpha_composite(assets[wd["img"] + ("_on.png" if on else "_off.png")], (wd["x"], wd["y"]))
        elif k in ("stomp", "button"):
            s = wd["size"]
            on = norm_of(p) >= 0.5
            img = assets["stomp_on.png" if on else "stomp_off.png"] if k == "stomp" else assets[wd["on"] if on else wd["off"]]
            im.alpha_composite(img, (wd["cx"] - s // 2, wd["cy"] - s // 2))
        elif k == "led":
            s = wd["size"]
            im.alpha_composite(frame(assets[wd["strip"]], int(DEMO.get(p, 0)), wd["frames"]), (wd["cx"] - s // 2, wd["cy"] - s // 2))
        elif k == "ledover":
            s = wd["size"]
            if DEMO.get(p, 0) and DEMO.get(wd["also"], 0):
                im.alpha_composite(assets[wd["img"]], (wd["cx"] - s // 2, wd["cy"] - s // 2))
        elif k == "dip":
            im.alpha_composite(assets["dip_on.png" if DEMO.get(p, 0) else "dip_off.png"], (wd["x"], wd["y"]))
    if qrect:
        x, y, w, h = map(int, qrect.split())
        d.rounded_rectangle([x, y, x + w, y + h], radius=10, outline=(255, 162, 26, 255), width=3)
    return im


# ------------------------------------------------------------------------------------------------------------------
def dump_compact(value):
    if isinstance(value, Obj):
        return "{" + ",".join(json.dumps(str(k)) + ":" + dump_compact(v) for k, v in value) + "}"
    if isinstance(value, (list, tuple)):
        return "[" + ",".join(dump_compact(v) for v in value) + "]"
    if isinstance(value, bool):
        return "true" if value else "false"
    if isinstance(value, (int, float)):
        return repr(value) if isinstance(value, float) else str(value)
    return json.dumps(value, ensure_ascii=False)


def check_params(params_json):
    with open(params_json, encoding="utf-8") as f:
        params = json.load(f)["params"]
    names = [p["name"] for p in params]
    if names != PARAMS:
        for i, (a, b) in enumerate(zip(names, PARAMS)):
            if a != b:
                sys.exit('make_skin: parameter %d is "%s", the skin expects "%s"' % (i, a, b))
        sys.exit("make_skin: the plugin has %d parameters, the skin expects %d" % (len(names), len(PARAMS)))
    for p in params:
        if p["name"] in CHOICES and p.get("choices") and p["choices"] != CHOICES[p["name"]]:
            sys.exit("make_skin: choices of %s differ: %s" % (p["name"], p["choices"]))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("params")
    ap.add_argument("out")
    ap.add_argument("--preview")
    ap.add_argument("--scene", help="only write the 3D scene for tools/stomp3d/bake.py into this folder")
    ap.add_argument("--marker-font", default="sedgwick", help="sedgwick (ships) or a path to a font for mock-ups only")
    a = ap.parse_args()
    if a.marker_font != "sedgwick":
        bent_board.set_marker_font("slopdogz", a.marker_font)
    check_params(a.params)
    if a.scene:
        face3d.build(face_widgets()).export(a.scene)
        return
    global CH
    CH = stomp3d.Chassis(CHASSIS)
    face = skin.place(CH, face_widgets())
    if os.path.isdir(a.out):
        shutil.rmtree(a.out)
    os.makedirs(a.out)
    assets = {}

    def save(name, im):
        assets[name] = im
        im.save(os.path.join(a.out, name), optimize=True)

    save("knob_mid.png", knob_strip(MIDI_KNOB))
    skin.save_parts(CH, face, save, {"pearl": dict(color=(92, 36, 98), width=4.4, edge=(255, 246, 253, 150))}, FONT_SEMI)
    # TAP and SAVE act on every touch (the parameter just flips), so both images are the same
    tap_img = round_button(110, "TAP", False, (255, 120, 110), ring=PRINT, off_fill=PRINT, off_text=(255, 236, 246))
    save("btn_tap_on.png", tap_img)
    save("btn_tap_off.png", tap_img)
    for wd in midi_widgets():
        if wd["kind"] == "pill":
            momentary = wd["param"] in ("Save Left", "Save Right")
            save(wd["img"] + "_on.png", pill_button(wd["text"], not momentary, wd["w"], wd["h"], PRINT))
            save(wd["img"] + "_off.png", pill_button(wd["text"], False, wd["w"], wd["h"], PRINT))
    save("dip_on.png", dip_switch(True, DIP_W, DIP_H))
    save("dip_off.png", dip_switch(False, DIP_W, DIP_H))
    for name, rgba_ in (("pill_val.png", (255, 255, 255, 95)), ("pill_val_dark.png", (255, 255, 255, 26))):
        big = Image.new("RGBA", (96 * SS, VAL_H * SS), (0, 0, 0, 0))
        ImageDraw.Draw(big).rounded_rectangle([0, 0, 96 * SS - 1, VAL_H * SS - 1], radius=VAL_H * SS // 2, fill=rgba_)
        save(name, downsample(big, 96, VAL_H))

    bg_pedal = draw_pedal_tab()
    bg_dips, bg_midi = draw_dips_tab(), draw_midi_tab()
    # Value pills are printed into the backgrounds (an Image widget under the value label was not drawn on the MPC)
    for bg, widgets in ((bg_midi, midi_widgets()),):
        for wd in widgets:
            if wd["kind"] == "knob":
                pill = assets["pill_val_dark.png" if wd["vcol"] == HID_TEXT else "pill_val.png"]
                bg.alpha_composite(pill, (wd["cx"] - 48, wd["cy"] - wd["size"] // 2 + wd["size"] + wd["pill"]))
    for n, im in (("bg_pedal.png", bg_pedal), ("bg_dips.png", bg_dips), ("bg_midi.png", bg_midi)):
        im.convert("RGB").save(os.path.join(a.out, n), optimize=True)

    # BENT page: the circuit-bent board (tools/bent_board.py + tools/bent_spec.py)
    bg_bent = bent_board.render_page(bent_spec.SPEC)
    bg_bent.save(os.path.join(a.out, "bg_bent.png"), optimize=True)
    for n, im in bent_board.make_assets(bent_spec.SPEC).items():
        save(n, im)

    cell_defs = {}
    for wd in midi_widgets():
        if wd["kind"] == "knob":
            dark = wd["vcol"] == HID_TEXT
            name = cell_name(wd)
            if name not in cell_defs:
                cd, cw, chh = knob_cell_def(wd["strip"], wd["size"], wd["vcol"], "pill_val_dark.png" if dark else "pill_val.png",
                                            wd["pill"])
                cell_defs[name] = cd
                cell_defs_size[name] = (cw, chh)
        if wd["kind"] == "lever":
            name = "lever_%s" % wd["strip"].split(".")[0]
            cell_defs[name] = lever_def(wd["strip"], wd.get("size", TOG), wd["frames"])
    cell_defs.update(skin.defs(face, VALUE_COL))
    tui = build_tui({"face": face, "dips": dips_widgets(), "midi": midi_widgets()}, None, cell_defs)
    with open(os.path.join(a.out, "TUI.json"), "w", encoding="utf-8", newline="\n") as f:
        f.write(dump_json(tui) + "\n")
    with open(os.path.join(a.out, "Q-Links.json"), "w", encoding="utf-8", newline="\n") as f:
        f.write(dump_json(build_qlinks()) + "\n")

    if a.preview:
        os.makedirs(a.preview, exist_ok=True)
        for name, bg, wg, qr in (("PEDAL (clean)", bg_pedal, face, None), ("PEDAL", bg_pedal, face, skin.qrect(face, FACE_COLS[0], ch=CH)),
                                 ("HIDDEN", bg_pedal, face, skin.qrect(face, HID_COLS[1], ch=CH)),
                                 ("DIPS", bg_dips, dips_widgets(), dip_qrect(0)),
                                 ("MIDI", bg_midi, midi_widgets(), midi_qrect())):
            render_preview(bg, wg, assets, qr).convert("RGB").save(os.path.join(a.preview, "MoodRing - %s.png" % name))
        bent_board.page_with_widgets(bg_bent, bent_spec.SPEC, assets, bent_spec.DEMO).convert("RGB").save(
            os.path.join(a.preview, "MoodRing - BENT.png"))
    total = sum(os.path.getsize(os.path.join(a.out, n)) for n in os.listdir(a.out))
    print("make_skin: %d files, %.1f KB" % (len(os.listdir(a.out)), total / 1024))


if __name__ == "__main__":
    main()
