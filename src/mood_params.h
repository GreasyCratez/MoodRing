// mood_params.h - MoodRing parameter list and its map onto the MOOD MKII's MIDI CCs.
//
// SPDX-License-Identifier: MIT
//
// PARAMETER ORDER IS FROZEN (saved projects, the skin and Q-Links depend on it). Only ever append.
//
// Every knob parameter holds the pedal's own MIDI value (0..127), every switch the pedal's step, so a plugin value
// is the CC value the real MOOD MKII wants (MIDI manual, pages 3-8). kCC below is that map; it is also printed in
// docs/CC-MAP.md and drawn on the skin. Default MIDI channel 2 (the pedal's default).

#pragma once

namespace moodp {

enum P
{
    // --- pedal face: one column per vertical strip (the Q-Link banks of the PEDAL tab) -----------------------
    kTime, kModW, kWetMode, kWetOn,            // wet channel strip:   TIME, MODIFY, REVERB/DELAY/SLIP, footswitch
    kMix, kClock, kRouting, kPreset,           // centre strip:        MIX (RAMP), CLOCK, routing toggle, preset toggle
    kLength, kModL, kLoopMode, kLoopOn,        // micro-looper strip:  LENGTH, MODIFY, ENV/TAPE/STRETCH, footswitch
    // --- hidden options (HIDDEN tab): each sits where it lives on the pedal (hold both footswitches) ----------
    kWidth, kTone, kSync, kFreeze,             // under TIME, wet MODIFY, wet toggle; FREEZE = wet footswitch hold
    kRampWave, kBalance, kSpreadSolo, kRampSpeed,   // under MIX, CLOCK, routing; ramp speed (MIX while ramping)
    kFade, kDirect, kLoopSize, kOverdub,       // under LENGTH, loop MODIFY, loop toggle; OVERDUB = loop footswitch hold
    // --- dip switches: left bank (CONTROL / ramping & expression), right bank (CUSTOMIZE) ---------------------
    kDipTime, kDipModW, kDipClock, kDipModL, kDipLength, kDipBounce, kDipSweep, kDipPolarity,
    kDipClassic, kDipMiso, kDipSpread, kDipDryKill, kDipTrails, kDipLatch, kDipNoDub, kDipSmooth,
    // --- MIDI / misc --------------------------------------------------------------------------------------------
    kMidiClock, kRamping, kDivWet, kDivLoop, kTap, kExpression, kExpActive, kMidiCh, kSaveL, kSaveR,
    // --- read-only, for the screen ------------------------------------------------------------------------------
    kWetLed, kLoopLed,
    // --- BENT page (0.2.0, appended): circuit bends, all inert while Bend is down -----------------------------------
    kBXtal, kBFinger, kBRot, kBAddr, kBStarve, kBCross, kBPins, kBend,
    kNumParams
};

// CC number per parameter (-1 = plugin only, no pedal CC). Pedal value encodings are in mood_params.h users.
constexpr int kCC[kNumParams] = {
    14, 17, 21, 103,
    15, 18, 22, -1,
    16, 19, 23, 102,
    24, 27, 31, 105,
    25, 28, 32, 20,
    26, 29, 33, 106,
    61, 62, 63, 64, 65, 66, 67, 68,
    71, 72, 73, 74, 75, 76, 77, 78,
    51, 52, 53, 54, 93, 100, -1, -1, -1, -1,
    -1, -1,
    -1, -1, -1, -1, -1, -1, -1, -1,
};

// Three-way toggles: the CC value sent for each position, and how a received value is read (MIDI manual p.3-4:
// "0, 1" / "2" / ">2").
constexpr int kTriOut[3] = { 0, 2, 127 };
inline int triFromCC(int v) { return v <= 1 ? 0 : (v == 2 ? 1 : 2); }

}  // namespace moodp
