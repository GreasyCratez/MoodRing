// MoodRing.cpp - MoodRing: a wet channel + micro-looper pedal for standalone MPCs, modelled on the Chase Bliss
// MOOD MKII, with every control on the pedal's own MIDI CC values.
//
// SPDX-License-Identifier: MIT
//
// The DSP lives in src/mood_engine.h, the parameter list and CC map in src/mood_params.h (both shared with the
// tests). This file feeds the engine, runs ramping / expression / tap tempo, handles the two preset slots of the
// preset toggle, and maps parameters to and from the pedal's CCs.
//
// Threads (0.1.3): MoodRing never calls the host and never writes its own parameters. 0.1.0-0.1.2 ran a worker
// thread that told the MPC about LED blinks, preset recalls and momentary buttons (audioMasterAutomate from a
// background thread, about twice a second per instance, also while projects load and plugins are removed), and could
// recall a stale preset slot in the middle of a project load. MPCs running it crashed now and then, so all of that is
// gone:
//   * LEDs are drawn by the skin straight from Wet On / Freeze / Loop On / Overdub.
//   * TAP and SAVE L/R act on any change of their parameter (each touch flips it), so nothing has to reset them.
//   * The preset toggle works like the pedal's: recalling a slot changes the sound, not the knobs. Each stored value
//     plays until its control is moved, then the control takes over (PresetHold below, audio thread only).
//   * prepare()/reset() can arrive on the UI thread while process() runs (host contract), so they only raise a flag
//     and the engine is reset at the start of the next block, on the audio thread.
//
// MIDI: the MPC gives effects no MIDI and drops plugin MIDI output (SDK host contract), and this library only runs
// on MPCs, so there is no MIDI code. The parameter values are the pedal's CC values; docs/CC-MAP.md shows how to drive
// the real MOOD MKII from an MPC MIDI track with the same numbers.

#include "mpc_plugin.h"
#include "gc_preset_report.h"   // the MPC's knobs follow a preset pick
#include "mood_engine.h"
#include "mood_params.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>   // std::this_thread::yield only: MoodRing starts no threads
#include <vector>

using namespace moodp;

class MoodRing : public mpc::Plugin
{
public:
    MoodRing() : mpc::Plugin(makeInfo())
    {
        using namespace mpc;
        auto knob = [&](const char* id, const char* name, float def) { addParam(floatParam(id, name, 0.0f, 127.0f, def, "", 0)); };
        auto tri = [&](const char* id, const char* name, std::vector<std::string> c, int def) { addParam(choiceParam(id, name, std::move(c), def)); };
        // pedal face
        knob("time", "Time", 70);
        knob("modw", "Modify Wet", 80);
        tri("wetmode", "Wet Mode", { "Reverb", "Delay", "Slip" }, 0);
        addParam(boolParam("weton", "Wet On", false));
        knob("mix", "Mix", 64);
        knob("clock", "Clock", 127);
        tri("routing", "Routing", { "In", "Loop+In", "Loop" }, 1);
        tri("preset", "Preset", { "Left", "Live", "Right" }, 1);
        knob("length", "Length", 127);
        knob("modl", "Modify Loop", 91);
        tri("loopmode", "Loop Mode", { "Env", "Tape", "Stretch" }, 1);
        addParam(boolParam("loopon", "Loop On", false));
        // hidden options
        knob("width", "Width", 127);
        knob("tone", "Tone", 0);
        tri("sync", "Sync", { "Loop>Wet", "Off", "Wet>Loop" }, 1);
        addParam(boolParam("freeze", "Freeze", false));
        knob("rampwave", "Ramp Wave", 0);
        knob("balance", "Balance", 64);
        tri("spreadsolo", "Spread Solo", { "Wet", "Both", "Loop" }, 1);
        knob("rampspeed", "Ramp Speed", 64);
        knob("fade", "Fade", 127);
        knob("direct", "Direct Loop", 0);
        tri("loopsize", "Loop Size", { "Half", "Full" }, 1);
        addParam(boolParam("overdub", "Overdub", false));
        // dip switches
        addParam(boolParam("dip_time", "Ramp Time", false));
        addParam(boolParam("dip_modw", "Ramp Mod W", false));
        addParam(boolParam("dip_clock", "Ramp Clock", false));
        addParam(boolParam("dip_modl", "Ramp Mod L", false));
        addParam(boolParam("dip_length", "Ramp Length", false));
        addParam(boolParam("dip_bounce", "Bounce", false));
        tri("dip_sweep", "Sweep", { "Bottom", "Top" }, 0);
        tri("dip_polarity", "Polarity", { "Fwd", "Rev" }, 0);
        addParam(boolParam("dip_classic", "Classic", false));
        addParam(boolParam("dip_miso", "Miso", false));
        addParam(boolParam("dip_spread", "Spread", false));
        addParam(boolParam("dip_drykill", "Dry Kill", false));
        addParam(boolParam("dip_trails", "Trails", false));
        addParam(boolParam("dip_latch", "Latch", false));
        addParam(boolParam("dip_nodub", "No Dub", false));
        addParam(boolParam("dip_smooth", "Smooth", false));
        // MIDI / misc
        tri("midiclock", "MIDI Clock", { "Ignore", "Follow" }, 0);
        tri("ramping", "Ramping", { "Stop", "Run" }, 1);
        std::vector<std::string> divs(mood::kDivName, mood::kDivName + mood::kNumDivs);
        tri("divwet", "Clk Div Wet", divs, 5);
        tri("divloop", "Clk Div Loop", divs, 5);
        { Param p = boolParam("tap", "Tap", false); p.automatable = false; addParam(p); }
        knob("expr", "Expression", 0);
        addParam(boolParam("expactive", "Exp Active", false));
        addParam(intParam("midich", "MIDI Ch", 1, 16, 2));
        { Param p = boolParam("savel", "Save Left", false); p.automatable = false; addParam(p); }
        { Param p = boolParam("saver", "Save Right", false); p.automatable = false; addParam(p); }
        { Param p = choiceParam("wetled", "Wet LED", { "Off", "On", "Freeze" }, 0); p.automatable = false; addParam(p); }
        { Param p = choiceParam("loopled", "Loop LED", { "Off", "Listen", "Play", "Dub" }, 0); p.automatable = false; addParam(p); }
        // BENT page (0.2.0): circuit bends. Plugin-only (no pedal CC); every one is inert while Bend is down.
        knob("b_xtal", "Xtal", 0);
        knob("b_finger", "Finger", 0);
        knob("b_rot", "Bit Rot", 0);
        knob("b_addr", "Addr Skip", 0);
        knob("b_starve", "Starve", 0);
        knob("b_cross", "Cross Clk", 0);
        tri("b_pins", "Pins", { "LSB", "MID", "MSB" }, 1);
        addParam(boolParam("b_bend", "Bend", false));
        if (numParams() != kNumParams) mpc::log("MoodRing: parameter count mismatch");

        addPrograms();
        for (int i = 0; i < kNumParams; ++i) { eff_[i].store(getNormalised(i)); held_[i].store(false); }
        for (auto& sl : slots_) { sl.valid.store(false); for (auto& v : sl.v) v.store(0.0f); }
    }

    // prepare() and reset() may come from the UI thread while process() runs (SDK host contract), so they only leave
    // a note; the engine is prepared / reset at the start of the next block, on the audio thread.
    void prepare(double sampleRate, int /*maxBlockSize*/) override
    {
        pendingFs_.store(sampleRate > 1000.0 ? sampleRate : 48000.0, std::memory_order_release);
        resetPending_.store(true, std::memory_order_release);
    }

    void reset() override { resetPending_.store(true, std::memory_order_release); }

    void process(mpc::ProcessContext& ctx) override
    {
        const double newFs = pendingFs_.exchange(0.0, std::memory_order_acq_rel);
        if (newFs > 0.0) { fs_ = newFs; engine_.prepare((float)fs_); resetPending_.store(true); }
        if (resetPending_.exchange(false, std::memory_order_acq_rel)) audioReset();
        int ready = kStageReady;
        if (stage_.compare_exchange_strong(ready, kStageReading, std::memory_order_acq_rel))
        {
            applyStaged();
            stage_.store(kStageIdle, std::memory_order_release);
        }
        updatePresetHold();

        const int n = ctx.numFrames;
        const double dt = (double)n / fs_;
        mood::Settings s;
        s.wetMode = effInt(kWetMode); s.routing = effInt(kRouting); s.loopMode = effInt(kLoopMode);
        s.wetOn = getBool(kWetOn); s.loopOn = getBool(kLoopOn);
        s.width = eff(kWidth); s.tone = eff(kTone); s.balance = eff(kBalance); s.direct = eff(kDirect); s.fade = eff(kFade);
        s.sync = effInt(kSync); s.spreadSolo = effInt(kSpreadSolo);
        s.fullBuffer = effInt(kLoopSize) == 1;
        s.freeze = getBool(kFreeze); s.overdub = getBool(kOverdub);
        s.classic = effBool(kDipClassic); s.miso = effBool(kDipMiso); s.spread = effBool(kDipSpread);
        s.dryKill = effBool(kDipDryKill); s.trails = effBool(kDipTrails); s.noDub = effBool(kDipNoDub);
        s.smooth = effBool(kDipSmooth);
        s.mix = eff(kMix);
        s.bend = effBool(kBend);
        s.bXtal = eff(kBXtal); s.bFinger = eff(kBFinger); s.bRot = eff(kBRot); s.bAddr = eff(kBAddr);
        s.bStarve = eff(kBStarve); s.bCross = eff(kBCross); s.bPins = effInt(kBPins);

        // --- ramping / expression on the knobs whose CONTROL dips are on ---
        float time = eff(kTime), modW = eff(kModW), clock = eff(kClock), modL = eff(kModL), length = eff(kLength);
        const bool anyOn = s.wetOn || s.loopOn;
        const bool bounce = effBool(kDipBounce);
        if (anyOn && !prevAnyOn_ && !bounce) ramper_.trigger();   // RAMP: one movement when the pedal turns on
        prevAnyOn_ = anyOn;
        const bool targets = effBool(kDipTime) || effBool(kDipModW) || effBool(kDipClock) || effBool(kDipModL) || effBool(kDipLength);
        if (targets)
        {
            float w;
            if (effBool(kExpActive))
            {
                w = eff(kExpression) / 127.0f;
                if (effInt(kDipPolarity) == 1) w = 1.0f - w;
            }
            else
                w = ramper_.advance(dt, eff(kRampSpeed), eff(kRampWave), bounce, effInt(kRamping) == 1);
            const bool top = effInt(kDipSweep) == 1;
            if (effBool(kDipTime)) time = mood::Ramper::apply(time, w, top);
            if (effBool(kDipModW)) modW = mood::Ramper::apply(modW, w, top);
            if (effBool(kDipClock)) clock = mood::Ramper::apply(clock, w, top);
            if (effBool(kDipModL)) modL = mood::Ramper::apply(modL, w, top);
            if (effBool(kDipLength)) length = mood::Ramper::apply(length, w, top);
        }
        s.time = time; s.modW = modW; s.clock = clock; s.modL = modL; s.length = length;

        // --- tempo: MIDI Clock "Follow" uses the MPC's tempo; tap tempo (each touch of TAP flips the parameter) ---
        const mpc::Transport& tr = ctx.transport;
        if (effInt(kMidiClock) == 1 && tr.valid && tr.tempoValid && tr.bpm > 20.0 && tr.bpm < 1000.0) s.quarterSec = 60.0 / tr.bpm;
        s.divWet = mood::kDivQ[std::clamp(effInt(kDivWet), 0, mood::kNumDivs - 1)];
        s.divLoop = mood::kDivQ[std::clamp(effInt(kDivLoop), 0, mood::kNumDivs - 1)];
        const float tapN = getNormalised(kTap);
        if (tapN != lastTapN_)
        {
            lastTapN_ = tapN;
            if (lastTapSample_ >= 0)
            {
                const double sec = (double)(sampleCount_ - lastTapSample_) / fs_;
                if (sec > 0.03 && sec < 20.0) { tapSec_ = sec; tapTime_ = eff(kTime); }
            }
            lastTapSample_ = sampleCount_;
        }
        if (tapSec_ > 0.0 && std::fabs(eff(kTime) - tapTime_) > 2.0f) tapSec_ = 0.0;   // moving TIME leaves tap tempo
        s.tapSec = tapSec_;
        sampleCount_ += n;

        engine_.set(s);
        const float* inL = ctx.inputs[0];
        const float* inR = ctx.numInputs > 1 ? ctx.inputs[1] : ctx.inputs[0];
        float* outL = ctx.outputs[0];
        float* outR = ctx.numOutputs > 1 ? ctx.outputs[1] : ctx.outputs[0];
        engine_.process(inL, inR, outL, outR, n);
    }

    bool formatValue(int index, float v, std::string& out) override
    {
        char buf[32];
        const int iv = (int)std::lround(v);
        switch (index)
        {
            case kClock:
                if (getBool(kDipSmooth)) { std::snprintf(buf, sizeof buf, "%.1fk", (double)mood::clockHz(v, true) * 0.001); out = buf; }
                else out = mood::kClockName[mood::stepOf(mood::kClockTop, v)];
                return true;
            case kTime:
                if (getInt(kWetMode) == mood::kDelay)
                {
                    if (getInt(kMidiClock) == 1) { out = mood::kSyncTimeName[mood::stepOf(mood::kSyncTimeTop, v)]; return true; }
                    const float fc = mood::clockHz(get(kClock), getBool(kDipSmooth));
                    const float ms = 256.0f * std::pow((float)(mood::kWetMax - 8) / 256.0f, v / 127.0f) / fc * 1000.0f;
                    std::snprintf(buf, sizeof buf, ms < 1000.0f ? "%.0f ms" : "%.2f s", ms < 1000.0f ? (double)ms : (double)ms * 0.001);
                    out = buf; return true;
                }
                break;
            case kModW:
                if (getInt(kWetMode) == mood::kSlip)
                {
                    const float sp = mood::slipSpeed(v);
                    const int semis = (int)std::lround(12.0f * std::log2(std::fabs(sp)));
                    std::snprintf(buf, sizeof buf, sp < 0 ? "Rev +%d" : (semis ? "Fwd +%d" : "Neutral"), semis);
                    out = buf; return true;
                }
                break;
            case kModL:
                if (getInt(kLoopMode) == mood::kTape) { out = mood::kTapeName[mood::stepOf(mood::kTapeTop, v)]; return true; }
                if (getInt(kLoopMode) == mood::kStretch) { out = mood::kStretchName[mood::stepOf(mood::kStretchTop, v)]; return true; }
                break;
            case kLength:
                if (getInt(kLoopMode) == mood::kTape && getInt(kMidiClock) == 1 && !getBool(kDipClassic))
                { out = mood::kSyncLenName[mood::stepOf(mood::kSyncLenTop, v)]; return true; }
                break;
            case kRampWave:
            {
                static const char* names[5] = { "Triangle", "Square", "Sine", "Random", "Smooth Rnd" };
                const float m = mood::waveMorph(v);
                const int i = (int)std::lround(m);
                out = (std::fabs(m - (float)i) < 0.2f) ? names[i] : std::string(names[(int)m]) + ">";
                return true;
            }
            case kRampSpeed:
            {
                const double p = mood::Ramper::periodSec(v);
                std::snprintf(buf, sizeof buf, p < 1.0 ? "%.2f s" : "%.1f s", p);
                out = buf; return true;
            }
            case kBalance:
                if (iv == 64 || iv == 63) { out = "Even"; return true; }
                std::snprintf(buf, sizeof buf, iv < 64 ? "Wet %d" : "Loop %d", iv < 64 ? 64 - iv : iv - 64);
                out = buf; return true;
            case kFade:
                if (iv >= 127) { out = "Infinite"; return true; }
                break;
            case kDirect:
                if (iv <= 0) { out = "None"; return true; }
                if (iv >= 127) { out = "Unity"; return true; }
                break;
            case kTap: case kSaveL: case kSaveR: out = ""; return true;
            case kBXtal:
            {
                if (iv <= 0) { out = "Stock"; return true; }
                std::snprintf(buf, sizeof buf, "/%.1f", (double)std::exp2(4.0f * v / 127.0f));
                out = buf; return true;
            }
            case kBFinger: case kBRot: case kBAddr: case kBStarve: case kBCross:
                if (iv <= 0) { out = "Off"; return true; }
                std::snprintf(buf, sizeof buf, "%d %%", (int)std::lround(v / 1.27f));
                out = buf; return true;
            default: break;
        }
        if (index < kNumParams && param(index).kind == mpc::Param::Kind::Float)
        {
            std::snprintf(buf, sizeof buf, "%d", iv);
            out = buf; return true;
        }
        return false;
    }

    // ----- preset slots: saved with the project ---------------------------------------------------------------
    // "MRS2" | u32 nParams | slot L {u8 valid, f32 x n} | slot R {...} | held {u8 x n} | held values {f32 x n}
    // (0.1.0-0.1.2 wrote "MRSL" with a third "live" slot; the two real slots are read from it.)
    void saveExtraState(std::vector<uint8_t>& out) override
    {
        out.clear();
        auto put = [&](const void* p, size_t n) { const uint8_t* b = (const uint8_t*)p; out.insert(out.end(), b, b + n); };
        const uint32_t magic = kMagic2, np = kNumParams;
        put(&magic, 4); put(&np, 4);
        for (const SlotA& sl : slots_)
        {
            const uint8_t valid = sl.valid.load() ? 1 : 0;
            put(&valid, 1);
            for (const auto& v : sl.v) { const float f = v.load(); put(&f, 4); }
        }
        for (const auto& h : held_) { const uint8_t b = h.load() ? 1 : 0; put(&b, 1); }
        for (const auto& e : eff_) { const float f = e.load(); put(&f, 4); }
    }

    void loadExtraState(const uint8_t* data, size_t size) override
    {
        uint32_t magic = 0, np = 0;
        if (data == nullptr || size < 8) return;
        std::memcpy(&magic, data, 4); std::memcpy(&np, data + 4, 4);
        // 0.2.0 appended the BENT parameters: a state from 0.1.x holds fewer, the rest keep their current values.
        if (np == 0 || np > (uint32_t)kNumParams) return;
        const size_t slotBytes = 1 + sizeof(float) * np;
        const bool v2 = magic == kMagic2 && size >= 8 + 2 * slotBytes + np * (1 + sizeof(float));
        const bool v1 = magic == kMagic1 && size >= 8 + 3 * slotBytes;
        if (!v1 && !v2) return;
        // Take the staging buffer: wait (UI thread, microseconds) while the audio thread is reading a previous one.
        for (;;)
        {
            int st = stage_.load(std::memory_order_acquire);
            if (st != kStageReading && stage_.compare_exchange_weak(st, kStageWriting, std::memory_order_acq_rel)) break;
            std::this_thread::yield();
        }
        size_t pos = 8;
        for (int k = 0; k < 2; ++k)
        {
            staged_.valid[k] = data[pos] != 0; pos += 1;
            for (int i = (int)np; i < kNumParams; ++i) staged_.v[k][i] = getNormalised(i);
            std::memcpy(staged_.v[k], data + pos, sizeof(float) * np); pos += sizeof(float) * np;
        }
        staged_.hasHold = v2;
        if (v2)
        {
            for (int i = 0; i < kNumParams; ++i) staged_.held[i] = i < (int)np && data[pos + i] != 0;
            pos += np;
            for (int i = (int)np; i < kNumParams; ++i) staged_.heldV[i] = getNormalised(i);
            std::memcpy(staged_.heldV, data + pos, sizeof(float) * np);
        }
        stage_.store(kStageReady, std::memory_order_release);   // taken over by the audio thread (applyStaged)
    }

private:
    static constexpr uint32_t kMagic1 = 0x4D52534C, kMagic2 = 0x4D525332;   // "MRSL", "MRS2"
    struct SlotA { std::atomic<bool> valid; std::atomic<float> v[kNumParams]; };
    struct Staged { bool valid[2]; float v[2][kNumParams]; bool hasHold; bool held[kNumParams]; float heldV[kNumParams]; };

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "MoodRing";
        i.vendor = "GreasyCratez";
        i.uniqueId = MPC_FOURCC('M', 'd', 'R', 'g');   // == "uid" in plugin.json
        i.version = 4000;
        i.isInstrument = false;
        i.numInputs = 2;
        i.numOutputs = 2;
        i.sendsMidi = false;   // the MPC drops plugin MIDI output and gives effects no MIDI (host contract)
        i.wantsMidi = false;
        i.tailSamples = 0;     // trails, frozen sounds and loops ring on
        return i;
    }

    // Parameters that a preset slot stores: everything that shapes the sound, not the footswitch states
    // (Wet On, Loop On, Freeze, Overdub), the toggle itself, momentary buttons, the MIDI channel or the LEDs.
    static bool inPreset(int i)
    {
        return i != kWetOn && i != kLoopOn && i != kFreeze && i != kOverdub && i != kPreset && i != kTap &&
               i != kMidiCh && i != kSaveL && i != kSaveR && i != kWetLed && i != kLoopLed;
    }

    // ----- effective values: the parameters, except where a recalled preset slot still holds them -------------
    float eff(int i) const { return param(i).toPlain(eff_[i].load(std::memory_order_relaxed)); }
    int effInt(int i) const { return (int)std::lround(eff(i)); }
    bool effBool(int i) const { return eff(i) >= 0.5f; }

    // Audio thread only. The preset toggle, the pedal's way: moving it to L or R plays that slot's values without
    // moving any control; each held value is released as soon as its own control is touched. LIVE releases them all.
    // SAVE L / SAVE R store what is playing now (any change of the button's parameter is one press).
    void updatePresetHold()
    {
        for (int k = 0; k < 2; ++k)
        {
            const int p = k == 0 ? kSaveL : kSaveR;
            const float sv = getNormalised(p);
            if (sv == lastSave_[k]) continue;
            lastSave_[k] = sv;
            for (int i = 0; i < kNumParams; ++i) slots_[k].v[i].store(inPreset(i) ? eff_[i].load() : 0.0f);
            slots_[k].valid.store(true);
        }
        const int pr = getInt(kPreset);
        if (pr != lastPreset_)
        {
            lastPreset_ = pr;
            const bool recall = pr != 1 && slots_[pr == 0 ? 0 : 1].valid.load();
            for (int i = 0; i < kNumParams; ++i)
            {
                const bool hold = recall && inPreset(i);
                held_[i].store(hold);
                if (hold) { eff_[i].store(slots_[pr == 0 ? 0 : 1].v[i].load()); heldAt_[i] = getNormalised(i); }
            }
        }
        for (int i = 0; i < kNumParams; ++i)
        {
            const float cur = getNormalised(i);
            if (held_[i].load(std::memory_order_relaxed))
            {
                if (cur == heldAt_[i]) continue;          // control untouched: the slot keeps playing
                held_[i].store(false, std::memory_order_relaxed);
            }
            eff_[i].store(cur, std::memory_order_relaxed);
        }
    }

    void audioReset()
    {
        engine_.reset();
        ramper_.reset();
        prevAnyOn_ = false;
        tapSec_ = 0.0; lastTapSample_ = -1; lastTapN_ = getNormalised(kTap);
        lastSave_[0] = getNormalised(kSaveL); lastSave_[1] = getNormalised(kSaveR);
        lastPreset_ = getInt(kPreset);           // a loaded or restored toggle position recalls nothing by itself
        for (int i = 0; i < kNumParams; ++i) { held_[i].store(false); eff_[i].store(getNormalised(i)); }
    }

    void applyStaged()
    {
        for (int k = 0; k < 2; ++k)
        {
            for (int i = 0; i < kNumParams; ++i) slots_[k].v[i].store(staged_.v[k][i]);
            slots_[k].valid.store(staged_.valid[k]);
        }
        if (!staged_.hasHold) return;
        for (int i = 0; i < kNumParams; ++i)
        {
            const bool hold = staged_.held[i] && inPreset(i);
            held_[i].store(hold);
            if (hold) { eff_[i].store(staged_.heldV[i]); heldAt_[i] = getNormalised(i); }
        }
    }

    // ----- factory programs ------------------------------------------------------------------------------------
    void addPrograms()
    {
        std::vector<float> def((size_t)numParams());
        for (int i = 0; i < numParams(); ++i) def[(size_t)i] = param(i).def;
        struct KV { int p; float v; };
        auto prog = [&](const char* name, std::initializer_list<KV> kv) {
            std::vector<float> v = def;
            for (const KV& x : kv) v[(size_t)x.p] = x.v;
            addProgram(name, v);
        };
        prog("Init", {});
        prog("Haze Reverb", { { kWetOn, 1 }, { kTime, 96 }, { kModW, 120 }, { kMix, 70 }, { kTone, 30 } });
        prog("Multi-Tap Cluster", { { kWetOn, 1 }, { kTime, 60 }, { kModW, 0 }, { kMix, 60 } });
        prog("Lo-Fi Echo", { { kWetOn, 1 }, { kWetMode, 1 }, { kTime, 70 }, { kModW, 85 }, { kClock, 40 }, { kMix, 48 } });
        prog("Ping Pong", { { kWetOn, 1 }, { kWetMode, 1 }, { kTime, 92 }, { kModW, 70 }, { kDipSpread, 1 }, { kMix, 60 } });
        prog("Slip Octaves", { { kWetOn, 1 }, { kWetMode, 2 }, { kTime, 40 }, { kModW, 127 }, { kMix, 64 } });
        prog("Reverse Slip", { { kWetOn, 1 }, { kWetMode, 2 }, { kTime, 90 }, { kModW, 50 }, { kMix, 70 } });
        prog("Half-Speed Tape", { { kLoopMode, 1 }, { kModL, 72 }, { kMix, 70 } });
        prog("Reverse Tape", { { kLoopMode, 1 }, { kModL, 30 }, { kMix, 70 }, { kDipSpread, 1 } });
        prog("Stretch Epic", { { kLoopMode, 2 }, { kModL, 100 }, { kLength, 60 }, { kWetMode, 0 }, { kTime, 90 }, { kModW, 110 }, { kMix, 80 } });
        prog("Env Stutter", { { kLoopMode, 0 }, { kLength, 40 }, { kModL, 80 }, { kMix, 70 } });
        prog("Clock Bounce", { { kWetOn, 1 }, { kTime, 85 }, { kModW, 100 }, { kDipClock, 1 }, { kDipBounce, 1 }, { kDipSweep, 1 }, { kClock, 60 }, { kRampSpeed, 40 }, { kRampWave, 67 }, { kMix, 48 } });
        prog("Classic MKI", { { kWetOn, 1 }, { kDipClassic, 1 }, { kClock, 50 }, { kTime, 80 }, { kModW, 90 }, { kLoopSize, 0 }, { kMix, 48 } });
        prog("Bent: Dying Battery", { { kWetOn, 1 }, { kTime, 80 }, { kModW, 90 }, { kMix, 64 }, { kBend, 1 }, { kBStarve, 96 }, { kBFinger, 30 } });
        prog("Bent: Rotten RAM", { { kLoopMode, 1 }, { kModL, 72 }, { kMix, 70 }, { kBend, 1 }, { kBRot, 90 }, { kBAddr, 60 }, { kBPins, 1 } });
        prog("Bent: Crystal Finger", { { kWetOn, 1 }, { kWetMode, 1 }, { kTime, 70 }, { kModW, 85 }, { kMix, 48 }, { kBend, 1 }, { kBXtal, 40 }, { kBFinger, 80 }, { kBCross, 50 } });
    }

    mood::Engine engine_;
    mood::Ramper ramper_;
    double fs_ = 48000.0;
    bool prevAnyOn_ = false;
    // tap tempo (audio thread)
    int64_t sampleCount_ = 0, lastTapSample_ = -1;
    double tapSec_ = 0.0;
    float tapTime_ = 0.0f, lastTapN_ = 0.0f;
    // deferred prepare / reset (set from any thread, done on the audio thread)
    std::atomic<double> pendingFs_{ 0.0 };
    std::atomic<bool> resetPending_{ true };
    // preset slots: written by the audio thread, read by saveExtraState (UI thread)
    SlotA slots_[2];
    std::atomic<float> eff_[kNumParams];
    std::atomic<bool> held_[kNumParams];
    float heldAt_[kNumParams] = {};
    float lastSave_[2] = { 0.0f, 0.0f };
    int lastPreset_ = 1;
    // a loaded state, handed from loadExtraState (UI thread) to the audio thread
    enum { kStageIdle, kStageWriting, kStageReady, kStageReading };
    Staged staged_{};
    std::atomic<int> stage_{ kStageIdle };
};

GC_PLUGIN_ENTRY(MoodRing)
