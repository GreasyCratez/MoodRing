# MoodRing / MOOD MKII CC map

Source: Chase Bliss MOOD MKII MIDI manual (pages 3-8). Default MIDI channel 2. Every MoodRing parameter value is the
value the pedal expects on that CC, so a setting copied from the plugin can be sent to the pedal unchanged.

| Plugin parameter | CC | Values the pedal reads | MoodRing sends |
|---|---|---|---|
| Time | 14 | 0-127 (synced: 32nd 0-12, 16th 13-36, 8T 37-61, 8th 62-84, dotted 8th 85-110, quarter 111-127) | value |
| Mix | 15 | 0-127 | value |
| Length | 16 | 0-127 (synced Tape: x1/32 .. x1 in the same bands) | value |
| Modify Wet | 17 | 0-127 | value |
| Clock | 18 | stepped: 2k 0-4, 3k 5-15, 4k 16-28, 6k 29-40, 8k 41-53, 12k 54-69, 16k 70-83, 24k 84-95, 32k 96-109, 48k 110-121, 64k 122-127 | value |
| Modify Loop | 19 | Tape: 4xR 0-4, 2xR 5-23, 1xR 24-42, .5xR 43-61, .5xF 62-84, 1xF 85-97, 2xF 98-119, 4xF 120-127. Stretch: NoStr R 0-15, 1.5xR 16-30, 2xR 31-46, 4xR 47-60, Stalled 61-80, 4xF 81-96, 2xF 97-111, 1.5xF 112-126, NoStr F 127 | value |
| Ramp Speed | 20 | 0-127 | value |
| Wet Mode | 21 | Reverb 0-1, Delay 2, Slip >2 | 0 / 2 / 127 |
| Routing | 22 | In 0-1, Loop+In 2, Loop >2 | 0 / 2 / 127 |
| Loop Mode | 23 | Env 0-1, Tape 2, Stretch >2 | 0 / 2 / 127 |
| Width (hidden) | 24 | 0-127 | value |
| Ramp Wave (hidden) | 25 | Triangle 0-14, Square 15-54, Sine 55-80, Random 81-126, Smooth random 127 | value |
| Fade (hidden) | 26 | 0-127 | value |
| Tone (hidden) | 27 | 0-127 | value |
| Balance (hidden) | 28 | 0-127 | value |
| Direct Loop (hidden) | 29 | 0-127 | value |
| Sync (hidden) | 31 | Loop>Wet 0-1, off 2, Wet>Loop >2 | 0 / 2 / 127 |
| Spread Solo (hidden) | 32 | Wet only 0-1, both 2, Loop only >2 | 0 / 2 / 127 |
| Loop Size (hidden) | 33 | Half 0-1, Full >1 | 0 / 127 |
| MIDI Clock | 51 | 0 ignore, >0 follow | 0 / 127 |
| Ramping | 52 | 0 stop, >0 run | 0 / 127 |
| Clk Div Wet / Loop | 53 / 54 | 0 1/32, 1 1/16, 2 1/8T, 3 1/8, 4 dotted 1/8, 5 1/4, 6 1/2, 7 whole | 0-7 |
| Dips CONTROL: Time, Modify W, Clock, Modify L, Length, Bounce, Sweep (B 0 / T >0), Polarity (F 0 / R >0) | 61-68 | off 0, on 1+ | 0 / 127 |
| Dips CUSTOMIZE: Classic, Miso, Spread, Dry Kill, Trails, Latch, No Dub, Smooth | 71-78 | off 0, on 1+ | 0 / 127 |
| Tap | 93 (or 107) | any value > 0 | 127 per tap |
| Expression | 100 | 0-127 | value |
| Loop On (footswitch) | 102 | off 0, on 1+ | 0 / 127 |
| Wet On (footswitch) | 103 | off 0, on 1+ | 0 / 127 |
| Freeze | 105 | off 0, on 1+ | 0 / 127 |
| Overdub | 106 | off 0, on 1+ | 0 / 127 |
| (pedal only) Hidden menu 104, True bypass 55, Factory reset 56, MIDI reset 110, Preset save 111, Synth mode 57-59, 80-84 | | | not sent |
| Preset | PC | PC 1 = right slot, PC 2 = left slot, PC 0 = live; save = PC while holding both footswitches | not sent |

## Controlling the real pedal from the MPC

The MPC host discards MIDI from plugins and gives insert effects no MIDI input (SDK host contract), so MoodRing on an
MPC track cannot drive the pedal. To play the hardware with the same layout:

1. Connect the MPC's MIDI out to the pedal's MIDI jack (TRS; Chase Bliss MIDIBox from 5-pin). Pedal on channel 2.
2. Make a MIDI track sending to that port, channel 2.
3. Assign its Q-Links to the CCs in the same order as MoodRing's PEDAL tab (column 1: 14, 17, 21, 103; column 2: 15,
   18, 22, -; column 3: 16, 19, 23, 102) and HIDDEN tab (24, 27, 31, 105 / 25, 28, 32, 20 / 26, 29, 33, 106).
4. Record or draw CC automation on that track; a value you liked in MoodRing is the same number on the pedal.

In a host that passes plugin MIDI on (most desktop DAWs), MoodRing sends each change as its CC on MIDI Ch, and also
accepts these CCs as input, so a MOOD MKII controller patch drives the plugin directly.
