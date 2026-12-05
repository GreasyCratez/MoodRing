// mood_engine.h - MoodRing DSP: a two-channel "wet channel + micro-looper" engine modelled on the Chase Bliss MOOD MKII.
//
// SPDX-License-Identifier: MIT
//
// Header-only and free of the plugin framework so tests/dsp_test.cpp can drive it directly.
//
// How it is built (everything here follows the MOOD MKII manual and MIDI manual; see docs/DESIGN.md):
//
//   * The dry signal never touches the digital path (the pedal's dry is analog): it is mixed in clean at the end.
//   * CLOCK is the sample rate of everything else. The effect core runs at Fc (2k..64k, eleven harmonised steps, or
//     continuous with SMOOTH), fed by a resampler with no anti-alias filter (low clocks alias on purpose: "computer
//     noises") and read back with linear interpolation (zero-order hold in CLASSIC). All buffers are counted in
//     core samples, so halving the clock halves the speed of the loop and the wet effect, exactly as on the pedal.
//   * The micro-looper is always listening: while bypassed it records input + wet output into a ring of
//     65536 core samples (FULL; 32768 = HALF, the MKI length), i.e. 1 s at 64k up to 32 s at 2k. Engaging it loops
//     the most recent buffer's worth. Env / Tape / Stretch read that loop in different ways.
//   * The wet channel (Reverb / Delay / Slip) shares one ring of 32768 core samples.
//
// All knob values are the pedal's MIDI values (0..127 floats), so a value here equals the CC value on the pedal.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace mood {

constexpr int kLoopMax = 65536;          // FULL buffer, core samples (power of two)
constexpr int kLoopHalf = 32768;         // HALF buffer (MKI)
constexpr int kWetMax = 32768;           // wet channel ring, core samples (power of two)
constexpr float kPi = 3.14159265358979f;

// ----------------------------------------------------------------------------------------------------------------
// Pedal value tables (MIDI manual pages 4 and 8). Upper bound of each step, inclusive.
// ----------------------------------------------------------------------------------------------------------------
constexpr int kNumClockSteps = 11;
constexpr float kClockHz[kNumClockSteps] = { 2000, 3000, 4000, 6000, 8000, 12000, 16000, 24000, 32000, 48000, 64000 };
constexpr int kClockTop[kNumClockSteps] = { 4, 15, 28, 40, 53, 69, 83, 95, 109, 121, 127 };
constexpr const char* kClockName[kNumClockSteps] = { "2k", "3k", "4k", "6k", "8k", "12k", "16k", "24k", "32k", "48k", "64k" };

constexpr int kTapeTop[8] = { 4, 23, 42, 61, 84, 97, 119, 127 };
constexpr float kTapeSpeed[8] = { -4.0f, -2.0f, -1.0f, -0.5f, 0.5f, 1.0f, 2.0f, 4.0f };
constexpr const char* kTapeName[8] = { "4x Rev", "2x Rev", "1x Rev", ".5x Rev", ".5x Fwd", "1x Fwd", "2x Fwd", "4x Fwd" };

constexpr int kStretchTop[9] = { 15, 30, 46, 60, 80, 96, 111, 126, 127 };
// progress through the loop per output sample (1 = no stretch); |1/x| is the stretch factor
constexpr float kStretchRate[9] = { -1.0f, -1.0f / 1.5f, -0.5f, -0.25f, 0.0f, 0.25f, 0.5f, 1.0f / 1.5f, 1.0f };
constexpr const char* kStretchName[9] = { "No Str R", "1.5x Rev", "2x Rev", "4x Rev", "Stalled", "4x Fwd", "2x Fwd", "1.5x Fwd", "No Str F" };

constexpr int kSyncTimeTop[6] = { 12, 36, 61, 84, 110, 127 };   // synced TIME (CC14): note values in quarter notes
constexpr float kSyncTimeQ[6] = { 0.125f, 0.25f, 1.0f / 3.0f, 0.5f, 0.75f, 1.0f };
constexpr const char* kSyncTimeName[6] = { "1/32", "1/16", "1/8T", "1/8", "1/8D", "1/4" };
constexpr int kSyncLenTop[6] = { 12, 36, 61, 84, 110, 127 };    // synced LENGTH (CC16, Tape only): loop fraction
constexpr float kSyncLenFrac[6] = { 1.0f / 32, 1.0f / 16, 1.0f / 8, 1.0f / 4, 1.0f / 2, 1.0f };
constexpr const char* kSyncLenName[6] = { "x1/32", "x1/16", "x1/8", "x1/4", "x1/2", "x1" };
// Clock division (CC53/54): what one beat of the host tempo counts as.
constexpr int kNumDivs = 8;
constexpr float kDivQ[kNumDivs] = { 0.125f, 0.25f, 1.0f / 3.0f, 0.5f, 0.75f, 1.0f, 2.0f, 4.0f };
constexpr const char* kDivName[kNumDivs] = { "1/32", "1/16", "1/8T", "1/8", "1/8D", "1/4", "1/2", "1/1" };

template <int N>
inline int stepOf(const int (&top)[N], float v)
{
    const int iv = (int)std::lround(std::clamp(v, 0.0f, 127.0f));
    for (int i = 0; i < N; ++i) if (iv <= top[i]) return i;
    return N - 1;
}

inline float clockHz(float v, bool smooth)
{
    if (smooth) return 2000.0f * std::pow(32.0f, std::clamp(v, 0.0f, 127.0f) / 127.0f);
    return kClockHz[stepOf(kClockTop, v)];
}

// Slip MODIFY: playback speed in semitone steps. Noon is neutral (1x forward); clockwise up to 2x forward,
// counter-clockwise reverse, 1x reverse just left of noon down to 2x reverse at the minimum.
inline float slipSpeed(float v)
{
    v = std::clamp(v, 0.0f, 127.0f);
    const float c = 63.5f;
    const int semis = (int)std::lround(std::fabs(v - c) / c * 12.0f);
    const float r = std::pow(2.0f, (float)semis / 12.0f);
    return v >= c ? r : -r;
}

// Ramping waveform morph (CC25): Triangle 0-14, Square 15-54, Sine 55-80, Random 81-126, Smooth Random 127.
// The shapes warp smoothly from one to the next; these are the centres of each band.
inline float waveMorph(float v)
{
    static const float anchors[5] = { 7.0f, 34.5f, 67.5f, 103.5f, 127.0f };
    v = std::clamp(v, 0.0f, 127.0f);
    if (v <= anchors[0]) return 0.0f;
    for (int i = 0; i < 4; ++i)
        if (v <= anchors[i + 1]) return (float)i + (v - anchors[i]) / (anchors[i + 1] - anchors[i]);
    return 4.0f;
}

// ----------------------------------------------------------------------------------------------------------------
// Small helpers
// ----------------------------------------------------------------------------------------------------------------
struct Rng
{
    uint32_t s = 0x9E3779B9u;
    float next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return (float)(s >> 8) * (1.0f / 8388608.0f) - 1.0f; }   // -1..1
    float uni() { return 0.5f * next() + 0.5f; }
};

inline float softClip(float x)   // transparent below ~0.5, never above 1
{
    if (x > -0.25f && x < 0.25f) return x * (1.0f - 0.2963f * x * x);   // same curve, no division (|err| < 1e-4)
    x = std::clamp(x, -3.0f, 3.0f);
    return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
}

struct OnePole
{
    float a = 1.0f, z = 0.0f;
    void setHz(float hz, float fs) { a = 1.0f - std::exp(-2.0f * kPi * std::min(hz, 0.49f * fs) / fs); }
    float run(float x) { z += a * (x - z); return z; }
};

template <int SIZE>
struct Allpass   // Schroeder allpass, integer delay
{
    float buf[SIZE] = {};
    int w = 0;
    float run(float x, int d, float g)
    {
        d = std::clamp(d, 1, SIZE - 1);
        int r = w - d; if (r < 0) r += SIZE;
        const float y = buf[r];
        const float v = x + g * y;
        buf[w] = v;
        if (++w == SIZE) w = 0;
        return y - g * v;
    }
    void clear() { std::memset(buf, 0, sizeof buf); w = 0; }
};

// Grain window, ph 0..1: a smoothstep rise and fall. Two grains half a period apart always sum to exactly 1
// (smoothstep(t) + smoothstep(1 - t) = 1), like a Hann pair, without a sin() per sample.
inline float hann(float ph)
{
    float t = ph < 0.5f ? 2.0f * ph : 2.0f - 2.0f * ph;
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return t * t * (3.0f - 2.0f * t);
}

// ----------------------------------------------------------------------------------------------------------------
// Settings for one block (host rate). Knobs are 0..127 pedal values, after ramping.
// ----------------------------------------------------------------------------------------------------------------
enum WetMode { kReverb, kDelay, kSlip };
enum Routing { kRouteIn, kRouteInLoop, kRouteLoop };
enum LoopMode { kEnv, kTape, kStretch };
enum Sync { kSyncLoopToWet, kSyncNone, kSyncWetToLoop };
enum SpreadSolo { kSpreadWetOnly, kSpreadBoth, kSpreadLoopOnly };

struct Settings
{
    float time = 64, modW = 64, mix = 64, clock = 127, length = 127, modL = 90;
    int wetMode = kReverb, routing = kRouteIn, loopMode = kTape;
    bool wetOn = false, loopOn = false;
    float width = 127, tone = 0, balance = 64, direct = 0, fade = 127;
    int sync = kSyncNone, spreadSolo = kSpreadBoth;
    bool fullBuffer = true, freeze = false, overdub = false;
    bool classic = false, miso = false, spread = false, dryKill = false, trails = false, noDub = false, smooth = false;
    // Tempo: > 0 when TIME (delay) and LENGTH (tape) follow the host tempo. Seconds per quarter note.
    double quarterSec = 0.0;
    float divWet = 1.0f, divLoop = 1.0f;     // quarter notes per beat (clock division)
    double tapSec = 0.0;                      // > 0: tap tempo sets the delay time
    // BENT page (0.2.0): circuit bends. All of them do nothing while bend is false (the stock pedal).
    bool bend = false;
    float bXtal = 0, bFinger = 0, bRot = 0, bAddr = 0, bStarve = 0, bCross = 0;   // 0..127
    int bPins = 1;                            // Bit Rot targets: 0 LSB, 1 MID, 2 MSB
};

// ----------------------------------------------------------------------------------------------------------------
// The engine
// ----------------------------------------------------------------------------------------------------------------
class Engine
{
public:
    enum LoopState { kListening, kPlaying };

    Engine()
    {
        loopL_.assign(kLoopMax, 0.0f); loopR_.assign(kLoopMax, 0.0f);
        wetL_.assign(kWetMax, 0.0f);  wetR_.assign(kWetMax, 0.0f);
    }

    void prepare(float fs)
    {
        fs_ = fs > 1000.0f && fs < 400000.0f ? fs : 48000.0f;
        reset();
    }

    void reset()
    {
        std::fill(loopL_.begin(), loopL_.end(), 0.0f); std::fill(loopR_.begin(), loopR_.end(), 0.0f);
        clearWet();
        acc_ = 0.0; inPrevL_ = inPrevR_ = 0.0f;
        y0L_ = y0R_ = y1L_ = y1R_ = 0.0f;
        lpL1_ = lpL2_ = lpR1_ = lpR2_ = 0.0f;
        lw_ = 0; state_ = kListening; loopLen_ = kLoopMax; loopStart_ = 0; pos_ = 0.0;
        loopGain_ = 0.0f; wetInGain_ = 0.0f; wetOutGain_ = 1.0f; dryGain_ = 1.0f; effGain_ = 0.0f;
        prevWetOn_ = prevLoopOn_ = false; wetSilent_ = true;
        env_ = 0.0f; stutter_ = false;
        fcSmooth_ = fcTarget_;
        lastWetOutL_ = lastWetOutR_ = 0.0f;
        dlyCur_ = dlyOld_ = -1.0f; dlyXf_ = 1.0f;
        for (auto& g : slip_) g = SlipGrain{};
        slip_[1].ph = 0.5f;
        for (auto& g : grain_) g = StretchGrain{};
        grain_[1].ph = 0.5f;
        center_ = 0.0;
        panPh_ = 0.0f;
        revS_ = -1.0f;
        bendMul_ = 1.0f; bendCtl_ = 0; fingerV_ = fingerT_ = 0.0f; fingerTimer_ = 0; inEnv_ = outEnv_ = 0.0f;
        stallBlocks_ = 0; addrMask_ = 0; addrTimer_ = 0; starveEnv_ = 0.0f; starveOpen_ = true; rotP_ = 0.0f;
    }

    // --- read-outs for the screen ------------------------------------------------------------------------------
    LoopState loopState() const { return state_; }
    bool overdubbing() const { return state_ == kPlaying && s_.overdub; }
    // 0..1 position of the loop LED blink while listening (one blink per buffer length), or of the playhead
    float loopPhase() const
    {
        if (state_ == kListening) return (float)(lw_ % bufLen()) / (float)bufLen();
        return loopLen_ > 0 ? (float)(pos_ / (double)loopLen_) : 0.0f;
    }
    float clockNow() const { return fc_; }
    int bufLen() const { return s_.fullBuffer ? kLoopMax : kLoopHalf; }
    // Loop length in seconds at the current clock (what the LED blink shows).
    float loopSeconds() const { return (float)(state_ == kPlaying ? loopLen_ : bufLen()) / std::max(fc_, 1.0f); }

    void set(const Settings& s)
    {
        // channel switching edges
        if (s.loopOn && !prevLoopOn_) engageLoop(s);
        if (!s.loopOn && prevLoopOn_) state_ = kListening;
        if (s.wetOn && !prevWetOn_ && !s.trails) clearWet();
        prevLoopOn_ = s.loopOn; prevWetOn_ = s.wetOn;
        s_ = s;
        if (!s_.bend) { bendMul_ = 1.0f; addrMask_ = 0; rotP_ = 0.0f; }
        if (!s_.loopOn) state_ = kListening;
        fcTarget_ = clockHz(s.clock, s.smooth);
        if (fcSmooth_ <= 0.0f) fcSmooth_ = fcTarget_;
        if (!s.smooth) fcSmooth_ = fcTarget_;
        blockSetup();
    }

    // In place is fine: each frame's input is read before its output is written.
    void process(const float* inL, const float* inR, float* outL, float* outR, int n)
    {
        const float m = std::clamp(s_.mix / 127.0f, 0.0f, 1.0f);
        const bool anyOn = s_.wetOn || s_.loopOn;
        const float dryT = s_.dryKill ? 0.0f : (anyOn ? std::min(1.0f, 2.0f * (1.0f - m)) : 1.0f);
        const float effT = std::min(1.0f, 2.0f * m);
        const float sm = 1.0f - std::exp(-1.0f / (0.010f * fs_));   // 10 ms gain smoothing (host rate)
        const float smClock = 1.0f - std::exp(-1.0f / (0.030f * fs_));
        for (int i = 0; i < n; ++i)
        {
            float xL = inL[i];
            float xR = s_.miso ? xL : inR[i];
            // clock
            if (s_.smooth) fcSmooth_ += smClock * (fcTarget_ - fcSmooth_);
            fc_ = s_.smooth ? fcSmooth_ : fcTarget_;
            if (s_.bend)
            {
                if (--bendCtl_ <= 0) bendControl(xL, xR);
                // Clamp to updateCoefs' range before the step is taken: FINGER/CROSS can ask for 8x a 64k clock
                // (11+ core ticks per host sample), and a clock outside the range made updateCoefs run every sample.
                fc_ = std::clamp(fc_ * bendMul_, 100.0f, 70000.0f);
            }
            const double step = (double)fc_ / (double)fs_;
            if (std::fabs(fc_ - coefFc_) > 0.002f * coefFc_) updateCoefs();   // 0.2 %: not every sample while SMOOTH glides
            acc_ += step;
            while (acc_ >= 1.0)
            {
                acc_ -= 1.0;
                float cL, cR;
                if (s_.classic) { cL = xL; cR = xR; }
                else
                {   // the core sample falls between the previous and the current host sample
                    const float t = (float)(1.0 - acc_ / step);
                    cL = inPrevL_ + (xL - inPrevL_) * t;
                    cR = inPrevR_ + (xR - inPrevR_) * t;
                }
                float yL, yR;
                coreTick(cL, cR, yL, yR);
                y0L_ = y1L_; y0R_ = y1R_; y1L_ = yL; y1R_ = yR;
            }
            inPrevL_ = xL; inPrevR_ = xR;
            float eL, eR;
            if (s_.classic) { eL = y1L_; eR = y1R_; }
            else
            {
                const float t = (float)acc_;
                eL = y0L_ + (y1L_ - y0L_) * t;
                eR = y0R_ + (y1R_ - y0R_) * t;
                lpL1_ += recon_ * (eL - lpL1_); lpL2_ += recon_ * (lpL1_ - lpL2_); eL = lpL2_;
                lpR1_ += recon_ * (eR - lpR1_); lpR2_ += recon_ * (lpR1_ - lpR2_); eR = lpR2_;
            }
            dryGain_ += sm * (dryT - dryGain_);
            effGain_ += sm * (effT - effGain_);
            outL[i] = xL * dryGain_ + softClip(eL) * effGain_;
            outR[i] = xR * dryGain_ + softClip(eR) * effGain_;
        }
    }

    // Length the wet channel's TIME currently stands for, in core samples (Sync: loop follows wet).
    float wetTimeSamples() const
    {
        switch (s_.wetMode)
        {
            case kReverb: return reverbSize(s_.time);
            case kDelay: return delayTarget();
            default: return slipWindow(s_.time);
        }
    }

private:
    // ===== core tick at the clock rate ========================================================================
    void coreTick(float xL, float xR, float& yL, float& yR)
    {
        const float sm = smCore_;
        // --- micro-looper ---
        float lL = 0.0f, lR = 0.0f;
        const float loopT = s_.loopOn ? 1.0f : 0.0f;
        loopGain_ += sm * (loopT - loopGain_);
        if (state_ == kListening)
        {
            // always listening: record the input and whatever the wet channel is making
            loopL_[lw_] = xL + lastWetOutL_;
            loopR_[lw_] = xR + lastWetOutR_;
            if (rotP_ > 0.0f) { loopL_[lw_] = rot(loopL_[lw_]); loopR_[lw_] = rot(loopR_[lw_]); }
            lw_ = (lw_ + 1) & (kLoopMax - 1);
        }
        else
        {
            loopTick(xL, xR, lL, lR);
        }
        lL *= loopGain_; lR *= loopGain_;
        if (s_.classic && s_.noDub && overdubbing()) { lL = 0.0f; lR = 0.0f; }   // MKI: loop muted while recording

        // --- routing into the wet channel ---
        float wiL = xL, wiR = xR;
        const bool both = s_.wetOn && s_.loopOn;
        bool loopThroughWet = false;
        if (both)
        {
            if (s_.routing == kRouteInLoop) { wiL = xL + lL; wiR = xR + lR; loopThroughWet = true; }
            else if (s_.routing == kRouteLoop) { wiL = lL; wiR = lR; loopThroughWet = true; }
        }
        const float inT = (s_.wetOn && !s_.freeze) ? 1.0f : 0.0f;
        wetInGain_ += sm * (inT - wetInGain_);
        wiL *= wetInGain_; wiR *= wetInGain_;

        // --- wet channel ---
        float wL = 0.0f, wR = 0.0f;
        const bool wetAlive = s_.wetOn || (s_.trails && !wetSilent_) || wetOutGain_ > 1e-4f;
        if (wetAlive)
        {
            const bool fr = s_.freeze && s_.wetOn;
            switch (s_.wetMode)
            {
                case kReverb: reverbTick(wiL, wiR, fr, wL, wR); break;
                case kDelay: delayTick(wiL, wiR, fr, wL, wR); break;
                default: slipTick(wiL, wiR, fr, wL, wR); break;
            }
            // tone (hi-cut) on the wet algorithms
            toneL1_ += toneA_ * (wL - toneL1_); toneL2_ += toneA_ * (toneL1_ - toneL2_);
            toneR1_ += toneA_ * (wR - toneR1_); toneR2_ += toneA_ * (toneR1_ - toneR2_);
            wL = toneL2_; wR = toneR2_;
            if (rotP_ > 0.0f) { wL = rot(wL); wR = rot(wR); }   // the wet RAM's data lines are shorted too
            const float outT = (s_.wetOn || s_.trails) ? 1.0f : 0.0f;
            wetOutGain_ += sm * (outT - wetOutGain_);
            wL *= wetOutGain_; wR *= wetOutGain_;
            const float lvl = std::fabs(wL) + std::fabs(wR);
            silentCount_ = lvl > 1e-5f ? 0 : silentCount_ + 1;
            wetSilent_ = silentCount_ > 4096;
        }
        lastWetOutL_ = wL; lastWetOutR_ = wR;

        // --- loop that went through the wet channel is replaced by its wet version (DIRECT MICRO-LOOP blends it back)
        if (loopThroughWet)
        {
            const float d = std::clamp(s_.direct / 127.0f, 0.0f, 1.0f);
            lL *= d; lR *= d;
        }
        const float b = std::clamp(s_.balance / 127.0f, 0.0f, 1.0f);
        const float wetBal = std::min(1.0f, 2.0f * (1.0f - b)), loopBal = std::min(1.0f, 2.0f * b);
        yL = wL * wetBal + lL * loopBal;
        yR = wR * wetBal + lR * loopBal;
        if (s_.classic && (s_.wetOn || s_.loopOn))   // MKI: noise creeps in as the clock goes down
        {
            yL += noiseAmt_ * rng_.next();
            yR += noiseAmt_ * rng_.next();
        }
        if (s_.bend && s_.bStarve > 0.5f) starve(yL, yR);
    }

    void updateCoefs()
    {
        // Never trust fc_ blindly: a clock of 0 (or NaN) here made toneA_ = 0/0 = NaN, which silences the wet
        // channel for good (0.1.0-0.1.2, SMOOTH on, engine reset racing a block).
        // (0.2.0: the XTAL bend takes the clock down to 125 Hz, so the floor is 100 Hz)
        if (!(fc_ >= 100.0f && fc_ <= 70000.0f)) fc_ = std::clamp(fcTarget_ > 0.0f ? fcTarget_ : 64000.0f, 100.0f, 70000.0f);
        coefFc_ = fc_;
        smCore_ = 1.0f - std::exp(-1.0f / (0.005f * fc_));     // 5 ms
        recon_ = 1.0f - std::exp(-2.0f * kPi * std::min(0.42f * fc_, 0.45f * fs_) / fs_);
        const float toneHz = 18000.0f * std::pow(0.035f, std::clamp(s_.tone / 127.0f, 0.0f, 1.0f));
        toneA_ = 1.0f - std::exp(-2.0f * kPi * std::min(toneHz, 0.45f * fc_) / fc_);
        const float lo = std::clamp(1.0f - std::log2(fc_ / 2000.0f) / 5.0f, 0.0f, 1.0f);   // 1 at 2k, 0 at 64k
        noiseAmt_ = 0.006f * lo * lo;
        toneFor_ = s_.tone;
    }
public:
    // Call once per block after set(): tone may change without the clock changing.
    void refreshCoefs() { if (toneFor_ != s_.tone || fc_ != coefFc_) { fc_ = s_.smooth ? (fcSmooth_ > 0 ? fcSmooth_ : fcTarget_) : fcTarget_; updateCoefs(); } }
private:

    // ===== micro-looper =========================================================================================
    void engageLoop(const Settings& s)
    {
        const int buf = s.fullBuffer ? kLoopMax : kLoopHalf;
        int len = buf;
        if (s.sync == kSyncLoopToWet)
        {
            const Settings keep = s_; s_ = s;
            len = (int)std::clamp(wetTimeSamples(), 64.0f, (float)buf);
            s_ = keep;
        }
        else if (s.quarterSec > 0.0)
        {   // follow the tempo: the longest power-of-two number of beats that fits the buffer
            const double unit = s.quarterSec * s.divLoop * (double)clockHz(s.clock, s.smooth);
            if (unit >= 32.0 && unit <= buf)
            {
                double l = unit;
                while (l * 2.0 <= buf) l *= 2.0;
                len = (int)l;
            }
        }
        loopLen_ = std::max(len, 64);
        loopStart_ = (lw_ - loopLen_) & (kLoopMax - 1);
        state_ = kPlaying;
        pos_ = 0.0;
        center_ = 0.0;
        stutter_ = false;
        for (int g = 0; g < 2; ++g) { grain_[g].ph = g * 0.5f; grain_[g].active = false; }
    }

    int loopIndex(double p) const   // p: position within the loop, may be out of range
    {
        double q = p;
        if (q < 0.0 || q >= (double)loopLen_) { q = std::fmod(q, (double)loopLen_); if (q < 0) q += loopLen_; }
        return (loopStart_ + (int)q) & (kLoopMax - 1);
    }
    void readLoop(double p, float& l, float& r) const
    {
        double q = p;
        if (q < 0.0 || q >= (double)loopLen_) { q = std::fmod(q, (double)loopLen_); if (q < 0) q += loopLen_; }
        int i0 = (int)q;
        const float f = (float)(q - i0);
        if (addrMask_) i0 = (i0 ^ addrMask_) % loopLen_;   // ADDR SKIP: shorted address lines
        const int a = (loopStart_ + i0) & (kLoopMax - 1);
        const int b = (loopStart_ + (i0 + 1 >= loopLen_ ? 0 : i0 + 1)) & (kLoopMax - 1);
        if (s_.classic) { l = loopL_[a]; r = loopR_[a]; return; }
        l = loopL_[a] + (loopL_[b] - loopL_[a]) * f;
        r = loopR_[a] + (loopR_[b] - loopR_[a]) * f;
    }

    void overdubAt(double p, float xL, float xR)
    {
        if (!s_.overdub) return;
        const int i = loopIndex(p);
        // FADE: below max the old material decays a little on every pass while overdubbing. NO DUB: replace.
        const float fb = s_.noDub ? 0.0f : 0.80f + 0.20f * std::pow(std::clamp(s_.fade / 127.0f, 0.0f, 1.0f), 0.5f);
        const float k = s_.fade >= 126.5f && !s_.noDub ? 1.0f : fb;
        loopL_[i] = loopL_[i] * k + xL;
        loopR_[i] = loopR_[i] * k + xR;
        if (rotP_ > 0.0f) { loopL_[i] = rot(loopL_[i]); loopR_[i] = rot(loopR_[i]); }
    }

    void degradeAt(double p)   // CLASSIC: loops slowly deteriorate as they play
    {
        const int i = loopIndex(p);
        degL_ += 0.35f * (loopL_[i] - degL_);
        degR_ += 0.35f * (loopR_[i] - degR_);
        loopL_[i] = softClip(degL_ * 1.002f) * 0.9996f + 2e-5f * rng_.next();
        loopR_[i] = softClip(degR_ * 1.002f) * 0.9996f + 2e-5f * rng_.next();
    }

    bool spreadLoop() const { return s_.spread && s_.spreadSolo != kSpreadWetOnly; }
    bool spreadWet() const { return s_.spread && s_.spreadSolo != kSpreadLoopOnly; }

    void loopTick(float xL, float xR, float& oL, float& oR)
    {
        const double L = (double)loopLen_;
        if (s_.loopMode == kTape)
        {
            double region = L;
            float gate = 1.0f;
            if (s_.classic)
            {   // MKI: LENGTH chops the loop instead of shortening it
                const double period = std::max(64.0, L * std::pow(2.0, -6.0 * (1.0 - s_.length / 127.0)));
                if (s_.length < 126.5f) gate = std::fmod(pos_, period) < period * 0.5 ? 1.0f : 0.0f;
            }
            else if (s_.quarterSec > 0.0)
                region = L * kSyncLenFrac[stepOf(kSyncLenTop, s_.length)];
            else
                region = L * std::pow(2.0, -6.0 * (1.0 - std::clamp(s_.length, 0.0f, 127.0f) / 127.0));
            region = std::max(region, 32.0);
            const float sp = kTapeSpeed[stepOf(kTapeTop, s_.modL)];
            if (pos_ >= region) pos_ = std::fmod(pos_, region);
            float l, r;
            readLoop(pos_, l, r);
            if (spreadLoop())
            {   // right plays forward, left plays a reversed copy
                float l2, r2;
                readLoop(region - 1.0 - pos_, l2, r2);
                const float mono = 0.5f * (l + r), monoRev = 0.5f * (l2 + r2);
                oL = monoRev; oR = mono;
            }
            else { oL = l; oR = r; }
            oL *= gate; oR *= gate;
            overdubAt(pos_, xL, xR);
            if (s_.classic && !s_.overdub) degradeAt(pos_);
            pos_ += sp;
            while (pos_ < 0) pos_ += region;
            while (pos_ >= region) pos_ -= region;
            return;
        }
        if (s_.loopMode == kEnv)
        {
            const double slice = std::min(L, std::pow(2.0, 6.0 + 8.0 * std::clamp(s_.length, 0.0f, 127.0f) / 127.0));
            // MODIFY = sensitivity: lower is less sensitive
            const float thrDb = -12.0f - 54.0f * std::clamp(s_.modL / 127.0f, 0.0f, 1.0f);
            const float thr = std::pow(10.0f, thrDb / 20.0f);
            const float a = std::fabs(xL) + std::fabs(xR);
            env_ = a > env_ ? env_ + envAtk_ * (a - env_) : env_ + envRel_ * (a - env_);
            const bool hot = env_ > thr;
            if (hot && !stutter_) { stutter_ = true; sliceStart_ = pos_; sliceOff_ = 0.0; }
            if (!hot && stutter_) { stutter_ = false; pos_ = sliceStart_ + sliceOff_; }
            double p = stutter_ ? sliceStart_ + sliceOff_ : pos_;
            float l, r;
            readLoop(p, l, r);
            if (stutter_)
            {   // short fades at the slice edges
                const double fadeN = std::min(32.0, slice * 0.25);
                float g = 1.0f;
                if (sliceOff_ < fadeN) g = (float)(sliceOff_ / fadeN);
                else if (slice - sliceOff_ < fadeN) g = (float)((slice - sliceOff_) / fadeN);
                l *= g; r *= g;
            }
            if (spreadLoop() && stutter_)
            {   // pans left/right while the input is above the threshold
                panPh_ += (float)(1.0 / (2.0 * slice));
                if (panPh_ >= 1.0f) panPh_ -= 1.0f;
                const float pan = std::sin(2.0f * kPi * panPh_);
                const float mono = 0.5f * (l + r);
                oL = mono * std::sqrt(0.5f * (1.0f - pan)) * 1.4142f;
                oR = mono * std::sqrt(0.5f * (1.0f + pan)) * 1.4142f;
            }
            else { oL = l; oR = r; }
            overdubAt(p, xL, xR);
            if (s_.classic && !s_.overdub) degradeAt(p);
            if (stutter_) { sliceOff_ += 1.0; if (sliceOff_ >= slice) sliceOff_ = 0.0; }
            else { pos_ += 1.0; if (pos_ >= L) pos_ -= L; }
            return;
        }
        // Stretch: two Hann grains of size G, re-seeded from a centre that moves through the loop at `rate`.
        const int si = stepOf(kStretchTop, s_.modL);
        const float rate = kStretchRate[si];
        if (si == 0 || si == 8)
        {   // no stretch: plain playback (forward at max: "you will not hear any effect")
            float l, r;
            readLoop(center_, l, r);
            oL = l; oR = r;
            overdubAt(center_, xL, xR);
            center_ += rate;
        }
        else
        {
            const double G = std::clamp(std::pow(2.0, 7.0 + 7.5 * std::clamp(s_.length, 0.0f, 127.0f) / 127.0), 64.0, L);
            const float inc = (float)(1.0 / G);
            oL = oR = 0.0f;
            for (auto& g : grain_)
            {
                if (!g.active || g.ph >= 1.0f)
                {
                    if (g.ph >= 1.0f) g.ph -= 1.0f;
                    g.active = true;
                    g.start = center_;
                    g.dir = rate < 0.0f ? -1.0f : 1.0f;
                }
                float l, r;
                readLoop(g.start + g.dir * (double)g.ph * G, l, r);
                const float w = hann(g.ph);
                oL += l * w; oR += r * w;
                g.ph += inc;
            }
            overdubAt(center_, xL, xR);
            center_ += rate;
        }
        if (s_.classic && !s_.overdub) degradeAt(center_);
        while (center_ < 0) center_ += L;
        while (center_ >= L) center_ -= L;
        pos_ = center_;
        if (spreadLoop())
        {   // slow, smooth panning; speed follows MODIFY
            panPh_ += (0.15f + 1.5f * std::fabs(rate)) / std::max(fc_, 1.0f);
            if (panPh_ >= 1.0f) panPh_ -= 1.0f;
            const float pan = std::sin(2.0f * kPi * panPh_);
            const float mono = 0.5f * (oL + oR);
            oL = mono * std::sqrt(0.5f * (1.0f - pan)) * 1.4142f;
            oR = mono * std::sqrt(0.5f * (1.0f + pan)) * 1.4142f;
        }
    }

    // ===== wet channel ==========================================================================================
    void clearWet()
    {
        std::fill(wetL_.begin(), wetL_.end(), 0.0f); std::fill(wetR_.begin(), wetR_.end(), 0.0f);
        ww_ = 0;
        for (auto& a : apInL_) a.clear();
        for (auto& a : apInR_) a.clear();
        for (auto& a : apFbL_) a.clear();
        for (auto& a : apFbR_) a.clear();
        ringL_.clear(); ringR_.clear();
        toneL1_ = toneL2_ = toneR1_ = toneR2_ = 0.0f;
        silentCount_ = 1 << 20; wetSilent_ = true;
        dlyFbL_ = dlyFbR_ = 0.0f;
    }

    float wetAt(const std::vector<float>& b, float d) const   // fractional delay read
    {
        d = std::clamp(d, 1.0f, (float)(kWetMax - 2));
        const float rp = (float)ww_ - d;
        const float fl = std::floor(rp);
        const int i0 = (int)fl & (kWetMax - 1);
        const float f = rp - fl;
        if (s_.classic && s_.wetMode == kSlip) return b[i0];
        return b[i0] + (b[(i0 + 1) & (kWetMax - 1)] - b[i0]) * f;
    }

    float wetAtFast(const std::vector<float>& b, float d) const   // d already in range
    {
        const float rp = (float)(ww_ + kWetMax) - d;
        const int i = (int)rp;
        const float f = rp - (float)i;
        const int i0 = i & (kWetMax - 1);
        return b[i0] + (b[(i0 + 1) & (kWetMax - 1)] - b[i0]) * f;
    }

    // --- Reverb: a dense multi-tap cluster that MODIFY smears from discrete taps into a haze ---
    static float reverbSize(float time) { return 600.0f * std::pow(30000.0f / 600.0f, std::clamp(time, 0.0f, 127.0f) / 127.0f); }

    void reverbTick(float xL, float xR, bool frozen, float& oL, float& oR)
    {
        static const float tapPos[8] = { 0.137f, 0.229f, 0.318f, 0.427f, 0.533f, 0.661f, 0.797f, 1.0f };
        const float target = reverbSize(s_.time);
        if (revS_ < 0.0f) revS_ = target;
        revS_ += revGlide_ * (target - revS_);          // gliding taps: moving TIME bends the pitch of the cluster
        lfo_ += lfoInc_; if (lfo_ >= 1.0f) lfo_ -= 1.0f;
        const float tri = lfo_ < 0.5f ? 4.0f * lfo_ - 1.0f : 3.0f - 4.0f * lfo_;   // -1..1
        const float S = revS_ * (s_.classic ? 1.0f : 1.0f + 0.003f * tri);
        const float smear = std::clamp(s_.modW / 127.0f, 0.0f, 1.0f);
        const float tt = std::clamp(s_.time / 127.0f, 0.0f, 1.0f);
        float fb = frozen ? 1.0f : 0.30f + 0.62f * std::pow(tt, 0.6f);
        // input diffusion (more MODIFY = more smear)
        const float gIn = 0.72f * smear;
        const float sc = std::max(1.0f, S / 6000.0f);
        float dL = xL, dR = xR;
        static const int apD[4] = { 113, 179, 263, 397 };
        for (int k = 0; k < 4; ++k)
        {
            dL = apInL_[k].run(dL, (int)(apD[k] * sc), gIn);
            dR = apInR_[k].run(dR, (int)(apD[k] * sc * 1.07f), gIn);
        }
        // recirculation from the last tap, smeared again inside the loop
        float rL = wetAtFast(wetL_, S), rR = wetAtFast(wetR_, S * 1.013f);
        const float gFb = 0.62f * smear;
        static const int fbD[2] = { 331, 541 };
        for (int k = 0; k < 2; ++k)
        {
            rL = apFbL_[k].run(rL, (int)(fbD[k] * sc), gFb);
            rR = apFbR_[k].run(rR, (int)(fbD[k] * sc * 1.05f), gFb);
        }
        if (s_.classic)
        {   // MKI: resonant, ringy trails (a short comb inside the loop)
            rL += 0.45f * ringL_.read(53);
            rR += 0.45f * ringR_.read(61);
            ringL_.write(rL); ringR_.write(rR);
            fb = frozen ? 0.995f : std::min(fb * 1.02f, 0.97f);
        }
        float inL = frozen ? 0.0f : dL, inR = frozen ? 0.0f : dR;
        wetL_[ww_] = softClip(inL + fb * rL * (s_.classic ? 0.69f : 1.0f));
        wetR_[ww_] = softClip(inR + fb * rR * (s_.classic ? 0.69f : 1.0f));
        float aL = 0.0f, aR = 0.0f;
        const bool spread = spreadWet();
        for (int k = 0; k < 8; ++k)
        {
            const float tL = wetAtFast(wetL_, S * tapPos[k]), tR = wetAtFast(wetR_, S * tapPos[k] * 1.009f);
            if (spread)
            {   // each tap scattered to its own place in the stereo field (gains set per block from WIDTH)
                const float mono = 0.5f * (tL + tR);
                aL += tapPanL_[k] * mono;
                aR += tapPanR_[k] * mono;
            }
            else { aL += kTapGain[k] * tL; aR += kTapGain[k] * tR; }
        }
        ww_ = (ww_ + 1) & (kWetMax - 1);
        oL = aL; oR = aR;
    }

    // --- Delay: clean, looping; TIME changes crossfade (no pitch bends) unless CLASSIC ---
    static float delayFromKnob(float time) { return 256.0f * std::pow((float)(kWetMax - 8) / 256.0f, std::clamp(time, 0.0f, 127.0f) / 127.0f); }
    float delayTarget() const
    {
        float t;
        if (s_.tapSec > 0.0)
            t = (float)(s_.tapSec * s_.divWet * fc_);
        else if (s_.sync == kSyncWetToLoop && state_ == kPlaying)
        {   // TIME moves in steps related to the micro-loop length
            static const float fr[6] = { 1.0f / 16, 1.0f / 8, 1.0f / 4, 1.0f / 3, 1.0f / 2, 1.0f };
            t = (float)loopLen_ * fr[std::min(5, (int)(std::clamp(s_.time, 0.0f, 127.0f) / 127.0f * 6.0f))];
        }
        else if (s_.quarterSec > 0.0)
            t = (float)(s_.quarterSec * s_.divWet * kSyncTimeQ[stepOf(kSyncTimeTop, s_.time)] * fc_);
        else
            return delayFromKnob(s_.time);
        while (t > (float)(kWetMax - 8)) t *= 0.5f;   // too long for the buffer at this clock: halve (MIDI manual)
        return std::max(t, 16.0f);
    }

    void delayTick(float xL, float xR, bool frozen, float& oL, float& oR)
    {
        const float target = delayTarget();
        float rL, rR;
        if (s_.classic)
        {   // MKI: the read head slides, so TIME bends the pitch
            if (dlyCur_ < 0.0f) dlyCur_ = target;
            dlyCur_ += dlyGlide_ * (target - dlyCur_);
            rL = wetAt(wetL_, dlyCur_); rR = wetAt(wetR_, dlyCur_);
        }
        else
        {
            if (dlyCur_ < 0.0f) dlyCur_ = target;
            if (dlyXf_ >= 1.0f && std::fabs(target - dlyCur_) > 0.5f) { dlyOld_ = dlyCur_; dlyCur_ = target; dlyXf_ = 0.0f; }
            rL = wetAt(wetL_, dlyCur_); rR = wetAt(wetR_, dlyCur_);
            if (dlyXf_ < 1.0f)
            {
                const float oLd = wetAt(wetL_, dlyOld_), oRd = wetAt(wetR_, dlyOld_);
                const float g = 0.5f - 0.5f * std::cos(kPi * dlyXf_);
                rL = oLd + (rL - oLd) * g; rR = oRd + (rR - oRd) * g;
                dlyXf_ += xfInc_;
            }
        }
        const float m = std::clamp(s_.modW / 127.0f, 0.0f, 1.0f);
        const float fb = frozen ? 1.0f : (m >= 0.995f ? 1.0f : std::pow(m, 0.85f) * 0.985f);
        const float inL = frozen ? 0.0f : xL, inR = frozen ? 0.0f : xR;
        if (spreadWet())
        {   // ping-pong: every echo swaps sides (mirrors the input's panning)
            const float w = std::clamp(s_.width / 127.0f, 0.0f, 1.0f);
            const float crossL = rR * w + rL * (1.0f - w), crossR = rL * w + rR * (1.0f - w);
            wetL_[ww_] = clampAudio(inL + fb * crossL);
            wetR_[ww_] = clampAudio(inR + fb * crossR);
        }
        else
        {
            wetL_[ww_] = clampAudio(inL + fb * rL);
            wetR_[ww_] = clampAudio(inR + fb * rR);
        }
        ww_ = (ww_ + 1) & (kWetMax - 1);
        oL = rL; oR = rR;
    }
    static float clampAudio(float x) { return x > 4.0f ? 4.0f : (x < -4.0f ? -4.0f : x); }

    // --- Slip: samples the input continuously and plays it back at a speed/direction (semitone steps) ---
    static float slipWindow(float time) { return 128.0f * std::pow(10000.0f / 128.0f, std::clamp(time, 0.0f, 127.0f) / 127.0f); }

    void slipTick(float xL, float xR, bool frozen, float& oL, float& oR)
    {
        const float W = slipWindow(s_.time);
        const float sp = slipSpeed(s_.modW);
        if (!frozen)
        {   // frozen: the buffer stops, so the grains keep repeating the same moment (a repeating tone)
            wetL_[ww_] = xL; wetR_[ww_] = xR;
            ww_ = (ww_ + 1) & (kWetMax - 1);
        }
        oL = oR = 0.0f;
        for (auto& g : slip_)
        {
            if (g.ph >= 1.0f || g.len <= 0.0f)
            {
                if (g.ph >= 1.0f) g.ph -= 1.0f;
                g.len = W * (s_.classic ? 0.7f + 0.6f * rng_.uni() : 1.0f);   // MKI: uneven
                g.speed = sp;
                // offset behind the write head at the grain start; it moves by (1 - speed) per sample
                g.off0 = g.speed >= 1.0f ? (g.speed - 1.0f) * g.len + 2.0f : 2.0f;
            }
            const float t = g.ph * g.len;
            const float off = g.off0 + (1.0f - g.speed) * t;
            const float w = hann(g.ph);
            oL += w * wetAt(wetL_, off);
            oR += w * wetAt(wetR_, off);
            g.ph += 1.0f / g.len;
        }
        if (spreadWet())
        {   // smooth auto-pan, speed set by TIME (and CLOCK)
            panPhW_ += 1.0f / (4.0f * W);
            if (panPhW_ >= 1.0f) panPhW_ -= 1.0f;
            const float p = std::sin(2.0f * kPi * panPhW_) * std::clamp(s_.width / 127.0f, 0.0f, 1.0f);
            const float mono = 0.5f * (oL + oR);
            oL = mono * std::sqrt(0.5f * (1.0f - p)) * 1.4142f;
            oR = mono * std::sqrt(0.5f * (1.0f + p)) * 1.4142f;
        }
    }

public:
    // Per-block constants that depend on the clock (called by process via updateCoefs, and here for glides).
    void blockSetup()
    {
        const float fc = std::max(fc_ > 0 ? fc_ : fcTarget_, 1.0f);
        revGlide_ = 1.0f - std::exp(-1.0f / (0.060f * fc));
        dlyGlide_ = 1.0f - std::exp(-1.0f / (0.120f * fc));
        xfInc_ = 1.0f / std::max(64.0f, 0.040f * fc);
        envAtk_ = 1.0f - std::exp(-1.0f / (0.002f * fc));
        envRel_ = 1.0f - std::exp(-1.0f / (0.080f * fc));
        lfoInc_ = 0.37f / fc;
        static const float tapPan[8] = { -0.9f, 0.7f, -0.4f, 1.0f, -1.0f, 0.35f, -0.6f, 0.85f };
        const float width = std::clamp(s_.width / 127.0f, 0.0f, 1.0f);
        for (int k = 0; k < 8; ++k)
        {
            const float p = tapPan[k] * width;
            tapPanL_[k] = kTapGain[k] * std::sqrt(0.5f * (1.0f - p)) * 1.4142f;
            tapPanR_[k] = kTapGain[k] * std::sqrt(0.5f * (1.0f + p)) * 1.4142f;
        }
        if (fc_ <= 0.0f) { fc_ = fcTarget_; updateCoefs(); }
        refreshCoefs();
    }

private:
    struct Ring64 { float b[64] = {}; int w = 0; float read(int d) const { return b[(w - d) & 63]; } void write(float x) { b[w] = x; w = (w + 1) & 63; } void clear() { std::memset(b, 0, sizeof b); w = 0; } };
    struct SlipGrain { float ph = 0.0f, len = 0.0f, speed = 1.0f, off0 = 2.0f; };
    struct StretchGrain { float ph = 0.0f; bool active = false; double start = 0.0; float dir = 1.0f; };

    Settings s_;
    float fs_ = 48000.0f;
    float fc_ = 0.0f, fcTarget_ = 64000.0f, fcSmooth_ = 0.0f, coefFc_ = -1.0f, toneFor_ = -1.0f;
    double acc_ = 0.0;
    float inPrevL_ = 0, inPrevR_ = 0, y0L_ = 0, y0R_ = 0, y1L_ = 0, y1R_ = 0;
    float recon_ = 1.0f, lpL1_ = 0, lpL2_ = 0, lpR1_ = 0, lpR2_ = 0;
    float smCore_ = 0.01f, toneA_ = 1.0f, noiseAmt_ = 0.0f;
    float toneL1_ = 0, toneL2_ = 0, toneR1_ = 0, toneR2_ = 0;
    float dryGain_ = 1.0f, effGain_ = 0.0f, loopGain_ = 0.0f, wetInGain_ = 0.0f, wetOutGain_ = 1.0f;
    bool prevWetOn_ = false, prevLoopOn_ = false, wetSilent_ = true;
    int silentCount_ = 1 << 20;
    float lastWetOutL_ = 0, lastWetOutR_ = 0;
    // ===== BENT page (0.2.0) ===================================================================================
    // Control rate (every 32 host samples while BEND is up): the bent clock multiplier, the address mask, the rot rate.
    //   XTAL    a pot across the clock crystal: the clock goes down to 1/16 of the CLOCK knob (125 Hz at 2k), past
    //           the pedal's own range, with every buffer slowing and aliasing with it (PT2399 pin-6 / SK-1 clock bend).
    //   FINGER  a finger on the crystal: the clock wanders (smooth random) and is pulled by the input level.
    //   CROSS   the wet channel's output wired into the clock: loud wet sound speeds everything up (cross-clock).
    //   STARVE  a pot in series with the supply: the clock sags on loud passages, sometimes nearly stalls (a reset),
    //           the converter loses bits and quiet sound sputters out (voltage-drop crash, dying battery).
    //   BIT ROT a data line touching its neighbour: random bit flips in what is written to the loop RAM and read from
    //           the wet RAM; flips in the loop are recorded, so they pile up pass after pass (PINS: which bits).
    //   ADDR    shorted address lines: the looper's read index is XORed with 1-4 high address bits while the
    //           contact is made, so playback jumps around the loop in power-of-two chunks (Permut8-style).
    void bendControl(float xL, float xR)
    {
        bendCtl_ = 32;
        const float blk = 32.0f / fs_;
        const float x = std::clamp(s_.bXtal / 127.0f, 0.0f, 1.0f);
        const float fi = std::clamp(s_.bFinger / 127.0f, 0.0f, 1.0f);
        const float cr = std::clamp(s_.bCross / 127.0f, 0.0f, 1.0f);
        const float st = std::clamp(s_.bStarve / 127.0f, 0.0f, 1.0f);
        const float rt = std::clamp(s_.bRot / 127.0f, 0.0f, 1.0f);
        const float ad = std::clamp(s_.bAddr / 127.0f, 0.0f, 1.0f);
        const float a = std::fabs(xL) + std::fabs(xR);
        inEnv_ += (a > inEnv_ ? 0.5f : 0.02f) * (a - inEnv_);
        const float w = std::fabs(lastWetOutL_) + std::fabs(lastWetOutR_);
        outEnv_ += (w > outEnv_ ? 0.5f : 0.03f) * (w - outEnv_);
        float oct = -4.0f * x;                                            // XTAL: down to 1/16
        if (fi > 0.0f)
        {   // FINGER: a new random target every 30..180 ms, glided to
            if (--fingerTimer_ <= 0)
            {
                fingerT_ = brng_.next();
                fingerTimer_ = (int)((0.03f + 0.15f * brng_.uni()) / blk) + 1;
            }
            fingerV_ += 0.12f * (fingerT_ - fingerV_);
            oct += fi * (0.9f * fingerV_ + 1.2f * std::min(inEnv_, 1.0f));
        }
        if (cr > 0.0f) oct += cr * 2.0f * std::min(outEnv_ * 2.0f, 1.0f);
        float mul = std::exp2(oct);
        if (st > 0.0f)
        {
            mul *= 1.0f - 0.45f * st * std::min(1.0f, (inEnv_ + outEnv_) * 1.5f);   // sag under load
            if (stallBlocks_ > 0) { --stallBlocks_; mul *= 0.04f; }
            else if (brng_.uni() < st * st * st * 0.01f) stallBlocks_ = 1 + (int)(brng_.uni() * 0.12f / blk);
        }
        bendMul_ = std::clamp(mul, 0.002f, 8.0f);
        rotP_ = rt * rt * 0.004f;
        if (ad > 0.0f)
        {   // the contact is made for a while, then lost; more ADDR = longer contact, more lines
            if (--addrTimer_ <= 0)
            {
                const bool make = brng_.uni() < 0.15f + 0.8f * ad;
                addrMask_ = 0;
                if (make)
                {
                    const int lines = 1 + (int)(ad * 3.99f);
                    for (int k = 0; k < lines; ++k) addrMask_ |= 1 << (9 + (int)(brng_.uni() * 6.99f));
                }
                addrTimer_ = (int)((0.05f + 0.5f * brng_.uni()) / blk) + 1;
            }
        }
        else addrMask_ = 0;
    }

    float rot(float x)
    {
        if (brng_.uni() >= rotP_) return x;
        static const int lo[3] = { 1, 6, 11 }, span[3] = { 5, 5, 4 };
        const int pins = std::clamp(s_.bPins, 0, 2);
        int v = (int)std::lround(std::clamp(x, -1.0f, 1.0f) * 32767.0f);
        v ^= 1 << (lo[pins] + (int)(brng_.uni() * ((float)span[pins] - 0.01f)));
        v = std::clamp(v, -32768, 32767);
        return (float)v * (1.0f / 32767.0f);
    }

    void starve(float& yL, float& yR)
    {
        const float st = std::clamp(s_.bStarve / 127.0f, 0.0f, 1.0f);
        const float steps = std::exp2(15.0f - 11.0f * st);                  // 16 bits down to 5
        yL = std::round(yL * steps) / steps;
        yR = std::round(yR * steps) / steps;
        const float a = std::fabs(yL) + std::fabs(yR);
        starveEnv_ += (a > starveEnv_ ? 0.3f : 0.002f) * (a - starveEnv_);
        const float thr = 0.03f * st * st;
        if (starveOpen_ && starveEnv_ < thr * (0.6f + 0.8f * brng_.uni())) starveOpen_ = false;
        else if (!starveOpen_ && starveEnv_ > thr * 1.3f) starveOpen_ = true;
        if (!starveOpen_) { yL = 0.0f; yR = 0.0f; }
    }

    Rng brng_{ 0x51ED2701u };
    float bendMul_ = 1.0f, fingerV_ = 0.0f, fingerT_ = 0.0f, inEnv_ = 0.0f, outEnv_ = 0.0f, rotP_ = 0.0f, starveEnv_ = 0.0f;
    int bendCtl_ = 0, fingerTimer_ = 0, stallBlocks_ = 0, addrMask_ = 0, addrTimer_ = 0;
    bool starveOpen_ = true;

    Rng rng_;

    // looper
    std::vector<float> loopL_, loopR_;
    int lw_ = 0, loopLen_ = kLoopMax, loopStart_ = 0;
    LoopState state_ = kListening;
    double pos_ = 0.0, center_ = 0.0, sliceStart_ = 0.0, sliceOff_ = 0.0;
    float env_ = 0.0f, envAtk_ = 0.1f, envRel_ = 0.001f;
    bool stutter_ = false;
    float panPh_ = 0.0f, panPhW_ = 0.0f;
    float degL_ = 0.0f, degR_ = 0.0f;
    StretchGrain grain_[2];

    // wet
    std::vector<float> wetL_, wetR_;
    int ww_ = 0;
    Allpass<4096> apInL_[4], apInR_[4], apFbL_[2], apFbR_[2];
    Ring64 ringL_, ringR_;
    float revS_ = -1.0f, revGlide_ = 0.001f, lfo_ = 0.0f, lfoInc_ = 0.0f;
    float tapPanL_[8] = {}, tapPanR_[8] = {};
    static constexpr float kTapGain[8] = { 0.55f, 0.473f, 0.4068f, 0.3498f, 0.3009f, 0.2587f, 0.2225f, 0.1914f };   // 0.55 * 0.86^k
    float dlyCur_ = -1.0f, dlyOld_ = -1.0f, dlyXf_ = 1.0f, dlyGlide_ = 0.001f, xfInc_ = 0.001f;
    float dlyFbL_ = 0.0f, dlyFbR_ = 0.0f;
    SlipGrain slip_[2];
};

// ----------------------------------------------------------------------------------------------------------------
// Ramping (BOUNCE / RAMP) and expression: moves the knobs whose CONTROL dip switches are on.
// ----------------------------------------------------------------------------------------------------------------
class Ramper
{
public:
    // Speed (CC20): 0 = one cycle in 30 s, 127 = ten cycles a second.
    static double periodSec(float speed) { return 30.0 * std::pow(1.0 / 300.0, std::clamp(speed, 0.0f, 127.0f) / 127.0); }

    void trigger() { rampPos_ = 0.0; }    // RAMP (bounce off): the one-shot starts when the pedal is turned on
    void reset() { phase_ = 0.0; rampPos_ = 1.0; rndA_ = 0.5f; rndB_ = rng_.uni(); rndHeld_ = rng_.uni(); }

    // Advances by dt seconds and returns the modulation position 0..1.
    float advance(double dt, float speed, float waveCC, bool bounce, bool running)
    {
        const double P = periodSec(speed);
        if (!bounce)
        {
            if (running && rampPos_ < 1.0) rampPos_ = std::min(1.0, rampPos_ + dt / (0.5 * P));
            return (float)rampPos_;
        }
        if (running)
        {
            phase_ += dt / P;
            while (phase_ >= 1.0)
            {
                phase_ -= 1.0;
                rndA_ = rndB_; rndB_ = rng_.uni();
                rndHeld_ = rng_.uni();
            }
        }
        const float ph = (float)phase_;
        const float shapes[5] = {
            ph < 0.5f ? 2.0f * ph : 2.0f - 2.0f * ph,                         // triangle
            ph < 0.5f ? 1.0f : 0.0f,                                           // square
            0.5f - 0.5f * std::cos(2.0f * kPi * ph),                           // sine
            rndHeld_,                                                          // random (stepped)
            rndA_ + (rndB_ - rndA_) * (0.5f - 0.5f * std::cos(kPi * ph)),      // smooth random
        };
        const float m = waveMorph(waveCC);
        const int i = std::min(3, (int)m);
        const float f = m - (float)i;
        return shapes[i] + (shapes[i + 1] - shapes[i]) * f;
    }

    // Where a knob sits for modulation position w: SWEEP bottom = the knob sets the top of the range
    // (moves between 0 and the knob), SWEEP top = the knob sets the bottom (moves between the knob and 127).
    static float apply(float knob, float w, bool sweepTop)
    {
        return sweepTop ? knob + (127.0f - knob) * (1.0f - w) : knob * w;
    }

private:
    double phase_ = 0.0, rampPos_ = 1.0;
    float rndA_ = 0.5f, rndB_ = 0.5f, rndHeld_ = 0.5f;
    Rng rng_;
};

}  // namespace mood
