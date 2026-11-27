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

Tested on an MPC Key 61, MPC OS 3.10.1.12 ([tested.json](tested.json)).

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

Touch: drag a knob, double-tap for the big editor. Toggles: tap a legend (REVERB / DELAY / SLIP ...) or drag the
lever. Footswitches toggle the channel; their LEDs show on / freeze (wet) and listening blink / play / overdub (loop).

Preset toggle: SAVE L / SAVE R (MIDI tab) store the current sound; flipping the toggle to L or R recalls it, LIVE goes
back to what you had. Slots are saved with the project. Footswitch states are not part of a preset.

## Driving the real pedal

Parameter values are the pedal's CC values (Time 70 = CC14 value 70, Wet Mode Delay = CC21 value 2, ...). The MPC
gives effect plugins no MIDI and drops plugin MIDI output, so on the MPC the plugin cannot talk to the pedal itself.
See [docs/CC-MAP.md](docs/CC-MAP.md) for the full map and how to set up a MIDI track that controls the MOOD MKII with the
same layout. In hosts that pass plugin MIDI, the plugin sends and receives these CCs on MIDI Ch (default 2).

## Build

`./build.sh` in WSL: DSP tests (ASan/UBSan), skin + previews (`docs/skin-preview`), native + arm32 + arm64 builds,
skin validation, Akai's host simulator, an end-to-end test of the real library, and the zip in `dist/`. `./release.sh GreasyCratez/MoodRing` then makes the open-mpc catalog zips in `release/`.
`./build.sh test` runs the DSP tests only. Design notes: [docs/DESIGN.md](docs/DESIGN.md).
