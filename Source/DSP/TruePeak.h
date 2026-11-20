#pragma once
// True-peak estimation: the peak of the analogue waveform a DAC rebuilds from the
// samples, which can sit between them (inter-sample peaks).
//
// 4x polyphase interpolation with a Kaiser-windowed sinc. Two sizes:
//   32 taps per phase (128 in all)  - the meter, and the main limiter's detector
//   64 taps per phase (256 in all)  - the Crest guard: a sharper filter, flat to
//                                     ~0.47 fs, so even near-Nyquist content (bright
//                                     cymbals, noise) is measured, not filtered away.
// For the limiter, each run of interpolated points is also refined with a parabola
// through the highest point and its neighbours: a 4x grid alone can miss a peak by
// up to ~0.5 dB at 20 kHz, the parabola brings that to ~0.01 dB.
//
// The interpolated points of step n lie between input samples n - D and n - D + 1,
// D = taps per phase / 2. TruePeakDetector gives the peak around one sample (both
// neighbouring intervals) kDelay = D steps after it went in.

#include "Common.h"

#include <array>

namespace lv
{
template <int TapsPerPhase>
class TruePeakInterpolator
{
public:
    static constexpr int kFactor = 4;
    static constexpr int kTapsPerPhase = TapsPerPhase;
    static constexpr int kTaps = kFactor * kTapsPerPhase;
    /** Interval reported at step n starts at input sample n - kIntervalDelay. */
    static constexpr int kIntervalDelay = kTapsPerPhase / 2;

    /** Detectors (`detector` = true) put their low-pass a little above the original Nyquist:
        content right up to fs/2 is seen (a touch over-read, never under-read: a limiter must
        err on the safe side). The meter uses exactly the original Nyquist. */
    explicit TruePeakInterpolator (bool detector = false)
    {
        static const auto standard = makeTable (1.0);
        static const auto widened = makeTable (detectorCutoff());
        coeffs = detector ? &widened : &standard;
        reset();
    }

    static constexpr double detectorCutoff() { return TapsPerPhase >= 64 ? 1.03 : 1.06; }

    void reset() noexcept
    {
        history.fill (0.0f);
        pos = 0;
    }

    /** Feeds one sample. Returns the interpolated points of the newest complete interval
        in `points` (4 values, time order), and the two input samples bounding it. */
    void push (float x, std::array<float, kFactor>& points, float& left, float& right) noexcept
    {
        history[(size_t) pos] = x;
        history[(size_t) (pos + kTapsPerPhase)] = x;   // mirrored: contiguous reads
        const float* h = history.data() + pos + 1;      // oldest .. newest (kTapsPerPhase values)

        for (int p = 0; p < kFactor; ++p)
        {
            const float* c = (*coeffs)[(size_t) p].data();
            float acc = 0.0f;
            for (int j = 0; j < kTapsPerPhase; ++j) acc += c[j] * h[j];
            points[(size_t) p] = acc;
        }
        left  = h[kTapsPerPhase - 1 - kIntervalDelay];
        right = h[kTapsPerPhase - kIntervalDelay];
        pos = (pos + 1) % kTapsPerPhase;
    }

private:
    using Table = std::array<std::array<float, (size_t) kTapsPerPhase>, (size_t) kFactor>;

    static Table makeTable (double cutoffScale)
    {
        const auto h = kaiserSinc (kTaps, cutoffScale * 0.5 / kFactor, kTapsPerPhase >= 64 ? 9.0 : 8.0);
        Table t {};
        for (int p = 0; p < kFactor; ++p)
            for (int j = 0; j < kTapsPerPhase; ++j)
            {
                // Reversed per phase so the dot product runs oldest -> newest.
                const int tap = p + kFactor * (kTapsPerPhase - 1 - j);
                t[(size_t) p][(size_t) j] = (float) (kFactor * h[(size_t) tap]);
            }
        return t;
    }

    const Table* coeffs = nullptr;
    std::array<float, (size_t) (2 * kTapsPerPhase)> history {};
    int pos = 0;
};

/** Limiter detector: the true peak around each sample (max of both neighbouring intervals,
    with parabolic refinement), reported kDelay steps after the sample went in. */
template <int TapsPerPhase>
class TruePeakDetectorT
{
public:
    static constexpr int kDelay = TruePeakInterpolator<TapsPerPhase>::kIntervalDelay;

    void reset() noexcept { interp.reset(); prevPoint = prevPrevPoint = prevInterval = 0.0f; }

    /** Feeds a sample; returns the true peak around the sample fed kDelay steps ago. */
    float push (float x) noexcept
    {
        std::array<float, 4> pts {};
        float left = 0.0f, right = 0.0f;
        interp.push (x, pts, left, right);

        // Uniform grid: prevPoint, pts[0..3] (spacing 1/4 sample). Refine around the maximum.
        float best = std::max (std::abs (left), std::abs (right));
        const float grid[5] { prevPoint, pts[0], pts[1], pts[2], pts[3] };
        for (int i = 1; i < 4; ++i)
            best = std::max (best, refine (grid[i - 1], grid[i], grid[i + 1]));
        best = std::max (best, std::abs (pts[3]));   // last point: refined with the next interval
        // The edge point of the previous interval, now with its right neighbour known.
        best = std::max (best, refine (prevPrevPoint, prevPoint, pts[0]));
        prevPrevPoint = pts[2];
        prevPoint = pts[3];

        // Peak around the sample between the previous interval and this one.
        const float around = std::max (prevInterval, best);
        prevInterval = best;
        return around;
    }

    /** Parabolic peak of |y| through three equally spaced points, or |b| if b is not a peak. */
    static float refine (float a, float b, float c) noexcept
    {
        const float s = b >= 0.0f ? 1.0f : -1.0f;
        a *= s; b *= s; c *= s;
        if (b < a || b < c) return std::abs (b);
        const float den = a - 2.0f * b + c;
        if (den >= -1.0e-12f) return b;
        const float d = a - c;
        return b - d * d / (8.0f * den);
    }

private:
    TruePeakInterpolator<TapsPerPhase> interp { true };
    float prevPoint = 0.0f, prevPrevPoint = 0.0f, prevInterval = 0.0f;
};

using TruePeakDetector = TruePeakDetectorT<32>;        // main limiter
using PrecisePeakDetector = TruePeakDetectorT<64>;     // Crest guard

/** Meter: BS.1770-style true peak (max of the 4x points and the samples, no refinement). */
class TruePeakMeter
{
public:
    void reset() noexcept { interp.reset(); }
    float push (float x) noexcept
    {
        std::array<float, 4> pts {};
        float left = 0.0f, right = 0.0f;
        interp.push (x, pts, left, right);
        float m = std::max (std::abs (left), std::abs (right));
        for (float p : pts) m = std::max (m, std::abs (p));
        return m;
    }

private:
    TruePeakInterpolator<32> interp { false };
};
} // namespace lv
