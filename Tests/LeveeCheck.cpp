// Levee offline check: click measurements on the real processor for every factory
// preset, and null-test renders. Uses only the processor API shared by 1.0.0 and later
// (parameters by ID, programs), so the same tool measures a release against the one before.
//
//   LeveeCheck static [-v]     knob jumps, switch flips, preset changes and transport
//                              restarts over sound, on every preset (exit 1 on a click)
//   LeveeCheck render <dir>    every factory preset, 4 s, both channels (raw float32)
//
// Method (shared with the LowKei Audio family checkers, see StarfireCheck): the sharpness of
// a signal is its second difference |x[n] - 2x[n-1] + x[n-2]|, the worst of both channels.
// An event is judged over 85 ms against the sound's own sharpness: the same render before
// the event and once it has settled, and the same moment of a control render with no event.
// It must stay under 1.25x.
//
// The test signal is the family tone (233 Hz with two harmonics) plus a soft kick twice a
// second, played with Push at +6 dB so the levee is working (about 4 to 8 dB of gain
// reduction on the kicks, depending on the preset). Presets never move Push, so every preset
// is heard limiting. Diagnostics: LV_ONLY=<text> checks only matching presets; LV_DUMP=<event name> writes that event to /tmp/lv_event.raw
// (left, right, control left, control right).

#include "PluginProcessor.h"
#include <cstdio>
#include <functional>

namespace
{
constexpr double kFs = 48000.0;
constexpr int    kBlock = 512;
constexpr float  kLimit = 1.25f;
constexpr float  kPushDb = 6.0f;

void setPlain (LeveeProcessor& p, const char* id, float v)
{
    if (auto* rp = p.getState().getParameter (id))
        rp->setValueNotifyingHost (rp->convertTo0to1 (v));
}

/** A host transport the check moves by hand. */
struct Head : juce::AudioPlayHead
{
    bool playing = true;
    juce::int64 samples = 0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo i;
        i.setBpm (120.0);
        i.setTimeInSamples (samples);
        i.setIsPlaying (playing);
        return i;
    }
};

/** Family tone plus a soft kick every 0.5 s (3 ms raised-cosine onset, 60 Hz, 120 ms decay):
    a steady part for the sharpness reference and a dynamic part that makes the levee work. */
struct Program
{
    double ph = 0.0, kickPh = 0.0;
    long n = 0;
    float next()
    {
        constexpr double twoPi = 2.0 * 3.14159265358979323846;
        const float fade = (float) std::min (1.0, (double) n / 240.0);
        float v = 0.30f * (float) (std::sin (ph) + 0.4 * std::sin (2 * ph) + 0.2 * std::sin (3 * ph));
        ph += twoPi * 233.08 / kFs;

        const long beat = (long) (0.5 * kFs);
        const long t = n % beat;
        if (t == 0) kickPh = 0.0;
        const double onset = std::min (1.0, t / (0.003 * kFs));
        const double env = 0.5 - 0.5 * std::cos (3.14159265358979323846 * onset);
        const double decay = std::exp (-(double) t / (0.120 * kFs));
        v += (float) (0.55 * env * decay * std::sin (kickPh));
        kickPh += twoPi * 60.0 / kFs;
        ++n;
        return v * fade;
    }
};

/** One processor playing the program: blocks in, both channels recorded. */
struct Session
{
    LeveeProcessor p;
    Head head;
    Program prog;
    std::vector<float> l, r;

    explicit Session (int preset)
    {
        p.setPlayConfigDetails (2, 2, kFs, kBlock);
        p.setPlayHead (&head);
        p.prepareToPlay (kFs, kBlock);
        if (preset >= 0) p.setCurrentProgram (preset);
        setPlain (p, "push", kPushDb);
        p.prepareToPlay (kFs, kBlock);   // start settled on the preset (no glide from Init)
        play (kBlock);
    }
    void play (int samples)
    {
        juce::MidiBuffer midi;
        for (int done = 0; done < samples; done += kBlock)
        {
            juce::AudioBuffer<float> buf (2, kBlock);
            for (int i = 0; i < kBlock; ++i) { const float v = prog.next(); buf.setSample (0, i, v); buf.setSample (1, i, 0.9f * v); }
            p.processBlock (buf, midi);
            l.insert (l.end(), buf.getReadPointer (0), buf.getReadPointer (0) + kBlock);
            r.insert (r.end(), buf.getReadPointer (1), buf.getReadPointer (1) + kBlock);
            if (head.playing) head.samples += kBlock;
        }
    }
    std::vector<float> sharpness() const
    {
        std::vector<float> d (l.size(), 0.0f);
        for (size_t i = 2; i < l.size(); ++i)
            d[i] = std::max (std::abs (l[i] - 2 * l[i - 1] + l[i - 2]), std::abs (r[i] - 2 * r[i - 1] + r[i - 2]));
        return d;
    }
};

float maxIn (const std::vector<float>& d, int a, int b)
{
    float m = 0.0f;
    for (int i = std::max (0, a); i < std::min ((int) d.size(), b); ++i) m = std::max (m, d[(size_t) i]);
    return m;
}

/** An event at `at`, judged over 85 ms against the same render one second before and one
    second after (the program repeats every 0.5 s, so the same kick phase), and the same
    moment of the control render. The 85 ms end before the next kick. */
float judge (const std::vector<float>& d, const std::vector<float>& c, int at)
{
    const int span = 8 * kBlock;
    const int sec = (int) kFs;
    const float own = std::max ({ maxIn (d, at - sec - 16, at - sec + span), maxIn (d, at + sec - 16, at + sec + span),
                                  maxIn (c, at - 16, at + span) });
    return maxIn (d, at - 16, at + span) / (own + 1.0e-6f);
}

struct Tally
{
    const char* name;
    int events = 0, clicks = 0;
    float worst = 0.0f;
    juce::String worstName;
    void add (const juce::String& what, float ratio, bool showAll)
    {
        ++events;
        const bool ok = ratio < kLimit;   // NaN fails too
        clicks += ok ? 0 : 1;
        if (! (ratio <= worst)) { worst = ratio; worstName = what; }
        if (! ok || showAll) std::printf ("  %-4s %-58s %.2f\n", ok ? "ok" : "!!", what.toRawUTF8(), ratio);
    }
    void print() const
    {
        std::printf ("%-30s %4d event(s), %3d click(s), worst %.2fx (%s)\n", name, events, clicks, worst, worstName.toRawUTF8());
    }
};

void maybeDump (const juce::String& what, const Session& s, const Session& c, int at)
{
    const auto dump = juce::SystemStats::getEnvironmentVariable ("LV_DUMP", {});
    if (dump.isEmpty() || dump != what) return;
    std::vector<float> out;
    const size_t n = std::min (s.l.size(), c.l.size());
    for (auto* v : { &s.l, &s.r, &c.l, &c.r }) out.insert (out.end(), v->begin(), v->begin() + (long) n);
    juce::File ("/tmp/lv_event.raw").replaceWithData (out.data(), out.size() * sizeof (float));
    std::printf ("dumped %s at sample %d of %d\n", what.toRawUTF8(), at, (int) n);
}

/** Continuous controls: jumped end to end. Target Custom only sets what Fill aims for. */
bool isContinuous (const juce::RangedAudioParameter& rp)
{
    return rp.getNumSteps() >= 16 && rp.paramID != "target_custom";
}

int checkStatic (bool showAll)
{
    LeveeProcessor probe;
    const int n = probe.getNumPrograms();
    const int sec = (int) kFs;
    Tally knobs { "Knob jumps (every preset)" }, switches { "Switch flips (every preset)" },
          presetsT { "Preset changes" }, restarts { "Transport restarts over sound" };

    // LV_ONLY=<text>: only presets whose name contains it (quick iteration).
    const auto only = juce::SystemStats::getEnvironmentVariable ("LV_ONLY", {});
    for (int preset = 0; preset < n; ++preset)
    {
        const auto pname = probe.getProgramName (preset);
        if (only.isNotEmpty() && ! pname.contains (only)) continue;
        Session c (preset);
        c.play (3 * sec);
        const auto cd = c.sharpness();

        // Runs one event twice and judges each: on a kick (1.5 s, the levee is attacking and
        // releasing hard) and between two kicks (1.75 s, only the steady tone and the release
        // are heard, so even a small click stands out). Each 85 ms window ends before the next kick.
        auto event = [&] (Tally& tally, const juce::String& what, const std::function<void (Session&)>& act)
        {
            for (const int start : { 3 * sec / 2, 7 * sec / 4 })
            {
                Session s (preset);
                s.play (start);
                const int at = (int) s.l.size();
                act (s);
                s.play (3 * sec - at);
                const auto name = what + (start == 3 * sec / 2 ? " [kick]" : " [tone]");
                tally.add (name, judge (s.sharpness(), cd, at), showAll);
                maybeDump (name, s, c, at);
            }
        };

        for (auto* prm : probe.getParameters())
        {
            auto* rp = dynamic_cast<juce::RangedAudioParameter*> (prm);
            if (rp == nullptr) continue;
            const juce::String id = rp->paramID;
            const auto what = pname + ": " + rp->getName (40);

            if (isContinuous (*rp))
            {
                // An automation step from where the preset has it to the far end.
                event (knobs, what, [id] (Session& s)
                {
                    auto* q = s.p.getState().getParameter (id);
                    q->setValueNotifyingHost (q->getValue() < 0.5f ? 1.0f : 0.0f);
                });
            }
            else if (id != "target")   // Target changes nothing in the sound by itself
            {
                // A switch or choice stepped to its next value (wrapping round).
                event (switches, what, [id] (Session& s)
                {
                    auto* q = s.p.getState().getParameter (id);
                    const int steps = juce::jmax (2, q->getNumSteps());
                    const int cur = juce::roundToInt (q->getValue() * (float) (steps - 1));
                    q->setValueNotifyingHost ((float) ((cur + 1) % steps) / (float) (steps - 1));
                });
            }
        }

        // Preset change (the preset browser, the host's program list): to the next preset.
        // Push stays where it is, as it does for a user.
        event (presetsT, pname + " -> " + probe.getProgramName ((preset + 1) % n), [n, preset] (Session& s)
        {
            s.p.setCurrentProgram ((preset + 1) % n);
        });

        // Transport: the host stops for one block and plays again while the input carries on
        // (Levee restarts its loudness meters; the sound must not notice).
        event (restarts, pname, [] (Session& s)
        {
            s.head.playing = false;
            s.play (kBlock);
            s.head.playing = true;
            s.head.samples = 0;
        });
    }

    knobs.print();
    switches.print();
    presetsT.print();
    restarts.print();
    const int clicks = knobs.clicks + switches.clicks + presetsT.clicks + restarts.clicks;
    std::printf ("%d click(s) in %d events (limit %.2fx)\n", clicks,
                 knobs.events + switches.events + presetsT.events + restarts.events, kLimit);
    return clicks == 0 ? 0 : 1;
}

/** Null tests: every factory preset as saved (Push +6 dB), 4 s over the program, both
    channels (raw float32, left then right) to <dir>/<index>.raw. */
int renderAll (const juce::String& dir)
{
    LeveeProcessor probe;
    for (int i = 0; i < probe.getNumPrograms(); ++i)
    {
        Session s (i);
        s.play (4 * (int) kFs);
        juce::MemoryBlock raw;
        raw.append (s.l.data(), s.l.size() * sizeof (float));
        raw.append (s.r.data(), s.r.size() * sizeof (float));
        juce::File (dir + "/" + juce::String (i) + ".raw").replaceWithData (raw.getData(), raw.getSize());
        std::printf ("%d %s\n", i, probe.getProgramName (i).toRawUTF8());
    }
    return 0;
}
} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juce;
    const juce::String mode = argc > 1 ? argv[1] : "";
    if (mode == "static") return checkStatic (argc > 2 && juce::String (argv[2]) == "-v");
    if (mode == "render" && argc > 2) return renderAll (argv[2]);
    std::printf ("usage: LeveeCheck static [-v] | render <dir>\n");
    return 2;
}
