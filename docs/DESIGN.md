# MoodRing design notes

Sources: the MOOD MKII manual and MIDI manual (chasebliss.com), the user's photos of the pedal. The Max for Live
"Chase Bliss Mood MK2 MIDI controller" page refused automated access (HTTP 403), so the CC map comes from the official
MIDI manual alone.

## Files

* `src/mood_engine.h` the DSP (no framework): resampled clock core, wet channel, micro-looper, ramper.
* `src/mood_params.h` the frozen parameter order and the CC map.
* `src/MoodRing.cpp` parameters, ramping/expression/tap, the preset hold, deferred reset.
* `tools/make_skin.py` the whole skin from code (one layout table for TUI.json and the previews).
* `tests/dsp_test.cpp`, `tests/plugin_e2e.cpp`.

## Engine

* **Clock.** The effect core runs at Fc = 2k..64k (eleven steps at the MIDI manual's thresholds, or continuous with
  SMOOTH). Input reaches it through linear interpolation with no anti-alias filter (low clocks alias on purpose),
  output returns through linear interpolation and a gentle reconstruction low-pass (CLASSIC: zero-order hold, plus
  noise that grows as the clock drops). Buffers are in core samples, so the clock scales every time and pitch.
* **Buffers.** Looper 65536 core samples (FULL: 1 s at 64k .. 32 s at 2k; HALF = 32768, the MKI's 0.5-16 s, which
  matches the published MKI range). Wet ring 32768.
* **Reverb.** Input diffusion (4 allpasses, gain from MODIFY), 8 taps spread over a size set by TIME, recirculation
  through 2 more allpasses. MODIFY 0 = discrete multi-tap, max = smooth reverb. TIME glides, so moving it bends the
  cluster (the manual's "wild modulation"). CLASSIC adds a short comb in the loop (ringy trails).
* **Delay.** TIME crossfades between read heads (no pitch bends; CLASSIC slides the head instead). MODIFY max = feedback
  exactly 1 (loops forever). Spread = ping-pong that mirrors the input's panning.
* **Slip.** Two-grain shifter over a continuously written buffer; MODIFY in semitone steps: noon neutral, clockwise to
  2x forward, counter-clockwise reverse (1x just left of noon to 2x at the minimum). Freeze stops the writing.
* **Looper.** Always records input + wet output while bypassed; engaging loops the last buffer's worth (or the wet
  TIME with Sync Loop>Wet, or a power-of-two number of beats when following the tempo). Env: an envelope over the
  input repeats the current slice while it is above the MODIFY threshold. Tape: MIDI-table speeds, LENGTH shortens
  (CLASSIC: chops). Stretch: two grains re-seeded from a centre that moves at the MIDI-table rate. Overdub writes the
  clean input; FADE < max decays old material per pass; NO DUB replaces; CLASSIC + NO DUB mutes the loop while dubbing.
* **Mix.** Dry and effect both full at noon (dry falls above noon, effect below). Both channels off: unity dry.
  DRY KILL removes it always. BALANCE: wet only at 0, even at noon, loop only at 127.
* **Ramping.** The CONTROL dips choose knobs. BOUNCE: continuous motion between the knob and 0 (SWEEP B) or 127
  (SWEEP T), waveform morphing through the five shapes; off: one ramp when a channel turns on. RAMP SPEED: 30 s per
  cycle at 0 down to 0.1 s at 127. Ramping (CC52) Stop pauses it.

## Interpretations (the manuals do not say)

* Slip's reverse side layout, Env's threshold range, all time ranges in ms, reverb tap pattern, ramp speed range.
* Sync Wet>Loop: TIME picks 1/16, 1/8, 1/4, 1/3, 1/2 or 1x the loop length.
* Clock division: the note value one MPC beat stands for; synced note values are relative to it (quarter = identity).
  Delays that do not fit the buffer at the current clock halve until they do (as the MIDI manual describes).

## Where the plugin differs from the pedal

* **MIDI Clock defaults to Ignore.** The MPC always has a tempo; the pedal only syncs when it receives clock.
* **Freeze / Overdub are switches** (no footswitch hold on a touch screen). LATCH is kept for the CC map and presets.
* **MIX stays MIX while ramping**; RAMP SPEED is its own knob (HIDDEN tab, centre bottom). On the pedal the MIX knob
  turns into ramp speed.
* **Expression:** the MPC has no expression input; EXPRESSION (CC100) takes over from ramping when Exp Active is on
  (a plugin-only switch standing for "a pedal is plugged in"). POLARITY reverses it.
* **Not modelled:** Synth Mode (needs MIDI notes; MPC effects get none), true bypass, the hidden-menu footswitch combo,
  factory reset.

## CPU

x86 (this PC), 64k clock, 128-frame blocks: bypass 0.16 %, reverb 0.85 %, delay 0.38 %, slip 0.45 %, tape 0.30 %,
stretch 0.50 %, env 0.36 %; worst combination 1.3 % (DSP test). host_sim average 0.18 %. TouchEQ (0.66 %) and
DualBank (1.1 %) run on the Key 61, so this should fit, but it is unverified on the device. Lower clocks cost less.
No threads of its own and no calls into the host since 0.1.3 (see below).

## Status (0.1.0, 2026-11-20)

Built, all offline checks pass (DSP tests, validator 0 errors, host_sim 20/20, end-to-end). Not yet on the MPC:
skin rendering on hardware, Q-Link banking, CPU, the LED refresh, the legend buttons.

## Crash fix (0.1.3, 2026-12-04)

Reported: MPCs crashing now and then with MoodRing loaded (the user's Key 61 and another user). The Key 61's Sentry
marker shows an MPC crash on 2026-11-29 07:47:45 UTC; the dump had already been uploaded and deleted and the journal
does not survive a reboot, so no log names the cause. What MoodRing 0.1.0-0.1.2 did that a plain effect does not:

1. A worker thread called `audioMasterAutomate` (the host's "parameter changed" callback) from outside the audio
   and UI threads: the loop LED blinked while the looper was listening (always), about twice a second per instance,
   for as long as the plugin existed, including during project load and plugin removal. Also preset recalls (a burst
   of up to 40 calls), momentary-button releases and received CCs.
2. On project load the framework restores parameters first and preset slots second; in between the worker saw the
   Preset toggle "move" and recalled a stale slot, writing parameters and calling the host in the middle of the load.
3. prepare()/reset() arrive on the UI thread and could reset the engine while process() ran. Memory-safe (every
   buffer index is masked or clamped), but with SMOOTH on the clock could read 0 and put a NaN (0/0) in the tone
   filter, silencing the wet channel.
4. MIDI in/out code that cannot work on an MPC (no MIDI to effects, plugin MIDI out dropped) but still made host calls
   from the audio thread.

0.1.3 removes all four: no thread, no host calls at all (tested: zero `audioMasterAutomate`/MIDI calls, no new
thread), LEDs drawn by the skin from Wet On / Freeze / Loop On / Overdub, TAP and SAVE act on every flip of their
parameter, the preset toggle holds a slot's values pedal-style (audio thread only, nothing written back), and
prepare()/reset() only raise flags handled at the start of the next block. The engine also refuses a clock below
1 kHz and recomputes filter coefficients at most every 0.2 % of clock change (SMOOTH glides used to do it every
sample). Stress test: audio on one thread, suspend/resume, sample-rate changes, parameter writes and state
save/load on another; ThreadSanitizer finds no race in MoodRing's code (the ones it reports are in the SDK
framework's own prepare/sample-rate flags, shared by every SDK plugin).

The two LED parameters (indices 50, 51) stay in the list so saved projects keep their order; nothing writes them.

## 3D face (0.4.0, 2026-12-22)

Skin only; `skins/Q-Links.json` is byte-identical to 0.3.2's. PEDAL and HIDDEN are one baked page: `tools/face3d.py` holds the
artwork and the flat positions, `tools/stomp3d/` is the family kit (its README has the loop), `tools/chassis/` the checked-in
results. Re-bake with `python tools/stomp3d/bake.py` (Blender 5.1); `build_all.py` never needs Blender. LOOP>WET and WET>LOOP
stand on one line with OFF under them, because the three words at a readable size do not fit side by side.
