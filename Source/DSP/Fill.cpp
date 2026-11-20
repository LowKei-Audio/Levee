#include "Fill.h"
#include "LeveeEngine.h"

#include <cmath>
#include <memory>
#include <vector>

namespace lv
{
FillResult computeFill (const float* left, const float* right, int numSamples, double sampleRate, int channels,
                        EngineParams params, double targetLufs,
                        std::atomic<int>* progress, const std::atomic<bool>* cancel)
{
    using L = FillLimits;
    FillResult result;
    auto cancelled = [cancel] { return cancel != nullptr && cancel->load (std::memory_order_relaxed); };

    // What came in: long enough, loud enough?
    {
        LoudnessMeter meter;
        meter.prepare (sampleRate, false);
        meter.setChannels (channels);
        for (int i = 0; i < numSamples; ++i) meter.push (left[i], right[i]);
        result.inputLufs = meter.integrated();
    }
    if (numSamples < (int) (L::kMinSeconds * sampleRate)) { result.status = FillResult::Status::TooShort; return result; }
    if (result.inputLufs < L::kMinInputLufs)              { result.status = FillResult::Status::TooQuiet; return result; }

    // A private engine with the current sound and no monitoring.
    params.bypass = false;
    params.overflow = false;
    params.monitorGainDb = 0.0f;
    params.dither = Dither::Off;
    auto engine = std::make_unique<LeveeEngine>();
    engine->setParams (params);
    engine->prepare (sampleRate);
    engine->setChannels (channels);
    engine->setLightMetering (true);

    constexpr int kBlock = 1024;
    std::vector<float> bl (kBlock), br (kBlock);

    struct Eval { float push; double lufs; double avgGr; double maxGr; };
    auto render = [&] (float push) -> Eval
    {
        params.pushDb = push;
        engine->setParams (params);
        engine->reset();
        const int latency = engine->getLatencySamples();
        for (int i = 0; i < numSamples + latency; i += kBlock)
        {
            const int n = std::min (kBlock, numSamples + latency - i);
            for (int k = 0; k < n; ++k)
            {
                const int s = i + k;
                bl[(size_t) k] = s < numSamples ? left[s] : 0.0f;
                br[(size_t) k] = s < numSamples ? right[s] : 0.0f;
            }
            engine->process (bl.data(), br.data(), n);
        }
        ++result.renders;
        if (progress != nullptr) progress->store (result.renders, std::memory_order_relaxed);
        return { push, engine->outputMeter().integrated(), engine->stats().averageDb(), engine->stats().grMaxDb };
    };

    Eval best { 0.0f, -1.0e9, 0.0, 0.0 };
    auto consider = [&] (const Eval& e)
    {
        if (std::abs (e.lufs - targetLufs) < std::abs (best.lufs - targetLufs)) best = e;
    };

    // Below the limit, Push moves loudness 1:1: start there.
    float p0 = (float) std::clamp (targetLufs - result.inputLufs, (double) L::kMinPushDb, (double) L::kMaxPushDb);
    Eval e0 = render (p0);
    consider (e0);

    // Bracket: lo has output below the target, hi above (when found).
    bool haveLo = false, haveHi = false;
    Eval lo {}, hi {};
    auto file = [&] (const Eval& e)
    {
        if (e.lufs < targetLufs) { if (! haveLo || e.push > lo.push) { lo = e; haveLo = true; } }
        else                     { if (! haveHi || e.push < hi.push) { hi = e; haveHi = true; } }
    };
    file (e0);

    Eval prev = e0, cur = e0;
    bool first = true;
    while (std::abs (cur.lufs - targetLufs) > L::kToleranceLu && result.renders < L::kMaxRenders && ! cancelled())
    {
        const double err = targetLufs - cur.lufs;
        double next;
        if (first)
        {
            // First step: the limiter makes the slope < 1; assume a moderate slope.
            next = cur.push + err / (err > 0.0 ? 0.6 : 1.0);
            first = false;
        }
        else
        {
            const double slope = (cur.lufs - prev.lufs) / (double) (cur.push - prev.push);
            next = slope > 0.02 ? cur.push + err / slope : cur.push + err * 2.0;
        }
        // Stay inside the bracket (bisect when the secant leaves it).
        if (haveLo && haveHi && (next <= lo.push || next >= hi.push)) next = 0.5 * (lo.push + hi.push);
        next = std::clamp (next, (double) L::kMinPushDb, (double) L::kMaxPushDb);
        if (std::abs (next - cur.push) < 1.0e-3)
        {
            if (next >= L::kMaxPushDb - 1.0e-3 && cur.lufs < targetLufs) break;   // the target is out of reach
            next = cur.push + (err > 0.0 ? 0.05 : -0.05);
        }
        prev = cur;
        cur = render ((float) next);
        consider (cur);
        file (cur);
    }

    if (cancelled()) { result.status = FillResult::Status::Cancelled; return result; }

    result.pushDb = best.push;
    result.outputLufs = best.lufs;
    result.averageGrDb = best.avgGr;
    result.maxGrDb = best.maxGr;
    result.status = std::abs (best.lufs - targetLufs) <= 0.5 ? FillResult::Status::Ok : FillResult::Status::Unreachable;
    return result;
}
} // namespace lv
