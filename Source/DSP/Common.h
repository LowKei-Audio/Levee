#pragma once
// Small DSP building blocks shared by the Levee engine (no JUCE).
//
// Everything here is allocation-free after prepare()/resize(), deterministic
// (no hidden randomness, no time-dependent state) and safe for the audio thread.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace lv
{
inline constexpr double kPi = 3.14159265358979323846;

inline float dbToGain (float db) noexcept   { return std::pow (10.0f, db * 0.05f); }
inline double dbToGain (double db) noexcept { return std::pow (10.0, db * 0.05); }
inline float gainToDb (float g, float floorDb = -150.0f) noexcept
{
    return g > 0.0f ? std::max (floorDb, 20.0f * std::log10 (g)) : floorDb;
}

/** One-pole coefficient for a time constant (time to reach ~63%). */
inline double onePoleCoeff (double ms, double sampleRate) noexcept
{
    if (ms <= 0.0) return 0.0;
    return std::exp (-1.0 / (0.001 * ms * sampleRate));
}

/** Two-pole (critically damped) smoother: a parameter glides to its target with no step and
    no corner. A one-pole glide starts at full speed, so an automation step still put a corner
    (a kink in the slope) into the gain; two cascaded one-poles start at zero speed, speed up,
    then settle (an S-curve), which is what the LowKei Audio family uses for every continuous
    control since Starfire 1.1. `ms` is the overall glide time (each stage takes half).
    The state is double: in float, the step (distance x (1 - coeff)) falls below one float
    step about 1e-5 short of the target and the value would stall there forever. In double both
    stages get within the snap distance and land exactly on the target (bit-exact bypass, unity). */
class Smoother
{
public:
    void prepare (double sampleRate, double ms) noexcept { coeff = onePoleCoeff (0.5 * ms, sampleRate); }
    void reset (float v) noexcept { value = mid = target = v; }
    void setTarget (float t) noexcept { target = t; }
    float next() noexcept
    {
        mid = target + (mid - target) * coeff;
        value = mid + (value - mid) * coeff;
        if (std::abs (mid - target) < 1.0e-9 && std::abs (value - target) < 1.0e-9) value = mid = target;
        return (float) value;
    }
    float current() const noexcept { return (float) value; }
    float getTarget() const noexcept { return (float) target; }
    bool settled() const noexcept { return ! (value < target || value > target) && ! (mid < target || mid > target); }

private:
    double value = 0.0, mid = 0.0, target = 0.0, coeff = 0.0;
};

/** Integer delay line with a fixed maximum (power-of-two ring). */
class DelayLine
{
public:
    void resize (int maxDelay)
    {
        int size = 1;
        while (size < maxDelay + 1) size <<= 1;
        buffer.assign ((size_t) size, 0.0f);
        mask = size - 1;
        pos = 0;
    }
    void clear() noexcept { std::fill (buffer.begin(), buffer.end(), 0.0f); pos = 0; }
    /** Sets every stored sample to `v` (a gain line starts at unity, not at silence). */
    void fill (float v) noexcept { std::fill (buffer.begin(), buffer.end(), v); pos = 0; }

    /** Writes x and returns the sample written `delay` samples ago (0 = x itself). */
    float process (float x, int delay) noexcept
    {
        buffer[(size_t) pos] = x;
        const float y = buffer[(size_t) ((pos - delay) & mask)];
        pos = (pos + 1) & mask;
        return y;
    }

private:
    std::vector<float> buffer { 0.0f };
    int mask = 0, pos = 0;
};

/** Deterministic xorshift32: dither noise that is the same on every run (playback == bounce). */
class Random
{
public:
    explicit Random (uint32_t seed = 0x9E3779B9u) noexcept : state (seed != 0 ? seed : 1u) {}
    void seed (uint32_t s) noexcept { state = s != 0 ? s : 1u; }
    /** Uniform in [0, 1). */
    float next() noexcept
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return (float) (state >> 8) * (1.0f / 16777216.0f);
    }

private:
    uint32_t state;
};

/** Zeroth-order modified Bessel function (Kaiser windows). */
inline double besselI0 (double x) noexcept
{
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 50; ++k)
    {
        term *= (x / (2.0 * k)) * (x / (2.0 * k));
        sum += term;
        if (term < sum * 1.0e-12) break;
    }
    return sum;
}

/** Kaiser-windowed sinc low-pass. `cutoff` in cycles per sample (0..0.5), odd or even length. */
inline std::vector<double> kaiserSinc (int length, double cutoff, double beta)
{
    std::vector<double> h ((size_t) length);
    const double centre = 0.5 * (length - 1);
    const double norm = besselI0 (beta);
    for (int i = 0; i < length; ++i)
    {
        const double t = i - centre;
        const double sinc = std::abs (t) < 1.0e-12 ? 2.0 * cutoff : std::sin (2.0 * kPi * cutoff * t) / (kPi * t);
        const double r = centre > 0.0 ? t / centre : 0.0;
        const double w = besselI0 (beta * std::sqrt (std::max (0.0, 1.0 - r * r))) / norm;
        h[(size_t) i] = sinc * w;
    }
    return h;
}

/** NaN / inf guard: true if the value is finite. */
inline bool isFinite (float x) noexcept { return std::isfinite (x); }
} // namespace lv
