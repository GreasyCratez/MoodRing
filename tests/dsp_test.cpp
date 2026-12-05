// DSP tests for src/mood_engine.h (no plugin framework). Build: tools/run_tests.py (or tools/check_linux.sh).
#include "mood_engine.h"
#include "mood_params.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace mood;
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { ++fails; std::printf("FAIL line %d: ", __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const float FS = 48000.0f;
static const int B = 128;

struct Run
{
    Engine e;
    std::vector<float> L, R;
    explicit Run(const Settings& s) { e.prepare(FS); e.set(s); }
    // feeds n samples of f(t) (t in samples), returns output
    template <class F> void feed(int n, F f, const Settings& s)
    {
        L.assign((size_t)n, 0.0f); R.assign((size_t)n, 0.0f);
        std::vector<float> a(B), b(B);
        for (int i = 0; i < n; i += B)
        {
            const int m = std::min(B, n - i);
            for (int k = 0; k < m; ++k) { a[k] = f(i + k); b[k] = a[k]; }
            e.set(s);
            e.process(a.data(), b.data(), a.data(), b.data(), m);
            for (int k = 0; k < m; ++k) { L[i + k] = a[k]; R[i + k] = b[k]; }
        }
    }
    float rms(int from, int to) const
    {
        double s = 0; for (int i = from; i < to; ++i) s += (double)L[i] * L[i] + (double)R[i] * R[i];
        return (float)std::sqrt(s / std::max(1, 2 * (to - from)));
    }
    bool finite() const { for (size_t i = 0; i < L.size(); ++i) if (!std::isfinite(L[i]) || !std::isfinite(R[i])) return false; return true; }
    float peak() const { float p = 0; for (size_t i = 0; i < L.size(); ++i) p = std::max(p, std::max(std::fabs(L[i]), std::fabs(R[i]))); return p; }
};

static float sine(int t, float hz = 440.0f, float a = 0.5f) { return a * std::sin(2.0f * kPi * hz * (float)t / FS); }

static void testTables()
{
    // MIDI manual p.8: stepped clock
    const int probes[][2] = { { 0, 0 }, { 4, 0 }, { 5, 1 }, { 15, 1 }, { 16, 2 }, { 28, 2 }, { 29, 3 }, { 41, 4 }, { 54, 5 }, { 70, 6 },
                              { 84, 7 }, { 96, 8 }, { 110, 9 }, { 121, 9 }, { 122, 10 }, { 127, 10 } };
    for (auto& p : probes) CHECK(stepOf(kClockTop, (float)p[0]) == p[1], "clock CC %d -> step %d", p[0], stepOf(kClockTop, (float)p[0]));
    CHECK(clockHz(127, false) == 64000.0f && clockHz(0, false) == 2000.0f && clockHz(60, false) == 12000.0f, "clock Hz");
    CHECK(std::fabs(clockHz(127, true) - 64000.0f) < 1.0f && std::fabs(clockHz(0, true) - 2000.0f) < 0.1f, "smooth clock ends");
    // tape speeds (CC19)
    CHECK(kTapeSpeed[stepOf(kTapeTop, 0)] == -4.0f && kTapeSpeed[stepOf(kTapeTop, 24)] == -1.0f && kTapeSpeed[stepOf(kTapeTop, 62)] == 0.5f &&
          kTapeSpeed[stepOf(kTapeTop, 85)] == 1.0f && kTapeSpeed[stepOf(kTapeTop, 98)] == 2.0f && kTapeSpeed[stepOf(kTapeTop, 127)] == 4.0f, "tape table");
    // stretch (CC19)
    CHECK(kStretchRate[stepOf(kStretchTop, 70)] == 0.0f && kStretchRate[stepOf(kStretchTop, 127)] == 1.0f &&
          kStretchRate[stepOf(kStretchTop, 0)] == -1.0f && kStretchRate[stepOf(kStretchTop, 50)] == -0.25f, "stretch table");
    // synced time / length
    CHECK(kSyncTimeQ[stepOf(kSyncTimeTop, 0)] == 0.125f && kSyncTimeQ[stepOf(kSyncTimeTop, 127)] == 1.0f && stepOf(kSyncTimeTop, 62) == 3, "sync time");
    // slip speeds: noon neutral, max 2x forward, min 2x reverse
    CHECK(slipSpeed(64) == 1.0f && std::fabs(slipSpeed(127) - 2.0f) < 1e-5f && std::fabs(slipSpeed(0) + 2.0f) < 1e-5f && slipSpeed(63) == -1.0f, "slip speed");
    // waveform bands
    CHECK(waveMorph(0) == 0.0f && std::fabs(waveMorph(34.5f) - 1.0f) < 1e-5f && waveMorph(127) == 4.0f, "wave morph");
    // CC map: unique pedal CC numbers
    for (int i = 0; i < moodp::kNumParams; ++i)
        for (int j = i + 1; j < moodp::kNumParams; ++j)
            CHECK(moodp::kCC[i] < 0 || moodp::kCC[i] != moodp::kCC[j], "CC %d used twice (%d, %d)", moodp::kCC[i], i, j);
    CHECK(moodp::kCC[moodp::kTime] == 14 && moodp::kCC[moodp::kRampSpeed] == 20 && moodp::kCC[moodp::kLoopOn] == 102 &&
          moodp::kCC[moodp::kWetOn] == 103 && moodp::kCC[moodp::kDipSmooth] == 78 && moodp::kCC[moodp::kExpression] == 100, "CC map anchors");
    CHECK(moodp::triFromCC(0) == 0 && moodp::triFromCC(1) == 0 && moodp::triFromCC(2) == 1 && moodp::triFromCC(3) == 2, "toggle decode");
}

static void testBypass()
{
    Settings s;   // both channels off
    Run r(s);
    r.feed(48000, [](int t) { return sine(t); }, s);
    float err = 0;
    for (int i = 0; i < 48000; ++i) err = std::max(err, std::fabs(r.L[i] - sine(i)));
    CHECK(err < 1e-6f, "bypass not clean: %g", err);
    s.dryKill = true;
    r.feed(9600, [](int t) { return sine(t); }, s);
    CHECK(r.rms(4800, 9600) < 1e-5f, "dry kill leaves %g", r.rms(4800, 9600));
}

static void testLooper()
{
    // a 0.25 s burst, silence; engaging the looper at 64k (1 s buffer) must bring the burst back once a second
    Settings s; s.mix = 127; s.clock = 127; s.loopMode = kTape; s.modL = 91; s.length = 127;
    Run r(s);
    auto burst = [](int t) { return (t >= 12000 && t < 24000) ? sine(t, 330.0f) : 0.0f; };
    r.feed(48000, burst, s);                    // record (always listening)
    s.loopOn = true;
    r.feed(48000 * 3, [](int) { return 0.0f; }, s);
    // loop = last 65536 core samples at 64 kHz = 1.024 s; burst plays back each pass
    float on = r.rms(0, 48000 * 3);
    CHECK(on > 0.05f, "loop silent (%g)", on);
    // repeats with the loop period: the energy profile one period apart matches
    const int P = (int)std::lround(65536.0 / 64000.0 * FS);
    float a = r.rms(10000, 20000), b = r.rms(10000 + P, 20000 + P);
    CHECK(std::fabs(a - b) < 0.02f, "loop period: %g vs %g", a, b);
    CHECK(r.finite(), "loop NaN");

    // half the clock -> the same loop plays at half speed (the 330 Hz tone drops an octave)
    s.clock = 112;   // 48k? no: 110-121 = 48k
    Settings s2 = s; s2.clock = 100;   // 32k: half of 64k
    r.feed(48000 * 2, [](int) { return 0.0f; }, s2);
    // count zero crossings in a window that is inside the burst
    int zc = 0, n = 0;
    for (int c = 0; c + 4800 <= (int)r.L.size(); c += 4800)
    {
        if (r.rms(c, c + 4800) < 0.1f) continue;   // only chunks inside the burst
        n += 4800;
        for (int i = c + 1; i < c + 4800; ++i) if ((r.L[i - 1] < 0) != (r.L[i] < 0)) ++zc;
    }
    const float hz = n > 0 ? 0.5f * zc * FS / n : 0;
    CHECK(hz > 140 && hz < 190, "half clock: tone %g Hz, expected ~165", hz);

    // FULL vs HALF buffer
    Settings h; h.fullBuffer = false; Engine e; e.prepare(FS); e.set(h);
    CHECK(e.bufLen() == kLoopHalf, "half buffer");
}

static void testDelayTiming()
{
    // delay mode, an impulse; echo arrives at TIME's delay (in core samples) / clock
    Settings s; s.wetOn = true; s.wetMode = kDelay; s.mix = 127; s.time = 64; s.modW = 0; s.clock = 127;
    Run r(s);
    r.feed(48000, [](int t) { return t == 1000 ? 1.0f : 0.0f; }, s);
    int peakAt = 0; float pk = 0;
    for (int i = 1100; i < 48000; ++i) if (std::fabs(r.L[i]) > pk) { pk = std::fabs(r.L[i]); peakAt = i; }
    const float expect = 256.0f * std::pow((float)(kWetMax - 8) / 256.0f, 64.0f / 127.0f) / 64000.0f * FS;
    CHECK(std::fabs((peakAt - 1000) - expect) < 6.0f && pk > 0.3f, "echo at %d (expected %.0f), peak %g", peakAt - 1000, expect, pk);
    // max feedback is stable: after 10 s still there, never growing
    s.modW = 127; s.time = 20;
    Run r2(s);
    r2.feed(48000 * 10, [](int t) { return t < 2000 ? sine(t) : 0.0f; }, s);
    const float early = r2.rms(48000, 96000), late = r2.rms(48000 * 9, 48000 * 10);
    CHECK(late > 0.3f * early && late < 1.2f * early && r2.finite(), "max feedback early %g late %g", early, late);
}

static void testFreeze()
{
    for (int mode = 0; mode < 3; ++mode)
    {
        Settings s; s.wetOn = true; s.wetMode = mode; s.mix = 127; s.time = 70; s.modW = mode == kSlip ? 64 : 90;
        Run r(s);
        r.feed(48000, [](int t) { return sine(t, 220.0f); }, s);
        s.freeze = true;
        r.feed(48000 * 4, [](int) { return 0.0f; }, s);
        const float held = r.rms(48000 * 3, 48000 * 4);
        CHECK(held > 0.01f && r.finite() && r.peak() <= 1.0f, "freeze mode %d: rms %g peak %g", mode, held, r.peak());
    }
}

static void testAllModesSafe()
{
    // every wet/loop mode, routing, spread, classic, clock extremes: finite and bounded, and nothing when silent
    int combos = 0;
    for (int wm = 0; wm < 3; ++wm)
        for (int lm = 0; lm < 3; ++lm)
            for (int rt = 0; rt < 3; ++rt)
                for (int flags = 0; flags < 4; ++flags)
                {
                    Settings s; s.wetOn = true; s.loopOn = false; s.wetMode = wm; s.loopMode = lm; s.routing = rt;
                    s.spread = flags & 1; s.classic = (flags & 2) != 0; s.mix = 100; s.time = 127; s.modW = 127; s.clock = 0;
                    s.modL = 30; s.length = 20; s.overdub = false;
                    Run r(s);
                    r.feed(24000, [](int t) { return sine(t, 1000.0f, 0.9f); }, s);
                    s.loopOn = true; s.overdub = true; s.clock = 127;
                    r.feed(24000, [](int t) { return sine(t, 3000.0f, 0.9f); }, s);
                    CHECK(r.finite() && r.peak() <= 1.9f, "combo wm%d lm%d rt%d f%d peak %g", wm, lm, rt, flags, r.peak());
                    ++combos;
                }
    std::printf("  %d mode combinations finite and bounded\n", combos);
    // all off, silence in -> silence out
    Settings s; Run r(s);
    r.feed(9600, [](int) { return 0.0f; }, s);
    CHECK(r.peak() == 0.0f, "silence leaks %g", r.peak());
}

static void testTrails()
{
    Settings s; s.wetOn = true; s.wetMode = kReverb; s.time = 100; s.modW = 120; s.mix = 127; s.trails = true;
    Run r(s);
    r.feed(24000, [](int t) { return sine(t); }, s);
    s.wetOn = false;
    r.feed(24000, [](int) { return 0.0f; }, s);
    CHECK(r.rms(4800, 9600) > 0.01f, "trails cut");
    s.trails = false; s.wetOn = true;
    Run r2(s);
    r2.feed(24000, [](int t) { return sine(t); }, s);
    s.wetOn = false;
    r2.feed(24000, [](int) { return 0.0f; }, s);
    CHECK(r2.rms(4800, 24000) < 1e-3f, "no trails, but %g remains", r2.rms(4800, 24000));
}

static void testRamper()
{
    Ramper rp; rp.reset();
    float lo = 1, hi = 0;
    for (int i = 0; i < 2000; ++i) { const float w = rp.advance(0.001, 127, 0, true, true); lo = std::min(lo, w); hi = std::max(hi, w); }
    CHECK(lo < 0.05f && hi > 0.95f, "bounce range %g..%g", lo, hi);
    CHECK(Ramper::apply(100, 0.0f, false) == 0.0f && Ramper::apply(100, 1.0f, false) == 100.0f, "sweep bottom");
    CHECK(Ramper::apply(40, 0.0f, true) == 127.0f && Ramper::apply(40, 1.0f, true) == 40.0f, "sweep top");
    rp.trigger();
    const float w0 = rp.advance(0.001, 64, 0, false, true);
    for (int i = 0; i < 100000; ++i) rp.advance(0.001, 64, 0, false, true);
    CHECK(w0 < 0.1f && rp.advance(0.001, 64, 0, false, true) == 1.0f, "ramp one-shot");
}

static void testCpu()
{
#ifdef MOOD_ASAN
    return;   // timing is meaningless under the sanitizers
#endif
    Settings s; s.wetOn = true; s.loopOn = false; s.wetMode = kReverb; s.mix = 64; s.time = 127; s.modW = 127; s.clock = 127;
    s.spread = true; s.loopMode = kStretch; s.modL = 100; s.length = 64;
    Engine e; e.prepare(FS); e.set(s);
    std::vector<float> a(B), b(B);
    for (int i = 0; i < 48000; i += B) { for (int k = 0; k < B; ++k) a[k] = b[k] = sine(i + k); e.set(s); e.process(a.data(), b.data(), a.data(), b.data(), B); }
    s.loopOn = true;
    const int blocks = 3000;
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < blocks; ++i) { for (int k = 0; k < B; ++k) a[k] = b[k] = sine(i * B + k); e.set(s); e.process(a.data(), b.data(), a.data(), b.data(), B); }
    const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const double load = sec / (blocks * B / (double)FS) * 100.0;
    std::printf("  worst case (64k clock, reverb + spread + stretch looper): %.2f %% of one x86 core\n", load);
    CHECK(load < 6.0, "too slow: %.2f %%", load);   // the MPC is ~10-40x slower than a laptop
}

// BENT page (0.2.0): with Bend down every bend knob is ignored (bit-identical to stock); with it up, all of them at
// once stay finite and bounded in every mode, and each one changes the sound.
static void testBend()
{
    Settings s; s.wetOn = true; s.loopOn = false; s.wetMode = kDelay; s.mix = 64; s.time = 70; s.modW = 80; s.clock = 100;
    Settings b = s; b.bXtal = 90; b.bFinger = 100; b.bRot = 127; b.bAddr = 127; b.bStarve = 127; b.bCross = 127; b.bPins = 2;
    Run r0(s), r1(b);
    r0.feed(48000, [](int t) { return sine(t, 220.0f); }, s);
    r1.feed(48000, [](int t) { return sine(t, 220.0f); }, b);
    bool same = true;
    for (size_t i = 0; i < r0.L.size(); ++i) if (r0.L[i] != r1.L[i] || r0.R[i] != r1.R[i]) { same = false; break; }
    CHECK(same, "bend knobs change the sound while Bend is down");
    for (int wm = 0; wm < 3; ++wm)
        for (int lm = 0; lm < 3; ++lm)
            for (int pins = 0; pins < 3; ++pins)
            {
                Settings x = b; x.bend = true; x.wetMode = wm; x.loopMode = lm; x.bPins = pins; x.clock = (float)(pins * 60);
                Run r(x);
                r.feed(100000, [](int t) { return sine(t, 110.0f, 0.8f); }, x);
                x.loopOn = true; x.overdub = pins == 1;
                r.feed(48000, [](int t) { return sine(t, 330.0f, 0.8f); }, x);
                CHECK(r.finite() && r.peak() < 4.0f, "bent wm %d lm %d pins %d: finite %d peak %.2f", wm, lm, pins, r.finite(), r.peak());
            }
    float Settings::*const knobs[6] = { &Settings::bXtal, &Settings::bFinger, &Settings::bRot, &Settings::bAddr, &Settings::bStarve, &Settings::bCross };
    const char* names[6] = { "xtal", "finger", "rot", "addr", "starve", "cross" };
    Settings base = s; base.loopOn = false; base.bend = true;
    Run ref(base);
    ref.feed(100000, [](int t) { return sine(t, 220.0f); }, base);
    base.loopOn = true;
    ref.feed(48000, [](int t) { return sine(t, 220.0f); }, base);
    for (int k = 0; k < 6; ++k)
    {
        Settings x = s; x.loopOn = false; x.bend = true; x.*knobs[k] = 127;
        Run r(x);
        r.feed(100000, [](int t) { return sine(t, 220.0f); }, x);
        x.loopOn = true;
        r.feed(48000, [](int t) { return sine(t, 220.0f); }, x);
        double d = 0;
        for (size_t i = 0; i < r.L.size(); ++i) d += std::fabs(r.L[i] - ref.L[i]);
        CHECK(d / r.L.size() > 1e-4 && r.finite(), "%s does nothing (mean diff %.6f)", names[k], d / r.L.size());
    }
}

int main()
{
    testTables();
    testBypass();
    testLooper();
    testDelayTiming();
    testFreeze();
    testAllModesSafe();
    testTrails();
    testRamper();
    testBend();
    testCpu();
    if (fails) { std::printf("dsp_test: %d FAILED\n", fails); return 1; }
    std::printf("dsp_test: all passed\n");
    return 0;
}
