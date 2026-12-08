#pragma once
// Spillway: the soft clipper in front of the levee. It takes the sharpest peaks
// (snares, 808 attacks) before the limiter sees them, so the limiter works less
// and pumps less. Clipping makes harmonics, so it runs oversampled: 2x, 4x or 8x,
// with linear-phase half-band filters (Kaiser-windowed, ~80 dB stopband).
//
// Structure (per channel):
//   x -> up1 (2x, shared) -> clip @2x ------------------------------> down1a -> chain 2x
//                  '-> up2 (4x, shared) -> clip @4x -> pad -> down2a -> down1b -> chain 4x
//                             '-> up3 (8x) -> clip @8x -> pad -> down3 -> down2b -> down1c -> chain 8x
//   x -> delay (kLatency) ------------------------------------------------------> dry
// All three chains run all the time (they are cheap), each padded to the same integer
// latency (kLatency base samples), so switching Quality, or switching the Spillway on and
// off, is a short crossfade between signals that are already warm and aligned: no click.
// With the Spillway off the output is the dry path: bit-exact, untouched.

#include "Common.h"

#include <array>

namespace lv
{
/** Half-band FIR shared by the 2x interpolators and decimators. Odd length N = 4k + 3,
    centre c = (N - 1) / 2 (odd): every tap at an even distance from the centre is zero. */
struct HalfbandKernel
{
    std::vector<float> even;   // taps at even indices (all non-zero), oldest -> newest order
    int length = 0, centre = 0;

    static HalfbandKernel make (int length, double beta)
    {
        HalfbandKernel k;
        k.length = length;
        k.centre = (length - 1) / 2;
        const auto h = kaiserSinc (length, 0.25, beta);
        // The centre tap is 0.5 by construction; scale the even taps to sum to exactly 0.5 so
        // both polyphase branches have unity gain (no DC step between even and odd samples).
        double evenSum = 0.0;
        for (int i = 0; i < length; i += 2) evenSum += h[(size_t) i];
        for (int i = 0; i < length; i += 2) k.even.push_back ((float) (0.5 * h[(size_t) i] / evenSum));
        return k;
    }
};

/** 2x interpolator: one sample in, two out (gain 2 so the level is kept). */
class HalfbandUp
{
public:
    void init (const HalfbandKernel& k)
    {
        kernel = &k;
        const int n = (int) k.even.size();
        hist.assign ((size_t) (2 * n), 0.0f);
        size = n;
        pos = 0;
        centreDelay = (k.centre - 1) / 2;           // the odd phase is the centre tap alone
    }
    void reset() { std::fill (hist.begin(), hist.end(), 0.0f); pos = 0; }

    void process (float x, float& outEven, float& outOdd) noexcept
    {
        hist[(size_t) pos] = x;
        hist[(size_t) (pos + size)] = x;
        const float* h = hist.data() + pos + 1;     // oldest .. newest
        const float* c = kernel->even.data();
        float acc = 0.0f;
        // y[2n] = 2 * sum_j h[2j] x[n - j]: newest sample pairs with tap 0.
        for (int j = 0; j < size; ++j) acc += c[j] * h[size - 1 - j];
        outEven = 2.0f * acc;
        outOdd = h[size - 1 - centreDelay];          // 2 * h[c] * x[n - (c - 1) / 2], h[c] = 0.5
        pos = (pos + 1) % size;
    }

private:
    const HalfbandKernel* kernel = nullptr;
    std::vector<float> hist;
    int size = 1, pos = 0, centreDelay = 0;
};

/** 2x decimator: two samples in, one out. Output n is centred on input 2n - c, so the
    interpolator + decimator pair is a delay of exactly c samples at the lower rate. */
class HalfbandDown
{
public:
    void init (const HalfbandKernel& k)
    {
        kernel = &k;
        size = (int) k.even.size();
        histEven.assign ((size_t) (2 * size), 0.0f);
        histOdd.assign ((size_t) (2 * size), 0.0f);
        pos = 0;
        centreDelay = (k.centre - 1) / 2;
        pendingOdd = 0.0f;
    }
    void reset()
    {
        std::fill (histEven.begin(), histEven.end(), 0.0f);
        std::fill (histOdd.begin(), histOdd.end(), 0.0f);
        pos = 0;
        pendingOdd = 0.0f;
    }

    /** Takes two consecutive samples (v[2n], v[2n + 1]) and returns y[n]. */
    float push2 (float first, float second) noexcept
    {
        // y[n] = sum_k h[k] v[2n - k]: even k hit the "first" stream (v[2n - 2j]); the centre
        // (odd) hits v[2n - c], an odd sample: the "second" stream delayed (c + 1) / 2 calls,
        // i.e. the previous call's second sample delayed (c - 1) / 2 more.
        histEven[(size_t) pos] = first;
        histEven[(size_t) (pos + size)] = first;
        histOdd[(size_t) pos] = pendingOdd;
        histOdd[(size_t) (pos + size)] = pendingOdd;
        pendingOdd = second;
        const float* e = histEven.data() + pos + 1;
        const float* o = histOdd.data() + pos + 1;
        const float* c = kernel->even.data();
        float acc = 0.0f;
        for (int j = 0; j < size; ++j) acc += c[j] * e[size - 1 - j];
        acc += 0.5f * o[size - 1 - centreDelay];
        pos = (pos + 1) % size;
        return acc;
    }

private:
    const HalfbandKernel* kernel = nullptr;
    std::vector<float> histEven, histOdd;
    int size = 1, pos = 0, centreDelay = 0;
    float pendingOdd = 0.0f;
};

class Spillway
{
public:
    /** Path latency in base samples (the same for every chain and for the dry path). */
    static constexpr int kLatency = 64;

    enum Source : int { Dry = 0, Chain2, Chain4, Chain8 };

    Spillway()
    {
        static const HalfbandKernel k1 = HalfbandKernel::make (107, 10.0); // base <-> 2x: passes to 0.44 fs, ~100 dB stopband
        static const HalfbandKernel k2 = HalfbandKernel::make (31, 7.9);   // 2x <-> 4x: images are further away
        static const HalfbandKernel k3 = HalfbandKernel::make (23, 7.9);   // 4x <-> 8x
        up1.init (k1); up2.init (k2); up3.init (k3);
        down1a.init (k1); down1b.init (k1); down1c.init (k1);
        down2a.init (k2); down2b.init (k2);
        down3.init (k3);
        // Pads make every chain an integer number of base samples (see kLatency):
        //   2x: c1 = 53                              -> +11 base samples
        //   4x: 53 + 15/2 = 60.5         (+2 @4x)    -> 61, then +3 base samples
        //   8x: 53 + 15/2 + 11/4 = 63.25 (+6 @8x)    -> 64
        pad4.resize (4);
        pad8.resize (8);
        dryDelay.resize (kLatency);
        delay2.resize (16);
        delay4.resize (4);
    }

    void prepare (double sampleRate)
    {
        fadeStep = (float) (1.0 / std::max (1.0, 0.020 * sampleRate));   // 20 ms crossfades
        reset();
    }

    void reset()
    {
        up1.reset(); up2.reset(); up3.reset();
        down1a.reset(); down1b.reset(); down1c.reset(); down2a.reset(); down2b.reset(); down3.reset();
        pad4.clear(); pad8.clear(); dryDelay.clear(); delay2.clear(); delay4.clear();
        from = to;
        fade = 1.0f;
    }

    /** Chooses the path: Dry when the Spillway is off, otherwise the chain for the Quality.
        A change made while a crossfade runs waits for it to finish, then fades on from there
        (1.0 restarted from the dominant path, which jumped when presets or automation
        changed Spillway or Quality twice within 20 ms). */
    void setSource (Source s) noexcept { pending = s; }
    void snapToSource (Source s) noexcept { from = to = pending = s; fade = 1.0f; }
    /** The path asked for last (it may still be on its way). */
    Source currentSource() const noexcept { return pending; }

    /** Clipper threshold (linear) and shape (0 hard .. 1 soft) for the next sample. */
    void setClip (float threshold, float shape) noexcept
    {
        thr = std::max (1.0e-6f, threshold);
        invThr = 1.0f / thr;
        knee = 1.0f - 0.5f * std::clamp (shape, 0.0f, 1.0f);   // linear below knee * threshold
    }

    /** One base sample in, one out (delayed by kLatency). `dryOut` receives the aligned dry signal. */
    float process (float x, float& dryOut) noexcept
    {
        // --- 2x: shared up-stage, clip, its own decimator ---
        float u0, u1;
        up1.process (x, u0, u1);
        const float c2 = down1a.push2 (clip (u0), clip (u1));

        // --- 4x ---
        float v0, v1, v2, v3;
        up2.process (u0, v0, v1);
        up2.process (u1, v2, v3);
        const float a0 = pad4.process (clip (v0), 2), a1 = pad4.process (clip (v1), 2);
        const float a2 = pad4.process (clip (v2), 2), a3 = pad4.process (clip (v3), 2);
        // (Separate statements: the order of evaluation of function arguments is unspecified.)
        const float m0 = down2a.push2 (a0, a1);
        const float m1 = down2a.push2 (a2, a3);
        const float c4 = down1b.push2 (m0, m1);

        // --- 8x ---
        std::array<float, 8> w {};
        up3.process (v0, w[0], w[1]);
        up3.process (v1, w[2], w[3]);
        up3.process (v2, w[4], w[5]);
        up3.process (v3, w[6], w[7]);
        for (auto& s : w) s = pad8.process (clip (s), 6);
        const float b0 = down3.push2 (w[0], w[1]), b1 = down3.push2 (w[2], w[3]);
        const float b2 = down3.push2 (w[4], w[5]), b3 = down3.push2 (w[6], w[7]);
        const float n0 = down2b.push2 (b0, b1);
        const float n1 = down2b.push2 (b2, b3);
        const float c8 = down1c.push2 (n0, n1);

        const float s2 = delay2.process (c2, 11);
        const float s4 = delay4.process (c4, 3);
        dryOut = dryDelay.process (x, kLatency);

        const float outs[4] { dryOut, s2, s4, c8 };
        if (fade >= 1.0f)
        {
            if (pending == to) return outs[to];
            from = to;
            to = pending;
            fade = 0.0f;
        }
        // Raised-cosine crossfade: it starts and ends at zero speed (no corner in the level).
        fade = std::min (1.0f, fade + fadeStep);
        const float mix = 0.5f - 0.5f * std::cos (3.14159265f * fade);
        return outs[from] + (outs[to] - outs[from]) * mix;
    }

    /** The clip curve on its own (tests): hard at shape 0, tanh-soft above the knee at 1. */
    float clip (float x) const noexcept
    {
        const float u = std::abs (x) * invThr;
        if (u <= knee) return x;
        float y;
        if (knee >= 1.0f) y = 1.0f;
        else
        {
            const float span = 1.0f - knee;
            y = knee + span * fastTanh ((u - knee) / span);
        }
        return std::copysign (y * thr, x);
    }

    static float fastTanh (float x) noexcept
    {
        if (x >= 3.0f) return 1.0f;
        const float x2 = x * x;
        return std::min (1.0f, x * (27.0f + x2) / (27.0f + 9.0f * x2));
    }

private:
    HalfbandUp up1, up2, up3;
    HalfbandDown down1a, down1b, down1c, down2a, down2b, down3;
    DelayLine pad4, pad8, dryDelay, delay2, delay4;

    float thr = 1.0f, invThr = 1.0f, knee = 0.75f;
    Source from = Dry, to = Dry, pending = Dry;
    float fade = 1.0f, fadeStep = 0.001f;
};
} // namespace lv
