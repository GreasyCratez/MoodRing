// End-to-end check of the REAL plugin library, driven through the VST2 interface the way a host drives it:
//   * parameter layout and value texts (the pedal's own values: clock steps, tape speeds, ...),
//   * CCs out on the MOOD MKII's numbers and channel (for hosts that pass plugin MIDI on), and CCs in,
//   * the preset toggle: Save Left, change things, flip to Left (recall), back to Live (restore), saved in the chunk,
//   * momentary buttons (Save, Tap) reset by the plugin, and the LEDs, all announced to the host from the worker
//     thread, never from the audio thread.
//   g++ -std=c++17 -O2 -I<sdk>/framework -Icommon tests/plugin_e2e.cpp -ldl -lpthread -o plugin_e2e && ./plugin_e2e <moodring.so>
#include "mpc_vst2_abi.h"
#include "mood_params.h"
#include <dlfcn.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace moodp;

static std::atomic<int> automates[kNumParams];
static std::atomic<int> automatesOnAudioThread{ 0 };
static std::thread::id audioThread;
static std::mutex midiMutex;
static std::vector<std::vector<int>> midiOut;   // {status, cc, value}

static VstIntPtr host(AEffect*, VstInt32 op, VstInt32 index, VstIntPtr, void* ptr, float)
{
    if (op == audioMasterAutomate && index >= 0 && index < kNumParams)
    {
        ++automates[index];
        if (std::this_thread::get_id() == audioThread) ++automatesOnAudioThread;
    }
    if (op == audioMasterProcessEvents && ptr)
    {
        const VstEvents* ev = (const VstEvents*)ptr;
        std::lock_guard<std::mutex> lk(midiMutex);
        for (int i = 0; i < ev->numEvents; ++i)
        {
            const VstMidiEvent* m = (const VstMidiEvent*)ev->events[i];
            midiOut.push_back({ (unsigned char)m->midiData[0], (unsigned char)m->midiData[1], (unsigned char)m->midiData[2] });
        }
    }
    return op == 1 ? 2400 : 0;
}

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { ++fails; std::printf("FAIL line %d: ", __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)
static void settle(int ms = 250) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

static AEffect* e = nullptr;
static std::vector<float> bufL(128), bufR(128);
static void block(int n = 1)
{
    for (int b = 0; b < n; ++b)
    {
        for (int i = 0; i < 128; ++i) { bufL[i] = 0.2f * std::sin(0.05f * i); bufR[i] = bufL[i]; }
        float* io[2] = { bufL.data(), bufR.data() };
        e->processReplacing(e, io, io, 128);
    }
}
static std::string display(int i) { char buf[256] = {}; e->dispatcher(e, effGetParamDisplay, i, 0, buf, 0); return buf; }
static std::string pname(int i) { char buf[256] = {}; e->dispatcher(e, effGetParamName, i, 0, buf, 0); return buf; }
static void setp(int i, float norm) { e->setParameter(e, i, norm); }
static float getp(int i) { return e->getParameter(e, i); }
static float knob(float cc) { return cc / 127.0f; }
static bool sawCC(int ch, int cc, int value)
{
    std::lock_guard<std::mutex> lk(midiMutex);
    for (auto& m : midiOut) if (m[0] == (0xB0 | ch) && m[1] == cc && m[2] == value) return true;
    return false;
}
static void clearMidi() { std::lock_guard<std::mutex> lk(midiMutex); midiOut.clear(); }

int main(int argc, char** argv)
{
    if (argc < 2) { std::printf("usage: plugin_e2e <moodring.so>\n"); return 2; }
    audioThread = std::this_thread::get_id();
    void* h = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!h) { std::printf("dlopen: %s\n", dlerror()); return 2; }
    e = ((AEffect * (*)(audioMasterCallback)) dlsym(h, "VSTPluginMain"))(host);
    e->dispatcher(e, effOpen, 0, 0, nullptr, 0);
    e->dispatcher(e, effSetSampleRate, 0, 0, nullptr, 44100.0f);
    e->dispatcher(e, effSetBlockSize, 0, 128, nullptr, 0);
    e->dispatcher(e, effMainsChanged, 0, 1, nullptr, 0);
    e->dispatcher(e, effStartProcess, 0, 0, nullptr, 0);

    // --- layout ---
    CHECK(e->numParams == kNumParams, "numParams %d", e->numParams);
    CHECK(pname(kTime) == "Time" && pname(kLoopOn) == "Loop On" && pname(kDipSmooth) == "Smooth" && pname(kLoopLed) == "Loop LED",
          "layout moved: %s %s %s", pname(kTime).c_str(), pname(kLoopOn).c_str(), pname(kDipSmooth).c_str());
    CHECK(e->dispatcher(e, effCanBeAutomated, kTime, 0, nullptr, 0) == 1, "Time must be automatable");
    CHECK(e->dispatcher(e, effCanBeAutomated, kLoopLed, 0, nullptr, 0) == 0, "LEDs must not be automatable");
    block(4);

    // --- value texts follow the pedal ---
    setp(kClock, knob(60)); CHECK(display(kClock) == "12k", "clock 60 -> %s", display(kClock).c_str());
    setp(kClock, knob(127)); CHECK(display(kClock) == "64k", "clock 127 -> %s", display(kClock).c_str());
    setp(kModL, knob(30)); CHECK(display(kModL) == "1x Rev", "tape modify 30 -> %s", display(kModL).c_str());
    setp(kLoopMode, 1.0f); setp(kModL, knob(70)); CHECK(display(kModL) == "Stalled", "stretch modify 70 -> %s", display(kModL).c_str());
    setp(kLoopMode, 0.5f); setp(kModL, knob(91));
    setp(kWetMode, 1.0f); setp(kModW, knob(127)); CHECK(display(kModW) == "Fwd +12", "slip modify max -> %s", display(kModW).c_str());
    setp(kWetMode, 0.0f); setp(kModW, knob(80));
    CHECK(display(kBalance) == "Even" && display(kFade) == "Infinite" && display(kDirect) == "None", "hidden defaults %s %s %s",
          display(kBalance).c_str(), display(kFade).c_str(), display(kDirect).c_str());

    // --- CCs out: real changes only, on channel 2 by default, with the pedal's encodings ---
    block(2);
    clearMidi();
    setp(kTime, knob(100)); block();
    CHECK(sawCC(1, 14, 100), "TIME 100 not sent as CC14 on ch 2");
    setp(kWetMode, 1.0f); block();
    CHECK(sawCC(1, 21, 127), "wet mode Slip not sent as CC21 > 2");
    setp(kWetMode, 0.5f); block();
    CHECK(sawCC(1, 21, 2), "wet mode Delay not sent as CC21 = 2");
    setp(kWetOn, 1.0f); block();
    CHECK(sawCC(1, 103, 127), "wet footswitch not sent as CC103");
    setp(kDipSmooth, 1.0f); block();
    CHECK(sawCC(1, 78, 127), "SMOOTH dip not sent as CC78");
    setp(kDivWet, 3.0f / 7.0f); block();
    CHECK(sawCC(1, 53, 3), "clock division 1/8 not sent as CC53 = 3");
    setp(kMidiCh, (5.0f - 1.0f) / 15.0f); clearMidi();
    setp(kMix, knob(90)); block();
    CHECK(sawCC(4, 15, 90), "MIX not sent on the new channel 5");
    setp(kMidiCh, (2.0f - 1.0f) / 15.0f); setp(kDipSmooth, 0.0f); setp(kWetMode, 0.0f); block();

    // --- CCs in (same map) ---
    {
        VstMidiEvent ev[3] = {};
        const int msgs[3][3] = { { 0xB1, 18, 5 }, { 0xB1, 23, 3 }, { 0xB1, 106, 1 } };   // CLOCK 3k, loop STRETCH, OVERDUB on
        VstEvent* ptrs[3];
        for (int i = 0; i < 3; ++i)
        {
            ev[i].type = kVstMidiType; ev[i].byteSize = sizeof(VstMidiEvent);
            ev[i].midiData[0] = (char)msgs[i][0]; ev[i].midiData[1] = (char)msgs[i][1]; ev[i].midiData[2] = (char)msgs[i][2];
            ptrs[i] = (VstEvent*)&ev[i];
        }
        std::vector<char> store(sizeof(VstEvents) + 3 * sizeof(VstEvent*));
        VstEvents* evs = (VstEvents*)store.data();
        evs->numEvents = 3; evs->reserved = 0;
        std::memcpy(evs->events, ptrs, sizeof ptrs);
        for (auto& a : automates) a.store(0);
        e->dispatcher(e, effProcessEvents, 0, 0, evs, 0);
        block();
        settle();
        CHECK(display(kClock) == "3k", "CC18=5 -> clock %s", display(kClock).c_str());
        CHECK(display(kLoopMode) == "Stretch", "CC23=3 -> loop mode %s", display(kLoopMode).c_str());
        CHECK(getp(kOverdub) > 0.5f, "CC106=1 -> overdub off");
        CHECK(automates[kClock].load() >= 1 && automates[kLoopMode].load() >= 1, "received CCs not announced to the screen");
        setp(kOverdub, 0.0f); setp(kLoopMode, 0.5f); setp(kClock, 1.0f);
    }

    // --- preset toggle: save to Left, change, recall Left, back to Live ---
    setp(kTime, knob(20)); setp(kTone, knob(90)); setp(kDipClassic, 1.0f); block();
    setp(kSaveL, 1.0f); block(); settle();
    CHECK(getp(kSaveL) < 0.5f, "Save Left was not released");
    setp(kTime, knob(110)); setp(kTone, knob(5)); setp(kDipClassic, 0.0f); setp(kWetOn, 1.0f); block();
    setp(kPreset, 0.0f); block(); settle();   // Left
    CHECK(std::lround(getp(kTime) * 127) == 20 && std::lround(getp(kTone) * 127) == 90 && getp(kDipClassic) > 0.5f,
          "recall Left: time %ld tone %ld classic %g", std::lround(getp(kTime) * 127), std::lround(getp(kTone) * 127), getp(kDipClassic));
    CHECK(getp(kWetOn) > 0.5f, "a preset must not switch the footswitch states");
    setp(kPreset, 0.5f); block(); settle();   // Live
    CHECK(std::lround(getp(kTime) * 127) == 110 && std::lround(getp(kTone) * 127) == 5 && getp(kDipClassic) < 0.5f,
          "back to Live: time %ld tone %ld", std::lround(getp(kTime) * 127), std::lround(getp(kTone) * 127));
    setp(kPreset, 1.0f); block(); settle();   // Right: empty slot, nothing changes
    CHECK(std::lround(getp(kTime) * 127) == 110, "empty Right slot changed the settings");
    setp(kPreset, 0.5f); block(); settle();

    // slots survive the chunk
    {
        void* data = nullptr;
        const VstIntPtr n = e->dispatcher(e, effGetChunk, 0, 0, &data, 0);
        std::vector<char> chunk((char*)data, (char*)data + n);
        AEffect* e2 = ((AEffect * (*)(audioMasterCallback)) dlsym(h, "VSTPluginMain"))(host);
        e2->dispatcher(e2, effOpen, 0, 0, nullptr, 0);
        e2->dispatcher(e2, effSetSampleRate, 0, 0, nullptr, 44100.0f);
        e2->dispatcher(e2, effSetBlockSize, 0, 128, nullptr, 0);
        e2->dispatcher(e2, effMainsChanged, 0, 1, nullptr, 0);
        CHECK(e2->dispatcher(e2, effSetChunk, 0, (VstIntPtr)chunk.size(), chunk.data(), 0) == 1, "chunk not accepted");
        settle();
        e2->setParameter(e2, kPreset, 0.0f);
        float* io[2] = { bufL.data(), bufR.data() };
        e2->processReplacing(e2, io, io, 128);
        settle();
        CHECK(std::lround(e2->getParameter(e2, kTime) * 127) == 20, "Left slot lost in the chunk (time %ld)", std::lround(e2->getParameter(e2, kTime) * 127));
        e2->dispatcher(e2, effMainsChanged, 0, 0, nullptr, 0);
        e2->dispatcher(e2, effClose, 0, 0, nullptr, 0);
    }

    // --- tap tempo button releases itself; LEDs follow the footswitches ---
    setp(kTap, 1.0f); block(); settle();
    CHECK(getp(kTap) < 0.5f, "Tap not released");
    setp(kWetOn, 1.0f); setp(kFreeze, 0.0f); block(); settle();
    CHECK(display(kWetLed) == "On", "wet LED %s", display(kWetLed).c_str());
    setp(kFreeze, 1.0f); block(); settle();
    CHECK(display(kWetLed) == "Freeze", "wet LED with freeze %s", display(kWetLed).c_str());
    setp(kLoopOn, 1.0f); block(); settle();
    CHECK(display(kLoopLed) == "Play", "loop LED %s", display(kLoopLed).c_str());
    setp(kOverdub, 1.0f); block(); settle();
    CHECK(display(kLoopLed) == "Dub", "loop LED overdub %s", display(kLoopLed).c_str());
    CHECK(automates[kLoopLed].load() >= 2, "loop LED changes not announced");
    CHECK(automatesOnAudioThread.load() == 0, "%d announcements came from the audio thread", automatesOnAudioThread.load());

    // audio stays finite through all of it
    bool finite = true;
    for (int b = 0; b < 200; ++b) { block(); for (float v : bufL) finite = finite && std::isfinite(v); }
    CHECK(finite, "non-finite output");

    e->dispatcher(e, effStopProcess, 0, 0, nullptr, 0);
    e->dispatcher(e, effMainsChanged, 0, 0, nullptr, 0);
    e->dispatcher(e, effClose, 0, 0, nullptr, 0);
    if (fails) { std::printf("plugin_e2e: %d FAILED\n", fails); return 1; }
    std::printf("plugin_e2e: all passed (CC out/in on the pedal's map, preset slots, momentary buttons, LEDs, threads)\n");
    return 0;
}
