// MoodRing.cpp - MoodRing: a wet channel + micro-looper pedal for standalone MPCs, modelled on the Chase Bliss
// MOOD MKII, with every control on the pedal's own MIDI CC values.
//
// SPDX-License-Identifier: MIT
//
// The DSP lives in common/mood_engine.h, the parameter list and CC map in common/mood_params.h (both shared with the
// tests). This file feeds the engine, runs ramping / expression / tap tempo, handles the two preset slots of the
// preset toggle, and maps parameters to and from the pedal's CCs.
//
// Threads: process() (audio) only reads parameters, runs the engine and queues CC output. Everything that writes
// parameters back (preset recall, momentary buttons, LEDs, CCs received) happens on a low-priority worker thread
// that also announces the change to the host (the MPC redraws a control only when told; never from the audio thread).
//
// MIDI: the MPC host gives effects no MIDI and drops plugin MIDI output (SDK host contract), so on the MPC the CC
// map is for driving the real pedal from a MIDI track (docs/CC-MAP.md). In hosts that do pass MIDI the plugin sends
// and receives the same CCs on the MIDI Ch parameter (default 2, the pedal's default).

#include "mpc_plugin.h"
#include "../../../common/mood_engine.h"
#include "../../../common/mood_params.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#if defined(__linux__)
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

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
        if (numParams() != kNumParams) mpc::log("MoodRing: parameter count mismatch");

        for (int i = 0; i < kNumParams; ++i) { lastSent_[i] = -1; ccDirty_[i].store(false); }
        addPrograms();
        worker_ = std::thread([this] { workerLoop(); });
    }

    ~MoodRing() override
    {
        { std::lock_guard<std::mutex> lk(wakeMutex_); stop_.store(true); }
        wake_.notify_all();
        if (worker_.joinable()) worker_.join();
    }

    void prepare(double sampleRate, int /*maxBlockSize*/) override
    {
        fs_ = sampleRate;
        engine_.prepare((float)sampleRate);
    }

    void reset() override
    {
        engine_.reset();
        ramper_.reset();
        prevAnyOn_ = false;
        tapSec_ = 0.0; tapArmed_ = false; lastTapSample_ = -1;
    }

    void process(mpc::ProcessContext& ctx) override
    {
        handleMidiIn(ctx);
        const int n = ctx.numFrames;
        const double dt = (double)n / fs_;
        mood::Settings s;
        s.wetMode = getInt(kWetMode); s.routing = getInt(kRouting); s.loopMode = getInt(kLoopMode);
        s.wetOn = getBool(kWetOn); s.loopOn = getBool(kLoopOn);
        s.width = get(kWidth); s.tone = get(kTone); s.balance = get(kBalance); s.direct = get(kDirect); s.fade = get(kFade);
        s.sync = getInt(kSync); s.spreadSolo = getInt(kSpreadSolo);
        s.fullBuffer = getInt(kLoopSize) == 1;
        s.freeze = getBool(kFreeze); s.overdub = getBool(kOverdub);
        s.classic = getBool(kDipClassic); s.miso = getBool(kDipMiso); s.spread = getBool(kDipSpread);
        s.dryKill = getBool(kDipDryKill); s.trails = getBool(kDipTrails); s.noDub = getBool(kDipNoDub);
        s.smooth = getBool(kDipSmooth);
        s.mix = get(kMix);

        // --- ramping / expression on the knobs whose CONTROL dips are on ---
        float time = get(kTime), modW = get(kModW), clock = get(kClock), modL = get(kModL), length = get(kLength);
        const bool anyOn = s.wetOn || s.loopOn;
        const bool bounce = getBool(kDipBounce);
        if (anyOn && !prevAnyOn_ && !bounce) ramper_.trigger();   // RAMP: one movement when the pedal turns on
        prevAnyOn_ = anyOn;
        const bool targets = getBool(kDipTime) || getBool(kDipModW) || getBool(kDipClock) || getBool(kDipModL) || getBool(kDipLength);
        if (targets)
        {
            float w;
            if (getBool(kExpActive))
            {
                w = get(kExpression) / 127.0f;
                if (getInt(kDipPolarity) == 1) w = 1.0f - w;
            }
            else
                w = ramper_.advance(dt, get(kRampSpeed), get(kRampWave), bounce, getInt(kRamping) == 1);
            const bool top = getInt(kDipSweep) == 1;
            if (getBool(kDipTime)) time = mood::Ramper::apply(time, w, top);
            if (getBool(kDipModW)) modW = mood::Ramper::apply(modW, w, top);
            if (getBool(kDipClock)) clock = mood::Ramper::apply(clock, w, top);
            if (getBool(kDipModL)) modL = mood::Ramper::apply(modL, w, top);
            if (getBool(kDipLength)) length = mood::Ramper::apply(length, w, top);
        }
        s.time = time; s.modW = modW; s.clock = clock; s.modL = modL; s.length = length;

        // --- tempo: MIDI Clock "Follow" uses the MPC's tempo; tap tempo ---
        const mpc::Transport& tr = ctx.transport;
        if (getInt(kMidiClock) == 1 && tr.valid && tr.tempoValid && tr.bpm > 20.0) s.quarterSec = 60.0 / tr.bpm;
        s.divWet = mood::kDivQ[std::clamp(getInt(kDivWet), 0, mood::kNumDivs - 1)];
        s.divLoop = mood::kDivQ[std::clamp(getInt(kDivLoop), 0, mood::kNumDivs - 1)];
        const bool tap = getBool(kTap);
        if (tap && !tapArmed_)
        {
            if (lastTapSample_ >= 0)
            {
                const double sec = (double)(sampleCount_ - lastTapSample_) / fs_;
                if (sec > 0.03 && sec < 20.0) { tapSec_ = sec; tapTime_ = get(kTime); }
            }
            lastTapSample_ = sampleCount_;
            sendCC(kTap, 127);
        }
        tapArmed_ = tap;
        if (tapSec_ > 0.0 && std::fabs(get(kTime) - tapTime_) > 2.0f) tapSec_ = 0.0;   // moving TIME leaves tap tempo
        s.tapSec = tapSec_;
        sampleCount_ += n;

        engine_.set(s);
        const float* inL = ctx.inputs[0];
        const float* inR = ctx.numInputs > 1 ? ctx.inputs[1] : ctx.inputs[0];
        float* outL = ctx.outputs[0];
        float* outR = ctx.numOutputs > 1 ? ctx.outputs[1] : ctx.outputs[0];
        engine_.process(inL, inR, outL, outR, n);

        // --- for the worker: LEDs ---
        int loopLed = 0;
        if (engine_.loopState() == mood::Engine::kPlaying) loopLed = engine_.overdubbing() ? 3 : 2;
        else loopLed = engine_.loopPhase() < 0.12f ? 1 : 0;           // listening: one blink per loop length
        loopLed_.store(loopLed, std::memory_order_relaxed);
        wetLed_.store(s.wetOn ? (s.freeze ? 2 : 1) : 0, std::memory_order_relaxed);

        sendChangedCCs();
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
            default: break;
        }
        if (index < kNumParams && param(index).kind == mpc::Param::Kind::Float)
        {
            std::snprintf(buf, sizeof buf, "%d", iv);
            out = buf; return true;
        }
        return false;
    }

    // ----- preset slots (the pedal's preset toggle): saved with the project ------------------------------------
    void saveExtraState(std::vector<uint8_t>& out) override
    {
        std::lock_guard<std::mutex> lk(slotMutex_);
        out.clear();
        const uint32_t magic = 0x4D52534C;   // "MRSL"
        auto put = [&](const void* p, size_t n) { const uint8_t* b = (const uint8_t*)p; out.insert(out.end(), b, b + n); };
        put(&magic, 4);
        const uint32_t np = kNumParams;
        put(&np, 4);
        for (const Slot* s : { &slots_[0], &slots_[1], &live_ })
        {
            const uint8_t valid = s->valid ? 1 : 0;
            put(&valid, 1);
            put(s->v, sizeof(float) * kNumParams);
        }
    }

    void loadExtraState(const uint8_t* data, size_t size) override
    {
        std::lock_guard<std::mutex> lk(slotMutex_);
        const size_t need = 8 + 3 * (1 + sizeof(float) * kNumParams);
        uint32_t magic = 0, np = 0;
        if (size < 8) return;
        std::memcpy(&magic, data, 4); std::memcpy(&np, data + 4, 4);
        if (magic != 0x4D52534C || np != (uint32_t)kNumParams || size < need) return;
        size_t pos = 8;
        for (Slot* s : { &slots_[0], &slots_[1], &live_ })
        {
            s->valid = data[pos] != 0; pos += 1;
            std::memcpy(s->v, data + pos, sizeof(float) * kNumParams); pos += sizeof(float) * kNumParams;
        }
        lastPreset_ = -1;   // the restored Preset parameter is taken as is, without recalling a slot
    }

private:
    struct Slot { bool valid = false; float v[kNumParams] = {}; };

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "MoodRing";
        i.vendor = "GreasyCratez";
        i.uniqueId = MPC_FOURCC('M', 'd', 'R', 'g');   // == "uid" in plugin.json
        i.version = 1000;
        i.isInstrument = false;
        i.numInputs = 2;
        i.numOutputs = 2;
        i.sendsMidi = true;    // the pedal's CCs, for hosts that pass plugin MIDI on (the MPC drops it)
        i.wantsMidi = true;    // and the same CCs in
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

    // ----- CCs ---------------------------------------------------------------------------------------------------
    int ccValue(int i) const
    {
        const float v = get(i);
        switch (i)
        {
            case kWetMode: case kRouting: case kLoopMode: case kSync: case kSpreadSolo: return kTriOut[std::clamp((int)v, 0, 2)];
            case kDivWet: case kDivLoop: return std::clamp((int)v, 0, 7);
            default: break;
        }
        if (param(i).kind == mpc::Param::Kind::Float) return std::clamp((int)std::lround(v), 0, 127);
        return v >= 0.5f ? 127 : 0;   // switches: off = 0, on = "1 or >"
    }

    void sendCC(int i, int value)
    {
        const int ch = std::clamp(getInt(kMidiCh), 1, 16) - 1;
        sendMidi(mpc::MidiEvent::cc(ch, kCC[i], value, 0));
    }

    void sendChangedCCs()
    {
        for (int i = 0; i < kNumParams; ++i)
        {
            if (kCC[i] < 0 || i == kTap) continue;
            const int v = ccValue(i);
            if (v == lastSent_[i]) continue;
            const bool first = lastSent_[i] < 0;
            lastSent_[i] = v;
            if (!first) sendCC(i, v);   // nothing on load; only real changes go to the pedal
        }
    }

    void handleMidiIn(const mpc::ProcessContext& ctx)
    {
        const int ch = std::clamp(getInt(kMidiCh), 1, 16) - 1;
        for (int e = 0; e < ctx.numMidiEvents; ++e)
        {
            const mpc::MidiEvent& m = ctx.midi[e];
            if ((m.data[0] & 0xF0) != 0xB0 || (m.data[0] & 0x0F) != ch) continue;
            const int cc = m.data[1], v = m.data[2];
            if (cc == 93 || cc == 107) { setNormalised(kTap, 1.0f); ccDirty_[kTap].store(true); continue; }
            for (int i = 0; i < kNumParams; ++i)
            {
                if (kCC[i] != cc || i == kTap) continue;
                float plain;
                switch (i)
                {
                    case kWetMode: case kRouting: case kLoopMode: case kSync: case kSpreadSolo: plain = (float)triFromCC(v); break;
                    case kLoopSize: plain = v > 1 ? 1.0f : 0.0f; break;   // Half = 0, 1; Full = > 1
                    case kDivWet: case kDivLoop: plain = (float)std::min(v, 7); break;
                    default: plain = param(i).kind == mpc::Param::Kind::Float ? (float)v : (v >= 1 ? 1.0f : 0.0f); break;
                }
                set(i, plain);
                lastSent_[i] = ccValue(i);   // do not echo it back
                ccDirty_[i].store(true);
            }
        }
    }

    // ----- worker thread ---------------------------------------------------------------------------------------
    void workerLoop()
    {
#if defined(__linux__)
        setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);
#endif
        std::unique_lock<std::mutex> lk(wakeMutex_);
        while (!stop_.load())
        {
            wake_.wait_for(lk, std::chrono::milliseconds(33), [this] { return stop_.load(); });
            if (stop_.load()) break;
            workerTick();
        }
    }

    void announce(int i, float plain)
    {
        set(i, plain);
        notifyHostParameterChanged(i);
    }

    void workerTick()
    {
        // CCs received: tell the screen
        for (int i = 0; i < kNumParams; ++i)
            if (ccDirty_[i].exchange(false)) notifyHostParameterChanged(i);

        // momentary buttons: let the audio thread see the press (a few blocks), then release
        if (getBool(kTap)) { if (++tapHold_ >= 2) { tapHold_ = 0; announce(kTap, 0.0f); } }
        else tapHold_ = 0;

        {
            std::lock_guard<std::mutex> lk(slotMutex_);
            for (int k = 0; k < 2; ++k)
            {
                const int p = k == 0 ? kSaveL : kSaveR;
                if (!getBool(p)) continue;
                Slot& s = slots_[k];
                for (int i = 0; i < kNumParams; ++i) s.v[i] = getNormalised(i);
                s.valid = true;
                announce(p, 0.0f);
            }
            // the preset toggle: Left / Live / Right
            const int pr = getInt(kPreset);
            if (lastPreset_ < 0) lastPreset_ = pr;
            if (pr != lastPreset_)
            {
                if (lastPreset_ == 1)   // leaving Live: remember the live settings
                {
                    for (int i = 0; i < kNumParams; ++i) live_.v[i] = getNormalised(i);
                    live_.valid = true;
                }
                const Slot* src = pr == 1 ? &live_ : &slots_[pr == 0 ? 0 : 1];
                if (src->valid)
                    for (int i = 0; i < kNumParams; ++i)
                        if (inPreset(i) && getNormalised(i) != src->v[i]) { setNormalised(i, src->v[i]); notifyHostParameterChanged(i); }
                lastPreset_ = pr;
            }
        }

        // LEDs
        const int wl = wetLed_.load(std::memory_order_relaxed), ll = loopLed_.load(std::memory_order_relaxed);
        if (getInt(kWetLed) != wl) announce(kWetLed, (float)wl);
        if (getInt(kLoopLed) != ll) announce(kLoopLed, (float)ll);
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
        prog("Lo-Fi Echo", { { kWetOn, 1 }, { kWetMode, 1 }, { kTime, 70 }, { kModW, 85 }, { kClock, 40 }, { kMix, 64 } });
        prog("Ping Pong", { { kWetOn, 1 }, { kWetMode, 1 }, { kTime, 92 }, { kModW, 70 }, { kDipSpread, 1 }, { kMix, 60 } });
        prog("Slip Octaves", { { kWetOn, 1 }, { kWetMode, 2 }, { kTime, 40 }, { kModW, 127 }, { kMix, 64 } });
        prog("Reverse Slip", { { kWetOn, 1 }, { kWetMode, 2 }, { kTime, 90 }, { kModW, 50 }, { kMix, 70 } });
        prog("Half-Speed Tape", { { kLoopMode, 1 }, { kModL, 72 }, { kMix, 70 } });
        prog("Reverse Tape", { { kLoopMode, 1 }, { kModL, 30 }, { kMix, 70 }, { kDipSpread, 1 } });
        prog("Stretch Epic", { { kLoopMode, 2 }, { kModL, 100 }, { kLength, 60 }, { kWetMode, 0 }, { kTime, 90 }, { kModW, 110 }, { kMix, 80 } });
        prog("Env Stutter", { { kLoopMode, 0 }, { kLength, 40 }, { kModL, 80 }, { kMix, 70 } });
        prog("Clock Bounce", { { kWetOn, 1 }, { kTime, 85 }, { kModW, 100 }, { kDipClock, 1 }, { kDipBounce, 1 }, { kDipSweep, 1 }, { kClock, 60 }, { kRampSpeed, 40 }, { kRampWave, 67 } });
        prog("Classic MKI", { { kWetOn, 1 }, { kDipClassic, 1 }, { kClock, 50 }, { kTime, 80 }, { kModW, 90 }, { kLoopSize, 0 } });
    }

    mood::Engine engine_;
    mood::Ramper ramper_;
    double fs_ = 48000.0;
    bool prevAnyOn_ = false;
    // tap tempo (audio thread)
    int64_t sampleCount_ = 0, lastTapSample_ = -1;
    double tapSec_ = 0.0;
    float tapTime_ = 0.0f;
    bool tapArmed_ = false;
    // CCs (audio thread)
    int lastSent_[kNumParams];
    std::atomic<bool> ccDirty_[kNumParams];
    // worker
    std::thread worker_;
    std::mutex wakeMutex_, slotMutex_;
    std::condition_variable wake_;
    std::atomic<bool> stop_{ false };
    std::atomic<int> wetLed_{ 0 }, loopLed_{ 0 };
    int tapHold_ = 0;
    int lastPreset_ = -1;
    Slot slots_[2], live_;
};

MPC_PLUGIN_ENTRY(MoodRing)
