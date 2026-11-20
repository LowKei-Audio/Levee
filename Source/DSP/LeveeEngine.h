#pragma once
// LeveeEngine: the whole Levee signal path (no JUCE).
//
//   in -> DC filter -> Push -> Spillway (oversampled clipper) -> detector (true peak)
//      -> Levee (lookahead gain, linked) -> Crest guard -> safety clamp at the ceiling
//      -> monitoring -> dither -> out
//
// The Crest guard is a second, short true-peak stage. A gain that moves (the main
// limiter's attack and release) multiplies the signal by a changing curve, and that
// alone can put new peaks between the samples: a few tenths of a dB on dense mixes.
// The guard measures the true peak of the limited signal itself and takes those
// residuals off. Its corrections are tiny, so the peaks it could create in turn are
// a hundred times smaller. The final clamp only guards against floating-point dust.
//
// Latency is constant for a given sample rate, whatever the settings:
//   Spillway::kLatency + both detector delays + longest window + guard window.
// The window used by the limiter can be shorter (Attack, Style); its gain is then
// delayed by the difference, so everything stays aligned.
//
// Threading: process() is real-time safe (no allocation, no locks). prepare() and
// reset() allocate or clear and must not run concurrently with process().

#include "EngineParams.h"
#include "Limiter.h"
#include "Loudness.h"
#include "Spillway.h"
#include "Styles.h"
#include "TruePeak.h"
#include "VisualState.h"

#include <array>

namespace lv
{
class LeveeEngine
{
public:
    static constexpr int kChannels = 2;

    void prepare (double sampleRate);
    void reset();

    void setParams (const EngineParams& p) noexcept { params = p; }
    const EngineParams& getParams() const noexcept  { return params; }

    /** 1 for a mono layout (meters count one channel), 2 for stereo. */
    void setChannels (int n) noexcept;

    /** In place. Both pointers must be valid (mono: the processor passes a copy as `right`). */
    void process (float* left, float* right, int numSamples, const TransportInfo& transport = {}) noexcept;

    int getLatencySamples() const noexcept { return latency; }
    double getSampleRate() const noexcept  { return sampleRate; }

    /** Clears the loudness meters, the max true peak and the stats (message thread: request it). */
    void requestMeterReset() noexcept { meterResetRequested.store (true, std::memory_order_release); }

    VisualState& getVisualState() noexcept { return visual; }
    const LoudnessMeter& outputMeter() const noexcept { return outMeter; }
    const LoudnessMeter& inputMeter() const noexcept  { return inMeter; }
    float maxTruePeakDb() const noexcept { return gainToDb (maxTruePeak); }

    // --- Offline (Fill) ---------------------------------------------------------------------
    /** Turns the costlier meters off for offline renders (input meter, LRA, output true peak). */
    void setLightMetering (bool light) noexcept { lightMetering = light; }
    struct Stats
    {
        double grSumDb = 0.0;    // limiter + Spillway gain reduction, summed over loud samples
        int64_t grCount = 0;
        float grMaxDb = 0.0f;    // deepest (most negative)
        double averageDb() const noexcept { return grCount > 0 ? grSumDb / (double) grCount : 0.0; }
    };
    const Stats& stats() const noexcept { return statistics; }

private:
    void applyParams() noexcept;
    void doMeterReset() noexcept;
    void publish (float inPk, float pushedPk, float outPk, float outTp, float grDb, float clipDb) noexcept;

    struct Channel
    {
        float dcX1 = 0.0f, dcY1 = 0.0f;
        Spillway spill;
        TruePeakDetector detector;
        DelayLine samplePeakDelay;    // |x| aligned with the true-peak detector
        LimiterChannel limiter;
        DelayLine gainDelay;          // (maxWindow - window)
        DelayLine signalDelay;        // detector delay + maxWindow
        PrecisePeakDetector guardDetector;
        DelayLine guardSamplePeakDelay;
        LimiterChannel guard;
        DelayLine guardSignalDelay;   // detector delay + guard window
        DelayLine preClipDelay;       // Spillway latency + both stages (Overflow)
        DelayLine dryDelay;           // the whole latency (bypass)
        TruePeakMeter outTp;
        float ditherError = 0.0f;
    };

    double sampleRate = 48000.0;
    int maxWindow = 240, guardWindow = 36, latency = 0, channelCount = 2;
    EngineParams params;
    std::array<Channel, kChannels> ch;
    DelayLine ceilingToGuard, ceilingToOutput;   // the ceiling each stage's samples were detected with

    Smoother pushGain, ceilingDbSm, spillAmount, clipShapeSm, kneeSm, dcMix, bypassMix, overflowMix, monitorGain;
    Random rng;

    LoudnessMeter inMeter, outMeter;
    float maxTruePeak = 0.0f;
    bool wasPlaying = false, lightMetering = false;
    std::atomic<bool> meterResetRequested { false };
    Stats statistics;
    VisualState visual;
};
} // namespace lv
