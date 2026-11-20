#pragma once
// The levee itself: a lookahead gain computer that cannot overshoot.
//
// For each detector value d (the peak around one sample) the gain that puts that
// sample exactly at the ceiling is g = ceiling / d (or a soft-knee curve for Glue).
// Then, per channel:
//
//   hold     h[n] = min of g over the last D + 1 values        (sliding minimum)
//   release  e[n] = min(h[n], e[n-1] released toward 0 dB)      (dual-stage in Auto)
//   smooth   out  = two cascaded moving averages of length L     (D = 2L - 2)
//
// Every value averaged into out[n] is <= g of the sample n - D (each one is a
// minimum over a window that contains it), so the gain applied to the signal
// delayed by D is always low enough: the output never exceeds the ceiling, by
// construction. The two moving averages make the attack a smooth triangle of
// length ~D instead of a step, which is what keeps distortion low.
//
// The window D follows Attack and Style. A new window is not jumped to: it glides
// by 2 samples per sample (L by 1), and the moving averages grow or shrink over
// their real history, so changing Attack or Style mid-song never clicks. The
// engine keeps its latency constant by delaying the gain by (Dmax - D).

#include "Common.h"

#include <cstdint>
#include <vector>

namespace lv
{
/** Moving average over the last `length` values, whose length can change by one at a time
    without losing history (the ring keeps more values than the window uses). */
class MovingAverage
{
public:
    void prepare (int maxLength)
    {
        int cap = 4;
        while (cap < maxLength + 4) cap <<= 1;
        ring.assign ((size_t) cap, 1.0f);
        mask = cap - 1;
    }
    void reset (int len, float value) noexcept
    {
        std::fill (ring.begin(), ring.end(), value);
        length = len;
        w = 0;
        sum = (double) value * len;
        sinceResum = 0;
    }
    float push (float v) noexcept
    {
        ring[(size_t) (w & mask)] = v;
        sum += (double) v - (double) ring[(size_t) ((w - length) & mask)];
        ++w;
        // Re-sum now and then: the running sum never drifts, whatever the session length.
        if (++sinceResum >= 4096) resum();
        return (float) (sum / length);
    }
    void grow() noexcept   { sum += (double) ring[(size_t) ((w - length - 1) & mask)]; ++length; }
    void shrink() noexcept { if (length > 1) { sum -= (double) ring[(size_t) ((w - length) & mask)]; --length; } }
    int size() const noexcept { return length; }

private:
    void resum() noexcept
    {
        double s = 0.0;
        for (int i = 1; i <= length; ++i) s += ring[(size_t) ((w - i) & mask)];
        sum = s;
        sinceResum = 0;
    }

    std::vector<float> ring { 1.0f };
    int64_t w = 0;
    int mask = 0, length = 1, sinceResum = 0;
    double sum = 1.0;
};

class LimiterChannel
{
public:
    void prepare (double sr, int maxWindow)
    {
        sampleRate = sr;
        maxD = std::max (2, maxWindow + (maxWindow & 1));
        dequeIdx.assign ((size_t) (maxD + 4), 0);
        dequeVal.assign ((size_t) (maxD + 4), 1.0f);
        box1.prepare (maxD / 2 + 1);
        box2.prepare (maxD / 2 + 1);
        target = D = std::min (D, maxD);
        reset();
    }

    void reset()
    {
        head = tail = count = 0;
        n = 0;
        envDb = slowDb = 0.0f;
        D = target;
        box1.reset (D / 2 + 1, 1.0f);
        box2.reset (D / 2 + 1, 1.0f);
    }

    /** Lookahead window in samples (made even, clamped to the prepared maximum). It glides there. */
    void setWindow (int d) noexcept { target = std::clamp (d + (d & 1), 2, maxD); }
    /** Jumps to the window at once (only on a fresh start: reset() does this too). */
    void snapWindow() noexcept { D = target; box1.reset (D / 2 + 1, 1.0f); box2.reset (D / 2 + 1, 1.0f); }
    /** The window used by the last process() call: its output belongs to the sample fed D steps earlier. */
    int window() const noexcept { return D; }

    /** Release law: Auto (dual stage) or a single release time. */
    void setRelease (bool autoMode, double releaseMs, double fastScale, double slowScale, double slowAttackMs) noexcept
    {
        autoRelease = autoMode;
        relSingle = (float) onePoleCoeff (releaseMs, sampleRate);
        relFast   = (float) onePoleCoeff (std::max (2.0, releaseMs * fastScale), sampleRate);
        relSlow   = (float) onePoleCoeff (std::max (10.0, releaseMs * slowScale), sampleRate);
        atkSlow   = (float) onePoleCoeff (slowAttackMs, sampleRate);
    }

    /** Required gain for a detector value (linear), with an optional soft knee (dB). */
    static float requiredGain (float detect, float ceiling, float ceilingDb, float kneeDb) noexcept
    {
        if (kneeDb <= 0.0f)
            return detect > ceiling ? ceiling / detect : 1.0f;
        const float over = gainToDb (detect) - ceilingDb;   // dB above the ceiling
        const float w = kneeDb;
        if (over <= -w) return 1.0f;
        float grDb = -(over + w) * (over + w) / (4.0f * w);   // gentle compression into the knee
        if (over > 0.0f) grDb = std::min (grDb, -over);         // never above the ceiling
        return dbToGain (grDb);
    }

    /** Feeds one required gain; returns the gain for the sample fed window() steps earlier. */
    float process (float gReq) noexcept
    {
        // Glide toward the target window, 2 samples (one per moving average) at a time.
        if (D < target)      { D += 2; box1.grow();   box2.grow(); }
        else if (D > target) { D -= 2; box1.shrink(); box2.shrink(); }

        // Sliding minimum over the last D + 1 values (monotonic deque).
        const int cap = (int) dequeIdx.size();
        while (count > 0 && dequeVal[(size_t) ((tail - 1 + cap) % cap)] >= gReq) { tail = (tail - 1 + cap) % cap; --count; }
        dequeIdx[(size_t) tail] = n;
        dequeVal[(size_t) tail] = gReq;
        tail = (tail + 1) % cap;
        ++count;
        while (count > 0 && dequeIdx[(size_t) head] < n - D) { head = (head + 1) % cap; --count; }
        const float hold = dequeVal[(size_t) head];
        ++n;

        // Release (in dB). The envelope can only go down to the hold, never below what is needed.
        float e = 1.0f;
        if (hold < 1.0f || envDb < 0.0f || slowDb < 0.0f)
        {
            const float t = gainToDb (hold, -120.0f);
            if (autoRelease)
            {
                // Slow stage follows sustained limiting; the fast stage recovers single hits back to it.
                slowDb = t < slowDb ? t + (slowDb - t) * atkSlow : t + (slowDb - t) * relSlow;
                const float up = envDb < slowDb ? slowDb + (envDb - slowDb) * relFast : envDb;
                envDb = std::min (t, up);
            }
            else
            {
                envDb = std::min (t, envDb * relSingle);
            }
            if (envDb > -1.0e-6f) envDb = 0.0f;
            if (slowDb > -1.0e-6f) slowDb = 0.0f;
            e = envDb >= 0.0f ? 1.0f : std::min (hold, dbToGain (envDb));
        }

        // Two cascaded moving averages of length L.
        return std::min (1.0f, box2.push (box1.push (e)));
    }

private:
    double sampleRate = 48000.0;
    int maxD = 2, D = 2, target = 2;

    std::vector<int64_t> dequeIdx;   // 64-bit sample index: no wrap in any session
    std::vector<float> dequeVal;
    int head = 0, tail = 0, count = 0;
    int64_t n = 0;

    bool autoRelease = true;
    float relSingle = 0.0f, relFast = 0.0f, relSlow = 0.0f, atkSlow = 0.0f;
    float envDb = 0.0f, slowDb = 0.0f;

    MovingAverage box1, box2;
};
} // namespace lv
