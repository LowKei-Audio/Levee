#pragma once
// Riverbed (1.2): a slow limiter on the low end only, before the Spillway and the levee,
// so the levee no longer has to move the bass (that is where limiter distortion on
// 808s and sub-bass comes from).
//
//   detect   an LR4 low-pass (two Butterworth sections) of each channel, linked peak
//            envelope (8 ms attack, 250 ms release)
//   decide   4:1 above a threshold 3 dB (Amount 0%) to 12 dB (100%) under the ceiling,
//            3 dB soft knee, at most 12 dB, smoothed over 20 ms
//   apply    a dynamic 2nd-order low shelf, H(s) = (M^2 + sqrt2 M s + s^2) / (1 + sqrt2 s + s^2),
//            DC gain M^2, unity above, corner at Freq / sqrt(M) so Freq gets half the cut (dB)
//
// The LR4 band is only measured: subtracting a gained copy of it would not work, because
// its phase lag at the bass leaves most of the bass in place (found and measured in
// Seawall 1.1). The shelf is minimum phase and exactly the identity at M = 1, and the
// engine skips it there, so Amount 0% is bit-exact. The shelf's coefficients follow the
// gain once per 32 samples (the gain itself moves over 20 ms, so no zipper).

#include "Common.h"

#include <array>
#include <cmath>

namespace lv
{
/** Topology-preserving state-variable filter (Zavalishin): low, band and high outputs. */
class Svf
{
public:
    struct Out { float lp, bp, hp; };
    void setup (double hz, double q, double sampleRate) noexcept
    {
        const double g = std::tan (kPi * std::clamp (hz, 5.0, 0.45 * sampleRate) / sampleRate);
        const double r2 = 1.0 / q;
        G = g; R2 = r2; H = 1.0 / (1.0 + r2 * g + g * g);
    }
    void reset() noexcept { s1 = s2 = 0.0; }
    Out process (float x) noexcept
    {
        const double hp = (x - (R2 + G) * s1 - s2) * H;
        const double v1 = G * hp, bp = v1 + s1;
        s1 = bp + v1;
        const double v2 = G * bp, lp = v2 + s2;
        s2 = lp + v2;
        return { (float) lp, (float) bp, (float) hp };
    }
private:
    double G = 0.0, R2 = 1.41421356, H = 1.0, s1 = 0.0, s2 = 0.0;
};

class Riverbed
{
public:
    static constexpr float kMinHz = 40.0f, kMaxHz = 250.0f;
    static constexpr float kRangeDb = 9.0f, kMaxCutDb = 12.0f, kKneeDb = 3.0f;
    static constexpr int kTick = 32;

    void prepare (double sr) noexcept
    {
        sampleRate = sr;
        atk = (float) onePoleCoeff (8.0, sr);
        rel = (float) onePoleCoeff (250.0, sr);
        smoothC = onePoleCoeff (20.0, sr);    // cutting deeper: quick
        smoothUp = onePoleCoeff (150.0, sr);  // letting go: slow, so the low end returns without a thump
        thrC = (float) onePoleCoeff (100.0, sr); // the threshold glides: a Ceiling or amount jump is never a thump
        reset();
    }
    void reset() noexcept
    {
        for (auto& c : chans) { c.a.reset(); c.b.reset(); c.shelf.reset(); }
        env = 0.0f; gain = 1.0; m = 1.0f; lastHz = -1.0f; tick = 0; thrNow = 0.0f; thrPrimed = false;
    }

    /** One stereo sample in place. amount 0..1, hz the crossover, ceilDb the levee's ceiling.
        Returns the cut applied now (linear, <= 1) for the meters. */
    float process (float& l, float& r, float amount, float hz, float ceilDb) noexcept
    {
        if (tick == 0) retune (hz);
        if (++tick == kTick) tick = 0;

        auto& L = chans[0];
        auto& R = chans[1];
        const float lowL = L.b.process (L.a.process (l).lp).lp;
        const float lowR = R.b.process (R.a.process (r).lp).lp;
        const float d = std::max (std::abs (lowL), std::abs (lowR));
        env = d > env ? d + (env - d) * atk : d + (env - d) * rel;

        // The threshold follows the ceiling and the amount, gliding (100 ms) so a jump in either
        // moves the low end as gently as the music does. It starts where it is wanted.
        const float thrWant = ceilDb - 3.0f - kRangeDb * amount;
        thrNow = thrPrimed ? thrWant + (thrNow - thrWant) * thrC : thrWant;
        thrPrimed = true;

        float target = 1.0f;
        if (amount > 0.0f && env > 1.0e-6f)
        {
            const float thrDb = thrNow;
            const float over = gainToDb (env) - thrDb;
            // Soft knee, then 4:1 (0.75 of the overshoot taken off), faded in over the first 10%.
            float red = 0.0f;
            if (over >= kKneeDb * 0.5f) red = -over;
            else if (over > -kKneeDb * 0.5f) red = -(over + kKneeDb * 0.5f) * (over + kKneeDb * 0.5f) / (2.0f * kKneeDb);
            const float fade = std::clamp (amount / 0.1f, 0.0f, 1.0f);
            red = std::max (-kMaxCutDb, 0.75f * red) * (fade * fade * (3.0f - 2.0f * fade));
            if (red < 0.0f) target = dbToGain (red);
        }
        // In double: a 20 ms smoother's steps near unity are finer than a float can hold.
        gain = target + (gain - target) * (target < gain ? smoothC : smoothUp);
        // Back at unity: snap, so the shelf drops out and the path is exact again. Seamless:
        // at M = 1 the shelf (lp + sqrt2 bp + hp) is an identity.
        if (target >= 1.0f && gain > 0.99999) gain = 1.0;

        const auto sl = L.shelf.process (l), sr = R.shelf.process (r);
        if (m < 1.0f)
        {
            constexpr float kSqrt2 = 1.41421356f;
            const float m2 = m * m, m1 = kSqrt2 * m;
            l = m2 * sl.lp + m1 * sl.bp + sl.hp;
            r = m2 * sr.lp + m1 * sr.bp + sr.hp;
        }
        return m * m;
    }

private:
    void retune (float hz) noexcept
    {
        hz = std::clamp (hz, kMinHz, kMaxHz);
        if (std::abs (hz - lastHz) > 0.01f)
        {
            lastHz = hz;
            for (auto& c : chans) { c.a.setup (hz, 0.70710678, sampleRate); c.b.setup (hz, 0.70710678, sampleRate); }
        }
        m = gain >= 1.0 ? 1.0f : std::sqrt (std::max ((float) gain, dbToGain (-kMaxCutDb)));
        for (auto& c : chans) c.shelf.setup (hz / std::sqrt (m), 0.70710678, sampleRate);
    }

    struct Chan { Svf a, b, shelf; };
    std::array<Chan, 2> chans {};
    double sampleRate = 48000.0;
    float atk = 0.0f, rel = 0.0f, thrC = 0.0f, thrNow = 0.0f;
    bool thrPrimed = false;
    double smoothC = 0.0, smoothUp = 0.0, gain = 1.0;
    float env = 0.0f, m = 1.0f, lastHz = -1.0f;
    int tick = 0;
};
} // namespace lv
