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
// Window and release changes (1.1): the levee is a LeveePair (both channels at one window
// and one release law). When Attack, Style, Release or Auto Release asks for something
// else, the second pair is set to it, brought up to date by replaying the last
// maxWindow + 8 required gains (kept in a short history), and the engine crossfades to it
// over 15 ms (raised cosine). Each pair's gain is safe for the samples it is aligned to,
// so the blend is safe too; nothing runs backwards and no release bends mid-recovery.
//
// Stereo link (1.1) has two halves. Transient Link (the `link` parameter, as in 1.0) mixes
// the other channel's peaks into each detector: the attack. Release Link lets a channel
// that was not limited follow the other one's recovery (its release envelope, followed
// down over 10 ms), so the image stays put while the levee lets go. It only ever lowers a
// gain, so the ceiling guarantee is untouched; with full Transient Link it changes nothing.
//
// Mid/Side (1.2): a LeveePair runs either on left/right or on mid/side. The engine always
// measures both (true-peak detectors on L, R, M and S) and keeps both kinds of required
// gains in the history, so a Stereo change is just another pair change: the new pair, in the
// new domain, is replayed up to date and the engine crossfades between the two pairs'
// *outputs* (each under the ceiling, so any blend is). Within one domain the crossfade blends
// gains exactly as 1.1 did. The Crest guard and the clamp always check left and right.
//
// Riverbed (1.2) sits after Push, before the Spillway: see Riverbed.h. Spotify Loud (1.2):
// the Downstream preview can run Spotify's playback limiter after the preview gain.
//
// Threading: process() is real-time safe (no allocation, no locks). prepare() and
// reset() allocate or clear and must not run concurrently with process().

#include "EngineParams.h"
#include "Limiter.h"
#include "Loudness.h"
#include "Riverbed.h"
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
    /** How a levee recovers (Release, Auto Release and the style's release shape). */
    struct ReleaseLaw
    {
        bool autoMode = true;
        float releaseMs = 150.0f, fastScale = 0.25f, slowScale = 2.5f, slowAttackMs = 250.0f;
        bool operator== (const ReleaseLaw&) const = default;
    };

    /** One stereo levee at one lookahead window and release law (see the header comment). */
    struct LeveePair
    {
        std::array<LimiterChannel, 2> lim;
        std::array<DelayLine, 2> gainDelay;          // (maxWindow - window): constant latency
        std::array<float, 2> linkDb { 0.0f, 0.0f };   // Release Link: the other channel's release
        int window = 2;
        ReleaseLaw law;
        bool ms = false;                              // 1.2: channels are mid/side, not left/right

        void prepare (double sampleRate, int maxWindow);
        /** Starts at a window, law and domain with empty history (only the replay or a reset follows). */
        void start (int newWindow, const ReleaseLaw& newLaw, bool midSide);
        /** Required gains in, the aligned gains out (one sample, both channels). */
        void process (const float req[2], float releaseLink, float linkAttack, int maxWindow, float g[2]) noexcept;
    };

    /** Starts the other pair at the wanted window and law and crossfades to it. */
    void startChange() noexcept;
    void applyParams() noexcept;
    void doMeterReset() noexcept;
    void publish (float inPk, float pushedPk, float outPk, float outTp, float grDb, float clipDb) noexcept;

    struct Channel
    {
        float dcX1 = 0.0f, dcY1 = 0.0f;
        Spillway spill;
        TruePeakDetector detector;
        DelayLine samplePeakDelay;    // |x| aligned with the true-peak detector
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

    // The levee: two pairs, one active; the other takes over on a window change (crossfade).
    std::array<LeveePair, 2> pairs;
    int activePair = 0, wantedWindow = 2;
    bool wantedMs = false;
    ReleaseLaw wantedLaw;
    int fadePos = -1, fadeLength = 720;              // -1: no crossfade running
    std::array<std::vector<float>, 2> reqHistory;    // recent required gains (replayed on a change)
    std::array<std::vector<float>, 2> reqHistoryMs;  // the same in mid/side (1.2)
    std::array<TruePeakDetector, 2> msDetector;       // mid and side true peak (1.2)
    std::array<DelayLine, 2> msSamplePeakDelay;
    Riverbed riverbed;
    // Spotify Loud preview limiter (double: its slow release steps are finer than a float near unity).
    double streamLimEnv = 0.0, streamLimGain = 1.0, streamLimAtk = 0.0, streamLimRel = 0.0;
    int historyMask = 0, historyPos = 0, replayLength = 248;
    float linkAttack = 0.0f;
    // The ceiling (dB) of the last few ms, so each stage judges a sample against the ceiling
    // of that sample's own moment: the detector (TruePeakDetector::kDelay behind the input),
    // the Crest guard's detector and the safety clamp. (1.0 read the detector's and the
    // guard's ceilings a detector delay early, so a rising ceiling let the stages allow a
    // level the clamp then cut: an audible corner when switching to a louder target.)
    std::vector<float> ceilingHistory, ceilingGainHistory;   // dB, and the same as a gain
    int ceilingMask = 0, ceilingPos = 0;
    float ceilingAt (int samplesAgo) const noexcept     { return ceilingHistory[(size_t) ((ceilingPos - 1 - samplesAgo) & ceilingMask)]; }
    float ceilingGainAt (int samplesAgo) const noexcept { return ceilingGainHistory[(size_t) ((ceilingPos - 1 - samplesAgo) & ceilingMask)]; }

    Smoother pushGain, ceilingDbSm, spillAmount, clipShapeSm, kneeSm, dcMix, bypassMix, overflowMix, monitorGain,
             transientLinkSm, releaseLinkSm, riverbedSm, riverbedHzSm;
    Random rng;

    LoudnessMeter inMeter, outMeter;
    float maxTruePeak = 0.0f;
    bool wasPlaying = false, lightMetering = false, riverbedActive = false;
    std::atomic<bool> meterResetRequested { false };
    Stats statistics;
    VisualState visual;
};
} // namespace lv
