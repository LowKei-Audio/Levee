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
// The window D of one LimiterChannel is fixed while it runs (setWindow + snapWindow).
// When Attack or Style asks for another window, the engine does not move this one:
// it starts a second limiter at the new window, brings it up to date by replaying the
// last few milliseconds of required gains, and crossfades to it (LeveePair in the
// engine). Each limiter's gain is safe for the samples it is aligned to, so any blend of
// the two is safe too: the ceiling still holds by construction, and the gain curve never
// runs backwards or bends (the 1.0 glide moved D by 2 per sample, which replayed a little
// of the gain curve in reverse and clicked when the levee was working).
//
// envelope() and smooth() are the two halves of process(), so the engine can link the
// release of two channels in between (Release Link): it may only lower a gain there,
// which keeps the guarantee.

#include "Common.h"

#include <cstdint>
#include <vector>

namespace lv
{
/** Moving average over the last `length` values (the length is set by reset()). */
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

    /** Lookahead window in samples (made even, clamped to the prepared maximum). It takes
        effect at the next snapWindow() or reset(): a running limiter never changes its window. */
    void setWindow (int d) noexcept { target = std::clamp (d + (d & 1), 2, maxD); }
    /** Jumps to the window at once and clears the history (a fresh start). */
    void snapWindow() noexcept { reset(); }
    /** The window in use: process() output belongs to the sample fed window() steps earlier. */
    int window() const noexcept { return D; }
    int targetWindow() const noexcept { return target; }

    /** The release envelope (dB, <= 0), so a new limiter can start where an old one is. */
    struct ReleaseState { float envDb = 0.0f, slowDb = 0.0f; };
    ReleaseState releaseState() const noexcept { return { envDb, slowDb }; }
    void setReleaseState (ReleaseState r) noexcept { envDb = std::min (0.0f, r.envDb); slowDb = std::min (0.0f, r.slowDb); }
    /** The release envelope after the last envelope() call (dB, <= 0). */
    float envelopeDb() const noexcept { return envDb; }

    /** Release law: Auto (dual stage) or a single release time. */
    void setRelease (bool autoMode, double releaseMs, double fastScale, double slowScale, double slowAttackMs) noexcept
    {
        autoRelease = autoMode;
        relSingle = (float) onePoleCoeff (releaseMs, sampleRate);
        relFast   = (float) onePoleCoeff (std::max (2.0, releaseMs * fastScale), sampleRate);
        relSlow   = (float) onePoleCoeff (std::max (10.0, releaseMs * slowScale), sampleRate);
        atkSlow   = (float) onePoleCoeff (slowAttackMs, sampleRate);
    }

    /** Required gain for a detector value (linear), with an optional soft knee (dB).
        The knee is the classic quadratic one around the ceiling: from w below it, the gain
        reduction grows as (over + w)^2 / 4w, which meets "exactly at the ceiling" (over)
        with the same slope at w above it, and is "at the ceiling" from there on. It never
        lets a peak above the ceiling ((over - w)^2 >= 0), and as the knee narrows it becomes
        the hard knee smoothly. (1.0 kept the parabola going beyond w: it took more and more
        gain off big peaks, and a knee gliding to or from 0, on a Style change, asked for
        hundreds of dB and dropped the sound out.) */
    static float requiredGain (float detect, float ceiling, float ceilingDb, float kneeDb) noexcept
    {
        if (kneeDb <= 0.0f)
            return detect > ceiling ? ceiling / detect : 1.0f;
        const float over = gainToDb (detect) - ceilingDb;   // dB above the ceiling
        const float w = kneeDb;
        if (over <= -w) return 1.0f;
        if (over >= w) return ceiling / detect;              // past the knee: exactly at the ceiling
        const float grDb = -(over + w) * (over + w) / (4.0f * w);   // gentle compression into the knee
        return std::min (dbToGain (grDb), over > 0.0f ? ceiling / detect : 1.0f);
    }

    /** Lowest side gain M/S mode reaches before it takes reduction from the mid (-12 dB). */
    static constexpr float kSideFloor = 0.25118864f;

    /** M/S (1.2): required (mid, side) gains for one sample. Every L/R peak is |m| + |s|
        (max(|m + s|, |m - s|) = |m| + |s|, and the same holds for the detectors' peaks), so
        the ceiling asks rm am + rs as <= linked (am + as), where `linked` is what a linked
        limiter needs for that peak. Smaller gains always keep that rule, which is all the
        no-overshoot guarantee needs, per channel. Two answers meet it with equality:
          linked      rm = rs = linked
          side first  the side comes down first (to -12 dB), then the mid; the mid is never cut
                      deeper than a linked limiter would cut it (below -12 dB of reduction side
                      first has nothing to offer and is the linked answer)
        t (Transient Link) blends them: a blend of two answers is an answer. */
    static void midSideRequired (float am, float as, float linked, float t, float& rm, float& rs) noexcept
    {
        if (linked >= 1.0f) { rm = rs = 1.0f; return; }
        float sm = linked, ss = linked;
        if (linked > kSideFloor && as > 1.0e-12f)
        {
            const float T = linked * (am + as);
            if (am <= 1.0e-12f) { sm = 1.0f; ss = linked; }
            else
            {
                ss = std::max (kSideFloor, (T - am) / as);
                sm = std::min (1.0f, (T - ss * as) / am);
            }
        }
        t = std::clamp (t, 0.0f, 1.0f);
        rm = sm + (linked - sm) * t;
        rs = ss + (linked - ss) * t;
    }

    /** Feeds one required gain; returns the gain for the sample fed window() steps earlier. */
    float process (float gReq) noexcept { return smooth (envelope (gReq)); }

    /** First half of process(): the hold (sliding minimum) and the release. The result may be
        lowered (never raised) before it goes to smooth(). */
    float envelope (float gReq) noexcept
    {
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
        return e;
    }

    /** Second half of process(): two cascaded moving averages of length L. */
    float smooth (float e) noexcept { return std::min (1.0f, box2.push (box1.push (e))); }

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
