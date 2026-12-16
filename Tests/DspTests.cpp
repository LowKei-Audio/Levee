// Levee DSP tests (no JUCE). Run: LeveeTests -> non-zero exit on any failure.
//
// Covers: the loudness meter against the EBU Tech 3341 / 3342 reference cases
// (momentary, short-term, integrated with gating, LRA, mono weighting, every rate),
// true-peak accuracy (detector and meter) against a 32x reference reconstruction,
// the Spillway (latency of every chain, flat passband, clip curve, aliasing falling
// with oversampling, click-free switching, bit-exact dry path), the limiter (ceiling
// never exceeded in sample peak and in true peak, transparency below the ceiling,
// constant latency over every setting, gain law, release, auto release, stereo link,
// distortion per style, Glue's knee), Spillway relieving the limiter, Overflow,
// monitoring gain, bypass, dither and noise shaping, the DC filter, meter reset on
// transport start, NaN recovery, click-free automation of every control, repeatability
// across block sizes, every sample rate, Fill (accuracy, too quiet, too short,
// unreachable, matches a real render), 1.2's Mid/Side levee, Riverbed and the Spotify
// Loud preview limiter, and CPU cost.

#include "DSP/Fill.h"
#include "DSP/Delivery.h"
#include "DSP/LeveeEngine.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <vector>

using namespace lv;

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

constexpr double kSr = 48000.0;

struct Stereo
{
    std::vector<float> l, r;
    int size() const { return (int) l.size(); }
};

Stereo makeSignal (int n, const std::function<float (int, int)>& gen)
{
    Stereo s { std::vector<float> ((size_t) n), std::vector<float> ((size_t) n) };
    for (int i = 0; i < n; ++i) { s.l[(size_t) i] = gen (i, 0); s.r[(size_t) i] = gen (i, 1); }
    return s;
}

/** Processes a copy of `in` in blocks; `each` may change parameters before each block. */
Stereo run (LeveeEngine& e, const Stereo& in, int block = 256,
            const std::function<void (LeveeEngine&, int)>& each = nullptr, TransportInfo t = {})
{
    Stereo out = in;
    for (int i = 0; i < out.size(); i += block)
    {
        const int m = std::min (block, out.size() - i);
        if (each) each (e, i);
        e.process (out.l.data() + i, out.r.data() + i, m, t);
    }
    return out;
}

std::unique_ptr<LeveeEngine> makeEngine (EngineParams p, double sr = kSr)
{
    auto e = std::make_unique<LeveeEngine>();
    e->setParams (p);
    e->prepare (sr);
    return e;
}

float sine (int i, double f, double sr = kSr, float amp = 1.0f, double phase = 0.0)
{
    return amp * (float) std::sin (2.0 * kPi * f * i / sr + phase);
}

/** Deterministic noise in [-1, 1]. */
struct Noise
{
    uint32_t s = 12345u;
    float next() { s = s * 1664525u + 1013904223u; return (float) ((s >> 8) & 0xFFFFFF) / 8388608.0f - 1.0f; }
};

/** Music-like test material: kick + snare + hats + bass + pad, with level changes. */
Stereo music (int n, double sr = kSr, float level = 0.5f, uint32_t seed = 7u)
{
    Noise noise; noise.s = seed;
    Stereo s { std::vector<float> ((size_t) n), std::vector<float> ((size_t) n) };
    const int beat = (int) (sr * 60.0 / 92.0);   // 92 BPM
    float hatEnv = 0.0f, snareEnv = 0.0f, kickEnv = 0.0f, kickPhase = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const int b = i % beat;
        const int bar = (i / beat) % 4;
        if (b == 0) { kickEnv = 1.0f; kickPhase = 0.0f; }
        if (b == 0 && (bar == 1 || bar == 3)) snareEnv = 1.0f;
        if (b % (beat / 2) == 0) hatEnv = 0.6f;
        kickEnv *= 0.9995f; snareEnv *= 0.9990f; hatEnv *= 0.997f;
        kickPhase += (float) (2.0 * kPi * (45.0 + 120.0 * kickEnv * kickEnv) / sr);
        const float kick = 0.9f * kickEnv * std::sin (kickPhase);
        const float sn = 0.5f * snareEnv * noise.next();
        const float hat = 0.12f * hatEnv * noise.next();
        const float bass = 0.25f * sine (i, 55.0 * (bar == 2 ? 1.5 : 1.0), sr);
        const float pad = 0.08f * (sine (i, 220.0, sr) + sine (i, 277.2, sr) + sine (i, 329.6, sr));
        const float swell = 0.75f + 0.25f * (float) std::sin (2.0 * kPi * i / (sr * 7.0));
        const float m = level * swell * (kick + sn + hat + bass + pad);
        s.l[(size_t) i] = m + 0.05f * level * noise.next();
        s.r[(size_t) i] = m * 0.95f + 0.05f * level * noise.next();
    }
    return s;
}

float peakOf (const std::vector<float>& v, int from = 0)
{
    float p = 0.0f;
    for (size_t i = (size_t) from; i < v.size(); ++i) p = std::max (p, std::abs (v[i]));
    return p;
}

/** Band-limits a signal to ~20 kHz (at 48 kHz), like any real recording chain does. */
std::vector<float> bandLimit (const std::vector<float>& x, double sr = kSr)
{
    auto h = kaiserSinc (255, 19500.0 / sr, 9.0);
    double sum = 0.0;
    for (double v : h) sum += v;
    std::vector<float> y (x.size(), 0.0f);
    for (size_t i = 0; i < x.size(); ++i)
    {
        double acc = 0.0;
        for (size_t k = 0; k < h.size() && k <= i; ++k) acc += h[k] / sum * x[i - k];
        y[i] = (float) acc;
    }
    return y;
}

/** Reference true peak: 32x reconstruction with a long Kaiser sinc (independent of the plugin's filter). */
float referenceTruePeak (const std::vector<float>& x, int from = 0)
{
    constexpr int kUp = 32, kHalf = 48;   // 96 base samples of support per point
    const auto h = kaiserSinc (2 * kHalf * kUp + 1, 0.5 / kUp, 10.0);
    float peak = 0.0f;
    const int n = (int) x.size();
    for (int i = std::max (from, kHalf); i < n - kHalf; ++i)
        for (int ph = 0; ph < kUp; ++ph)
        {
            double acc = 0.0;
            // y(i + ph/kUp) = sum_k x[k] * kUp * h(centre + (i - k) * kUp + ph)
            for (int k = i - kHalf + 1; k <= i + kHalf; ++k)
            {
                const int idx = kHalf * kUp + (i - k) * kUp + ph;
                if (idx >= 0 && idx < (int) h.size()) acc += x[(size_t) k] * kUp * h[(size_t) idx];
            }
            peak = std::max (peak, (float) std::abs (acc));
        }
    return peak;
}

/** Magnitude of one frequency (Goertzel), normalised to amplitude. */
double goertzel (const std::vector<float>& x, int from, int len, double f, double sr = kSr)
{
    const double w = 2.0 * kPi * f / sr, c = 2.0 * std::cos (w);
    double s1 = 0.0, s2 = 0.0;
    for (int i = 0; i < len; ++i)
    {
        // Hann window: leakage from a strong fundamental stays out of the harmonic bins.
        const double win = 0.5 - 0.5 * std::cos (2.0 * kPi * i / (len - 1));
        const double s0 = x[(size_t) (from + i)] * win + c * s1 - s2;
        s2 = s1; s1 = s0;
    }
    return std::sqrt (s1 * s1 + s2 * s2 - c * s1 * s2) * 4.0 / len;
}

double dB (double x) { return 20.0 * std::log10 (std::max (x, 1.0e-12)); }

EngineParams baseParams()
{
    EngineParams p;
    p.ceilingDb = -1.0f;
    p.truePeak = true;
    return p;
}

// =====================================================================================
void testLoudnessMeter()
{
    section ("Loudness meter (EBU Tech 3341 / 3342)");
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        auto measure = [sr] (const std::vector<std::pair<double, double>>& parts, int channels = 2)
        {
            LoudnessMeter m;
            m.prepare (sr);
            m.setChannels (channels);
            int t = 0;
            for (auto [db, seconds] : parts)
            {
                const float a = (float) std::pow (10.0, db / 20.0);
                const int n = (int) (seconds * sr);
                for (int i = 0; i < n; ++i, ++t) { const float v = sine (t, 1000.0, sr, a); m.push (v, v); }
            }
            return m;
        };

        auto m1 = measure ({ { -23.0, 20.0 } });
        CHECK (std::abs (m1.integrated() + 23.0) < 0.1, "%.0f Hz: -23 dBFS stereo sine -> %.2f LUFS integrated", sr, m1.integrated());
        CHECK (std::abs (m1.momentary() + 23.0) < 0.1, "%.0f Hz: momentary %.2f", sr, m1.momentary());
        CHECK (std::abs (m1.shortTerm() + 23.0) < 0.1, "%.0f Hz: short-term %.2f", sr, m1.shortTerm());

        auto m2 = measure ({ { -33.0, 20.0 } });
        CHECK (std::abs (m2.integrated() + 33.0) < 0.1, "%.0f Hz: -33 dBFS -> %.2f", sr, m2.integrated());

        // Case 3: -36 / -23 / -36 dBFS for 10 / 60 / 10 s -> -23 LUFS (relative gate).
        auto m3 = measure ({ { -36.0, 10.0 }, { -23.0, 60.0 }, { -36.0, 10.0 } });
        CHECK (std::abs (m3.integrated() + 23.0) < 0.1, "%.0f Hz: gating case 3 -> %.2f", sr, m3.integrated());

        // Case 4: -72 / -36 / -23 / -36 / -72 (10/10/60/10/10 s) -> -23 (absolute gate too).
        auto m4 = measure ({ { -72.0, 10.0 }, { -36.0, 10.0 }, { -23.0, 60.0 }, { -36.0, 10.0 }, { -72.0, 10.0 } });
        CHECK (std::abs (m4.integrated() + 23.0) < 0.1, "%.0f Hz: gating case 4 -> %.2f", sr, m4.integrated());

        // Case 5: -26 / -20 / -26 (20 / 20.1 / 20 s) -> -23.
        auto m5 = measure ({ { -26.0, 20.0 }, { -20.0, 20.1 }, { -26.0, 20.0 } });
        CHECK (std::abs (m5.integrated() + 23.0) < 0.1, "%.0f Hz: gating case 5 -> %.2f", sr, m5.integrated());

        // Mono: one channel at -23 dBFS weighs 3 dB less.
        auto mm = measure ({ { -23.0, 10.0 } }, 1);
        CHECK (std::abs (mm.integrated() + 26.01) < 0.1, "%.0f Hz: mono -> %.2f (expected -26.0)", sr, mm.integrated());

        // LRA (Tech 3342 cases 1 and 2).
        auto r1 = measure ({ { -20.0, 20.0 }, { -30.0, 20.0 } });
        CHECK (std::abs (r1.range() - 10.0) < 1.0, "%.0f Hz: LRA case 1 = %.2f (expected 10)", sr, r1.range());
        auto r2 = measure ({ { -20.0, 20.0 }, { -15.0, 20.0 } });
        CHECK (std::abs (r2.range() - 5.0) < 1.0, "%.0f Hz: LRA case 2 = %.2f (expected 5)", sr, r2.range());
    }

    // Silence never produces a reading; reset clears.
    LoudnessMeter m;
    m.prepare (kSr);
    for (int i = 0; i < 48000 * 3; ++i) m.push (0.0f, 0.0f);
    CHECK (m.integrated() <= LoudnessMeter::kFloor + 1.0 && m.gatedBlocks() == 0, "silence -> no integrated value");
    for (int i = 0; i < 48000 * 3; ++i) { const float v = sine (i, 1000.0, kSr, 0.1f); m.push (v, v); }
    CHECK (m.integrated() > -30.0, "after signal: %.2f", m.integrated());
    m.reset();
    CHECK (m.integrated() <= LoudnessMeter::kFloor + 1.0 && m.seconds() == 0.0, "reset clears");
}

// =====================================================================================
void testTruePeak()
{
    section ("True peak: detector and meter vs a 32x reference");
    for (double sr : { 44100.0, 48000.0 })
        for (double f : { 997.0, 5003.0, 10007.0, 15013.0, 18997.0, 19997.0 })
        {
            if (f > 0.45 * sr) continue;
            for (double phase : { 0.1, 0.77, 1.9 })
            {
                const int n = 6000;
                std::vector<float> x ((size_t) n);
                for (int i = 0; i < n; ++i) x[(size_t) i] = sine (i, f, sr, 1.0f, phase);
                TruePeakDetector det;
                TruePeakMeter meter;
                float d = 0.0f, mtr = 0.0f;
                for (int i = 0; i < n; ++i)
                {
                    const float a = det.push (x[(size_t) i]);
                    const float b = meter.push (x[(size_t) i]);
                    if (i > 1000) { d = std::max (d, a); mtr = std::max (mtr, b); }
                }
                // The detector's filter is widened on purpose: it may over-read near Nyquist
                // (the limiter then works a touch harder), but must never under-read.
                const double over = f / sr > 0.38 ? 0.8 : 0.08;
                CHECK (dB (d) > -0.08 && dB (d) < over, "detector %.0f Hz @%.0f: %.3f dB (true 0)", f, sr, dB (d));
                CHECK (dB (mtr) < 0.1 && dB (mtr) > -0.7, "meter %.0f Hz @%.0f: %.3f dB", f, sr, dB (mtr));
            }
        }

    // Alignment: an impulse is reported around the sample it hit, kDelay steps later.
    TruePeakDetector det;
    int at = -1;
    float best = 0.0f;
    for (int i = 0; i < 100; ++i)
    {
        const float v = det.push (i == 10 ? 1.0f : 0.0f);
        if (v > best) { best = v; at = i; }
    }
    CHECK (at - 10 >= TruePeakDetector::kDelay - 1 && at - 10 <= TruePeakDetector::kDelay, "impulse reported %d steps later (kDelay %d)", at - 10, TruePeakDetector::kDelay);

    // The reference itself: a sine whose samples miss the peak.
    std::vector<float> x (4000);
    for (int i = 0; i < 4000; ++i) x[(size_t) i] = sine (i, 12000.0, kSr, 1.0f, 0.785398);
    CHECK (std::abs (dB (referenceTruePeak (x, 200)) ) < 0.02, "reference TP of a 12 kHz sine at 45 degrees: %.3f dB", dB (referenceTruePeak (x, 200)));
    CHECK (dB (peakOf (x)) < -2.5, "its sample peak is %.2f dB (inter-sample peaks exist)", dB (peakOf (x)));
}

// =====================================================================================
void testSpillway()
{
    section ("Spillway: latency, passband, curve, aliasing, switching");
    for (auto src : { Spillway::Chain2, Spillway::Chain4, Spillway::Chain8, Spillway::Dry })
    {
        Spillway s;
        s.prepare (kSr);
        s.snapToSource (src);
        s.setClip (100.0f, 0.5f);   // threshold far above: no clipping
        int at = -1;
        float best = 0.0f;
        for (int i = 0; i < 200; ++i)
        {
            float dry;
            const float y = s.process (i == 20 ? 1.0f : 0.0f, dry);
            if (std::abs (y) > best) { best = std::abs (y); at = i - 20; }
        }
        CHECK (at == Spillway::kLatency, "source %d: impulse at %d (expected %d)", (int) src, at, Spillway::kLatency);

        // Flat passband up to 18 kHz (and bit-exact on the dry path).
        for (double f : { 100.0, 1000.0, 10000.0, 18000.0 })
        {
            Spillway t;
            t.prepare (kSr);
            t.snapToSource (src);
            t.setClip (100.0f, 0.5f);
            std::vector<float> y (9600);
            for (int i = 0; i < 9600; ++i) { float dry; y[(size_t) i] = t.process (sine (i, f, kSr, 0.5f), dry); }
            const double g = goertzel (y, 2400, 7200, f) / 0.5;
            CHECK (std::abs (dB (g)) < 0.05, "source %d: %.0f Hz gain %.3f dB", (int) src, f, dB (g));
            if (src == Spillway::Dry)
            {
                bool exact = true;
                for (int i = Spillway::kLatency; i < 9600; ++i)
                    if (y[(size_t) i] != sine (i - Spillway::kLatency, f, kSr, 0.5f)) { exact = false; break; }
                CHECK (exact, "dry path is a bit-exact delay");
            }
        }
    }

    // Clip curve.
    Spillway c;
    c.setClip (0.5f, 0.0f);
    CHECK (c.clip (0.4f) == 0.4f && c.clip (2.0f) == 0.5f && c.clip (-2.0f) == -0.5f, "hard clip");
    c.setClip (0.5f, 1.0f);
    CHECK (c.clip (0.2f) == 0.2f, "soft: linear below half the threshold");
    CHECK (c.clip (0.4f) < 0.4f && c.clip (0.4f) > 0.3f && c.clip (5.0f) <= 0.5f + 1e-6f, "soft: bends above the knee, never past the threshold");
    float prev = 0.0f;
    bool monotonic = true;
    for (int i = 0; i <= 1000; ++i) { const float v = c.clip (i * 0.005f); if (v < prev) monotonic = false; prev = v; }
    CHECK (monotonic, "soft curve is monotonic");

    // Aliasing: a 7 kHz sine clipped 12 dB hard. Harmonics above Nyquist fold back to
    // non-harmonic frequencies; more oversampling -> less of them.
    auto aliasDb = [] (Spillway::Source src)
    {
        Spillway s;
        s.prepare (kSr);
        s.snapToSource (src);
        s.setClip (0.25f, 0.0f);
        const int n = 48000;
        std::vector<float> y ((size_t) n);
        for (int i = 0; i < n; ++i) { float dry; y[(size_t) i] = s.process (sine (i, 7000.0, kSr, 1.0f), dry); }
        // Harmonics of 7 kHz above Nyquist fold onto the 1 kHz grid (gcd of 7k and 48k). The real
        // harmonics are 7, 14 (none: the clip is symmetric) and 21 kHz; everything else is aliasing.
        double worst = 0.0;
        for (int k = 1; k <= 23; ++k)
            if (k != 7 && k != 14 && k != 21) worst = std::max (worst, goertzel (y, 4800, 38400, 1000.0 * k));
        return dB (worst);
    };
    const double a2 = aliasDb (Spillway::Chain2), a4 = aliasDb (Spillway::Chain4), a8 = aliasDb (Spillway::Chain8);
    std::printf ("  aliasing: 2x %.1f dB, 4x %.1f dB, 8x %.1f dB\n", a2, a4, a8);
    CHECK (a4 < a2 - 6.0 && a8 < a4 - 6.0, "aliasing falls with oversampling (2x %.1f, 4x %.1f, 8x %.1f)", a2, a4, a8);
    CHECK (a8 < -65.0, "8x aliasing below -65 dB on a 12 dB hard clip of 7 kHz (%.1f)", a8);

    // Switching between every pair of sources mid-signal: no jump.
    Spillway s;
    s.prepare (kSr);
    s.setClip (0.4f, 0.5f);
    float last = 0.0f, worstJump = 0.0f;
    const Spillway::Source seq[] { Spillway::Dry, Spillway::Chain2, Spillway::Chain8, Spillway::Chain4, Spillway::Dry, Spillway::Chain8 };
    for (int i = 0; i < 48000; ++i)
    {
        if (i % 7000 == 3000) s.setSource (seq[(i / 7000) % 6]);
        float dry;
        const float y = s.process (sine (i, 150.0, kSr, 0.6f), dry);
        if (i > 200) worstJump = std::max (worstJump, std::abs (y - last));
        last = y;
    }
    CHECK (worstJump < 0.03f, "source switches are smooth (largest step %.4f)", worstJump);
}

// =====================================================================================
void testCeiling()
{
    section ("Limiter: the ceiling is never crossed");
    struct Case { const char* name; std::function<float (int, int)> gen; };
    Noise noise;
    std::vector<float> rawBursts (48000 * 2);
    for (size_t i = 0; i < rawBursts.size(); ++i) rawBursts[i] = ((i / 2400) % 3 == 0 ? 4.0f : 0.3f) * noise.next();
    const auto bursts = bandLimit (rawBursts);
    auto drums = music (48000 * 4, kSr, 2.0f);
    drums.l = bandLimit (drums.l);
    drums.r = bandLimit (drums.r);
    const std::vector<Case> cases {
        { "noise bursts +12 dB", [&] (int i, int) { return bursts[(size_t) i % bursts.size()]; } },
        { "square 1 kHz +10 dB", [] (int i, int) { return (i / 24) % 2 ? 3.0f : -3.0f; } },
        { "sine 19 kHz +6 dB",   [] (int i, int) { return sine (i, 19000.0, kSr, 2.0f, 0.3); } },
        { "sine 11.3 kHz +6 dB", [] (int i, int) { return sine (i, 11300.0, kSr, 2.0f, 0.7); } },
        { "music +6 dB",         [&] (int i, int c) { return (c == 0 ? drums.l : drums.r)[(size_t) i % drums.l.size()]; } },
        { "single-sample spikes", [] (int i, int) { return i % 5000 == 1234 ? 8.0f : 0.1f * sine (i, 300.0); } },
    };

    for (int style = 0; style < kNumStyles; ++style)
        for (bool tp : { false, true })
            for (const auto& cs : cases)
            {
                auto p = baseParams();
                p.style = (Style) style;
                p.truePeak = tp;
                p.ceilingDb = -1.0f;
                p.pushDb = 3.0f;
                auto e = makeEngine (p);
                const auto in = makeSignal (48000 * 2, cs.gen);
                const auto out = run (*e, in, 333);
                const float ceil = dbToGain (-1.0f);
                const float sp = std::max (peakOf (out.l), peakOf (out.r));
                CHECK (sp <= ceil * 1.00001f, "%s, %s, TP %d: sample peak %.3f dB over -1", styleDef ((Style) style).name, cs.name, (int) tp, dB (sp));
                CHECK (e->getVisualState().clampCount.load() == 0, "%s, %s, TP %d: safety clamp hit %u times",
                       styleDef ((Style) style).name, cs.name, (int) tp, e->getVisualState().clampCount.load());
                if (tp && (style == 0 || style == 2))   // the reference reconstruction is slow: two styles
                {
                    const float ref = std::max (referenceTruePeak (out.l, 2000), referenceTruePeak (out.r, 2000));
                    CHECK (dB (ref) <= -1.0 + 0.05, "%s, %s: true peak %.3f dBTP (ceiling -1)", styleDef ((Style) style).name, cs.name, dB (ref));
                }
            }

    // White noise right up to Nyquist (synthetic: recordings roll off above ~20 kHz). Content
    // that close to fs/2 is rebuilt differently by every DAC filter. True-peak compliance is
    // defined by the BS.1770-4 meter (what loudness tools and delivery checks use): Levee meets
    // it. The ideal (brick-wall) reconstruction is reported for the record.
    for (float burst : { 1.6f, 4.0f })
    {
        auto p = baseParams();
        Noise wn;
        auto e = makeEngine (p);
        const auto in = makeSignal (48000 * 2, [&] (int i, int) { return ((i / 2400) % 3 == 0 ? burst : 0.3f) * wn.next(); });
        const auto out = run (*e, in, 333);
        const float ref = referenceTruePeak (out.l, 2000);
        TruePeakMeter meter;
        float bs1770 = 0.0f;
        for (size_t i = 0; i < out.l.size(); ++i) { const float v = meter.push (out.l[i]); if (i > 2000) bs1770 = std::max (bs1770, v); }
        std::printf ("  full-band white noise, peaks %+.0f dB over: %.3f dBTP (BS.1770-4 meter), %.3f dB ideal reconstruction\n",
                     dB (burst) + 1.0, dB (bs1770), dB (ref));
        CHECK (dB (bs1770) <= -1.0 + 0.02, "full-band noise: %.3f dBTP on a BS.1770-4 meter", dB (bs1770));
    }
}

// =====================================================================================
void testTransparencyAndLatency()
{
    section ("Limiter: transparent below the ceiling, constant latency");
    // Bit-exact delay when nothing reaches the ceiling (Spillway off, DC off, Push 0).
    auto p = baseParams();
    auto e = makeEngine (p);
    const int L = e->getLatencySamples();
    const auto in = makeSignal (24000, [] (int i, int c) { return sine (i, c ? 440.0 : 1000.0, kSr, 0.3f); });
    const auto out = run (*e, in, 128);
    bool exact = true;
    for (int i = L; i < 24000; ++i)
        if (out.l[(size_t) i] != in.l[(size_t) (i - L)] || out.r[(size_t) i] != in.r[(size_t) (i - L)]) { exact = false; break; }
    CHECK (exact, "below the ceiling the output is the input, delayed %d samples, bit for bit", L);
    CHECK (L == Spillway::kLatency + TruePeakDetector::kDelay + PrecisePeakDetector::kDelay + 240 + 36, "latency at 48 kHz = %d", L);

    // After automation glides back (Push 0, Bypass off), the output is bit-exact again: the
    // smoothers land exactly on their targets instead of stalling a hair short.
    {
        auto pp = baseParams();
        auto en = makeEngine (pp);
        pp.pushDb = -6.0f;
        en->setParams (pp);
        run (*en, makeSignal (9600, [] (int i, int) { return sine (i, 500.0, kSr, 0.3f); }));
        pp.pushDb = 0.0f;
        en->setParams (pp);
        run (*en, makeSignal (48000, [] (int, int) { return 0.0f; }));
        const auto later = makeSignal (24000, [] (int i, int c) { return sine (i, c ? 440.0 : 1000.0, kSr, 0.3f); });
        const auto o = run (*en, later, 128);
        bool same = true;
        for (int i = L; i < 24000; ++i) if (o.l[(size_t) i] != later.l[(size_t) (i - L)]) { same = false; break; }
        CHECK (same, "after Push glides back to 0 dB, the output is bit-exact again");
    }

    // The same latency for every setting.
    for (int style = 0; style < kNumStyles; ++style)
        for (int q = 0; q < kNumQualities; ++q)
            for (float atk : { 0.5f, 2.0f, 5.0f })
                for (float spill : { 0.0f, 0.6f })
                {
                    auto pp = baseParams();
                    pp.style = (Style) style; pp.quality = (Quality) q; pp.attackMs = atk; pp.spillway = spill;
                    auto en = makeEngine (pp);
                    CHECK (en->getLatencySamples() == L, "latency changes with settings");
                    const auto imp = makeSignal (2048, [] (int i, int) { return i == 100 ? 0.25f : 0.0f; });
                    const auto o = run (*en, imp, 64);
                    int at = -1; float best = 0.0f;
                    for (int i = 0; i < 2048; ++i) if (std::abs (o.l[(size_t) i]) > best) { best = std::abs (o.l[(size_t) i]); at = i - 100; }
                    CHECK (at == L, "style %d q %d atk %.1f spill %.1f: impulse at %d (latency %d)", style, q, atk, spill, at, L);
                }
}

// =====================================================================================
void testGainLawReleaseLink()
{
    section ("Limiter: gain law, release, auto release, link, knee");
    // A 0 dBFS sine under a -6 dB ceiling: steady output at -6 dB.
    {
        auto p = baseParams();
        p.ceilingDb = -6.0f;
        p.truePeak = false;
        auto e = makeEngine (p);
        const auto out = run (*e, makeSignal (48000, [] (int i, int) { return sine (i, 200.0); }));
        const float pk = peakOf (out.l, 24000);
        CHECK (std::abs (dB (pk) + 6.0) < 0.05, "0 dBFS sine at a -6 dB ceiling -> %.3f dB", dB (pk));
    }

    // Release: after a 0.5 s loud burst, the gain recovers; manual 100 ms vs 1000 ms.
    auto recoveryMs = [] (bool autoRel, float releaseMs, float burstSeconds)
    {
        auto p = baseParams();
        p.ceilingDb = -12.0f;
        p.truePeak = false;
        p.autoRelease = autoRel;
        p.releaseMs = releaseMs;
        auto e = makeEngine (p);
        const int burst = (int) (burstSeconds * kSr);
        const auto in = makeSignal (burst + 4 * 48000, [burst] (int i, int) { return sine (i, 300.0, kSr, i < burst ? 1.0f : 0.2f); });
        const auto out = run (*e, in, 64);
        // After the burst the quiet part (-14 dB, 2 dB under the ceiling) should come back to full level.
        const int L = e->getLatencySamples();
        const float target = 0.2f * 0.89f;   // within 1 dB of the input
        for (int i = burst + L; i < (int) out.l.size() - 160; i += 80)
            if (peakOf (std::vector<float> (out.l.begin() + i, out.l.begin() + i + 160)) >= target)
                return (double) (i - burst - L) * 1000.0 / kSr;
        return 1.0e9;
    };
    const double r100 = recoveryMs (false, 100.0f, 0.5f), r1000 = recoveryMs (false, 1000.0f, 0.5f);
    std::printf ("  release: 100 ms -> back in %.0f ms; 1000 ms -> %.0f ms\n", r100, r1000);
    CHECK (r100 < r1000 && r100 < 600.0 && r1000 > 1500.0 && r1000 < 4000.0, "release time is respected (%.0f, %.0f ms)", r100, r1000);

    // Auto: a short hit recovers fast; long limiting recovers slower (no pumping on dense parts).
    const double shortHit = recoveryMs (true, 200.0f, 0.02f), longPart = recoveryMs (true, 200.0f, 2.0f);
    std::printf ("  auto release: after a 20 ms hit %.0f ms, after 2 s %.0f ms\n", shortHit, longPart);
    CHECK (shortHit < longPart * 0.4, "auto release: fast after hits (%.0f ms), slow after sustained limiting (%.0f ms)", shortHit, longPart);

    // Link.
    for (float link : { 0.0f, 1.0f })
    {
        auto p = baseParams();
        p.ceilingDb = -6.0f;
        p.link = link;
        auto e = makeEngine (p);
        const auto out = run (*e, makeSignal (48000, [] (int i, int c) { return c == 0 ? sine (i, 200.0) : sine (i, 300.0, kSr, 0.3f); }));
        const float right = peakOf (out.r, 24000);
        if (link == 0.0f) CHECK (std::abs (dB (right / 0.3f)) < 0.05, "link 0: the quiet side is untouched (%.2f dB)", dB (right / 0.3f));
        else              CHECK (dB (right / 0.3f) < -5.0, "link 100%%: the quiet side follows (%.2f dB)", dB (right / 0.3f));
    }

    // Glue's knee: a sine 1.5 dB under the ceiling is touched by Glue only.
    for (int style : { (int) Style::Clear, (int) Style::Glue })
    {
        auto p = baseParams();
        p.ceilingDb = -1.0f;
        p.truePeak = false;
        p.style = (Style) style;
        auto e = makeEngine (p);
        const float a = dbToGain (-2.5f);
        const auto out = run (*e, makeSignal (48000, [a] (int i, int) { return sine (i, 200.0, kSr, a); }));
        const double gr = dB (peakOf (out.l, 24000) / a);
        if (style == (int) Style::Glue) CHECK (gr < -0.2, "Glue compresses into the knee (%.2f dB)", gr);
        else                            CHECK (std::abs (gr) < 0.001, "Clear leaves it alone (%.3f dB)", gr);
    }
}

// =====================================================================================
void testDistortion()
{
    section ("Limiter: distortion per style (100 Hz sine, 6 dB of limiting)");
    double clearThd = 0.0, safeThd = 0.0, loudThd = 0.0, punchThd = 0.0, edgeThd = 0.0, smoothThd = 0.0;
    for (int style = 0; style < kNumStyles; ++style)
    {
        auto p = baseParams();
        p.style = (Style) style;
        p.ceilingDb = -6.0f;
        p.truePeak = false;
        auto e = makeEngine (p);
        const auto out = run (*e, makeSignal (96000, [] (int i, int) { return sine (i, 100.0); }));
        const double f0 = goertzel (out.l, 48000, 38400, 100.0);
        double h = 0.0;
        for (int k = 2; k <= 9; ++k) { const double a = goertzel (out.l, 48000, 38400, 100.0 * k); h += a * a; }
        const double thd = dB (std::sqrt (h) / f0);
        std::printf ("  %-5s THD %.1f dB\n", styleDef ((Style) style).name, thd);
        // Punch, Loud and Edge trade a little distortion for loudness or attack, like every
        // "aggressive" limiter; Edge must still be no dirtier than Punch on a sustained tone.
        const bool fast = style == (int) Style::Punch || style == (int) Style::Loud || style == (int) Style::Edge;
        CHECK (thd < (fast ? -35.0 : -55.0), "%s: THD %.1f dB", styleDef ((Style) style).name, thd);
        if (style == (int) Style::Clear) clearThd = thd;
        if (style == (int) Style::Safe) safeThd = thd;
        if (style == (int) Style::Loud) loudThd = thd;
        if (style == (int) Style::Punch) punchThd = thd;
        if (style == (int) Style::Edge) edgeThd = thd;
        if (style == (int) Style::Smooth) smoothThd = thd;
    }
    CHECK (edgeThd <= punchThd + 0.5, "Edge no dirtier than Punch (%.1f, %.1f)", edgeThd, punchThd);
    CHECK (smoothThd <= clearThd, "Smooth cleaner than Clear (%.1f, %.1f)", smoothThd, clearThd);
    CHECK (safeThd <= clearThd + 0.5 && clearThd <= loudThd + 0.5, "Safe <= Clear <= Loud distortion (%.1f, %.1f, %.1f)", safeThd, clearThd, loudThd);
}

// =====================================================================================
void testSpillwayInEngine()
{
    section ("Spillway relieves the limiter; Overflow; monitoring; bypass");
    const auto in = music (48000 * 6, kSr, 1.2f);
    float maxGr = 0.0f;
    auto grWith = [&] (float spill)
    {
        auto p = baseParams();
        p.spillway = spill;
        p.pushDb = 4.0f;
        auto e = makeEngine (p);
        e->setLightMetering (true);   // collects the stats
        const auto out = run (*e, in, 512);
        CHECK (std::max (peakOf (out.l), peakOf (out.r)) <= dbToGain (-1.0f) * 1.00001f, "Spillway %.0f%%: still under the ceiling", spill * 100.0f);
        maxGr = e->stats().grMaxDb;
        return e->stats().averageDb();
    };
    const double g0 = grWith (0.0f);
    const float m0 = maxGr;
    const double g1 = grWith (0.7f);
    const float m1 = maxGr;
    std::printf ("  limiter gain reduction: Spillway 0%% avg %.2f max %.2f dB; 70%% avg %.2f max %.2f dB\n", g0, m0, g1, m1);
    CHECK (g1 > g0 + 0.15 && m1 > m0 + 1.0, "Spillway takes work off the limiter (avg %.2f vs %.2f, max %.2f vs %.2f dB)", g1, g0, m1, m0);

    // Overflow: below the ceiling (nothing removed) it is silent; above, it is what was removed.
    {
        auto p = baseParams();
        p.overflow = true;
        auto e = makeEngine (p);
        const auto quiet = run (*e, makeSignal (24000, [] (int i, int) { return sine (i, 440.0, kSr, 0.3f); }));
        CHECK (peakOf (quiet.l, 2000) < 1.0e-6f, "Overflow of an untouched signal is silent (%.2e)", peakOf (quiet.l, 2000));

        auto p2 = baseParams();
        auto e2 = makeEngine (p2);
        p2.overflow = true;
        auto e3 = makeEngine (p2);
        const auto loud = makeSignal (48000, [] (int i, int) { return sine (i, 200.0); });
        const auto normal = run (*e2, loud);
        const auto delta = run (*e3, loud);
        const int L = e2->getLatencySamples();
        float worst = 0.0f;
        for (int i = 24000; i < 48000; ++i)
            worst = std::max (worst, std::abs (normal.l[(size_t) i] + delta.l[(size_t) i] - loud.l[(size_t) (i - L)]));
        CHECK (worst < 1.0e-5f, "output + Overflow = input (delayed): %.2e", worst);
    }

    // Monitoring gain (Match / Preview) after the ceiling.
    {
        auto p = baseParams();
        p.monitorGainDb = -6.0f;
        auto e = makeEngine (p);
        const auto out = run (*e, makeSignal (24000, [] (int i, int) { return sine (i, 440.0, kSr, 0.3f); }));
        CHECK (std::abs (dB (peakOf (out.l, 6000) / 0.3) + 6.0) < 0.02, "monitor gain -6 dB: %.2f dB", dB (peakOf (out.l, 6000) / 0.3));
    }

    // Bypass: exactly the delayed input, even while limiting would be heavy.
    {
        auto p = baseParams();
        p.bypass = true;
        p.pushDb = 12.0f;
        auto e = makeEngine (p);
        const auto in2 = makeSignal (24000, [] (int i, int) { return sine (i, 440.0); });
        const auto out = run (*e, in2);
        const int L = e->getLatencySamples();
        bool exact = true;
        for (int i = L; i < 24000; ++i) if (out.l[(size_t) i] != in2.l[(size_t) (i - L)]) { exact = false; break; }
        CHECK (exact, "bypass is the input, delayed, bit for bit");
    }
}

// =====================================================================================
void testDitherDcAndReset()
{
    section ("Dither, noise shaping, DC filter, meter reset, NaN recovery");
    // 16-bit: every output sample sits on the 16-bit grid; silence becomes low noise.
    auto ditherRun = [] (bool shaping)
    {
        auto p = baseParams();
        p.dither = Dither::Bits16;
        p.noiseShaping = shaping;
        auto e = makeEngine (p);
        return run (*e, makeSignal (48000, [] (int i, int) { return sine (i, 1000.0, kSr, 0.25f); }));
    };
    const auto d = ditherRun (false);
    bool onGrid = true;
    for (float v : d.l) if (std::abs (v * 32768.0f - std::round (v * 32768.0f)) > 1.0e-3f) { onGrid = false; break; }
    CHECK (onGrid, "16-bit dither output is on the 16-bit grid");
    // Error vs the undithered signal: TPDF noise of about 1 LSB RMS (~ -93 dBFS).
    {
        auto p = baseParams();
        auto e = makeEngine (p);
        const auto clean = run (*e, makeSignal (48000, [] (int i, int) { return sine (i, 1000.0, kSr, 0.25f); }));
        double sq = 0.0;
        for (int i = 4000; i < 48000; ++i) { const double err = d.l[(size_t) i] - clean.l[(size_t) i]; sq += err * err; }
        const double rmsDb = dB (std::sqrt (sq / 44000.0));
        CHECK (rmsDb > -100.0 && rmsDb < -88.0, "TPDF dither noise %.1f dBFS RMS", rmsDb);

        // Noise shaping pushes the noise up in frequency: less at 1-3 kHz, more near 20 kHz.
        const auto s = ditherRun (true);
        std::vector<float> nf (48000), ns (48000);
        for (int i = 0; i < 48000; ++i) { nf[(size_t) i] = d.l[(size_t) i] - clean.l[(size_t) i]; ns[(size_t) i] = s.l[(size_t) i] - clean.l[(size_t) i]; }
        double lowF = 0, lowS = 0, highF = 0, highS = 0;
        for (double f = 1500.0; f <= 3000.0; f += 250.0) { lowF += goertzel (nf, 4000, 32768, f); lowS += goertzel (ns, 4000, 32768, f); }
        for (double f = 18000.0; f <= 21000.0; f += 500.0) { highF += goertzel (nf, 4000, 32768, f); highS += goertzel (ns, 4000, 32768, f); }
        CHECK (lowS < lowF && highS > highF, "noise shaping moves noise up (low %.2e -> %.2e, high %.2e -> %.2e)", lowF, lowS, highF, highS);
    }

    // DC filter.
    {
        auto p = baseParams();
        p.dcFilter = true;
        auto e = makeEngine (p);
        const auto out = run (*e, makeSignal (96000, [] (int i, int) { return 0.2f + sine (i, 1000.0, kSr, 0.2f); }));
        double mean = 0.0;
        for (int i = 48000; i < 96000; ++i) mean += out.l[(size_t) i];
        mean /= 48000.0;
        CHECK (std::abs (mean) < 0.002, "DC filter removes a 0.2 offset (left %.4f)", mean);
    }

    // Meter reset on transport start (and on request).
    {
        auto p = baseParams();
        auto e = makeEngine (p);
        const auto sig = makeSignal (48000 * 2, [] (int i, int) { return sine (i, 1000.0, kSr, 0.1f); });
        TransportInfo stopped { false, true }, playing { true, true };
        run (*e, sig, 512, nullptr, stopped);
        const double before = e->outputMeter().seconds();
        run (*e, makeSignal (4800, [] (int i, int) { return sine (i, 1000.0, kSr, 0.1f); }), 512, nullptr, playing);
        CHECK (before > 1.9 && e->outputMeter().seconds() < 0.2, "transport start resets the meters (%.2f s -> %.2f s)", before, e->outputMeter().seconds());
        e->requestMeterReset();
        run (*e, makeSignal (512, [] (int, int) { return 0.0f; }), 512, nullptr, playing);
        CHECK (e->outputMeter().seconds() < 0.02, "requested reset");
    }

    // NaN / inf in: finite out, and it recovers.
    {
        auto p = baseParams();
        auto e = makeEngine (p);
        auto sig = makeSignal (24000, [] (int i, int) { return sine (i, 300.0, kSr, 0.5f); });
        sig.l[1000] = std::numeric_limits<float>::quiet_NaN();
        sig.r[1001] = std::numeric_limits<float>::infinity();
        const auto out = run (*e, sig);
        bool finite = true;
        for (float v : out.l) if (! std::isfinite (v)) finite = false;
        for (float v : out.r) if (! std::isfinite (v)) finite = false;
        CHECK (finite, "NaN/inf input -> finite output");
        CHECK (std::abs (dB (peakOf (out.l, 12000) / 0.5)) < 0.01, "and normal output afterwards");
    }
}

// =====================================================================================
void testAutomationAndRepeatability()
{
    section ("Click-free automation; repeatability; every sample rate");
    {
        auto p = baseParams();
        auto e = makeEngine (p);
        Noise rnd;
        float last = 0.0f, worst = 0.0f;
        const auto in = makeSignal (48000 * 4, [] (int i, int) { return sine (i, 180.0, kSr, 0.7f); });
        auto out = in;
        for (int i = 0; i < in.size(); i += 256)
        {
            auto q = e->getParams();
            q.pushDb = 6.0f * (rnd.next() + 1.0f);
            q.ceilingDb = -0.5f - 3.0f * (rnd.next() + 1.0f) * 0.5f;
            q.spillway = std::max (0.0f, rnd.next());
            q.clipShape = 0.5f * (rnd.next() + 1.0f);
            q.style = (Style) ((int) ((rnd.next() + 1.0f) * 0.5f * (kNumStyles - 0.01f)));
            q.quality = (Quality) ((int) ((rnd.next() + 1.0f) * 1.49f));
            q.attackMs = 0.5f + 2.25f * (rnd.next() + 1.0f);
            q.releaseMs = 20.0f + 400.0f * (rnd.next() + 1.0f);
            q.autoRelease = rnd.next() > 0.0f;
            q.truePeak = rnd.next() > -0.5f;
            q.link = 0.5f * (rnd.next() + 1.0f);
            q.releaseLink = 0.5f * (rnd.next() + 1.0f);
            e->setParams (q);
            const int m = std::min (256, in.size() - i);
            e->process (out.l.data() + i, out.r.data() + i, m);
        }
        last = out.l[1999];
        for (int i = 2000; i < out.size(); ++i) { worst = std::max (worst, std::abs (out.l[(size_t) i] - last)); last = out.l[(size_t) i]; }
        // A 180 Hz sine at <= 0 dBFS moves at most 0.024 per sample.
        CHECK (worst < 0.04f, "random automation every block: largest step %.4f", worst);
        CHECK (peakOf (out.l) <= 1.0f, "and never above full scale");
        CHECK (e->getVisualState().clampCount.load() == 0, "and the safety clamp never acts (%u hits)", e->getVisualState().clampCount.load());
    }

    // Repeatability: block size does not change a single bit.
    {
        auto p = baseParams();
        p.spillway = 0.5f;
        p.pushDb = 6.0f;
        p.dither = Dither::Bits24;
        p.noiseShaping = true;
        const auto in = music (48000 * 2, kSr, 0.8f);
        std::vector<Stereo> outs;
        for (int block : { 1, 64, 517, 4096 })
        {
            auto e = makeEngine (p);
            outs.push_back (run (*e, in, block));
        }
        bool same = true;
        for (size_t k = 1; k < outs.size(); ++k)
            if (outs[k].l != outs[0].l || outs[k].r != outs[0].r) same = false;
        CHECK (same, "bit-identical output for block sizes 1, 64, 517, 4096 (playback == bounce)");
    }

    for (double sr : { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
    {
        auto p = baseParams();
        p.pushDb = 8.0f;
        p.spillway = 0.4f;
        auto e = makeEngine (p, sr);
        const auto in = music ((int) (sr * 2), sr, 1.0f);
        const auto out = run (*e, in, 480);
        const float sp = std::max (peakOf (out.l), peakOf (out.r));
        CHECK (sp <= dbToGain (-1.0f) * 1.00001f, "%.0f Hz: under the ceiling (%.3f dB)", sr, dB (sp));
        const int expected = Spillway::kLatency + TruePeakDetector::kDelay + PrecisePeakDetector::kDelay
                           + 2 * (int) std::ceil (0.0025 * sr) + 2 * (int) std::ceil (0.000375 * sr);
        CHECK (e->getLatencySamples() == expected, "%.0f Hz: latency %d (expected %d)", sr, e->getLatencySamples(), expected);
        CHECK (e->getVisualState().clampCount.load() == 0, "%.0f Hz: no clamp hits", sr);
    }
}

// =====================================================================================
/** Largest second difference |x[n] - 2x[n-1] + x[n-2]| of both channels from `from` on. */
float sharpest (const Stereo& s, int from)
{
    float m = 0.0f;
    for (int i = std::max (2, from); i < s.size(); ++i)
    {
        const size_t k = (size_t) i;
        m = std::max ({ m, std::abs (s.l[k] - 2.0f * s.l[k - 1] + s.l[k - 2]), std::abs (s.r[k] - 2.0f * s.r[k - 1] + s.r[k - 2]) });
    }
    return m;
}

void testWindowChangesAndReleaseLink()
{
    section ("1.1: window changes (Attack, Style) and Release Link");

    // A 100 Hz tone whose level swings 10 dB three times a second: the levee is always moving,
    // which is when a window change used to click (the 1.0 glide ran the gain curve backwards).
    const auto swell = makeSignal (48000 * 3, [] (int i, int c)
    {
        const float a = dbToGain (-5.0f + 5.0f * (float) std::sin (2.0 * kPi * 3.0 * i / kSr));
        return sine (i, 100.0, kSr, a, c * 0.3);
    });
    for (bool tp : { false, true })
    {
        const char* mode = tp ? "true peak" : "sample peak";
        auto p = baseParams();
        p.ceilingDb = -6.0f;
        p.truePeak = tp;
        // The reference: the sharpest the steady sound gets, over every style at both attack extremes.
        float steady = 0.0f;
        for (int st = 0; st < kNumStyles; ++st)
            for (float atk : { 0.5f, 5.0f })
            {
                auto q = p;
                q.style = (Style) st;
                q.attackMs = atk;
                auto control = makeEngine (q);
                steady = std::max (steady, sharpest (run (*control, swell, 128), 9600));
            }

        // Attack and Style changed every 60 ms between the extremes (each change crossfades).
        auto e = makeEngine (p);
        int k = 0;
        const auto out = run (*e, swell, 128, [&k] (LeveeEngine& en, int i)
        {
            if (i % 2880 != 0) return;
            auto q = en.getParams();
            ++k;
            q.attackMs = (k & 1) ? 0.5f : 5.0f;
            q.style = (Style) (k % kNumStyles);
            en.setParams (q);
        });
        const float r = sharpest (out, 9600) / steady;
        std::printf ("  %s: %d changes of Attack and Style, sharpest %.3fx the steady sound\n", mode, k, r);
        CHECK (r < 1.25f, "%s: window and style changes stay click-free (%.3fx)", mode, r);
        const float pk = std::max (peakOf (out.l), peakOf (out.r));
        CHECK (pk <= dbToGain (-6.0f) * 1.00001f, "%s: under the ceiling through every change (%.4f dB)", mode, dB (pk));
        CHECK (e->getVisualState().clampCount.load() == 0, "%s: the crossfaded gain never needed the safety clamp", mode);
    }

    // No dropouts: every style to every other one while limiting (1.0 dropped the sound out for
    // up to a second going to or from Glue: its knee formula blew up while the knee glided).
    {
        const auto tone = makeSignal (48000, [] (int i, int) { return sine (i, 100.0, kSr, 0.9f); });
        float worst = 1.0f;
        for (int a = 0; a < kNumStyles; ++a)
            for (int b = 0; b < kNumStyles; ++b)
            {
                auto p = baseParams();
                p.ceilingDb = -6.0f;
                p.truePeak = false;
                p.style = (Style) a;
                auto e = makeEngine (p);
                const auto out = run (*e, tone, 128, [b] (LeveeEngine& en, int i) { if (i == 24064) { auto q = en.getParams(); q.style = (Style) b; en.setParams (q); } });
                // Lowest 5 ms peak after the change, against the ceiling.
                for (int i = 24064; i + 240 <= out.size(); i += 240)
                    worst = std::min (worst, peakOf (std::vector<float> (out.l.begin() + i, out.l.begin() + i + 240)) / dbToGain (-6.0f));
            }
        std::printf ("  style changes while limiting: lowest level %.2f dB under the ceiling\n", -dB (worst));
        CHECK (dB (worst) > -1.0, "no dropout on any of %d style changes (lowest %.2f dB)", kNumStyles * kNumStyles, dB (worst));
    }

    // A window change mid-song lands on the same sound a fresh start at that window makes, once
    // the release has settled (the crossfade is a route, not a different destination).
    {
        auto p = baseParams();
        p.ceilingDb = -6.0f;
        p.truePeak = false;
        p.autoRelease = false;
        p.releaseMs = 20.0f;
        auto changed = makeEngine (p);
        const auto in = makeSignal (48000 * 2, [] (int i, int) { return sine (i, 200.0, kSr, 0.9f); });
        const auto a = run (*changed, in, 256, [] (LeveeEngine& en, int i) { if (i == 24064) { auto q = en.getParams(); q.attackMs = 4.0f; en.setParams (q); } });
        p.attackMs = 4.0f;
        auto fresh = makeEngine (p);
        const auto b = run (*fresh, in, 256);
        float diff = 0.0f;
        for (int i = 72000; i < in.size(); ++i) diff = std::max (diff, std::abs (a.l[(size_t) i] - b.l[(size_t) i]));
        CHECK (diff < 1.0e-5f, "after a window change: the same output as a fresh start (%.2g)", diff);
    }

    // The ceiling moving up and down (Target buttons, automation) while the levee works: every
    // stage judges a sample against that sample's own ceiling, so the clamp never has to act
    // (1.0 read the stages' ceilings a detector delay early: hundreds of clamp corners).
    {
        auto p = baseParams();
        p.pushDb = 9.0f;
        auto e = makeEngine (p);
        const auto in = music (48000 * 3, kSr, 0.8f);
        int k = 0;
        const auto out = run (*e, in, 256, [&k] (LeveeEngine& en, int i)
        {
            if (i % 4800 != 0) return;
            auto q = en.getParams();
            q.ceilingDb = (++k & 1) ? -0.1f : -6.0f;
            en.setParams (q);
        });
        CHECK (e->getVisualState().clampCount.load() == 0, "ceiling jumps of 6 dB every 100 ms: no clamp hits (%u)", e->getVisualState().clampCount.load());
        CHECK (std::max (peakOf (out.l), peakOf (out.r)) <= dbToGain (-0.1f) * 1.00001f, "and under the highest ceiling");
    }

    // Spillway on/off and Quality changed faster than its 20 ms crossfade: each change waits
    // for the last one (1.0 restarted from the dominant path mid-fade, a step in the output).
    {
        auto p = baseParams();
        p.pushDb = 9.0f;
        p.spillway = 0.6f;
        p.ceilingDb = -3.0f;
        const auto in = makeSignal (48000 * 2, [] (int i, int) { return sine (i, 180.0, kSr, 0.7f); });
        auto e = makeEngine (p);
        int k = 0;
        const auto out = run (*e, in, 128, [&k] (LeveeEngine& en, int i)
        {
            if (i % 384 != 0) return;   // every 8 ms
            auto q = en.getParams();
            ++k;
            q.spillway = (k % 3 == 0) ? 0.0f : 0.6f;
            q.quality = (Quality) (k % kNumQualities);
            en.setParams (q);
        });
        float worst = 0.0f;
        for (int i = 9600; i < out.size(); ++i) worst = std::max (worst, std::abs (out.l[(size_t) i] - out.l[(size_t) i - 1]));
        // A 180 Hz sine at the -3 dB ceiling moves at most 0.017 per sample; clipped edges a little more.
        CHECK (worst < 0.03f, "Spillway switched every 8 ms: largest step %.4f", worst);
    }

    // Release Link. Left: 60 ms bursts at 0 dBFS every 0.4 s; right: a steady quiet tone.
    // Transient Link 0, so only the release can be shared.
    const auto bursts = makeSignal (48000 * 2, [] (int i, int c)
    {
        if (c == 1) return sine (i, 300.0, kSr, 0.3f);
        return (i % 19200) < 2880 ? sine (i, 200.0) : 0.0f;
    });
    auto rightDip = [&] (float releaseLink, Stereo* outOut = nullptr)
    {
        auto p = baseParams();
        p.ceilingDb = -6.0f;
        p.truePeak = false;
        p.link = 0.0f;
        p.releaseLink = releaseLink;
        p.releaseMs = 300.0f;
        auto e = makeEngine (p);
        const auto out = run (*e, bursts, 256);
        if (outOut != nullptr) *outOut = out;
        // Deepest drop of the right channel's 10 ms peak level after the first second.
        float lo = 1.0f;
        for (int i = 48000; i + 480 <= out.size(); i += 480)
            lo = std::min (lo, peakOf (std::vector<float> (out.r.begin() + i, out.r.begin() + i + 480)));
        CHECK (e->getVisualState().clampCount.load() == 0, "release link %.0f%%: no clamp hits", releaseLink * 100.0f);
        return dB (lo / 0.3f);
    };
    const double d0 = rightDip (0.0f), d50 = rightDip (0.5f);
    Stereo full;
    const double d100 = rightDip (1.0f, &full);
    std::printf ("  release link: right channel dips %.2f / %.2f / %.2f dB at 0 / 50 / 100%%\n", d0, d50, d100);
    CHECK (std::abs (d0) < 0.05, "release link 0: the quiet side is untouched (%.2f dB)", d0);
    CHECK (d100 < -3.0, "release link 100%%: the quiet side recovers with the loud one (%.2f dB)", d100);
    CHECK (d50 < -0.5 && d50 > d100 * 0.75, "release link 50%%: about half the shared release (%.2f dB)", d50);
    CHECK (peakOf (full.r) <= dbToGain (-6.0f) * 1.00001f || peakOf (full.r) <= 0.3f * 1.0001f, "release link: the right side never louder than it came in");
    // It shares the recovery, not the hit: the quiet side is still near full level 2 ms into a burst.
    {
        const int L = makeEngine (baseParams())->getLatencySamples();
        const int at = 2 * 19200 + L + 96;   // 2 ms into the third burst, at the output
        const float early = peakOf (std::vector<float> (full.r.begin() + at - 96, full.r.begin() + at));
        const float before = peakOf (std::vector<float> (full.r.begin() + at - 2880, full.r.begin() + at - 2400));
        CHECK (dB (early / std::max (before, 1.0e-6f)) > -1.0, "release link: the hit itself stays on its own side (%.2f dB)", dB (early / std::max (before, 1.0e-6f)));
    }

    // With full Transient Link the channels already move together: Release Link changes nothing.
    {
        auto p = baseParams();
        p.pushDb = 6.0f;
        p.link = 1.0f;
        const auto in = music (48000 * 2, kSr, 0.8f);
        p.releaseLink = 0.0f;
        auto a = makeEngine (p);
        const auto oa = run (*a, in, 256);
        p.releaseLink = 1.0f;
        auto b = makeEngine (p);
        const auto ob = run (*b, in, 256);
        CHECK (oa.l == ob.l && oa.r == ob.r, "full transient link: release link changes no bit");
    }
}

// =====================================================================================
// =====================================================================================
/** Wide stereo material: a centred kick and bass with hats and a pad spread hard left and right. */
Stereo wideMusic (int n, float level = 0.5f)
{
    auto s = music (n, kSr, level, 11u);
    Noise noise; noise.s = 99u;
    float env = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        if (i % 6000 == 0) env = 1.0f;
        env *= 0.9993f;
        const float wide = level * (0.6f * env * noise.next() + 0.15f * sine (i, 440.0));
        s.l[(size_t) i] += wide;
        s.r[(size_t) i] -= wide;
    }
    return s;
}

double rmsOf (const std::vector<float>& v, int from)
{
    double a = 0.0;
    for (size_t i = (size_t) from; i < v.size(); ++i) a += (double) v[i] * v[i];
    return std::sqrt (a / (double) (v.size() - (size_t) from));
}

void testMidSide()
{
    section ("1.2: Mid/Side limiting");
    const auto in = [] { auto w = wideMusic (48000 * 4); w.l = bandLimit (w.l); w.r = bandLimit (w.r); return w; }();

    // The ceiling holds in L/R for every link and both detectors (|L|,|R| <= |m|+|s|).
    for (bool tp : { false, true })
        for (float link : { 0.0f, 0.5f, 1.0f })
            for (float push : { 6.0f, 12.0f })
            {
                auto p = baseParams();
                p.stereoMode = StereoMode::MS;
                p.truePeak = tp;
                p.link = link;
                p.pushDb = push;
                p.ceilingDb = -1.0f;
                auto e = makeEngine (p);
                const auto out = run (*e, in, 256);
                const float pk = std::max (peakOf (out.l), peakOf (out.r));
                CHECK (pk <= dbToGain (-1.0f) * 1.00001f, "M/S %s link %.1f push %.0f: sample peak under the ceiling (%.4f dB)",
                       tp ? "TP" : "SP", link, push, dB (pk));
                CHECK (e->getVisualState().clampCount.load() == 0, "M/S %s link %.1f push %.0f: the safety clamp never acts",
                       tp ? "TP" : "SP", link, push);
                if (tp && push == 12.0f)
                {
                    // True peak against the independent 32x reference over one busy second.
                    const std::vector<float> l (out.l.begin() + 96000, out.l.begin() + 144000);
                    const std::vector<float> r (out.r.begin() + 96000, out.r.begin() + 144000);
                    const float rtp = std::max (referenceTruePeak (l), referenceTruePeak (r));
                    std::printf ("  M/S link %.1f: true peak %.3f dBTP (ceiling -1)\n", link, dB (rtp));
                    CHECK (dB (rtp) <= -1.0 + 0.05, "M/S link %.1f: true peak at the ceiling (%.3f dBTP)", link, dB (rtp));
                }
            }

    // Full Transient Link: M/S is the same levee as L/R (with sample peaks |m|+|s| = max(|L|,|R|)).
    {
        auto p = baseParams();
        p.truePeak = false;
        p.link = 1.0f;
        p.pushDb = 9.0f;
        auto a = makeEngine (p);
        p.stereoMode = StereoMode::MS;
        auto b = makeEngine (p);
        const auto oa = run (*a, in), ob = run (*b, in);
        float diff = 0.0f;
        for (int i = 0; i < in.size(); ++i)
            diff = std::max ({ diff, std::abs (oa.l[(size_t) i] - ob.l[(size_t) i]), std::abs (oa.r[(size_t) i] - ob.r[(size_t) i]) });
        CHECK (diff < 1.0e-5f, "full link: M/S and L/R give the same output (%.2g)", diff);
    }

    // Side first: with the link off, a wide transient is taken out of the sides and the centre
    // (kick, bass, vocal) keeps more of its level than in L/R mode.
    {
        auto p = baseParams();
        p.link = 0.0f;
        p.pushDb = 9.0f;
        auto lr = makeEngine (p);
        p.stereoMode = StereoMode::MS;
        auto ms = makeEngine (p);
        const auto olr = run (*lr, in), oms = run (*ms, in);
        auto midOf = [] (const Stereo& s) { std::vector<float> m (s.l.size()); for (size_t i = 0; i < m.size(); ++i) m[i] = 0.5f * (s.l[i] + s.r[i]); return m; };
        const double mLr = rmsOf (midOf (olr), 24000), mMs = rmsOf (midOf (oms), 24000);
        std::printf ("  link 0: centre level %.2f dB in M/S vs L/R\n", dB (mMs / mLr));
        CHECK (mMs > mLr * dbToGain (0.5f), "M/S keeps the centre louder than L/R (%+.2f dB)", dB (mMs / mLr));
    }

    // Switching between L/R and M/S while limiting: crossfaded, click-free, under the ceiling.
    for (bool tp : { false, true })
    {
        auto p = baseParams();
        p.truePeak = tp;
        p.link = 0.3f;
        p.pushDb = 9.0f;
        float steady = 0.0f;
        for (auto m : { StereoMode::LR, StereoMode::MS })
        {
            auto q = p; q.stereoMode = m;
            auto c = makeEngine (q);
            steady = std::max (steady, sharpest (run (*c, in, 128), 9600));
        }
        auto e = makeEngine (p);
        int k = 0;
        const auto out = run (*e, in, 128, [&k] (LeveeEngine& en, int i)
        {
            if (i % 2880 != 0) return;
            auto q = en.getParams();
            q.stereoMode = (++k & 1) ? StereoMode::MS : StereoMode::LR;
            en.setParams (q);
        });
        const float r = sharpest (out, 9600) / steady;
        const float pk = std::max (peakOf (out.l), peakOf (out.r));
        std::printf ("  %s: %d Stereo switches, sharpest %.3fx the steady sound\n", tp ? "true peak" : "sample peak", k, r);
        CHECK (r < 1.25f, "Stereo switches stay click-free (%.3fx)", r);
        CHECK (pk <= dbToGain (-1.0f) * 1.00001f, "under the ceiling through every Stereo switch (%.4f dB)", dB (pk));
        CHECK (e->getVisualState().clampCount.load() == 0, "Stereo switches never need the safety clamp");
    }
}

void testRiverbed()
{
    section ("1.2: Riverbed (low-end anchor)");
    // A heavy 50 Hz bass under hats: pushed hard, the levee pumps the bass and the wave folds into harmonics.
    Noise noise;
    const auto in = makeSignal (48000 * 4, [&noise] (int i, int)
    {
        const float hats = (i % 6000 < 600) ? 0.15f * noise.next() : 0.0f;
        return sine (i, 50.0, kSr, 0.7f) + hats;
    });
    auto p = baseParams();
    p.pushDb = 10.0f;
    p.truePeak = false;
    p.autoRelease = false;
    p.releaseMs = 30.0f;   // fast: the release follows the bass wave (the worst case)
    auto off = makeEngine (p);
    p.riverbed = 1.0f;
    p.riverbedHz = 110.0f;
    auto on = makeEngine (p);
    const auto o0 = run (*off, in), o1 = run (*on, in);

    auto thd = [] (const Stereo& s)
    {
        const int from = 96000, len = 48000;
        const double f = goertzel (s.l, from, len, 50.0);
        double h = 0.0;
        for (int k = 2; k <= 6; ++k) { const double v = goertzel (s.l, from, len, 50.0 * k); h += v * v; }
        return std::sqrt (h) / f;
    };
    const double t0 = thd (o0), t1 = thd (o1);
    std::printf ("  50 Hz bass pushed 10 dB: distortion %.2f%% without, %.2f%% with Riverbed\n", 100.0 * t0, 100.0 * t1);
    CHECK (t1 < t0 * 0.5, "Riverbed at least halves the bass distortion (%.2f%% -> %.2f%%)", 100.0 * t0, 100.0 * t1);
    CHECK (std::max (peakOf (o1.l), peakOf (o1.r)) <= dbToGain (-1.0f) * 1.00001f, "Riverbed: the ceiling holds");
    CHECK (on->getVisualState().riverbedDb.load() < -1.0f, "Riverbed reports its cut (%.2f dB)", on->getVisualState().riverbedDb.load());

    // Off is bit-exact: an engine that had Riverbed on and was turned off settles back to the
    // same output as one that never had it.
    {
        auto q = p;
        auto e = makeEngine (q);
        const auto out = run (*e, in, 256, [] (LeveeEngine& en, int i) { if (i == 24064) { auto r = en.getParams(); r.riverbed = 0.0f; en.setParams (r); } });
        float diff = 0.0f;
        for (int i = 144000; i < in.size(); ++i) diff = std::max (diff, std::abs (out.l[(size_t) i] - o0.l[(size_t) i]));
        CHECK (diff < 1.0e-6f, "Riverbed off settles to the exact dry path (%.2g)", diff);
    }

    // Amount and frequency automated: no clicks.
    {
        const auto mus = music (48000 * 3, kSr, 0.6f);
        auto q = baseParams();
        q.pushDb = 8.0f;
        auto c = makeEngine (q);
        const float steady = sharpest (run (*c, mus, 128), 9600);
        q.riverbed = 1.0f;
        auto c2 = makeEngine (q);
        const float steady2 = std::max (steady, sharpest (run (*c2, mus, 128), 9600));
        auto e = makeEngine (q);
        int k = 0;
        const auto out = run (*e, mus, 128, [&k] (LeveeEngine& en, int i)
        {
            if (i % 2400 != 0) return;
            auto r = en.getParams();
            ++k;
            r.riverbed = (k & 1) ? 0.0f : 1.0f;
            r.riverbedHz = (k & 2) ? 40.0f : 250.0f;
            en.setParams (r);
        });
        const float r = sharpest (out, 9600) / steady2;
        std::printf ("  %d jumps of Riverbed amount and frequency: sharpest %.3fx the steady sound\n", k, r);
        CHECK (r < 1.25f, "Riverbed automation stays click-free (%.3fx)", r);
    }
}

void testSpotifyLoudPreview()
{
    section ("1.2: Spotify Loud preview limiter");
    // A master at -8 LUFS previewed at Spotify Loud (-11): turned down, no limiting.
    // A quiet master turned UP by +6 dB: Spotify's limiter holds it near -1 dBFS.
    const auto in = makeSignal (48000 * 3, [] (int i, int c) { return sine (i, 200.0, kSr, 0.8f, c * 0.2); });
    auto p = baseParams();
    p.ceilingDb = -1.0f;
    p.monitorGainDb = 6.0f;
    auto raw = makeEngine (p);
    p.previewLimiter = true;
    auto lim = makeEngine (p);
    const auto o0 = run (*raw, in), o1 = run (*lim, in);
    const float pk0 = peakOf (o0.l, 48000), pk1 = peakOf (o1.l, 48000);
    std::printf ("  +6 dB preview: %.2f dBFS without, %.2f dBFS with the limiter\n", dB (pk0), dB (pk1));
    CHECK (pk0 > 1.0f, "without the limiter the preview goes over 0 dBFS (%.2f)", dB (pk0));
    CHECK (std::abs (dB (pk1) + 1.0) < 0.2, "the limiter holds a steady tone at -1 dBFS (%.2f)", dB (pk1));

    // It lets go completely: a loud second, then quiet, ends bit-exact with a preview that never limited.
    {
        auto q = p;
        q.monitorGainDb = 0.0f;
        const auto burst = makeSignal (48000 * 4, [] (int i, int) { return sine (i, 200.0, kSr, i < 48000 ? 0.89f : 0.3f); });
        auto e = makeEngine (q);
        const auto out = run (*e, burst, 256, [] (LeveeEngine& en, int i)
        { auto r = en.getParams(); r.monitorGainDb = i < 48000 ? 6.0f : 0.0f; en.setParams (r); });
        q.previewLimiter = false;
        auto ref = makeEngine (q);
        const auto ro = run (*ref, burst, 256, [] (LeveeEngine& en, int i)
        { auto r = en.getParams(); r.monitorGainDb = i < 48000 ? 6.0f : 0.0f; en.setParams (r); });
        float d = 0.0f;
        for (int i = 48000 * 3; i < burst.size(); ++i) d = std::max (d, std::abs (out.l[(size_t) i] - ro.l[(size_t) i]));
        CHECK (d == 0.0f, "after limiting, the preview limiter lets go completely (%.2g)", d);
    }

    // Below its threshold the preview limiter does nothing.
    p.monitorGainDb = -3.0f;
    auto quietA = makeEngine (p);
    p.previewLimiter = false;
    auto quietB = makeEngine (p);
    const auto qa = run (*quietA, in), qb = run (*quietB, in);
    float diff = 0.0f;
    for (int i = 0; i < in.size(); ++i) diff = std::max (diff, std::abs (qa.l[(size_t) i] - qb.l[(size_t) i]));
    CHECK (diff == 0.0f, "below -1 dBFS the preview limiter is bit-exact (%.2g)", diff);
}

void testDeliveryCheck()
{
    section ("1.1: Delivery Check rules");
    auto make = [] (Target t, float integrated, float tp, float seconds = 60.0f)
    {
        DeliveryInput in;
        in.target = t;
        in.targetLufs = targetDef (t).lufs;
        in.ceilingParamDb = targetDef (t).ceilingDb;
        in.integrated = integrated;
        in.maxTruePeakDb = tp;
        in.seconds = seconds;
        return in;
    };
    auto item = [] (const DeliveryReport& r, const char* name) -> const DeliveryItem*
    {
        for (int k = 0; k < r.count; ++k) if (r.items[(size_t) k].name == name) return &r.items[(size_t) k];
        return nullptr;
    };

    // A clean streaming master: everything passes.
    {
        const auto r = checkDelivery (make (Target::Streaming, -14.2f, -1.05f));
        CHECK (r.overall == Verdict::Pass && r.notes == 0 && r.fails == 0, "streaming master on target: ready (%d notes, %d fails)", r.notes, r.fails);
    }
    // Waiting for programme; a true-peak failure shows at once.
    {
        const auto r = checkDelivery (make (Target::Streaming, -14.0f, -1.2f, 4.0f));
        CHECK (r.overall == Verdict::Waiting, "4 s measured: still listening");
        const auto f = checkDelivery (make (Target::Streaming, -14.0f, 0.3f, 4.0f));
        CHECK (f.overall == Verdict::Fail && item (f, "True peak")->verdict == Verdict::Fail, "a true peak 1.3 dB over the limit fails at once");
    }
    // Loudness: louder than a streaming target is a note; too quiet fails.
    {
        const auto loud = checkDelivery (make (Target::Streaming, -9.0f, -1.0f));
        CHECK (item (loud, "Loudness")->verdict == Verdict::Note, "5 LU over a streaming target: a note (services turn it down)");
        CHECK (item (loud, "Streaming")->verdict == Verdict::Note, "and the streaming turn-down is noted");
        const auto quiet = checkDelivery (make (Target::Streaming, -18.5f, -3.0f));
        CHECK (item (quiet, "Loudness")->verdict == Verdict::Fail && quiet.overall == Verdict::Fail, "4.5 LU under the target fails");
        CHECK (item (quiet, "Loudness")->advice.find ("FILL") != std::string::npos, "and says to press FILL");
        const auto club = checkDelivery (make (Target::Club, -2.5f, -0.3f));
        CHECK (item (club, "Loudness")->verdict == Verdict::Fail, "4.5 LU over a club target fails (not a streaming target)");
        const auto clubOk = checkDelivery (make (Target::Club, -7.3f, -0.31f));
        CHECK (item (clubOk, "Streaming")->verdict == Verdict::Pass, "a club master's streaming turn-down is expected, not a note");
    }
    // EBU R128 is strict: +/-0.5 LU.
    {
        const auto r = checkDelivery (make (Target::Broadcast, -22.2f, -10.0f));
        CHECK (item (r, "Loudness")->verdict == Verdict::Note, "broadcast 0.8 LU over: a note (R128 allows 0.5)");
        CHECK (item (r, "Streaming") == nullptr, "broadcast: no streaming row");
        const auto f = checkDelivery (make (Target::Broadcast, -21.5f, -10.0f));
        CHECK (item (f, "Loudness")->verdict == Verdict::Fail, "broadcast 1.5 LU over fails");
    }
    // True peak advice: True Peak off, or a Ceiling above the target's limit.
    {
        auto in = make (Target::Streaming, -14.0f, -0.2f);
        in.truePeakMode = false;
        const auto r = checkDelivery (in);
        CHECK (item (r, "True peak")->verdict == Verdict::Fail && item (r, "True peak")->advice.find ("TRUE PEAK") != std::string::npos, "true peak over with True Peak off: says to turn it on");
        in.truePeakMode = true;
        in.ceilingParamDb = -0.1f;
        const auto c = checkDelivery (in);
        CHECK (item (c, "True peak")->advice.find ("Ceiling") != std::string::npos, "ceiling above the target's limit: says to set it");
        auto custom = make (Target::Custom, -14.0f, -3.04f);
        custom.ceilingParamDb = -3.0f;
        custom.targetLufs = -14.0f;
        CHECK (item (checkDelivery (custom), "True peak")->verdict == Verdict::Pass, "custom target: the limit is the Ceiling");
    }
    // Dynamics: PLR.
    {
        CHECK (item (checkDelivery (make (Target::Streaming, -14.0f, -1.0f)), "Dynamics")->verdict == Verdict::Pass, "PLR 13: passes");
        CHECK (item (checkDelivery (make (Target::Streaming, -7.0f, -1.0f)), "Dynamics")->verdict == Verdict::Note, "PLR 6 on a streaming target: a note");
        CHECK (item (checkDelivery (make (Target::Club, -7.0f, -0.3f)), "Dynamics")->verdict == Verdict::Pass, "PLR 6.7 on a club target: passes");
        CHECK (item (checkDelivery (make (Target::Club, -3.5f, -0.3f)), "Dynamics")->verdict == Verdict::Fail, "PLR 3.2: over-squashed");
    }
    // Monitoring left on.
    {
        auto in = make (Target::Streaming, -14.0f, -1.0f);
        in.monitoring = true;
        const auto r = checkDelivery (in);
        CHECK (item (r, "Monitoring") != nullptr && r.overall == Verdict::Note, "MATCH / OVERFLOW / PREVIEW on: a note");
    }
}

// =====================================================================================
void testFill()
{
    section ("Fill: Push for a loudness target");
    const auto in = music (48000 * 12, kSr, 0.25f);
    for (double target : { -14.0, -9.0, -23.0, -7.0 })
    {
        auto p = baseParams();
        p.spillway = target > -10.0 ? 0.5f : 0.0f;
        std::atomic<int> progress { 0 };
        const auto t0 = std::chrono::steady_clock::now();
        const auto r = computeFill (in.l.data(), in.r.data(), in.size(), kSr, 2, p, target, &progress);
        const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        std::printf ("  target %.0f: push %+.2f dB -> %.2f LUFS in %d renders (%.2f s), GR avg %.1f max %.1f dB\n",
                     target, r.pushDb, r.outputLufs, r.renders, secs, r.averageGrDb, r.maxGrDb);
        CHECK (r.status == FillResult::Status::Ok, "target %.0f: status %d", target, (int) r.status);
        CHECK (std::abs (r.outputLufs - target) <= 0.1, "target %.0f: reached %.2f LUFS", target, r.outputLufs);
        CHECK (r.renders <= FillLimits::kMaxRenders && progress.load() == r.renders, "renders %d", r.renders);

        // The real engine at that Push gives the same loudness (Fill renders the real thing).
        p.pushDb = r.pushDb;
        auto e = makeEngine (p);
        auto padded = in;
        padded.l.resize ((size_t) (in.size() + e->getLatencySamples()), 0.0f);
        padded.r.resize ((size_t) (in.size() + e->getLatencySamples()), 0.0f);
        run (*e, padded, 777);
        CHECK (std::abs (e->outputMeter().integrated() - r.outputLufs) < 0.01, "realtime render: %.3f vs Fill %.3f", e->outputMeter().integrated(), r.outputLufs);
    }

    // Too short, too quiet, unreachable.
    {
        auto p = baseParams();
        const auto shortIn = music (48000 * 2, kSr, 0.3f);
        CHECK (computeFill (shortIn.l.data(), shortIn.r.data(), shortIn.size(), kSr, 2, p, -14.0).status == FillResult::Status::TooShort, "under 3 s: too short");
        const auto quiet = music (48000 * 5, kSr, 0.0005f);
        CHECK (computeFill (quiet.l.data(), quiet.r.data(), quiet.size(), kSr, 2, p, -14.0).status == FillResult::Status::TooQuiet, "under -50 LUFS: too quiet");
        const auto soft = music (48000 * 5, kSr, 0.05f);
        p.ceilingDb = -12.0f;
        const auto r = computeFill (soft.l.data(), soft.r.data(), soft.size(), kSr, 2, p, -3.0);
        CHECK (r.status == FillResult::Status::Unreachable, "a -3 LUFS target under a -12 dB ceiling is unreachable (status %d, %.2f LUFS)", (int) r.status, r.outputLufs);
    }
}

// =====================================================================================
void testCpu()
{
    section ("CPU");
    auto p = baseParams();
    p.spillway = 0.5f;
    p.quality = Quality::X8;
    p.pushDb = 6.0f;
    auto e = makeEngine (p);
    const auto in = music (48000 * 10, kSr, 0.5f);
    const auto t0 = std::chrono::steady_clock::now();
    run (*e, in, 512);
    const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    std::printf ("  10 s of stereo at 48 kHz in %.3f s (%.2f%% of real time, one core)\n", secs, secs * 10.0);
    CHECK (secs < 2.0, "processing is far faster than real time (%.2f s for 10 s)", secs);

    // 1.2's heaviest setting: M/S with Riverbed on.
    p.stereoMode = StereoMode::MS;
    p.riverbed = 0.7f;
    auto e2 = makeEngine (p);
    const auto t1 = std::chrono::steady_clock::now();
    run (*e2, in, 512);
    const double secs2 = std::chrono::duration<double> (std::chrono::steady_clock::now() - t1).count();
    std::printf ("  M/S + Riverbed: %.3f s (%.2f%% of real time, one core)\n", secs2, secs2 * 10.0);
    CHECK (secs2 < 2.0, "M/S + Riverbed: far faster than real time (%.2f s for 10 s)", secs2);
}
} // namespace

int main()
{
    testLoudnessMeter();
    testTruePeak();
    testSpillway();
    testCeiling();
    testTransparencyAndLatency();
    testGainLawReleaseLink();
    testDistortion();
    testSpillwayInEngine();
    testDitherDcAndReset();
    testAutomationAndRepeatability();
    testWindowChangesAndReleaseLink();
    testMidSide();
    testRiverbed();
    testSpotifyLoudPreview();
    testDeliveryCheck();
    testFill();
    testCpu();

    std::printf ("\n%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
