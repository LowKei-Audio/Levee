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
}

void LeveeEngine::prepare (double sr)
{
    sampleRate = sr > 0.0 ? sr : 48000.0;
    const int half = (int) std::ceil (0.5 * kMaxWindowMs * 0.001 * sampleRate);
    maxWindow = std::max (2, 2 * half);
    guardWindow = std::max (2, 2 * (int) std::ceil (0.5 * kGuardWindowMs * 0.001 * sampleRate));
    latency = Spillway::kLatency + TruePeakDetector::kDelay + PrecisePeakDetector::kDelay + maxWindow + guardWindow;

    for (auto& c : ch)
    {
        c.spill.prepare (sampleRate);
        c.limiter.prepare (sampleRate, maxWindow);
        c.samplePeakDelay.resize (TruePeakDetector::kDelay);
        c.gainDelay.resize (maxWindow);
        c.signalDelay.resize (TruePeakDetector::kDelay + maxWindow);
        c.guardSamplePeakDelay.resize (PrecisePeakDetector::kDelay);
        c.guard.prepare (sampleRate, guardWindow);
        c.guard.setWindow (guardWindow);
        c.guard.setRelease (false, kGuardReleaseMs, 1.0, 1.0, 1.0);
        c.guardSignalDelay.resize (PrecisePeakDetector::kDelay + guardWindow);
        c.preClipDelay.resize (latency);
        c.dryDelay.resize (latency);
    }
    ceilingToGuard.resize (TruePeakDetector::kDelay + maxWindow);
    ceilingToOutput.resize (PrecisePeakDetector::kDelay + guardWindow);

    pushGain.prepare (sampleRate, 20.0);
    ceilingDbSm.prepare (sampleRate, 30.0);
    spillAmount.prepare (sampleRate, 30.0);
    clipShapeSm.prepare (sampleRate, 30.0);
    kneeSm.prepare (sampleRate, 50.0);
    dcMix.prepare (sampleRate, 20.0);
    bypassMix.prepare (sampleRate, 10.0);
    overflowMix.prepare (sampleRate, 10.0);
    monitorGain.prepare (sampleRate, 30.0);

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
        c.limiter.reset();
        c.gainDelay.fill (1.0f);   // unity until the limiter's first gains arrive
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
    ceilingToGuard.clear();
    ceilingToOutput.clear();
    rng.seed (0x4C657665u);   // "Leve": the same dither noise on every run

    applyParams();
    // Start exactly at the current settings: no glide after a reset.
    for (auto& c : ch)
    {
        c.spill.snapToSource (c.spill.currentSource());
        c.limiter.snapWindow();
    }
    pushGain.reset (pushGain.getTarget());
    ceilingDbSm.reset (ceilingDbSm.getTarget());
    spillAmount.reset (spillAmount.getTarget());
    clipShapeSm.reset (clipShapeSm.getTarget());
    kneeSm.reset (kneeSm.getTarget());
    dcMix.reset (dcMix.getTarget());
    bypassMix.reset (bypassMix.getTarget());
    overflowMix.reset (overflowMix.getTarget());
    monitorGain.reset (monitorGain.getTarget());
    // The delayed ceilings start at the current one (nothing acts on a fresh start).
    const float ceil = dbToGain (ceilingDbSm.current());
    for (int i = 0; i <= TruePeakDetector::kDelay + maxWindow; ++i) ceilingToGuard.process (ceil, 0);
    for (int i = 0; i <= PrecisePeakDetector::kDelay + guardWindow; ++i) ceilingToOutput.process (ceil, 0);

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
    for (auto& c : ch)
    {
        c.limiter.setWindow (window);
        c.limiter.setRelease (p.autoRelease, std::clamp (p.releaseMs, 1.0f, 5000.0f), st.fastScale, st.slowScale, st.slowAttackMs);
        c.spill.setSource (source);
    }

    pushGain.setTarget (dbToGain (std::clamp (p.pushDb, -48.0f, 48.0f)));
    ceilingDbSm.setTarget (std::clamp (p.ceilingDb, -40.0f, 0.0f));
    spillAmount.setTarget (std::clamp (p.spillway, 0.0f, 1.0f));
    clipShapeSm.setTarget (std::clamp (p.clipShape, 0.0f, 1.0f));
    kneeSm.setTarget (st.kneeDb);
    dcMix.setTarget (p.dcFilter ? 1.0f : 0.0f);
    bypassMix.setTarget (p.bypass ? 1.0f : 0.0f);
    overflowMix.setTarget (p.overflow ? 1.0f : 0.0f);
    monitorGain.setTarget (dbToGain (std::clamp (p.monitorGainDb, -40.0f, 20.0f)));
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
    const float link = std::clamp (params.link, 0.0f, 1.0f);
    const int signalDelay = TruePeakDetector::kDelay + maxWindow;
    const int guardDelay = PrecisePeakDetector::kDelay + guardWindow;
    const int preClipDelay = latency;
    const float dcR = (float) std::exp (-2.0 * kPi * 5.0 / sampleRate);   // 5 Hz high-pass

    float inPk = 0.0f, pushedPk = 0.0f, outPk = 0.0f, outTpPk = 0.0f, minGain = 1.0f;
    float clipPre = 0.0f, clipPost = 0.0f;
    float* io[2] { left, right };

    for (int i = 0; i < numSamples; ++i)
    {
        const float push = pushGain.next();
        const float ceilDb = ceilingDbSm.next();
        const float ceil = dbToGain (ceilDb);
        const float amount = spillAmount.next();
        const float shape = clipShapeSm.next();
        const float knee = kneeSm.next();
        const float dc = dcMix.next();
        const float byp = bypassMix.next();
        const float ovf = overflowMix.next();
        const float mon = monitorGain.next();
        const float clipThr = dbToGain (ceilDb + kSpillwayRangeDb * (1.0f - amount));
        const float ceilAtGuard = ceilingToGuard.process (ceil, signalDelay);
        const float ceilAtOutput = ceilingToOutput.process (ceilAtGuard, guardDelay);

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

            s.spill.setClip (clipThr, shape);
            float dryAligned = 0.0f;
            xs[c] = s.spill.process (xp[c], dryAligned);
            clipPre = std::max (clipPre, std::abs (dryAligned));
            clipPost = std::max (clipPost, std::abs (xs[c]));

            const float tp = s.detector.push (xs[c]);
            const float sp = s.samplePeakDelay.process (std::abs (xs[c]), TruePeakDetector::kDelay);
            det[c] = truePeak ? tp : sp;

            inPk = std::max (inPk, std::abs (x));
            pushedPk = std::max (pushedPk, std::abs (xp[c]));
        }

        if (! lightMetering) inMeter.push (raw[0], raw[1]);

        const float d0 = std::max (det[0], link * det[1]);
        const float d1 = std::max (det[1], link * det[0]);
        // A hair under the ceiling once limiting (-0.0001 dB): rounding never lands on the wrong side.
        auto need = [&] (float d) { const float r = LimiterChannel::requiredGain (d, ceil, ceilDb, knee); return r < 1.0f ? r * kMargin : 1.0f; };
        const float req[2] { need (d0), need (d1) };

        // Stage 1: the levee.
        float y1[2], g[2], gd[2];
        for (int c = 0; c < 2; ++c)
        {
            auto& s = ch[(size_t) c];
            const float gl = s.limiter.process (req[c]);
            g[c] = s.gainDelay.process (gl, maxWindow - s.limiter.window());   // align to the constant latency
            y1[c] = s.signalDelay.process (xs[c], signalDelay) * g[c];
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

        for (int c = 0; c < 2; ++c)
        {
            auto& s = ch[(size_t) c];
            const float pre = s.preClipDelay.process (xp[c], preClipDelay);
            float o = y[c] * mon;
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
}
} // namespace lv
