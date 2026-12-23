# MoodRing for MPC

A wet channel + micro-looper insert effect for standalone MPCs, modelled on the Chase Bliss **MOOD MKII**, with a
screen laid out like the pedal and every control on the pedal's own MIDI CC values.

* **Wet channel:** Reverb (multi-tap cluster that MODIFY smears into a haze), Delay (clean, max feedback loops
  forever), Slip (auto-sampler / pitch shifter in semitone steps, forward or reverse). Freeze on all three.
* **Micro-looper:** always listening; engage it and it loops what just happened. Env (input-triggered stutter),
  Tape (speed/direction in octave steps, loop shortening), Stretch (granular time-stretch). Overdub, fade, no-dub.
* **CLOCK:** the shared sample rate, 2k to 64k in the pedal's eleven harmonised steps (or smooth): it sets loop length,
  delay time and grit. The dry signal never goes through it (the pedal's dry path is analog).
* Routing, hidden options, all 16 dip switches (Classic, Miso, Spread, Dry Kill, Trails, Latch, No Dub, Smooth and the
  ramping/expression bank), ramping with five waveforms, tap tempo, MPC-tempo sync, two preset slots on the toggle.

![PEDAL](docs/screenshots/moodring.png)

0.1.2, 0.2.1 and 0.3.1 were tested on an MPC Key 61, MPC OS 3.10.1.12 ([tested.json](tested.json)). The 0.3.2 files were tested on the MPC Key 61 (MPC OS 3.11.0.12) on 2026-12-20 while still numbered 0.3.1; only the version number changed after that test. 0.4.0 (the 3D look) was tested on the MPC Key 61 (MPC OS 3.11.0.12) on 2026-12-22.

## Install

Needs MPC OS 3.10.1 or later. On the MPC: **Menu > Preferences > Enhancements**, tick **Enable Enhancements** and
**External Plugin Support**, accept the warning, then restart the MPC.

### With the OpenMPC Plugin Manager (easiest)

The [Open MPC catalog](https://open-mpc.github.io/) lists MoodRing (id `moodring`), and its Plugin Manager installs,
updates and removes it for you.

1. **Get the Plugin Manager onto the MPC (once).** Follow
   [Install the Plugin Manager](https://open-mpc.github.io/install.html): download its `-mpc-sdk.zip`, unzip it, and
   copy the folder `OpenMPC - VST - Plugin Manager` into `VST2 Plugins` on a USB stick, an SD card or the MPC's
   internal drive.
2. **Open it.** Add a Plugin track and choose **External VST Plugins > OpenMPC > Plugin Manager**.
3. **Find MoodRing.** Browse on the MPC's screen, or open the web address shown on the Plugin Manager's status line
   on a phone or computer on the same Wi-Fi.
4. **Install.** Pick MoodRing, press **Apply**, and let the MPC restart once.
5. **Use it.** On an audio, drum or plugin track, add an insert effect: **External VST Plugins > GreasyCratez >
   MoodRing**.

To **update**, install the newer version the same way. To **remove** it, select it under **Installed**, press
**Remove**, then **Apply**. Your projects are kept.

**Can't find it?** The catalog lists a plugin only after its entry is merged and the nightly catalog build has
run. Beta versions (GitHub pre-releases) show up only in the beta channel.

### By hand

Download `MoodRing-<version>-mpc-sdk.zip` from the [Releases](../../releases) page and unzip it. Copy the folder
`GreasyCratez - VST - MoodRing` into a folder named `VST2 Plugins` at the root of an MPC drive, then restart the
MPC. One folder works on every model, 32-bit and 64-bit. To remove it, delete the folder.

The `-mpc-armv7.zip` (Key 61, Key 37, Live, Live II, One, X, Force) and `-mpc-aarch64.zip` (64-bit models) on each
release are the catalog's packages. The Plugin Manager uses them, and each one also carries its own `install.sh` and
`INSTALL.md` for installing over SSH.

## The screen

| Tab | What | Q-Links (Column banks, top to bottom) |
|---|---|---|
| PEDAL | The pedal face: wet strip, centre strip, looper strip. The hidden options panel sits to the right. | Bank 1: Time, Modify, Wet Mode, Wet footswitch. Bank 2: Mix, Clock, Routing, Preset. Bank 3: Length, Modify, Loop Mode, Loop footswitch |
| HIDDEN | Same screen; the knobs now drive the hidden panel (each option sits where it lives on the pedal) | Bank 1: Width, Tone, Sync, Freeze. Bank 2: Ramp Wave, Balance, Spread Solo, Ramp Speed. Bank 3: Fade, Direct Loop, Loop Size, Overdub |
| DIPS | The two red dip banks, as on the pedal's top edge (photo order: CUSTOMIZE left, CONTROL right) | Four banks of four adjacent switches (left to right) |
| MIDI | Clock divisions, expression, MIDI channel; MIDI clock, ramping run/stop, expression source, tap, save L/R; the CC chart | Clk Div Wet, Clk Div Loop, Expression, MIDI Ch |
| BENT | Circuit bends on the pedal's board (plugin only, no pedal CC; all inert while Bend is down): Xtal (clock down to 1/16), Finger (clock wanders and follows the input), Bit Rot (bit flips recorded into the loop; Pins picks the bits), Addr Skip (the loop jumps in chunks), Starve (sag, stalls, lost bits), Cross Clk (loud wet sound speeds the clock up) | Q-Links 9-12: Starve, Cross Clk, Pins, Bend. 13-16: Xtal, Finger, Bit Rot, Addr Skip |

Touch: drag a knob, double-tap for the big editor. Toggles: tap a legend (REVERB / DELAY / SLIP ...) or drag the
lever. Footswitches toggle the channel; their LEDs show on / freeze (wet) and listening (faint) / play / overdub (loop).

Preset toggle (works like the pedal's): SAVE L / SAVE R (MIDI tab) store what you hear. Flipping the toggle to L or R
plays that sound without moving any control on screen; touch a control and it takes over from the preset, as a knob
does on the pedal. LIVE goes back to the controls as they are. Slots and held values are saved with the project.
Footswitch states are not part of a preset.

## Driving the real pedal

Parameter values are the pedal's CC values (Time 70 = CC14 value 70, Wet Mode Delay = CC21 value 2, ...). The MPC
gives effect plugins no MIDI and drops plugin MIDI output, so on the MPC the plugin cannot talk to the pedal itself.
See [docs/CC-MAP.md](docs/CC-MAP.md) for the full map and how to set up a MIDI track that controls the MOOD MKII with the
same layout. (MIDI Ch is kept for that map and for saved projects; the plugin itself sends no MIDI.)

## MPC Sample (Knob FX)

On the MPC Sample (firmware 1.4.0 or later) MoodRing runs as a Knob FX with six controls: three knobs, and the same
three with SHIFT held. The Sample has no plugin screen, so everything else stays at the Init program's values. The
Q-Links and screen on the other MPCs are unchanged.

| Knob | Normal | SHIFT |
|---|---|---|
| 1 | Time | Wet (on / off) |
| 2 | Modify (wet) | Mode (Reverb / Delay / Slip) |
| 3 | Mix | Loop (on / off) |

Init loads with both channels off (the dry signal passes untouched), as on the other MPCs. Hold SHIFT and turn knob 1
past halfway to switch the wet channel on; SHIFT + knob 3 does the same for the micro-looper.

## Build

The project lives in the Akai MPC Plugin SDK's `plugins/` folder
([inmusic-software/mpc-plugin-builder-sdk](https://github.com/inmusic-software/mpc-plugin-builder-sdk)): clone the SDK,
then clone this repo into `plugins/MoodRing` (or set `MPC_SDK` to the SDK's path). With a Python that has Pillow:

```
python tools/build_all.py        # DSP tests, skin + previews, native + arm32 + arm64, validation, host_sim, dist/ zip
python tools/build_all.py test   # DSP tests only
```

On Linux or WSL, `tools/check_linux.sh` then adds the DSP tests under ASan/UBSan, the arm32 libc-import check and an
end-to-end test of the real library. Design notes: [docs/DESIGN.md](docs/DESIGN.md).

## Changes

* **0.4.0** (2026-12-22): the PEDAL and HIDDEN pages in 3D: the pedal and its hidden-options panel on a wooden desk, bigger print, glass value windows. Sound, parameters, Q-Links unchanged.
* **0.3.2** (2026-12-20): BENT page: the Greasy.wtf mark replaces the old crate logo. Sound, parameters, Q-Links unchanged.
* **0.3.1** (2026-12-12): picking a preset in the MPC's PRESET menu now moves the knobs on the screen to the preset's values. Before, the sound changed but the knobs kept showing the old settings. Sound and parameters unchanged.
* **0.3.0** (2026-12-08): MPC Sample support: a Knob FX mapping (Time, Modify, Mix; SHIFT: Wet, Mode, Loop). Nothing changes on the other MPCs.
* **0.2.1** (2026-12-06): Level-matched: switching it on no longer jumps in volume against the dry signal (Mix 48 in Lo-Fi Echo, Clock Bounce, Classic MKI, Bent: Crystal Finger; the hardware mix law keeps dry and wet both at full near noon).
* **0.2.0** BENT page: six circuit bends plus Pins and a Bend toggle, appended after the existing parameters (projects
  from 0.1.x load unchanged, with Bend down), and three Bent programs. The bent clock is held to 100 Hz-70 kHz so the
  bends cost no more CPU than the stock pedal. Includes the 0.1.3 fix.
* **0.1.3** (built, never published) Fixes MPCs crashing now and then: MoodRing no longer runs a background thread
  that told the MPC about LED blinks, preset recalls and button presses. It never calls the host now; the skin draws
  the LEDs and the preset toggle works like the pedal's (see the top of `src/MoodRing.cpp`).
* **0.1.2** First release.

## Release

`python tools/release.py` makes the OpenMPC catalog zips, checksums and pull-request text in `release/`.
The steps are in [docs/RELEASING.md](docs/RELEASING.md); the catalog entry is [catalog/moodring.json](catalog/moodring.json).

## Contact

Found a bug? Open an issue here with the plugin version, your MPC model and MPC OS version.
Anything else: [support@greasy.wtf](mailto:support@greasy.wtf). New releases and announcements:
[Discord](https://greasy.wtf/discord). Made something with it? We love being tagged:
[X @GreasyCratez](https://x.com/GreasyCratez) · [Instagram @greasy.wtf](https://instagram.com/greasy.wtf),
or post it in #show-and-tell on [Discord](https://greasy.wtf/discord).
All GreasyCratez plugins: [greasy.wtf/cratez](https://greasy.wtf/cratez).

## Licence and credits

MIT ([LICENSE](LICENSE)). All DSP is original. Skin font: Barlow Semi Condensed (SIL Open Font License,
[tools/fonts/OFL.txt](tools/fonts/OFL.txt)). BENT page notes: Sedgwick Ave (SIL Open Font License,
[tools/fonts/OFL-SedgwickAve.txt](tools/fonts/OFL-SedgwickAve.txt)). Built with Akai's MPC Plugin SDK.

MOOD and Chase Bliss are trademarks of their owner. MoodRing is an unofficial tribute: not affiliated with or endorsed
by Chase Bliss, Akai Professional or inMusic.
