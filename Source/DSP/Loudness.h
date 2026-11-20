#pragma once
// Loudness meter after ITU-R BS.1770-4 and EBU R128 / EBU Tech 3341-3342.
//
//   K-weighting   high shelf (+4 dB above ~1.7 kHz) then the RLB high-pass (~38 Hz),
//                 coefficients computed for any sample rate.
//   Momentary     mean square over the last 400 ms.
//   Short-term    over the last 3 s.
//   Integrated    400 ms blocks every 100 ms, gated at -70 LUFS (absolute) and
//                 -10 LU below the absolute-gated mean (relative).
//   LRA           short-term values every 100 ms, gated at -70 LUFS and -20 LU
//                 relative; the spread between the 10th and the 95th percentile.
//
// Gating uses histograms (0.01 LU bins), so the meter runs for hours with fixed
// memory and constant work per 100 ms. Allocation happens in prepare() only.

#include <array>
#include <cstdint>
#include <vector>

namespace lv
{
class LoudnessMeter
{
public:
    static constexpr double kFloor = -150.0;     // reported for "no measurement yet"

    void prepare (double sampleRate, bool withLra = true);
    void reset();
    /** 1 = mono (left only), 2 = stereo. */
    void setChannels (int n) noexcept { channels = n < 2 ? 1 : 2; }

    void push (float left, float right) noexcept;

    double momentary() const noexcept  { return momentaryLufs; }
    double shortTerm() const noexcept  { return shortTermLufs; }
    double integrated() const noexcept { return integratedLufs; }
    double range() const noexcept      { return lraLu; }
    /** Seconds of audio since the last reset. */
    double seconds() const noexcept    { return (double) samplesMeasured / rate; }
    /** Gated 400 ms blocks behind the integrated value (0 = nothing above -70 LUFS yet). */
    uint32_t gatedBlocks() const noexcept { return blocksAbsolute; }

    /** Loudness (LUFS) of a mean-square energy sum. */
    static double toLufs (double energy) noexcept;

private:
    struct Biquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        double process (double x) noexcept
        {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
        void reset() noexcept { z1 = z2 = 0.0; }
    };

    struct Histogram
    {
        static constexpr int kBins = 8000;           // -70 .. +10 LUFS in 0.01 steps
        std::vector<uint32_t> count;
        std::vector<double> energy;
        uint32_t total = 0;
        double totalEnergy = 0.0;
        void init() { count.assign (kBins, 0); energy.assign (kBins, 0.0); total = 0; totalEnergy = 0.0; }
        void clear() { std::fill (count.begin(), count.end(), 0u); std::fill (energy.begin(), energy.end(), 0.0); total = 0; totalEnergy = 0.0; }
        void add (double lufs, double e) noexcept;
        static int binOf (double lufs) noexcept;
        static double lufsOf (int bin) noexcept { return -70.0 + 0.01 * (bin + 0.5); }
    };

    void endOfSubBlock() noexcept;
    void updateIntegrated() noexcept;
    void updateRange() noexcept;

    double rate = 48000.0;
    int channels = 2;
    bool lraEnabled = true;

    std::array<Biquad, 2> shelf, highpass;
    int subBlockLength = 4800, subBlockPos = 0;
    double subBlockSum = 0.0;

    static constexpr int kRing = 30;                 // 3 s of 100 ms sub-blocks
    std::array<double, kRing> ring {};
    int ringPos = 0, ringFilled = 0;

    Histogram blocks, shortTerms;
    uint32_t blocksAbsolute = 0;
    int64_t samplesMeasured = 0;

    double momentaryLufs = kFloor, shortTermLufs = kFloor, integratedLufs = kFloor, lraLu = 0.0;
};
} // namespace lv
