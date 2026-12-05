// End-to-end check of the REAL plugin library, driven through the VST2 interface the way the MPC drives it.
//
// 0.1.3 is about not crashing the MPC, so most of this checks behaviour around the host:
//   * the plugin never calls the host (no audioMasterAutomate, no MIDI out) and starts no threads of its own,
//   * the preset toggle holds a saved slot without moving any control, a touched control takes over, LIVE releases,
//     and that state survives the project chunk (also the 0.1.0-0.1.2 chunk format),
//   * a loaded project's toggle position does not recall anything by itself,
//   * stress: audio on one thread while another thread suspends/resumes, writes parameters and saves/loads state
//     (the overlaps the MPC host contract allows); output must stay finite.
//   g++ -std=c++17 -O2 -I<sdk>/framework -Isrc tests/plugin_e2e.cpp -ldl -lpthread -o plugin_e2e && ./plugin_e2e <moodring.so>
#include "mpc_vst2_abi.h"
#include "mood_params.h"
#include <dirent.h>
#include <dlfcn.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <thread>
#include <vector>

using namespace moodp;

static std::atomic<int> hostAutomate{ 0 }, hostMidiOut{ 0 };
static VstIntPtr host(AEffect*, VstInt32 op, VstInt32, VstIntPtr, void*, float)
{
    if (op == audioMasterAutomate) ++hostAutomate;
    if (op == audioMasterProcessEvents) ++hostMidiOut;
    return op == 1 ? 2400 : 0;
}

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { ++fails; std::printf("FAIL line %d: ", __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static int threadCount()
{
    int n = 0;
    if (DIR* d = opendir("/proc/self/task")) { while (dirent* e = readdir(d)) if (e->d_name[0] != '.') ++n; closedir(d); }
    return n;
}

struct Inst
{
    AEffect* e = nullptr;
    std::vector<float> L = std::vector<float>(128), R = std::vector<float>(128);
    explicit Inst(void* h)
    {
        e = ((AEffect * (*)(audioMasterCallback)) dlsym(h, "VSTPluginMain"))(host);
        e->dispatcher(e, effOpen, 0, 0, nullptr, 0);
        e->dispatcher(e, effSetSampleRate, 0, 0, nullptr, 44100.0f);
        e->dispatcher(e, effSetBlockSize, 0, 128, nullptr, 0);
        e->dispatcher(e, effMainsChanged, 0, 1, nullptr, 0);
        e->dispatcher(e, effStartProcess, 0, 0, nullptr, 0);
    }
    ~Inst()
    {
        e->dispatcher(e, effStopProcess, 0, 0, nullptr, 0);
        e->dispatcher(e, effMainsChanged, 0, 0, nullptr, 0);
        e->dispatcher(e, effClose, 0, 0, nullptr, 0);
    }
    bool block(int n = 1)
    {
        bool finite = true;
        for (int b = 0; b < n; ++b)
        {
            for (int i = 0; i < 128; ++i) { L[i] = 0.3f * std::sin(0.031f * (float)i); R[i] = L[i]; }
            float* io[2] = { L.data(), R.data() };
            e->processReplacing(e, io, io, 128);
            for (int i = 0; i < 128; ++i) finite = finite && std::isfinite(L[i]) && std::isfinite(R[i]) && std::fabs(L[i]) < 8.0f;
        }
        return finite;
    }
    void set(int i, float norm) { e->setParameter(e, i, norm); }
    float get(int i) { return e->getParameter(e, i); }
    std::vector<char> chunk()
    {
        void* data = nullptr;
        const VstIntPtr n = e->dispatcher(e, effGetChunk, 0, 0, &data, 0);
        return std::vector<char>((char*)data, (char*)data + n);
    }
    bool load(std::vector<char>& c) { return e->dispatcher(e, effSetChunk, 0, (VstIntPtr)c.size(), c.data(), 0) == 1; }
};

// The plugin's extra state (after the framework's parameter list): "MRS2" | n | 2 slots | held[n] | heldV[n].
struct Extra { bool ok = false; bool slotValid[2] = {}; float slot[2][kNumParams] = {}; bool held[kNumParams] = {}; float heldV[kNumParams] = {}; };
static Extra parseExtra(const std::vector<char>& c)
{
    Extra x;
    size_t pos = 0;
    auto u32 = [&](uint32_t& v) { if (pos + 4 > c.size()) return false; std::memcpy(&v, c.data() + pos, 4); pos += 4; return true; };
    uint32_t magic, ver, np;
    if (!u32(magic) || !u32(ver) || !u32(np)) return x;
    for (uint32_t i = 0; i < np; ++i) { if (pos >= c.size()) return x; pos += 1 + (unsigned char)c[pos]; pos += ver >= 2 ? 8 : 4; }
    uint32_t extraLen;
    if (!u32(extraLen) || pos + extraLen > c.size()) return x;
    const char* d = c.data() + pos;
    uint32_t m2, n2;
    std::memcpy(&m2, d, 4); std::memcpy(&n2, d + 4, 4);
    if (m2 != 0x4D525332 || n2 != (uint32_t)kNumParams) return x;
    size_t p = 8;
    for (int k = 0; k < 2; ++k) { x.slotValid[k] = d[p] != 0; p += 1; std::memcpy(x.slot[k], d + p, 4 * kNumParams); p += 4 * kNumParams; }
    for (int i = 0; i < kNumParams; ++i) x.held[i] = d[p + i] != 0;
    p += kNumParams;
    std::memcpy(x.heldV, d + p, 4 * kNumParams);
    x.ok = true;
    return x;
}
static float knob(float v) { return v / 127.0f; }
static long asKnob(float norm) { return std::lround(norm * 127.0f); }

int main(int argc, char** argv)
{
    if (argc < 2) { std::printf("usage: plugin_e2e <moodring.so>\n"); return 2; }
    void* h = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!h) { std::printf("dlopen: %s\n", dlerror()); return 2; }

    const int threadsBefore = threadCount();
    {
        Inst a(h);
        CHECK(a.e->numParams == kNumParams, "numParams %d", a.e->numParams);
        CHECK(threadCount() == threadsBefore, "the plugin started %d thread(s)", threadCount() - threadsBefore);
        CHECK(a.e->dispatcher(a.e, effCanDo, 0, 0, (void*)"receiveVstMidiEvent", 0) != 1, "still asks for MIDI");
        CHECK(a.block(20), "non-finite output");

        // --- preset toggle, the pedal's way ---
        a.set(kTime, knob(20)); a.set(kTone, knob(90)); a.set(kDipClassic, 1.0f); a.block(2);
        a.set(kSaveL, 1.0f - a.get(kSaveL)); a.block(2);                   // one touch of SAVE L
        a.set(kTime, knob(110)); a.set(kTone, knob(5)); a.set(kDipClassic, 0.0f); a.block(2);
        a.set(kPreset, 0.0f); a.block(2);                                  // toggle to L
        Extra x = parseExtra(a.chunk());
        CHECK(x.ok && x.slotValid[0] && !x.slotValid[1], "slots after SAVE L: ok %d L %d R %d", x.ok, x.slotValid[0], x.slotValid[1]);
        CHECK(x.ok && asKnob(x.slot[0][kTime]) == 20 && asKnob(x.slot[0][kTone]) == 90, "slot L holds time %ld tone %ld",
              asKnob(x.slot[0][kTime]), asKnob(x.slot[0][kTone]));
        CHECK(x.ok && x.held[kTime] && asKnob(x.heldV[kTime]) == 20 && x.held[kDipClassic], "recall L does not hold the slot");
        CHECK(asKnob(a.get(kTime)) == 110 && asKnob(a.get(kTone)) == 5, "recall moved the controls (time %ld)", asKnob(a.get(kTime)));
        CHECK(x.ok && !x.held[kWetOn] && !x.held[kPreset], "footswitches / the toggle must not be held");
        a.set(kTone, knob(40)); a.block(2);                                // touching TONE takes it over
        x = parseExtra(a.chunk());
        CHECK(x.ok && !x.held[kTone] && x.held[kTime], "touched TONE still held (%d), or TIME released (%d)", x.held[kTone], x.held[kTime]);

        // the hold survives the project, and the toggle position alone recalls nothing on load
        std::vector<char> saved = a.chunk();
        {
            Inst b(h);
            CHECK(b.load(saved), "chunk not accepted");
            b.block(2);
            Extra y = parseExtra(b.chunk());
            CHECK(y.ok && y.held[kTime] && asKnob(y.heldV[kTime]) == 20 && !y.held[kTone], "hold lost in the chunk");
            CHECK(asKnob(b.get(kTime)) == 110, "loading moved TIME to %ld", asKnob(b.get(kTime)));
            b.set(kPreset, 0.5f); b.block(2);                              // LIVE releases everything
            y = parseExtra(b.chunk());
            bool any = false; for (bool hb : y.held) any = any || hb;
            CHECK(y.ok && !any, "LIVE left values held");
        }
        a.set(kPreset, 1.0f); a.block(2);                                  // R: empty slot, releases L's hold
        x = parseExtra(a.chunk());
        CHECK(x.ok && !x.held[kTime], "empty R slot kept L's hold");
        a.set(kPreset, 0.5f); a.block(2);

        // the 0.1.0-0.1.2 chunk ("MRSL", three slots) still loads its two slots
        {
            std::vector<char> c = a.chunk();
            // rewrite the extra block into the old layout: L, R, live
            size_t pos = 12;
            for (int i = 0; i < kNumParams; ++i) { pos += 1 + (unsigned char)c[pos]; pos += 8; }
            std::vector<char> old(c.begin(), c.begin() + (long)pos);
            std::vector<char> ex;
            auto put = [&](const void* p, size_t n) { ex.insert(ex.end(), (const char*)p, (const char*)p + n); };
            const uint32_t m1 = 0x4D52534C, np = kNumParams;
            put(&m1, 4); put(&np, 4);
            for (int k = 0; k < 3; ++k) { const uint8_t v = k == 1; put(&v, 1); for (int i = 0; i < kNumParams; ++i) { const float f = k == 1 ? knob(33) : 0.0f; put(&f, 4); } }
            const uint32_t len = (uint32_t)ex.size();
            old.insert(old.end(), (const char*)&len, (const char*)&len + 4);
            old.insert(old.end(), ex.begin(), ex.end());
            Inst b(h);
            CHECK(b.load(old), "old chunk not accepted");
            b.block(2);
            Extra y = parseExtra(b.chunk());
            CHECK(y.ok && !y.slotValid[0] && y.slotValid[1] && asKnob(y.slot[1][kTime]) == 33, "old chunk's R slot lost");
        }

        // tap tempo: every touch counts (the parameter just flips), nothing resets it
        a.set(kWetOn, 1.0f); a.set(kWetMode, 0.5f);
        for (int t = 0; t < 4; ++t) { a.set(kTap, 1.0f - a.get(kTap)); a.block(172); }   // ~0.5 s apart
        CHECK(a.block(50), "non-finite after tap tempo");

        // every mode and switch, at both clock ends, with SMOOTH: finite
        bool finite = true;
        for (int m = 0; m < 3; ++m)
            for (int lm = 0; lm < 3; ++lm)
            {
                a.set(kWetMode, m * 0.5f); a.set(kLoopMode, lm * 0.5f); a.set(kLoopOn, 1.0f); a.set(kDipSmooth, 1.0f);
                a.set(kClock, (m + lm) % 2 ? 0.0f : 1.0f); a.set(kDipClock, 1.0f); a.set(kDipBounce, 1.0f); a.set(kRampSpeed, 1.0f);
                finite = a.block(40) && finite;
            }
        CHECK(finite, "non-finite output across modes");
    }

    // --- stress: the overlaps the MPC allows (UI thread vs audio thread) ---
    {
        Inst a(h);
        a.set(kWetOn, 1.0f); a.set(kLoopOn, 1.0f); a.set(kDipSmooth, 1.0f); a.set(kDipClock, 1.0f); a.set(kDipBounce, 1.0f);
        std::atomic<bool> stop{ false }, bad{ false };
        std::thread audio([&] {
            while (!stop.load()) if (!a.block()) bad.store(true);
        });
        std::mt19937 rng(7);
        std::vector<char> c = a.chunk();
        auto t0 = std::chrono::steady_clock::now();
        int ops = 0;
        while (std::chrono::steady_clock::now() - t0 < std::chrono::seconds(4))
        {
            const int op = (int)(rng() % 6);
            if (op == 0) { a.e->dispatcher(a.e, effMainsChanged, 0, 0, nullptr, 0); a.e->dispatcher(a.e, effMainsChanged, 0, 1, nullptr, 0); }
            else if (op == 1) a.e->dispatcher(a.e, effSetSampleRate, 0, 0, nullptr, (rng() % 2) ? 48000.0f : 44100.0f);
            else if (op == 2) c = a.chunk();
            else if (op == 3) a.load(c);
            else if (op == 4) a.set((int)(rng() % kNumParams), (float)(rng() % 1000) / 999.0f);
            else a.set(kPreset, (float)(rng() % 3) * 0.5f);
            ++ops;
        }
        stop.store(true);
        audio.join();
        CHECK(!bad.load(), "non-finite output under the stress test");
        std::printf("  stress: %d UI-thread operations against a running audio thread, output finite\n", ops);
    }

    CHECK(hostAutomate.load() == 0, "the plugin called audioMasterAutomate %d times", hostAutomate.load());
    CHECK(hostMidiOut.load() == 0, "the plugin sent MIDI %d times", hostMidiOut.load());
    if (fails) { std::printf("plugin_e2e: %d FAILED\n", fails); return 1; }
    std::printf("plugin_e2e: all passed (no host calls, no threads, pedal-style preset hold, stress)\n");
    return 0;
}
