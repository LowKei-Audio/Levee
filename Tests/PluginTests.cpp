// Levee plugin-layer tests: the real processor and editor, no host.
// Covers parameters and bindings, text round trips, buses, latency (reported to
// the host and constant), transparency below the ceiling at awkward block sizes and
// in mono, limiting through the processor, host bypass, monitoring (Match,
// Overflow, Downstream preview) and its removal from offline renders, Fill end to
// end (listen, analyse, Push set as one gesture, the result on target, Undo, too
// short, cancel), targets setting their ceiling, state and preset round trips, every
// factory preset (contained, never moves Push), Lock Output, seamless preset changes,
// A/B compare, MIDI learn, the standalone audition player, 1.2's Stereo / Riverbed
// parameters and their upgrade path from 1.1, the Spotify Loud preview, the reference
// track (load, level match, crossfade, never in a bounce, remembered with the
// session), and the editor: both layouts, both themes, resize and real mouse
// gestures on the River.
//
// Run: LeveePluginTests                    -> exits non-zero on any failure.
//      LV_SNAPSHOT_DIR=/path LeveePluginTests -> also writes editor screenshots there.

#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "DSP/Downstream.h"
#include "Params/ParameterIDs.h"
#include "Params/ParameterLayout.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>

namespace
{
int failures = 0, checks = 0;

inline void reportFailure (const char* file, int line)
{
    if (std::getenv ("GITHUB_ACTIONS") != nullptr) std::printf ("::error file=%s,line=%d::", file, line);
    else                                           std::printf ("  FAIL (%s:%d): ", file, line);
}

#define CHECK(cond, ...)                                                                        \
    do {                                                                                        \
        ++checks;                                                                               \
        if (! (cond)) { ++failures; reportFailure (__FILE__, __LINE__); std::printf (__VA_ARGS__); \
                        std::printf ("\n"); }                                                   \
    } while (0)

void section (const char* name) { std::printf ("%s\n", name); }

namespace P = lv::pid;
constexpr double kPi = juce::MathConstants<double>::pi;

float plain (LeveeProcessor& p, const juce::String& id) { return p.getState().getRawParameterValue (id)->load(); }

void setPlain (LeveeProcessor& p, const juce::String& id, float v)
{
    auto* rp = p.getState().getParameter (id);
    rp->setValueNotifyingHost (rp->convertTo0to1 (v));
}

juce::AudioProcessor::BusesLayout layout (juce::AudioChannelSet in, juce::AudioChannelSet out)
{
    juce::AudioProcessor::BusesLayout l;
    l.inputBuses.add (in);
    l.outputBuses.add (out);
    return l;
}

std::unique_ptr<LeveeProcessor> prepared (double sr = 48000.0, int block = 512)
{
    auto p = std::make_unique<LeveeProcessor>();
    p->setPlayConfigDetails (2, 2, sr, block);
    p->prepareToPlay (sr, block);
    return p;
}

void pumpMessages (int ms = 50)
{
    juce::MessageManager::getInstance()->runDispatchLoopUntil (ms);
}

/** Music-like material: kick, snare, hats, bass, pad (deterministic). */
struct Music
{
    double sr = 48000.0;
    float level = 0.3f;
    int64_t t = 0;
    uint32_t seed = 99u;
    float kickEnv = 0, snareEnv = 0, hatEnv = 0, kickPhase = 0;

    float noise() { seed = seed * 1664525u + 1013904223u; return (float) ((seed >> 8) & 0xFFFFFF) / 8388608.0f - 1.0f; }

    void fill (juce::AudioBuffer<float>& b)
    {
        const int beat = (int) (sr * 60.0 / 92.0);
        for (int i = 0; i < b.getNumSamples(); ++i, ++t)
        {
            const int k = (int) (t % beat);
            const int bar = (int) ((t / beat) % 4);
            if (k == 0) { kickEnv = 1.0f; kickPhase = 0.0f; }
            if (k == 0 && (bar == 1 || bar == 3)) snareEnv = 1.0f;
            if (k % (beat / 2) == 0) hatEnv = 0.6f;
            kickEnv *= 0.9995f; snareEnv *= 0.999f; hatEnv *= 0.997f;
            kickPhase += (float) (2.0 * kPi * (45.0 + 120.0 * kickEnv * kickEnv) / sr);
            const float pad = 0.08f * (float) (std::sin (2.0 * kPi * 220.0 * t / sr) + std::sin (2.0 * kPi * 330.0 * t / sr));
            const float m = level * (0.9f * kickEnv * std::sin (kickPhase) + 0.5f * snareEnv * noise() + 0.12f * hatEnv * noise()
                                     + 0.25f * (float) std::sin (2.0 * kPi * 55.0 * t / sr) + pad);
            for (int c = 0; c < b.getNumChannels(); ++c) b.setSample (c, i, m * (c == 0 ? 1.0f : 0.95f));
        }
    }
};

/** Plays `seconds` of music through `p`; returns the output peak. */
float play (LeveeProcessor& p, Music& m, double seconds, int block = 512)
{
    float peak = 0.0f;
    juce::MidiBuffer midi;
    const int total = (int) (seconds * m.sr);
    for (int pos = 0; pos < total; pos += block)
    {
        juce::AudioBuffer<float> buf (2, std::min (block, total - pos));
        m.fill (buf);
        p.processBlock (buf, midi);
        peak = std::max (peak, buf.getMagnitude (0, buf.getNumSamples()));
        peak = std::max (peak, buf.getMagnitude (1, 0, buf.getNumSamples()));
    }
    return peak;
}

void fillSine (juce::AudioBuffer<float>& b, int channels, int t0, double sr, float amp = 0.4f)
{
    for (int c = 0; c < channels; ++c)
        for (int i = 0; i < b.getNumSamples(); ++i)
            b.setSample (c, i, amp * (float) std::sin (2.0 * kPi * (220.0 + 110.0 * c) * (t0 + i) / sr));
}

/** Streams a sine through the processor in blocks of `block`; returns the worst error vs. the delayed input. */
float nullTest (LeveeProcessor& p, int channels, int block, double sr, int totalSamples = 48000)
{
    const int L = p.getLatencySamples();
    std::vector<std::vector<float>> in ((size_t) channels), out ((size_t) channels);
    juce::MidiBuffer midi;
    for (int pos = 0; pos < totalSamples; pos += block)
    {
        const int n = std::min (block, totalSamples - pos);
        juce::AudioBuffer<float> buf (channels, n);
        fillSine (buf, channels, pos, sr);
        for (int c = 0; c < channels; ++c)
            in[(size_t) c].insert (in[(size_t) c].end(), buf.getReadPointer (c), buf.getReadPointer (c) + n);
        p.processBlock (buf, midi);
        for (int c = 0; c < channels; ++c)
            out[(size_t) c].insert (out[(size_t) c].end(), buf.getReadPointer (c), buf.getReadPointer (c) + n);
    }
    float err = 0.0f;
    for (int c = 0; c < channels; ++c)
        for (size_t i = (size_t) L + 2400; i < out[(size_t) c].size(); ++i)
            err = std::max (err, std::abs (out[(size_t) c][i] - in[(size_t) c][i - (size_t) L]));
    return err;
}

// --- Tests -------------------------------------------------------------------------------------
void testParameters()
{
    section ("Parameters and bindings");
    auto p = prepared();
    const auto& params = p->getParameters();
    CHECK (p->getNumBindings() == params.size(), "every parameter is bound to the engine (%d of %d)", p->getNumBindings(), params.size());
    CHECK (params.size() == 21, "21 parameters: 18 from 1.1, Stereo, Riverbed, Riverbed Freq (%d)", params.size());
    CHECK (plain (*p, P::link) == 100.0f && plain (*p, P::releaseLink) == 100.0f, "a new instance: both stereo links at 100%%");
    CHECK (p->getState().getParameter (P::link)->getName (64) == "Transient Link", "Stereo Link is now named Transient Link (same ID)");
    auto* style = dynamic_cast<juce::AudioParameterChoice*> (p->getState().getParameter (P::style));
    CHECK (style != nullptr && style->choices.size() == 7 && style->choices[5] == "Smooth" && style->choices[6] == "Edge",
           "seven styles, Smooth and Edge appended");
    for (auto* prm : params)
    {
        auto* withId = dynamic_cast<juce::RangedAudioParameter*> (prm);
        CHECK (withId != nullptr, "parameter has an ID");
        if (withId == nullptr) continue;
        CHECK (withId->getParameterID().isNotEmpty() && withId->getName (64).isNotEmpty(), "named and identified");
        CHECK (std::isfinite (withId->getDefaultValue()), "%s default is finite", withId->getParameterID().toRawUTF8());
    }
    CHECK (plain (*p, P::ceiling) == -1.0f && plain (*p, P::push) == 0.0f && plain (*p, P::truePeak) == 1.0f,
           "defaults: Push 0, Ceiling -1, True Peak on");
    CHECK (std::abs (p->targetLufs() + 14.0f) < 1.0e-4f, "default target is Streaming -14 LUFS");
}

void testTextRoundTrip()
{
    section ("Parameter text round trip");
    auto p = prepared();
    for (auto* prm : p->getParameters())
    {
        auto* rp = dynamic_cast<juce::RangedAudioParameter*> (prm);
        if (rp == nullptr || dynamic_cast<juce::AudioParameterFloat*> (rp) == nullptr) continue;
        for (float v : { 0.0f, 0.37f, 1.0f })
        {
            const auto text = rp->getText (v, 64);
            const float back = rp->getValueForText (text);
            CHECK (std::abs (rp->convertFrom0to1 (back) - rp->convertFrom0to1 (v)) <= 0.02f * (rp->getNormalisableRange().end - rp->getNormalisableRange().start) + 0.011f,
                   "%s: '%s' parses back", rp->getParameterID().toRawUTF8(), text.toRawUTF8());
        }
    }
}

void testBuses()
{
    section ("Buses");
    LeveeProcessor p;
    const auto st = juce::AudioChannelSet::stereo(), mono = juce::AudioChannelSet::mono();
    CHECK (p.checkBusesLayoutSupported (layout (st, st)), "stereo");
    CHECK (p.checkBusesLayoutSupported (layout (mono, mono)), "mono");
    CHECK (! p.checkBusesLayoutSupported (layout (mono, st)), "mono -> stereo refused");
    CHECK (! p.checkBusesLayoutSupported (layout (juce::AudioChannelSet::create5point1(), juce::AudioChannelSet::create5point1())), "5.1 refused");
}

void testLatencyAndProcessing()
{
    section ("Latency, transparency, limiting");
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        auto p = prepared (sr);
        CHECK (p->getLatencySamples() == p->getEngine().getLatencySamples() && p->getLatencySamples() > 0,
               "%.0f Hz: latency %d reported to the host", sr, p->getLatencySamples());
        const int before = p->getLatencySamples();
        setPlain (*p, P::attack, 5.0f);
        setPlain (*p, P::spillway, 50.0f);
        setPlain (*p, P::quality, 2.0f);
        p->prepareToPlay (sr, 512);
        CHECK (p->getLatencySamples() == before, "%.0f Hz: latency is the same with other settings", sr);
    }

    // Below the ceiling, Levee is a pure delay (Push 0, Spillway off), at any block size.
    for (int block : { 1, 7, 64, 513, 4096 })
    {
        auto p = prepared (48000.0, 512);
        const float err = nullTest (*p, 2, block, 48000.0);
        CHECK (err < 1.0e-6f, "block %d: transparent below the ceiling (err %.2e)", block, err);
    }
    {
        auto p = std::make_unique<LeveeProcessor>();
        p->setBusesLayout (layout (juce::AudioChannelSet::mono(), juce::AudioChannelSet::mono()));
        p->setPlayConfigDetails (1, 1, 48000.0, 256);
        p->prepareToPlay (48000.0, 256);
        CHECK (nullTest (*p, 1, 256, 48000.0) < 1.0e-6f, "mono: transparent");
        CHECK (nullTest (*p, 1, 1024, 48000.0) < 1.0e-6f, "mono: a block larger than announced is handled");
    }

    // Limiting through the processor.
    {
        auto p = prepared();
        setPlain (*p, P::push, 10.0f);
        setPlain (*p, P::spillway, 40.0f);
        Music m;
        m.level = 0.6f;
        const float peak = play (*p, m, 6.0);
        CHECK (peak <= juce::Decibels::decibelsToGain (-1.0f) * 1.00001f && peak > 0.8f, "pushed 10 dB: peak %.4f under the -1 dB ceiling", peak);
    }
}

void testHostBypass()
{
    section ("Host bypass through the parameter");
    auto p = prepared();
    CHECK (p->getBypassParameter() == p->getState().getParameter (P::bypass), "bypass parameter exposed to the host");
    setPlain (*p, P::push, 12.0f);
    setPlain (*p, P::bypass, 1.0f);
    juce::AudioBuffer<float> warm (2, 24000);
    warm.clear();
    juce::MidiBuffer midi;
    p->processBlock (warm, midi);   // let the 10 ms bypass fade settle completely (~160 ms)
    const float err = nullTest (*p, 2, 512, 48000.0);
    CHECK (err == 0.0f, "bypassed: the input, delayed (latency kept), bit for bit (err %.2e)", err);
}

void testMonitoring()
{
    section ("Monitoring: Match, Overflow, Downstream, never in a bounce");
    auto p = prepared();
    setPlain (*p, P::push, 8.0f);
    Music m;
    play (*p, m, 5.0);
    p->setMatch (true);
    p->tickForTests();
    const auto& v = p->getVisualState();
    const float expected = v.inIntegrated.load() - v.integrated.load();
    CHECK (expected < -4.0f && std::abs (p->getMonitorGainDb() - expected) < 0.2f,
           "Match turns the output down by the measured difference (%.2f dB, expected %.2f)", p->getMonitorGainDb(), expected);

    // Output loudness with Match on ~ input loudness.
    {
        p->resetMeters();
        float peak = 0.0f;
        juce::MidiBuffer midi;
        double inE = 0.0, outE = 0.0;
        for (int b = 0; b < 400; ++b)
        {
            juce::AudioBuffer<float> buf (2, 512);
            m.fill (buf);
            inE += buf.getRMSLevel (0, 0, 512);
            p->processBlock (buf, midi);
            outE += buf.getRMSLevel (0, 0, 512);
            peak = std::max (peak, buf.getMagnitude (0, 512));
            if (b % 20 == 0) p->tickForTests();
        }
        const double diff = 20.0 * std::log10 (outE / inE);
        CHECK (std::abs (diff) < 1.5, "with Match the output is about as loud as the input (%.2f dB RMS)", diff);
    }

    // Downstream preview overrides Match.
    p->setPreview (0);
    p->tickForTests();
    CHECK (! p->isMatch(), "Preview switches Match off");
    const float spotify = lv::platformGainDb (0, p->getVisualState().integrated.load(), p->getVisualState().maxTruePeakDb.load());
    CHECK (std::abs (p->getMonitorGainDb() - spotify) < 0.05f, "Spotify preview gain %.2f dB (monitor %.2f)", spotify, p->getMonitorGainDb());
    p->setPreview (-1);
    p->tickForTests();
    CHECK (p->getMonitorGainDb() == 0.0f && ! p->isMonitoring(), "monitoring off: no gain");

    // Overflow and Match never reach an offline render.
    auto renderWith = [] (bool overflow, bool match, bool offline)
    {
        auto q = prepared();
        setPlain (*q, P::push, 8.0f);
        q->setNonRealtime (offline);
        q->setOverflow (overflow);
        Music mm;
        play (*q, mm, 4.0);
        q->setMatch (match);
        q->tickForTests();
        juce::AudioBuffer<float> buf (2, 48000);
        mm.fill (buf);
        juce::MidiBuffer midi;
        q->processBlock (buf, midi);
        return buf;
    };
    const auto plainRender = renderWith (false, false, true);
    const auto monitoredOffline = renderWith (true, true, true);
    const auto monitoredLive = renderWith (true, true, false);
    float diffOffline = 0.0f, diffLive = 0.0f;
    for (int i = 0; i < 48000; ++i)
    {
        diffOffline = std::max (diffOffline, std::abs (plainRender.getSample (0, i) - monitoredOffline.getSample (0, i)));
        diffLive = std::max (diffLive, std::abs (plainRender.getSample (0, i) - monitoredLive.getSample (0, i)));
    }
    CHECK (diffOffline == 0.0f, "offline render with Match + Overflow on = the normal output, bit for bit (%.2e)", diffOffline);
    CHECK (diffLive > 0.01f, "while monitoring live, they do change what you hear");
}

void testFill()
{
    section ("Fill: listen, analyse, set Push");
    auto p = prepared();
    p->chooseTarget ((int) lv::Target::Loud);
    CHECK (plain (*p, P::target) == (float) lv::Target::Loud && std::abs (plain (*p, P::ceiling) + 0.5f) < 1.0e-4f,
           "choosing Loud sets -9 LUFS and its -0.5 dB ceiling");
    setPlain (*p, P::spillway, 40.0f);

    Music m;
    m.level = 0.15f;
    play (*p, m, 1.0);
    p->startFill();
    CHECK (p->getFillState().phase == LeveeProcessor::FillPhase::Listening, "listening");
    play (*p, m, 1.0);
    p->finishListening();
    CHECK (p->getFillState().phase == LeveeProcessor::FillPhase::Failed
           && p->getFillState().result.status == lv::FillResult::Status::TooShort, "1 s is too short: nothing changes");
    CHECK (plain (*p, P::push) == 0.0f, "Push untouched");

    p->toggleFill();
    play (*p, m, 8.0);
    CHECK (std::abs (p->getFillState().seconds - 8.0) < 0.1, "8 s captured (%.2f)", p->getFillState().seconds);
    p->toggleFill();   // finish
    CHECK (p->getFillState().phase == LeveeProcessor::FillPhase::Analysing, "analysing");
    p->waitForFillWorker();
    p->tickForTests();
    const auto st = p->getFillState();
    CHECK (st.phase == LeveeProcessor::FillPhase::Done, "done (phase %d, status %d)", (int) st.phase, (int) st.result.status);
    CHECK (std::abs (plain (*p, P::push) - st.result.pushDb) < 0.011f && st.result.pushDb > 3.0f, "Push set to %+.2f dB", st.result.pushDb);
    std::printf ("  Fill: Push %+.2f dB -> %.2f LUFS, GR avg %.1f max %.1f dB, %d renders\n",
                 st.result.pushDb, st.result.outputLufs, st.result.averageGrDb, st.result.maxGrDb, st.result.renders);

    // Played on through the real processor, the music lands on the target.
    play (*p, m, 12.0);
    const float lufs = p->getVisualState().integrated.load();
    CHECK (std::abs (lufs + 9.0f) < 0.3f, "the music now measures %.2f LUFS (target -9)", lufs);

    p->undoFill();
    CHECK (plain (*p, P::push) == 0.0f, "Undo puts Push back");

    // Cancel while listening.
    p->startFill();
    play (*p, m, 1.0);
    p->cancelFill();
    CHECK (p->getFillState().phase == LeveeProcessor::FillPhase::Idle, "cancel");
    CHECK (lv::ui::FillPanel::describe (*p).contains ("-9.0 LUFS"), "the Fill panel names the target: %s", lv::ui::FillPanel::describe (*p).toRawUTF8());
}

void testState()
{
    section ("State round trip");
    auto a = prepared();
    setPlain (*a, P::push, 6.5f);
    setPlain (*a, P::style, 3.0f);
    setPlain (*a, P::spillway, 33.0f);
    setPlain (*a, P::release, 420.0f);
    setPlain (*a, P::dither, 2.0f);
    a->setOutputLocked (true);
    a->setProMode (true);
    a->setMatch (true);
    a->setOverflow (true);
    juce::MemoryBlock mb;
    a->getStateInformation (mb);

    auto b = prepared();
    b->setStateInformation (mb.getData(), (int) mb.getSize());
    pumpMessages (60);
    bool same = true;
    for (int i = 0; i < a->getParameters().size(); ++i)
        if (a->getParameters()[i]->getValue() != b->getParameters()[i]->getValue()) same = false;
    CHECK (same, "every parameter restored exactly");
    CHECK (b->isOutputLocked() && b->isProMode(), "Lock Output and the view restored");
    CHECK (! b->isMatch() && ! b->isOverflow() && b->getPreview() < 0, "monitoring is never restored");
}

void testPresets()
{
    section ("Factory and user presets, Lock Output");
    auto p = prepared();
    auto& pm = p->getPresets();
    CHECK (pm.numFactoryPresets() >= 25, "%d factory presets", pm.numFactoryPresets());
    setPlain (*p, P::push, 7.0f);
    Music m;
    m.level = 0.5f;
    for (int i = 0; i < pm.numFactoryPresets(); ++i)
    {
        p->setCurrentProgram (i);
        CHECK (plain (*p, P::push) == 7.0f, "%s: Push untouched", pm.factoryName (i).toRawUTF8());
        const float peak = play (*p, m, 0.6);
        const float ceiling = juce::Decibels::decibelsToGain (plain (*p, P::ceiling));
        CHECK (std::isfinite (peak) && peak <= std::max (ceiling, juce::Decibels::decibelsToGain (-0.1f)) * 1.0001f,
               "%s: contained (peak %.3f)", pm.factoryName (i).toRawUTF8(), peak);
    }

    // Lock Output: the destination stays.
    p->setCurrentProgram (0);
    p->chooseTarget ((int) lv::Target::Broadcast);
    setPlain (*p, P::dither, 1.0f);
    p->setOutputLocked (true);
    int trap = -1;
    for (int i = 0; i < pm.numFactoryPresets(); ++i) if (pm.factoryName (i).endsWith ("Trap Slam")) trap = i;
    p->setCurrentProgram (trap);
    CHECK (plain (*p, P::target) == (float) lv::Target::Broadcast && plain (*p, P::ceiling) == -1.0f && plain (*p, P::dither) == 1.0f,
           "Lock Output keeps Target, Ceiling and Dither");
    CHECK (plain (*p, P::style) == 2.0f, "and the preset still sets the style");
    p->setOutputLocked (false);
    p->setCurrentProgram (trap);
    CHECK (plain (*p, P::target) == (float) lv::Target::Club, "unlocked, the preset sets its target");

    // User presets.
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("lv-presets-test");
    dir.deleteRecursively();
    pm.setUserPresetDirectory (dir);
    setPlain (*p, P::release, 777.0f);
    CHECK (pm.saveUser ("My Master"), "user preset saved");
    setPlain (*p, P::release, 50.0f);
    setPlain (*p, P::push, 3.0f);
    CHECK (p->loadUserPreset (dir.getChildFile ("My Master.lvpreset")), "user preset loaded");
    CHECK (std::abs (plain (*p, P::release) - 777.0f) < 0.5f && plain (*p, P::push) == 3.0f, "settings restored, Push kept");
    dir.deleteRecursively();
}

void testSoundChangesAreSeamless()
{
    section ("Preset changes while playing: no click");
    auto p = prepared();
    setPlain (*p, P::push, 6.0f);
    juce::MidiBuffer midi;
    float last = 0.0f, worst = 0.0f;
    int t = 0;
    for (int b = 0; b < 600; ++b)
    {
        if (b % 37 == 20) p->setCurrentProgram ((b / 37) % p->getNumPrograms());
        juce::AudioBuffer<float> buf (2, 256);
        fillSine (buf, 2, t, 48000.0, 0.7f);
        t += 256;
        p->processBlock (buf, midi);
        for (int i = 0; i < 256; ++i)
        {
            const float v = buf.getSample (0, i);
            if (b > 10) worst = std::max (worst, std::abs (v - last));
            last = v;
        }
    }
    // A 220 Hz sine at 0.7 moves at most ~0.02 per sample; allow modest level changes on top.
    CHECK (worst < 0.06f, "largest sample step across preset changes: %.4f", worst);
}

void testCompare()
{
    section ("A/B compare");
    auto p = prepared();
    setPlain (*p, P::release, 300.0f);
    p->selectSlot (1);
    CHECK (std::abs (plain (*p, P::release) - 300.0f) < 0.5f, "B starts as a copy of A");
    setPlain (*p, P::release, 900.0f);
    p->selectSlot (0);
    CHECK (std::abs (plain (*p, P::release) - 300.0f) < 0.5f, "A recalled");
    p->selectSlot (1);
    CHECK (std::abs (plain (*p, P::release) - 900.0f) < 0.5f, "B recalled");
    setPlain (*p, P::bypass, 1.0f);
    p->selectSlot (0);
    CHECK (plain (*p, P::bypass) == 1.0f, "compare never toggles bypass");
}

void testMidiLearn()
{
    section ("MIDI learn");
    auto p = prepared();
    auto& ml = p->getMidiLearn();
    const int idx = p->getState().getParameter (P::push)->getParameterIndex();
    ml.startLearning (idx);
    juce::AudioBuffer<float> buf (2, 64);
    buf.clear();
    juce::MidiBuffer midi;
    midi.addEvent (juce::MidiMessage::controllerEvent (1, 21, 127), 0);
    p->processBlock (buf, midi);
    CHECK (ml.ccForParam (idx) == 21, "CC 21 learned for Push");
    pumpMessages (80);
    p->tickForTests();
    CHECK (std::abs (plain (*p, P::push) - 24.0f) < 0.1f, "CC value applied (%.1f)", plain (*p, P::push));
    ml.clearParam (idx);
    CHECK (ml.ccForParam (idx) == -1, "mapping cleared");
}

void testAudition()
{
    section ("Standalone audition player");
    auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("lv-audition-test.wav");
    file.deleteFile();
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (44100.0)
                                                                                 .withNumChannels (2)
                                                                                 .withBitsPerSample (16));
        if (writer != nullptr)
        {
            juce::AudioBuffer<float> b (2, 22050);
            for (int i = 0; i < b.getNumSamples(); ++i)
            {
                b.setSample (0, i, 0.5f * (float) std::sin (2.0 * kPi * 330.0 * i / 44100.0));
                b.setSample (1, i, 0.5f * (float) std::sin (2.0 * kPi * 440.0 * i / 44100.0));
            }
            writer->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
        }
    }

    auto p = prepared();
    p->enableAuditionForTests();
    auto& player = p->getAudition();
    CHECK (player.load (file).isEmpty(), "loop loaded");
    CHECK (player.hasClip() && player.isPlaying(), "playing");
    setPlain (*p, P::push, 12.0f);
    float peak = 0.0f;
    juce::MidiBuffer midi;
    for (int b = 0; b < 100; ++b)
    {
        juce::AudioBuffer<float> buf (2, 512);
        buf.clear();
        p->processBlock (buf, midi);
        peak = std::max (peak, buf.getMagnitude (0, 512));
    }
    CHECK (peak > 0.8f && peak <= juce::Decibels::decibelsToGain (-1.0f) * 1.00001f, "the loop plays through the limiter (peak %.3f)", peak);
    player.setPlaying (false);
    setPlain (*p, P::push, 0.0f);
    for (int b = 0; b < 94; ++b)   // 8 s of silence: Auto Release's slow stage lets go completely
    {
        juce::AudioBuffer<float> rest (2, 4096);
        rest.clear();
        p->processBlock (rest, midi);
    }
    CHECK (nullTest (*p, 2, 512, 48000.0) < 1.0e-5f, "stopped: the real input passes again");
    player.clear();
    file.deleteFile();
}

juce::MouseEvent mouse (juce::Component& c, juce::Point<float> pos, juce::Point<float> downPos, bool dragged)
{
    auto src = juce::Desktop::getInstance().getMainMouseSource();
    return juce::MouseEvent (src, pos, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c,
                             juce::Time::getCurrentTime(), downPos, juce::Time::getCurrentTime(), 1, dragged);
}

template <typename T>
T* findOf (juce::Component& root)
{
    for (auto* c : root.getChildren())
    {
        if (auto* t = dynamic_cast<T*> (c)) return t;
        if (auto* deeper = findOf<T> (*c)) return deeper;
    }
    return nullptr;
}

// The product names its own build: guards against identity copied from a sibling plug-in.
void testIdentity()
{
    section ("Identity: name, vendor, version");
    auto p = prepared();
    CHECK (p->getName() == "Levee", "processor name is %s", p->getName().toRawUTF8());
    const auto about = lv::ui::HeaderBar::aboutText();
    CHECK (about == "Levee " + juce::String (JucePlugin_VersionString) + "  by LowKei Audio", "About line is '%s'", about.toRawUTF8());
}

void testEditor()
{
    section ("Editor: layouts, themes, resize, gestures");
    auto p = prepared();
    std::unique_ptr<juce::AudioProcessorEditor> ed (p->createEditor());
    auto* editor = dynamic_cast<LeveeEditor*> (ed.get());
    CHECK (editor != nullptr, "editor created");
    if (editor == nullptr) return;

    const auto snapDir = juce::SystemStats::getEnvironmentVariable ("LV_SNAPSHOT_DIR", {});
    Music m;
    m.level = 0.4f;
    for (bool pro : { false, true })
        for (bool dark : { true, false })
        {
            editor->setProMode (pro);
            editor->setDarkTheme (dark);
            setPlain (*p, P::push, pro ? 9.0f : 7.0f);
            setPlain (*p, P::spillway, pro ? 45.0f : 25.0f);
            p->resetMeters();
            juce::MidiBuffer midi;
            for (int k = 0; k < 360; ++k)   // 6 s of frames: the River fills up
            {
                juce::AudioBuffer<float> buf (2, 800);
                m.fill (buf);
                p->processBlock (buf, midi);
                editor->tickForTests (1.0f / 60.0f);
                if (k == 200) p->tickForTests();
            }
            if (pro) p->setMatch (true);
            p->tickForTests();
            editor->tickForTests();
            const auto img = editor->getCanvas().createComponentSnapshot (editor->getCanvas().getLocalBounds(), true, 1.0f);
            CHECK (img.getWidth() == LeveeEditor::kCanvasW, "snapshot rendered (%s, %s)", pro ? "pro" : "easy", dark ? "dark" : "light");
            if (snapDir.isNotEmpty())
            {
                const auto out = juce::File (snapDir).getChildFile (juce::String ("lv_") + (pro ? "pro" : "easy") + (dark ? "_dark" : "_light") + ".png");
                out.deleteFile();
                juce::FileOutputStream os (out);
                juce::PNGImageFormat().writeImageToStream (img, os);
            }
            p->setMatch (false);
        }

    // Pro tabs: HISTORY and DELIVERY (snapshots too), and the badge opening DELIVERY.
    editor->setProMode (true);
    {
        auto& c = editor->getCanvas();
        editor->setDarkTheme (true);
        editor->selectMeterTab (1);
        auto* hist = findOf<lv::ui::LoudnessHistory> (c);
        auto* bars = findOf<lv::ui::MeterBars> (c);
        CHECK (hist != nullptr && hist->isVisible() && bars != nullptr && ! bars->isVisible(), "pro: HISTORY tab shows the history");
        CHECK (hist != nullptr && hist->pointsStored() >= 50, "the history kept the last seconds (%d points)", hist != nullptr ? hist->pointsStored() : 0);
        auto snap = [&] (const char* name)
        {
            const auto img = c.createComponentSnapshot (c.getLocalBounds(), true, 1.0f);
            if (snapDir.isNotEmpty())
            {
                const auto out = juce::File (snapDir).getChildFile (name);
                out.deleteFile();
                juce::FileOutputStream os (out);
                juce::PNGImageFormat().writeImageToStream (img, os);
            }
        };
        snap ("lv_pro_history_dark.png");
        editor->setDarkTheme (false);
        editor->selectMeterTab (0);
        auto* badge = findOf<lv::ui::DeliveryBadge> (c);
        CHECK (badge != nullptr && badge->isVisible(), "pro: the Delivery badge is shown");
        if (badge != nullptr) badge->mouseUp (mouse (*badge, { 5.0f, 5.0f }, { 5.0f, 5.0f }, false));
        auto* card = findOf<lv::ui::DeliveryCard> (c);
        CHECK (editor->getMeterTab() == 2 && card != nullptr && card->isVisible(), "pro: the badge opens the DELIVERY tab");
        CHECK (card != nullptr && card->report().count >= 4, "the card lists the checks (%d)", card != nullptr ? card->report().count : 0);
        snap ("lv_pro_delivery_light.png");
        editor->selectMeterTab (0);
        editor->setProMode (false);
        CHECK (badge != nullptr && badge->isVisible(), "easy: the Delivery badge is shown");
    }

    auto& canvas = editor->getCanvas();
    for (bool pro : { false, true })
    {
        editor->setProMode (pro);
        auto* river = findOf<lv::ui::RiverView> (canvas);
        auto* fillPanel = findOf<lv::ui::FillPanel> (canvas);
        auto* down = findOf<lv::ui::DownstreamPanel> (canvas);
        CHECK (river != nullptr && river->isVisible() && river->getWidth() > 400, "%s: the River is shown", pro ? "pro" : "easy");
        CHECK (fillPanel != nullptr && fillPanel->isVisible(), "%s: Fill is shown", pro ? "pro" : "easy");
        CHECK (down != nullptr && down->isVisible(), "%s: Downstream is shown", pro ? "pro" : "easy");
        auto* bars = findOf<lv::ui::MeterBars> (canvas);
        CHECK (bars != nullptr && bars->isVisible() == pro, "%s: meter bars %s", pro ? "pro" : "easy", pro ? "shown" : "hidden");
        // Every visible child sits inside the canvas.
        for (auto* c : canvas.getChildren())
            if (c->isVisible())
                CHECK (canvas.getLocalBounds().contains (c->getBounds()), "%s: a control is placed inside the window", pro ? "pro" : "easy");
    }

    // Gestures on the River: drag the levee (Ceiling), drag the water (Push).
    editor->setProMode (false);
    if (auto* river = findOf<lv::ui::RiverView> (canvas))
    {
        setPlain (*p, P::ceiling, -1.0f);
        setPlain (*p, P::push, 0.0f);
        editor->tickForTests();
        const auto b = river->getLocalBounds().toFloat();
        // The levee's y: water area spans kTopDb..kBottomDb; find it by scanning for the ceiling.
        float leveeY = -1.0f;
        for (float y = 0.0f; y < b.getHeight(); y += 1.0f)
        {
            river->mouseMove (mouse (*river, { b.getCentreX(), y }, { b.getCentreX(), y }, false));
            if (river->getMouseCursor() == juce::MouseCursor::UpDownResizeCursor) { leveeY = y; break; }
        }
        CHECK (leveeY > 0.0f, "the levee is found on the River (y %.0f)", leveeY);
        const juce::Point<float> start { b.getCentreX(), leveeY + 3.0f }, end = start.translated (0.0f, 40.0f);
        river->mouseDown (mouse (*river, start, start, false));
        river->mouseDrag (mouse (*river, end, start, true));
        river->mouseUp (mouse (*river, end, start, true));
        CHECK (plain (*p, P::ceiling) < -2.0f, "dragging the levee down lowers the ceiling (%.2f dB)", plain (*p, P::ceiling));

        const juce::Point<float> ws { b.getCentreX(), b.getBottom() - 30.0f }, we = ws.translated (0.0f, -60.0f);
        river->mouseDown (mouse (*river, ws, ws, false));
        river->mouseDrag (mouse (*river, we, ws, true));
        river->mouseUp (mouse (*river, we, ws, true));
        CHECK (plain (*p, P::push) > 2.0f, "dragging the water up adds Push (%.2f dB)", plain (*p, P::push));
        river->mouseDoubleClick (mouse (*river, ws, ws, false));
        CHECK (plain (*p, P::push) == 0.0f, "double-click resets Push");
    }

    for (int w : { 640, 1280, 2560 })
    {
        editor->setSize (w, w * LeveeEditor::kCanvasH / LeveeEditor::kCanvasW);
        CHECK (editor->getWidth() == w, "resized to %d", w);
    }
    ed.reset();
    CHECK (true, "editor destroyed cleanly");
}
void testUpgradeFrom10()
{
    section ("1.1: sessions and presets from 1.0");
    // A 1.0 session: no release_link, stateVersion 1, Transient Link at 50%.
    juce::MemoryBlock old10;
    {
        auto a = prepared();
        setPlain (*a, P::link, 50.0f);
        setPlain (*a, P::style, 3.0f);
        a->getStateInformation (old10);
        auto xml = juce::AudioProcessor::getXmlFromBinary (old10.getData(), (int) old10.getSize());
        auto tree = juce::ValueTree::fromXml (*xml);
        tree.removeChild (tree.getChildWithProperty ("id", "release_link"), nullptr);
        tree.setProperty ("stateVersion", 1, nullptr);
        old10.reset();
        juce::AudioProcessor::copyXmlToBinary (*tree.createXml(), old10);
    }
    auto b = prepared();
    b->setStateInformation (old10.getData(), (int) old10.getSize());
    pumpMessages (60);
    CHECK (plain (*b, P::link) == 50.0f && plain (*b, P::releaseLink) == 0.0f,
           "a 1.0 session opens with its own link and Release Link 0%% (its sound: %.0f / %.0f)", plain (*b, P::link), plain (*b, P::releaseLink));
    CHECK (plain (*b, P::style) == 3.0f, "and its style");

    // A 1.0 user preset file, same story.
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("LeveeUpgradeTest");
    dir.deleteRecursively();
    dir.createDirectory();
    {
        auto xml = juce::AudioProcessor::getXmlFromBinary (old10.getData(), (int) old10.getSize());
        xml->writeTo (dir.getChildFile ("From 10.lvpreset"));
    }
    auto c = prepared();
    CHECK (plain (*c, P::releaseLink) == 100.0f, "a fresh instance starts at 100%%");
    CHECK (c->loadUserPreset (dir.getChildFile ("From 10.lvpreset")), "a 1.0 user preset loads");
    pumpMessages (60);
    CHECK (plain (*c, P::releaseLink) == 0.0f && plain (*c, P::link) == 50.0f, "a 1.0 user preset keeps its sound (Release Link 0%%)");
    dir.deleteRecursively();

    // New factory presets, appended (1.0 program numbers unchanged).
    auto& pm = c->getPresets();
    CHECK (pm.numFactoryPresets() == 47, "47 programs: Init, 30 from 1.0, 4 from 1.1, 12 from 1.2 (%d)", pm.numFactoryPresets());
    CHECK (pm.factoryName (30).endsWith ("Delivery 24-bit"), "1.0 presets keep their numbers (%s)", pm.factoryName (30).toRawUTF8());
    int smooth = -1, edge = -1;
    for (int i = 0; i < pm.numFactoryPresets(); ++i)
    {
        if (pm.factoryName (i).endsWith ("Smooth Vocal Master")) smooth = i;
        if (pm.factoryName (i).endsWith ("Edge Knock")) edge = i;
    }
    CHECK (smooth >= 31 && edge >= 31, "Smooth Vocal Master and Edge Knock are appended (%d, %d)", smooth, edge);
    c->setCurrentProgram (edge);
    pumpMessages (20);
    CHECK (plain (*c, P::style) == 6.0f, "Edge Knock uses the Edge style");
}
void testUpgradeFrom11()
{
    section ("1.2: sessions and presets from 1.1, the new presets");
    // A 1.1 session (no stereo_mode / riverbed, stateVersion 2) loaded into an instance that has
    // M/S and Riverbed turned up: it opens exactly as saved (L/R, Riverbed off).
    juce::MemoryBlock old11;
    {
        auto a = prepared();
        setPlain (*a, P::link, 40.0f);
        a->getStateInformation (old11);
        auto xml = juce::AudioProcessor::getXmlFromBinary (old11.getData(), (int) old11.getSize());
        auto tree = juce::ValueTree::fromXml (*xml);
        for (auto id : { "stereo_mode", "riverbed", "riverbed_freq" })
            tree.removeChild (tree.getChildWithProperty ("id", id), nullptr);
        tree.setProperty ("stateVersion", 2, nullptr);
        old11.reset();
        juce::AudioProcessor::copyXmlToBinary (*tree.createXml(), old11);
    }
    auto b = prepared();
    setPlain (*b, P::stereoMode, 1.0f);
    setPlain (*b, P::riverbed, 70.0f);
    setPlain (*b, P::riverbedFreq, 200.0f);
    b->setStateInformation (old11.getData(), (int) old11.getSize());
    pumpMessages (60);
    CHECK (plain (*b, P::stereoMode) == 0.0f && plain (*b, P::riverbed) == 0.0f && plain (*b, P::riverbedFreq) == 110.0f,
           "a 1.1 session opens in L/R with Riverbed off (%.0f / %.0f%% / %.0f Hz)",
           plain (*b, P::stereoMode), plain (*b, P::riverbed), plain (*b, P::riverbedFreq));
    CHECK (plain (*b, P::link) == 40.0f, "and keeps its own settings");

    // The new presets load what they promise; the older ones leave M/S and Riverbed off.
    auto& pm = b->getPresets();
    CHECK (pm.factoryName (34).endsWith ("Wide Live Mix"), "1.1 presets keep their numbers (%s)", pm.factoryName (34).toRawUTF8());
    int wide = -1, anchor = -1;
    for (int i = 0; i < pm.numFactoryPresets(); ++i)
    {
        if (pm.factoryName (i).endsWith ("M/S Wide Master")) wide = i;
        if (pm.factoryName (i).endsWith ("808 Anchor")) anchor = i;
    }
    CHECK (wide >= 35 && anchor >= 35, "the 1.2 presets are appended (%d, %d)", wide, anchor);
    b->setCurrentProgram (anchor);
    pumpMessages (20);
    CHECK (plain (*b, P::riverbed) == 70.0f && plain (*b, P::riverbedFreq) == 90.0f && plain (*b, P::stereoMode) == 0.0f,
           "808 Anchor: Riverbed 70%% at 90 Hz, L/R");
    b->setCurrentProgram (wide);
    pumpMessages (20);
    CHECK (plain (*b, P::stereoMode) == 1.0f && plain (*b, P::riverbed) == 0.0f, "M/S Wide Master: M/S, Riverbed off");
    b->setCurrentProgram (5);
    pumpMessages (20);
    CHECK (plain (*b, P::stereoMode) == 0.0f && plain (*b, P::riverbed) == 0.0f, "a 1.0 preset: L/R, Riverbed off");

    // The new parameters reach the engine.
    setPlain (*b, P::stereoMode, 1.0f);
    setPlain (*b, P::riverbed, 55.0f);
    setPlain (*b, P::riverbedFreq, 80.0f);
    Music m;
    play (*b, m, 0.1);
    const auto e = b->getEngine().getParams();
    CHECK (e.stereoMode == lv::StereoMode::MS && std::abs (e.riverbed - 0.55f) < 1.0e-6f && e.riverbedHz == 80.0f,
           "Stereo, Riverbed and its frequency are bound to the engine");
}

void testSpotifyLoud()
{
    section ("1.2: Spotify Loud preview");
    CHECK (lv::kNumPlatforms == 7 && juce::String (lv::platform (6).name) == "Spotify Loud" && lv::platform (6).limiter,
           "Spotify Loud is the 7th Downstream platform (appended)");
    CHECK (lv::platformGainDb (6, -14.0f, -0.2f) == 3.0f, "Spotify Loud turns a -14 LUFS song up 3 dB, past its peaks");
    CHECK (lv::platformGainDb (0, -14.0f, -0.2f) == 0.0f, "Spotify Normal does not (no headroom)");

    auto p = prepared();
    Music m;
    play (*p, m, 4.0);
    p->setPreview (6);
    p->tickForTests();
    play (*p, m, 0.1);
    CHECK (p->getEngine().getParams().previewLimiter, "previewing Spotify Loud runs its playback limiter");
    p->setPreview (0);
    p->tickForTests();
    play (*p, m, 0.1);
    CHECK (! p->getEngine().getParams().previewLimiter, "other platforms do not");
    p->setPreview (6);
    p->setNonRealtime (true);
    play (*p, m, 0.1);
    CHECK (! p->getEngine().getParams().previewLimiter && p->getEngine().getParams().monitorGainDb == 0.0f,
           "offline: no preview gain, no preview limiter");
}

juce::File writeTestWav (const juce::String& name, double sr, int len, const std::function<float (int, int)>& gen)
{
    auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (name);
    file.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
    auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (24));
    if (writer != nullptr)
    {
        juce::AudioBuffer<float> b (2, len);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < len; ++i) b.setSample (c, i, gen (i, c));
        writer->writeFromAudioSampleBuffer (b, 0, len);
    }
    return file;
}

void testReference()
{
    section ("1.2: reference track");
    // A quiet reference (a 1 kHz tone at -26 dBFS, 44.1 kHz) against a loud master.
    const auto file = writeTestWav ("lv-reference-test.wav", 44100.0, 44100 * 8,
                                    [] (int i, int) { return 0.05f * (float) std::sin (2.0 * kPi * 1000.0 * i / 44100.0); });
    auto p = prepared();
    auto& ref = p->getReference();
    CHECK (p->loadReference (file).isEmpty() && ref.hasClip(), "a reference loads");
    // BS.1770: a full-scale 1 kHz sine in one channel reads -3.01 LUFS, so in both it reads its peak in dBFS.
    const float expect = 20.0f * std::log10 (0.05f);
    CHECK (std::abs (ref.getLufs() - expect) < 0.3f, "its loudness is measured (%.2f LUFS, expected %.2f)", ref.getLufs(), expect);
    CHECK (p->loadReference (juce::File ("/no/such/file.wav")).isNotEmpty(), "a missing file is refused with a message");
    CHECK (ref.hasClip(), "and the loaded reference stays");

    setPlain (*p, P::push, 8.0f);
    Music m;
    play (*p, m, 5.0);
    p->tickForTests();
    const float master = p->getVisualState().integrated.load();
    CHECK (p->isReferenceMatched() && std::abs (ref.getGainDb() - (master - ref.getLufs())) < 0.05f,
           "matched: the reference plays at the master's loudness (%+.2f dB for %.2f LUFS)", ref.getGainDb(), master);

    // REF on: after the crossfade, the output is the reference at the matched level.
    p->setReferenceOn (true);
    juce::MidiBuffer midi;
    double refE = 0.0;
    float worstStep = 0.0f, prev = 0.0f;
    for (int b = 0; b < 200; ++b)
    {
        juce::AudioBuffer<float> buf (2, 512);
        m.fill (buf);
        p->processBlock (buf, midi);
        for (int i = 0; i < 512; ++i)
        {
            const float x = buf.getSample (0, i);
            if (b > 0 || i > 0) worstStep = std::max (worstStep, std::abs (x - prev));
            prev = x;
        }
        if (b >= 100) refE += buf.getRMSLevel (0, 0, 512) * buf.getRMSLevel (0, 0, 512);
    }
    const double refRms = std::sqrt (refE / 100.0);
    const double wantRms = 0.05 / std::sqrt (2.0) * std::pow (10.0, ref.getGainDb() / 20.0);
    CHECK (std::abs (20.0 * std::log10 (refRms / wantRms)) < 0.2, "REF: the reference at the matched level (%.2f dB off)", 20.0 * std::log10 (refRms / wantRms));
    CHECK (ref.isAudible(), "and it is heard");
    CHECK (worstStep < 0.5f, "the switch is crossfaded (largest step %.3f)", worstStep);

    // REF off: back to the master after the fade.
    p->setReferenceOn (false);
    play (*p, m, 0.1);
    CHECK (! ref.isAudible(), "REF off: the master again");

    // Never in a bounce: REF on in an offline render changes nothing.
    auto renderWith = [&file] (bool refOn)
    {
        auto q = prepared();
        setPlain (*q, P::push, 8.0f);
        q->setNonRealtime (true);
        q->loadReference (file);
        Music mm;
        play (*q, mm, 1.0);
        q->tickForTests();
        q->setReferenceOn (refOn);
        juce::AudioBuffer<float> buf (2, 48000);
        mm.fill (buf);
        juce::MidiBuffer mi;
        q->processBlock (buf, mi);
        return buf;
    };
    const auto a = renderWith (false), b2 = renderWith (true);
    float diff = 0.0f;
    for (int i = 0; i < 48000; ++i) diff = std::max (diff, std::abs (a.getSample (0, i) - b2.getSample (0, i)));
    CHECK (diff == 0.0f, "offline render with REF on = the master, bit for bit (%.2e)", diff);

    // Remembered with the session (REF itself is not: a session opens hearing the master).
    juce::MemoryBlock state;
    p->setReferenceOn (true);
    p->setReferenceMatch (false);
    p->getStateInformation (state);
    auto q = prepared();
    q->setStateInformation (state.getData(), (int) state.getSize());
    pumpMessages (60);
    q->tickForTests();
    CHECK (q->getReference().hasClip() && q->getReference().getFile() == file, "the reference comes back with the session");
    CHECK (! q->isReferenceOn(), "but REF starts off");
    CHECK (! q->getReference().isMatching(), "the level-match choice comes back too");
    CHECK (q->getReference().getGainDb() == 0.0f, "unmatched: the reference at its own level");

    // A preset never carries the reference.
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("LeveeRefPreset");
    dir.deleteRecursively();
    dir.createDirectory();
    p->getPresets().setUserPresetDirectory (dir);
    const auto pf = dir.getChildFile ("x.lvpreset");
    CHECK (p->getPresets().saveUser ("x"), "a user preset saves");
    CHECK (! pf.loadFileAsString().contains ("lv-reference-test"), "without the reference");
    dir.deleteRecursively();

    p->clearReference();
    CHECK (! p->getReference().hasClip() && ! p->isReferenceOn(), "cleared");
    file.deleteFile();
}
} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;

    testParameters();
    testTextRoundTrip();
    testBuses();
    testLatencyAndProcessing();
    testHostBypass();
    testMonitoring();
    testFill();
    testState();
    testUpgradeFrom10();
    testUpgradeFrom11();
    testSpotifyLoud();
    testReference();
    testPresets();
    testSoundChangesAreSeamless();
    testCompare();
    testMidiLearn();
    testAudition();
    testEditor();
    testIdentity();

    std::printf ("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
