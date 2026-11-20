#include "Loudness.h"
#include "Common.h"

#include <algorithm>
#include <cmath>

namespace lv
{
double LoudnessMeter::toLufs (double energy) noexcept
{
    return energy > 1.0e-15 ? -0.691 + 10.0 * std::log10 (energy) : kFloor;
}

int LoudnessMeter::Histogram::binOf (double lufs) noexcept
{
    const int b = (int) std::floor ((lufs + 70.0) * 100.0);
    return std::clamp (b, 0, kBins - 1);
}

void LoudnessMeter::Histogram::add (double lufs, double e) noexcept
{
    const int b = binOf (lufs);
    ++count[(size_t) b];
    energy[(size_t) b] += e;
    ++total;
    totalEnergy += e;
}

void LoudnessMeter::prepare (double sampleRate, bool withLra)
{
    rate = sampleRate;
    lraEnabled = withLra;

    // Stage 1: high shelf (BS.1770 pre-filter), analog prototype re-derived for this rate.
    {
        const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
        const double K = std::tan (kPi * f0 / rate);
        const double Vh = std::pow (10.0, G / 20.0);
        const double Vb = std::pow (Vh, 0.4996667741545416);
        const double a0 = 1.0 + K / Q + K * K;
        Biquad b;
        b.b0 = (Vh + Vb * K / Q + K * K) / a0;
        b.b1 = 2.0 * (K * K - Vh) / a0;
        b.b2 = (Vh - Vb * K / Q + K * K) / a0;
        b.a1 = 2.0 * (K * K - 1.0) / a0;
        b.a2 = (1.0 - K / Q + K * K) / a0;
        shelf = { b, b };
    }
    // Stage 2: RLB high-pass.
    {
        const double f0 = 38.13547087602444, Q = 0.5003270373238773;
        const double K = std::tan (kPi * f0 / rate);
        const double a0 = 1.0 + K / Q + K * K;
        Biquad b;
        b.b0 = 1.0; b.b1 = -2.0; b.b2 = 1.0;
        b.a1 = 2.0 * (K * K - 1.0) / a0;
        b.a2 = (1.0 - K / Q + K * K) / a0;
        highpass = { b, b };
    }

    subBlockLength = std::max (1, (int) std::lround (0.1 * rate));
    blocks.init();
    if (lraEnabled) shortTerms.init();
    reset();
}

void LoudnessMeter::reset()
{
    for (auto& b : shelf) b.reset();
    for (auto& b : highpass) b.reset();
    subBlockPos = 0;
    subBlockSum = 0.0;
    ring.fill (0.0);
    ringPos = ringFilled = 0;
    blocks.clear();
    if (lraEnabled) shortTerms.clear();
    blocksAbsolute = 0;
    samplesMeasured = 0;
    momentaryLufs = shortTermLufs = integratedLufs = kFloor;
    lraLu = 0.0;
}

void LoudnessMeter::push (float left, float right) noexcept
{
    const double l = highpass[0].process (shelf[0].process ((double) left));
    double sum = l * l;
    if (channels == 2)
    {
        const double r = highpass[1].process (shelf[1].process ((double) right));
        sum += r * r;
    }
    subBlockSum += sum;
    ++samplesMeasured;
    if (++subBlockPos >= subBlockLength) endOfSubBlock();
}

void LoudnessMeter::endOfSubBlock() noexcept
{
    ring[(size_t) ringPos] = subBlockSum / subBlockLength;
    ringPos = (ringPos + 1) % kRing;
    ringFilled = std::min (kRing, ringFilled + 1);
    subBlockPos = 0;
    subBlockSum = 0.0;

    auto meanOfLast = [this] (int k)
    {
        double s = 0.0;
        for (int i = 1; i <= k; ++i) s += ring[(size_t) ((ringPos - i + kRing) % kRing)];
        return s / k;
    };

    if (ringFilled >= 4)
    {
        const double e = meanOfLast (4);
        momentaryLufs = toLufs (e);
        if (momentaryLufs >= -70.0)
        {
            blocks.add (momentaryLufs, e);
            ++blocksAbsolute;
            updateIntegrated();
        }
    }
    if (ringFilled >= kRing)
    {
        const double e = meanOfLast (kRing);
        shortTermLufs = toLufs (e);
        if (lraEnabled && shortTermLufs >= -70.0)
        {
            shortTerms.add (shortTermLufs, e);
            updateRange();
        }
    }
}

void LoudnessMeter::updateIntegrated() noexcept
{
    if (blocks.total == 0) { integratedLufs = kFloor; return; }
    const double relGate = toLufs (blocks.totalEnergy / blocks.total) - 10.0;
    const int first = relGate <= -70.0 ? 0 : Histogram::binOf (relGate) + 1;   // bins fully above the gate
    double e = 0.0;
    uint32_t n = 0;
    for (int b = first; b < Histogram::kBins; ++b) { e += blocks.energy[(size_t) b]; n += blocks.count[(size_t) b]; }
    integratedLufs = n > 0 ? toLufs (e / n) : kFloor;
}

void LoudnessMeter::updateRange() noexcept
{
    if (shortTerms.total == 0) { lraLu = 0.0; return; }
    const double relGate = toLufs (shortTerms.totalEnergy / shortTerms.total) - 20.0;
    const int first = relGate <= -70.0 ? 0 : Histogram::binOf (relGate) + 1;
    uint32_t n = 0;
    for (int b = first; b < Histogram::kBins; ++b) n += shortTerms.count[(size_t) b];
    if (n < 2) { lraLu = 0.0; return; }

    const double lowRank = 0.10 * (n - 1), highRank = 0.95 * (n - 1);
    double low = 0.0, high = 0.0;
    bool haveLow = false;
    uint32_t seen = 0;
    for (int b = first; b < Histogram::kBins; ++b)
    {
        const uint32_t c = shortTerms.count[(size_t) b];
        if (c == 0) continue;
        if (! haveLow && (double) (seen + c) > lowRank) { low = Histogram::lufsOf (b); haveLow = true; }
        if ((double) (seen + c) > highRank) { high = Histogram::lufsOf (b); break; }
        seen += c;
    }
    lraLu = std::max (0.0, high - low);
}
} // namespace lv
