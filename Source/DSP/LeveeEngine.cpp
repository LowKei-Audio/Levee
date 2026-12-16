#include "LeveeEngine.h"

#include <cmath>

namespace lv
{
namespace
{
    /** Max-hold into an atomic the GUI takes with exchange(). */
    void atomicMax (std::atomic<float>& a, float v) noexcept
    {
        float cur = a.load (std::memory_order_relaxed);
        while (v > cur && ! a.compare_exchange_weak (cur, v, std::memory_order_relaxed)) {}
    }
    void atomicMin (std::atomic<float>& a, float v) noexcept
    {
        float cur = a.load (std::memory_order_relaxed);
        while (v < cur && ! a.compare_exchange_weak (cur, v, std::memory_order_relaxed)) {}
    }

    constexpr float kSpillwayRangeDb = 9.0f;   // Spillway 0% clips 9 dB above the ceiling, 100% at it
    constexpr double kGuardWindowMs = 0.75;    // Crest guard lookahead
    constexpr double kGuardReleaseMs = 40.0;
    constexpr float kMargin = 0.99999f;        // -0.0001 dB: rounding never lands a sample on the wrong side
    constexpr double kWindowFadeMs = 15.0;     // crossfade between levees on a window change
    constexpr double kLinkAttackMs = 10.0;     // Release Link: how quickly a channel follows the other down
}

// --- LeveePair ----------------------------------------------------------------------------------
void LeveeEngine::LeveePair::prepare (double sr, int maxWindow)
{
    for (int c = 0; c < 2; ++c)
    {
        lim[(size_t) c].prepare (sr, maxWindow);
        gainDelay[(size_t) c].resize (maxWindow);
    }
}

void LeveeEngine::LeveePair::start (int newWindow, const ReleaseLaw& newLaw, bool midSide)
{
    window = newWindow;
    law = newLaw;
    ms = midSide;
    for (int c = 0; c < 2; ++c)
    {
        lim[(size_t) c].setRelease (law.autoMode, law.releaseMs, law.fastScale, law.slowScale, law.slowAttackMs);
        lim[(size_t) c].setWindow (newWindow);
        lim[(size_t) c].snapWindow();
        gainDelay[(size_t) c].fill (1.0f);   // unity until the limiter's first gains arrive
    }
    linkDb = { 0.0f, 0.0f };
}

void LeveeEngine::LeveePair::process (const float req[2], float releaseLink, float atk, int maxWindow, float g[2]) noexcept
{
    float e[2] { lim[0].envelope (req[0]), lim[1].envelope (req[1]) };

    // Release Link: each channel may go as low as the other's release envelope (scaled), which
    // it follows down over a few ms and back up exactly. Only lowers a gain: always safe.
    const float envDb[2] { lim[0].envelopeDb(), lim[1].envelopeDb() };
    for (int c = 0; c < 2; ++c)
    {
        const float other = envDb[1 - c];
        float& f = linkDb[(size_t) c];
        f = other < f ? other + (f - other) * atk : other;
        if (f > -1.0e-6f) f = 0.0f;
        const float wantDb = releaseLink * f;
        if (wantDb < envDb[c] - 1.0e-4f) e[c] = std::min (e[c], dbToGain (wantDb));
    }

    const int delay = maxWindow - window;
    for (int c = 0; c < 2; ++c)
        g[c] = gainDelay[(size_t) c].process (lim[(size_t) c].smooth (e[c]), delay);
}

void LeveeEngine::startChange() noexcept
{
    const int from = activePair, to = 1 - activePair;
    auto& next = pairs[(size_t) to];
    const auto& prev = pairs[(size_t) from];
    next.start (wantedWindow, wantedLaw, wantedMs);
    if (prev.ms == wantedMs)
    {
        for (int c = 0; c < 2; ++c)
            next.lim[(size_t) c].setReleaseState (prev.lim[(size_t) c].releaseState());
        next.linkDb = prev.linkDb;
    }
    else
    {
        // Another domain: its channels mean something else, so both start from the deeper
        // release (the linked state, the same in either domain). Only ever more reduction.
        const auto a = prev.lim[0].releaseState(), b = prev.lim[1].releaseState();
        const LimiterChannel::ReleaseState r { std::min (a.envDb, b.envDb), std::min (a.slowDb, b.slowDb) };
        for (auto& l : next.lim) l.setReleaseState (r);
    }
    const auto& hist = wantedMs ? reqHistoryMs : reqHistory;

    // Bring it up to date: the last replayLength required gains, as if it had always run.
    // Its first `window` outputs lack history, but they are older than anything read later.
    const float rl = releaseLinkSm.current();
    float dummy[2];
    for (int k = replayLength; k >= 1; --k)
    {
        const int i = (historyPos - k) & historyMask;
        const float req[2] { hist[0][(size_t) i], hist[1][(size_t) i] };
        next.process (req, rl, linkAttack, maxWindow, dummy);
    }
    fadePos = 0;
}

void LeveeEngine::prepare (double sr)
{
    sampleRate = sr > 0.0 ? sr : 48000.0;
    const int half = (int) std::ceil (0.5 * kMaxWindowMs * 0.001 * sampleRate);
    maxWindow = std::max (2, 2 * half);
    guardWindow = std::max (2, 2 * (int) std::ceil (0.5 * kGuardWindowMs * 0.001 * sampleRate));
    latency = Spillway::kLatency + TruePeakDetector::kDelay + PrecisePeakDetector::kDelay + maxWindow + guardWindow;

    for (auto& pr : pairs) pr.prepare (sampleRate, maxWindow);
    // The replay must cover the longest gain delay plus the window's own history (see
    // startChange); the history keeps a little more.
    replayLength = maxWindow + 8;
    int hist = 1;
    while (hist < replayLength + 1) hist <<= 1;
    for (auto& h : reqHistory) h.assign ((size_t) hist, 1.0f);
    for (auto& h : reqHistoryMs) h.assign ((size_t) hist, 1.0f);
    historyMask = hist - 1;
    for (auto& d : msSamplePeakDelay) d.resize (TruePeakDetector::kDelay);
    riverbed.prepare (sampleRate);
    streamLimAtk = onePoleCoeff (5.0, sampleRate);    // Spotify: 5 ms attack
    streamLimRel = onePoleCoeff (100.0, sampleRate);  // 100 ms decay
    fadeLength = std::max (8, (int) std::lround (kWindowFadeMs * 0.001 * sampleRate));
    linkAttack = (float) onePoleCoeff (kLinkAttackMs, sampleRate);

    for (auto& c : ch)
    {
        c.spill.prepare (sampleRate);
        c.samplePeakDelay.resize (TruePeakDetector::kDelay);
        c.signalDelay.resize (TruePeakDetector::kDelay + maxWindow);
        c.guardSamplePeakDelay.resize (PrecisePeakDetector::kDelay);
        c.guard.prepare (sampleRate, guardWindow);
        c.guard.setWindow (guardWindow);
        c.guard.setRelease (false, kGuardReleaseMs, 1.0, 1.0, 1.0);
        c.guardSignalDelay.resize (PrecisePeakDetector::kDelay + guardWindow);
        c.preClipDelay.resize (latency);
        c.dryDelay.resize (latency);
    }
    int ceilingLength = 1;
    while (ceilingLength < latency + 1) ceilingLength <<= 1;
    ceilingHistory.assign ((size_t) ceilingLength, 0.0f);
    ceilingGainHistory.assign ((size_t) ceilingLength, 1.0f);
    ceilingMask = ceilingLength - 1;

    pushGain.prepare (sampleRate, 20.0);
    ceilingDbSm.prepare (sampleRate, 30.0);
    spillAmount.prepare (sampleRate, 30.0);
    clipShapeSm.prepare (sampleRate, 30.0);
    kneeSm.prepare (sampleRate, 50.0);
    dcMix.prepare (sampleRate, 20.0);
    bypassMix.prepare (sampleRate, 10.0);
    overflowMix.prepare (sampleRate, 10.0);
    monitorGain.prepare (sampleRate, 30.0);
    transientLinkSm.prepare (sampleRate, 30.0);
    releaseLinkSm.prepare (sampleRate, 30.0);
    riverbedSm.prepare (sampleRate, 50.0);
    riverbedHzSm.prepare (sampleRate, 50.0);

    inMeter.prepare (sampleRate, false);
    outMeter.prepare (sampleRate, true);
    setChannels (channelCount);
    reset();
}

void LeveeEngine::setChannels (int n) noexcept
{
    channelCount = n < 2 ? 1 : 2;
    inMeter.setChannels (channelCount);
    outMeter.setChannels (channelCount);
}

void LeveeEngine::reset()
{
    for (auto& c : ch)
    {
        c.dcX1 = c.dcY1 = 0.0f;
        c.spill.reset();
        c.detector.reset();
        c.samplePeakDelay.clear();
        c.signalDelay.clear();
        c.guardDetector.reset();
        c.guardSamplePeakDelay.clear();
        c.guard.reset();
        c.guardSignalDelay.clear();
        c.preClipDelay.clear();
        c.dryDelay.clear();
        c.outTp.reset();
        c.ditherError = 0.0f;
    }
    for (auto& d : msDetector) d.reset();
    for (auto& d : msSamplePeakDelay) d.clear();
    riverbed.reset();
    streamLimEnv = 0.0; streamLimGain = 1.0;
    rng.seed (0x4C657665u);   // "Leve": the same dither noise on every run

    applyParams();
    // Start exactly at the current settings: no glide or crossfade after a reset.
    for (auto& c : ch) c.spill.snapToSource (c.spill.currentSource());
    activePair = 0;
    fadePos = -1;
    pairs[0].start (wantedWindow, wantedLaw, wantedMs);
    pairs[1].start (wantedWindow, wantedLaw, wantedMs);
    for (auto& h : reqHistory) std::fill (h.begin(), h.end(), 1.0f);
    for (auto& h : reqHistoryMs) std::fill (h.begin(), h.end(), 1.0f);
    historyPos = 0;
    pushGain.reset (pushGain.getTarget());
    ceilingDbSm.reset (ceilingDbSm.getTarget());
    spillAmount.reset (spillAmount.getTarget());
    clipShapeSm.reset (clipShapeSm.getTarget());
    kneeSm.reset (kneeSm.getTarget());
    dcMix.reset (dcMix.getTarget());
    bypassMix.reset (bypassMix.getTarget());
    overflowMix.reset (overflowMix.getTarget());
    monitorGain.reset (monitorGain.getTarget());
    transientLinkSm.reset (transientLinkSm.getTarget());
    releaseLinkSm.reset (releaseLinkSm.getTarget());
    riverbedSm.reset (riverbedSm.getTarget());
    riverbedHzSm.reset (riverbedHzSm.getTarget());
    // The ceiling history starts at the current one (nothing acts on a fresh start).
    std::fill (ceilingHistory.begin(), ceilingHistory.end(), ceilingDbSm.current());
    std::fill (ceilingGainHistory.begin(), ceilingGainHistory.end(), dbToGain (ceilingDbSm.current()));
    ceilingPos = 0;

    wasPlaying = false;
    doMeterReset();
}

void LeveeEngine::doMeterReset() noexcept
{
    inMeter.reset();
    outMeter.reset();
    maxTruePeak = 0.0f;
    statistics = {};
    visual.meterResets.fetch_add (1, std::memory_order_relaxed);
}

void LeveeEngine::applyParams() noexcept
{
    const auto& p = params;
    const auto& st = styleDef (p.style);

    const float windowMs = std::clamp (p.attackMs * st.attackScale, kMinWindowMs, kMaxWindowMs);
    const int window = std::clamp ((int) std::lround (windowMs * 0.001 * sampleRate), 2, maxWindow);
    const auto source = p.spillway <= 0.0005f ? Spillway::Dry
                      : p.quality == Quality::X2 ? Spillway::Chain2
                      : p.quality == Quality::X8 ? Spillway::Chain8
                                                 : Spillway::Chain4;
    wantedWindow = window + (window & 1);
    wantedMs = p.stereoMode == StereoMode::MS;
    wantedLaw = { p.autoRelease, std::clamp (p.releaseMs, 1.0f, 5000.0f), st.fastScale, st.slowScale, st.slowAttackMs };
    for (auto& c : ch) c.spill.setSource (source);

    pushGain.setTarget (dbToGain (std::clamp (p.pushDb, -48.0f, 48.0f)));
    ceilingDbSm.setTarget (std::clamp (p.ceilingDb, -40.0f, 0.0f));
    spillAmount.setTarget (std::clamp (p.spillway, 0.0f, 1.0f));
    clipShapeSm.setTarget (std::clamp (p.clipShape, 0.0f, 1.0f));
    kneeSm.setTarget (st.kneeDb);
    dcMix.setTarget (p.dcFilter ? 1.0f : 0.0f);
    bypassMix.setTarget (p.bypass ? 1.0f : 0.0f);
    overflowMix.setTarget (p.overflow ? 1.0f : 0.0f);
    monitorGain.setTarget (dbToGain (std::clamp (p.monitorGainDb, -40.0f, 20.0f)));
    transientLinkSm.setTarget (std::clamp (p.link, 0.0f, 1.0f));
    releaseLinkSm.setTarget (std::clamp (p.releaseLink, 0.0f, 1.0f));
    riverbedSm.setTarget (std::clamp (p.riverbed, 0.0f, 1.0f));
    riverbedHzSm.setTarget (std::clamp (p.riverbedHz, Riverbed::kMinHz, Riverbed::kMaxHz));
}

void LeveeEngine::publish (float inPk, float pushedPk, float outPk, float outTp, float grDb, float clipDb) noexcept
{
    auto& v = visual;
    constexpr auto rl = std::memory_order_relaxed;
    atomicMax (v.inPeak, inPk);
    atomicMax (v.pushedPeak, pushedPk);
    atomicMax (v.outPeak, outPk);
    atomicMax (v.outTruePeak, outTp);
    atomicMin (v.limiterDb, grDb);
    atomicMin (v.spillwayDb, clipDb);

    v.momentary.store ((float) outMeter.momentary(), rl);
    v.shortTerm.store ((float) outMeter.shortTerm(), rl);
    v.integrated.store ((float) outMeter.integrated(), rl);
    v.range.store ((float) outMeter.range(), rl);
    v.maxTruePeakDb.store (gainToDb (maxTruePeak), rl);
    v.inShortTerm.store ((float) inMeter.shortTerm(), rl);
    v.inIntegrated.store ((float) inMeter.integrated(), rl);
    v.measuredSeconds.store ((float) outMeter.seconds(), rl);
    v.ceilingDb.store (params.ceilingDb, rl);
    v.pushDb.store (params.pushDb, rl);
    v.monitorGainDb.store (params.monitorGainDb, rl);
    v.overflow.store (params.overflow, rl);
    v.bypassed.store (params.bypass, rl);
}

void LeveeEngine::process (float* left, float* right, int numSamples, const TransportInfo& transport) noexcept
{
    if (numSamples <= 0) return;

    // Meters restart when asked, and when the host starts playback (a fresh pass).
    if (meterResetRequested.exchange (false, std::memory_order_acq_rel)) doMeterReset();
    if (transport.valid)
    {
        if (transport.isPlaying && ! wasPlaying) doMeterReset();
        wasPlaying = transport.isPlaying;
    }

    applyParams();

    const auto dither = params.dither;
    const bool shaping = params.noiseShaping;
    const float q = dither == Dither::Bits16 ? 1.0f / 32768.0f : 1.0f / 8388608.0f;
    const bool truePeak = params.truePeak;
    const int signalDelay = TruePeakDetector::kDelay + maxWindow;
    const int guardDelay = PrecisePeakDetector::kDelay + guardWindow;
    const int preClipDelay = latency;
    const float dcR = (float) std::exp (-2.0 * kPi * 5.0 / sampleRate);   // 5 Hz high-pass

    float inPk = 0.0f, pushedPk = 0.0f, outPk = 0.0f, outTpPk = 0.0f, minGain = 1.0f;
    float clipPre = 0.0f, clipPost = 0.0f, rbMin = 1.0f;
    float* io[2] { left, right };
    const bool previewLimit = params.previewLimiter;

    for (int i = 0; i < numSamples; ++i)
    {
        const float push = pushGain.next();
        const float ceilNowDb = ceilingDbSm.next();
        ceilingHistory[(size_t) ceilingPos] = ceilNowDb;
        ceilingGainHistory[(size_t) ceilingPos] = dbToGain (ceilNowDb);
        ceilingPos = (ceilingPos + 1) & ceilingMask;
        // The ceiling of the sample each stage is judging (see ceilingHistory).
        const float ceilDb = ceilingAt (TruePeakDetector::kDelay);
        const float ceil = ceilingGainAt (TruePeakDetector::kDelay);
        const float ceilAtGuard = ceilingGainAt (signalDelay + PrecisePeakDetector::kDelay);
        const float ceilAtOutput = ceilingGainAt (signalDelay + guardDelay);
        const float amount = spillAmount.next();
        const float shape = clipShapeSm.next();
        const float knee = kneeSm.next();
        const float dc = dcMix.next();
        const float byp = bypassMix.next();
        const float ovf = overflowMix.next();
        const float mon = monitorGain.next();
        const float link = transientLinkSm.next();
        const float relLink = releaseLinkSm.next();
        const float rbAmt = riverbedSm.next();
        const float rbHz = riverbedHzSm.next();
        const float clipThr = dbToGain (ceilNowDb + kSpillwayRangeDb * (1.0f - amount));

        float raw[2], xp[2], xs[2], det[2];
        for (int c = 0; c < 2; ++c)
        {
            float x = io[c][i];
            if (! isFinite (x)) x = 0.0f;
            raw[c] = x;
            auto& s = ch[(size_t) c];

            const float hp = x - s.dcX1 + dcR * s.dcY1;
            s.dcX1 = x;
            s.dcY1 = hp;
            xp[c] = (x + (hp - x) * dc) * push;
        }

        // Riverbed (1.2): slow low-end limiting before the Spillway (exact when off).
        if (rbAmt > 0.0f || riverbedActive)
        {
            const float cut = riverbed.process (xp[0], xp[1], rbAmt, rbHz, ceilNowDb);
            riverbedActive = rbAmt > 0.0f || cut < 1.0f;
            rbMin = std::min (rbMin, cut);
        }

        for (int c = 0; c < 2; ++c)
        {
            auto& s = ch[(size_t) c];
            s.spill.setClip (clipThr, shape);
            float dryAligned = 0.0f;
            xs[c] = s.spill.process (xp[c], dryAligned);
            clipPre = std::max (clipPre, std::abs (dryAligned));
            clipPost = std::max (clipPost, std::abs (xs[c]));

            const float tp = s.detector.push (xs[c]);
            const float sp = s.samplePeakDelay.process (std::abs (xs[c]), TruePeakDetector::kDelay);
            det[c] = truePeak ? tp : sp;

            inPk = std::max (inPk, std::abs (raw[c]));
            pushedPk = std::max (pushedPk, std::abs (xp[c]));
        }

        // Mid and side peaks (1.2), always measured so a Stereo change has a warm detector.
        float detMs[2];
        {
            const float mid = 0.5f * (xs[0] + xs[1]), side = 0.5f * (xs[0] - xs[1]);
            const float sig[2] { mid, side };
            for (int k = 0; k < 2; ++k)
            {
                const float tp = msDetector[(size_t) k].push (sig[k]);
                const float sp = msSamplePeakDelay[(size_t) k].process (std::abs (sig[k]), TruePeakDetector::kDelay);
                detMs[k] = truePeak ? tp : sp;
            }
        }

        if (! lightMetering) inMeter.push (raw[0], raw[1]);

        const float d0 = std::max (det[0], link * det[1]);
        const float d1 = std::max (det[1], link * det[0]);
        // A hair under the ceiling once limiting (-0.0001 dB): rounding never lands on the wrong side.
        auto need = [&] (float d) { const float r = LimiterChannel::requiredGain (d, ceil, ceilDb, knee); return r < 1.0f ? r * kMargin : 1.0f; };
        const float req[2] { need (d0), need (d1) };
        float reqMs[2];
        LimiterChannel::midSideRequired (detMs[0], detMs[1], need (detMs[0] + detMs[1]), link, reqMs[0], reqMs[1]);

        // Stage 1: the levee. A window or release change starts the other pair and crossfades to it.
        if (fadePos < 0)
        {
            const auto& active = pairs[(size_t) activePair];
            if (active.window != wantedWindow || ! (active.law == wantedLaw)) startChange();
        }
        float g[2];
        auto& act = pairs[(size_t) activePair];
        act.process (act.ms ? reqMs : req, relLink, linkAttack, maxWindow, g);
        // A crossfade between pairs in different domains blends their outputs, not gains.
        bool blendOutputs = false;
        float gn[2] { 1.0f, 1.0f }, fadeA = 0.0f;
        const bool newMs = pairs[(size_t) (1 - activePair)].ms;
        const bool oldMs = act.ms;
        if (fadePos >= 0)
        {
            auto& nxt = pairs[(size_t) (1 - activePair)];
            nxt.process (nxt.ms ? reqMs : req, relLink, linkAttack, maxWindow, gn);
            ++fadePos;
            fadeA = 0.5f - 0.5f * (float) std::cos (kPi * (double) fadePos / (double) fadeLength);
            if (nxt.ms == act.ms)
                for (int c = 0; c < 2; ++c) g[c] += (gn[c] - g[c]) * fadeA;   // as in 1.1
            else
                blendOutputs = true;
            if (fadePos >= fadeLength) { activePair = 1 - activePair; fadePos = -1; }
        }
        reqHistory[0][(size_t) historyPos] = req[0];
        reqHistory[1][(size_t) historyPos] = req[1];
        reqHistoryMs[0][(size_t) historyPos] = reqMs[0];
        reqHistoryMs[1][(size_t) historyPos] = reqMs[1];
        historyPos = (historyPos + 1) & historyMask;

        float y1[2], gd[2], sd[2];
        for (int c = 0; c < 2; ++c) sd[c] = ch[(size_t) c].signalDelay.process (xs[c], signalDelay);
        // Apply a pair's gains to the delayed L/R signal in its own domain.
        auto apply = [&sd] (bool ms, const float* gg, float* out)
        {
            if (! ms) { out[0] = sd[0] * gg[0]; out[1] = sd[1] * gg[1]; return; }
            const float m = 0.5f * (sd[0] + sd[1]) * gg[0], sv = 0.5f * (sd[0] - sd[1]) * gg[1];
            out[0] = m + sv; out[1] = m - sv;
        };
        if (! blendOutputs) apply (oldMs, g, y1);
        else
        {
            float yo[2], yn[2];
            apply (oldMs, g, yo);
            apply (newMs, gn, yn);
            for (int c = 0; c < 2; ++c) y1[c] = yo[c] + (yn[c] - yo[c]) * fadeA;
        }
        for (int c = 0; c < 2; ++c)
        {
            auto& s = ch[(size_t) c];
            const float tp = s.guardDetector.push (y1[c]);
            const float sp = s.guardSamplePeakDelay.process (std::abs (y1[c]), PrecisePeakDetector::kDelay);
            gd[c] = truePeak ? tp : sp;
        }

        // Stage 2: the Crest guard (fully linked: it only trims residual peaks).
        const float gpk = std::max (gd[0], gd[1]);
        const float greq = gpk > ceilAtGuard * kMargin ? kMargin * ceilAtGuard / gpk : 1.0f;
        float y[2];
        for (int c = 0; c < 2; ++c)
        {
            auto& s = ch[(size_t) c];
            const float gg = s.guard.process (greq);
            float v = s.guardSignalDelay.process (y1[c], guardDelay) * gg;
            if (std::abs (v) > ceilAtOutput)
            {
                v = std::copysign (ceilAtOutput, v);
                visual.clampCount.fetch_add (1, std::memory_order_relaxed);
            }
            y[c] = v;
            minGain = std::min (minGain, g[c] * gg);
        }

        outMeter.push (y[0], y[1]);
        if (! lightMetering)
            for (int c = 0; c < channelCount; ++c)
            {
                const float tp = ch[(size_t) c].outTp.push (y[c]);
                outTpPk = std::max (outTpPk, tp);
            }

        if (lightMetering && (std::abs (xp[0]) > 1.0e-3f || std::abs (xp[1]) > 1.0e-3f))
        {
            const float gr = gainToDb (std::min (g[0], g[1]), -60.0f);
            statistics.grSumDb += gr;
            ++statistics.grCount;
            statistics.grMaxDb = std::min (statistics.grMaxDb, gr);
        }

        // Spotify Loud preview (1.2): Spotify's playback limiter after the preview gain
        // (engages at -1 dB sample peak, 5 ms attack, 100 ms decay, no lookahead).
        float slg = 1.0f;
        if (previewLimit || streamLimGain < 1.0)
        {
            constexpr double kSpotifyThr = 0.89125094;   // -1 dBFS
            const double pk = (double) std::max (std::abs (y[0]), std::abs (y[1])) * mon;
            streamLimEnv = pk > streamLimEnv ? pk : pk + (streamLimEnv - pk) * streamLimRel;
            const double want = (previewLimit && streamLimEnv > kSpotifyThr) ? kSpotifyThr / streamLimEnv : 1.0;
            streamLimGain = want < streamLimGain ? want + (streamLimGain - want) * streamLimAtk
                                                 : want + (streamLimGain - want) * streamLimRel;
            // Snap home once released (float steps near unity are too fine to ever get there).
            if (want >= 1.0 && streamLimGain > 0.99999) streamLimGain = 1.0;
            slg = (float) streamLimGain;
        }

        for (int c = 0; c < 2; ++c)
        {
            auto& s = ch[(size_t) c];
            const float pre = s.preClipDelay.process (xp[c], preClipDelay);
            float o = y[c] * mon * slg;
            if (ovf > 0.0f) o += ((pre - y[c]) - o) * ovf;

            if (dither != Dither::Off)
            {
                const float v = shaping ? o - s.ditherError : o;
                const float tpdf = (rng.next() + rng.next() - 1.0f) * q;
                float qv = std::round ((v + tpdf) / q) * q;
                qv = std::clamp (qv, -1.0f, 1.0f - q);
                s.ditherError = qv - v;
                o = qv;
            }

            const float dry = s.dryDelay.process (raw[c], latency);
            float out = byp <= 0.0f ? o : byp >= 1.0f ? dry : o + (dry - o) * byp;
            if (! isFinite (out)) out = 0.0f;
            io[c][i] = out;
            outPk = std::max (outPk, std::abs (out));
        }
    }

    maxTruePeak = std::max (maxTruePeak, outTpPk);
    const float clipDb = clipPre > 1.0e-6f ? std::min (0.0f, gainToDb (clipPost / clipPre)) : 0.0f;
    publish (inPk, pushedPk, outPk, outTpPk, gainToDb (minGain, -60.0f), clipDb);
    atomicMin (visual.riverbedDb, gainToDb (rbMin, -60.0f));
}
} // namespace lv
