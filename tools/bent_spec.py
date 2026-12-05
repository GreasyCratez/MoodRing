"""bent_spec.py - MoodRing's BENT page: what goes on the purple board (drawn by tools/bent_board.py).

The board is the MOOD's digital heart: U1 (clock + DSP), its crystal Y1 and the loop RAM U2. The bends:
  XTAL      a pot soldered across the crystal          -> the clock goes below 2k (down to 1/16)
  FINGER    two brass body contacts on the crystal     -> the clock wanders and follows the input
  BIT ROT   a data line bridged on the RAM             -> bit flips that get recorded into the loop
  ADDR SKIP alligator clips across RAM address pins    -> the loop jumps around in chunks
  STARVE    a pot in series with the 9 V supply        -> sag, stalls, lost bits, sputter
  CROSS CLK a bodge wire from the wet output to Y1     -> loud wet sound speeds the clock up
  PINS      which data lines BIT ROT bridges (LSB / MID / MSB)
  BEND      the toggle that switches all of it in (down = the stock pedal)
"""

import bent_board as bb

U1 = (560, 300)
Y1 = (330, 222)
U2 = (930, 300)


def parts(d, lyr):
    _ = lyr
    # U1: clock + DSP
    bb.dip(d, U1[0], U1[1], 40, 236, 62, ["MOOD", "CLOCK+DSP"], print_size=15)
    bb.silk_text(d, (U1[0] - 118, U1[1] + 54), "U1", 15)
    # Y1 and its load caps
    bb.crystal(d, Y1[0], Y1[1], "16.000")
    bb.silk_text(d, (Y1[0] - 30, Y1[1] - 32), "Y1", 15)
    bb.ceramic(d, Y1[0] - 52, Y1[1] + 40, 10, "22p")
    bb.ceramic(d, Y1[0] + 52, Y1[1] + 40, 10, "22p")
    # the XTAL bend pot
    bb.pot(d, 190, 238, 24, "XTAL")
    # FINGER: two body contacts
    bb.body_contact(d, 450, 214)
    bb.body_contact(d, 512, 214)
    # U2: loop RAM
    bb.dip(d, U2[0], U2[1], 28, 196, 56, ["62256", "LOOP RAM"], print_size=14)
    bb.silk_text(d, (U2[0] - 98, U2[1] + 50), "U2  D0-D15  A0-A14", 13)
    # the STARVE pot and the supply
    bb.electrolytic(d, 262, 350, 16, "C9 100u")
    bb.pot(d, 160, 392, 24, "STARVE")
    bb.resistor(d, 740, 820, 236)
    bb.silk_text(d, (760, 212), "R7", 13)
    bb.film_box(d, 640, 236, 46, 20, "47n")


def on_tape(d, lyr):
    _ = lyr
    # PINS: the three data-line bridges, as bits of wire taped above the switch
    for k, x in enumerate((717, 801, 885)):
        bb.leads(d, (x - 16, 448 + (k - 1) * 0), (x + 16, 448), 2.4)
        bb.solder_joint(d, x - 16, 448, 4)
        bb.solder_joint(d, x + 16, 448, 4)


PRODUCT = "MoodRing"
TABS = ["PEDAL", "HIDDEN", "DIPS", "MIDI", "BENT"]
ACTIVE = 4
DEMO = {"Xtal": (0.35, "/2.6"), "Finger": (0.6, "60 %"), "Bit Rot": (0.25, "25 %"), "Addr Skip": (0.0, "Off"),
        "Starve": (0.45, "45 %"), "Cross Clk": (0.3, "30 %"), "Pins": (1, ""), "Bend": (1, "")}

SPEC = dict(
    mask="purple",
    title="MOODRING",
    rev="REV GC-2",
    mascot=("ring", 1070, 300, 0.72),
    seed=12,
    top=[
        dict(kind="knob", param="Xtal", name="Xtal", to=(190, 214), pad_dx=139),
        dict(kind="knob", param="Finger", name="Finger", to=(481, 232)),
        dict(kind="knob", param="Bit Rot", name="Bit Rot", to=(880, 262)),
        dict(kind="knob", param="Addr Skip", name="Addr Skip", to=(1010, 262)),
    ],
    bottom=[
        dict(kind="knob", param="Starve", name="Starve", to=(160, 418)),
        dict(kind="knob", param="Cross Clk", name="Cross Clk", to=(500, 344)),
        dict(kind="seg", param="Pins", name="Pins", options=["LSB", "MID", "MSB"]),
        dict(kind="toggle", param="Bend", name="BEND"),
    ],
    traces=[
        [(Y1[0] + 30, Y1[1]), (420, 222), (440, 242), (442, 270)],     # Y1 -> U1
        [(684, 300), (712, 300), (732, 280), (832, 280)],                # U1 <-> U2 bus
        [(684, 316), (742, 316), (762, 296), (832, 296)],
        [(684, 332), (752, 332), (772, 312), (832, 312)],
        [(278, 350), (420, 350), (442, 330)],                # supply
    ],
    parts=parts,
    tape=[(815, 446, 236, 40, 0.6, 31)],
    on_tape=on_tape,
    wires=[
        ((206, 238), (250, 200), (290, 196), (Y1[0] - 28, Y1[1]), (240, 200, 40)),       # XTAL pot across Y1
        ((462, 214), (470, 186), (370, 178), (Y1[0] + 6, Y1[1] - 10), (236, 236, 236)),  # finger contact -> Y1
        ((628, 344), (640, 410), (420, 300), (Y1[0] + 24, Y1[1] + 6), (60, 160, 236)),   # CROSS: U1 out -> Y1
    ],
    leads=[((1012, 264), (874, 264), -70, -110, (220, 40, 40), 60)],
    glue=[(390, 196, 18, 12)],
    kapton=[(560, 386, 34, 16, 18, 21)],
    sticker=(1186, 206),
    notes=[
        (196, 160, "lick the crystal", 19, -3),
        (536, 160, "finger here", 19, 2),
        (840, 160, "rotten bits", 19, -2),
        (1010, 190, "jumpy", 18, 4),
        (40, 292, "slower", 20, 6),
        (40, 314, "than 2k", 20, 6),
        (220, 446, "kill the juice", 19, -4),
        (560, 360, "wet -> clock", 19, 3),
        (1120, 448, "flip it", 20, -5),
    ],
    arrows=[[(78, 290), (104, 262), (162, 246)]],
    skulls=[(1140, 160, 10)],
    stars=[(128, 186), (1244, 446)],
    tag=(1000, 436),
    legend=(330, 404),
)
