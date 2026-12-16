#include "ReferencePlayer.h"
#include "DSP/Loudness.h"

#include <cmath>

namespace lv
{
ReferencePlayer::ReferencePlayer()
{
    formats.registerBasicFormats();
}

juce::String ReferencePlayer::load (const juce::File& file)
{
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr) return "That file could not be opened. Try WAV, AIFF, FLAC, OGG or MP3.";
    if (reader->sampleRate <= 0.0 || reader->lengthInSamples <= 0) return "That file contains no audio.";

    auto next = std::make_unique<Clip>();
    next->sampleRate = reader->sampleRate;
    const auto maxLen = (juce::int64) (kMaxSeconds * reader->sampleRate);
    const bool cut = reader->lengthInSamples > maxLen;
    const int len = (int) std::min (reader->lengthInSamples, maxLen);
    if (len < (int) reader->sampleRate) return "That file is too short to use as a reference (under a second).";
    next->audio.setSize (2, len);
    // Mono files play on both sides; anything wider uses the first two channels.
    reader->read (&next->audio, 0, len, 0, true, reader->numChannels > 1);
    if (reader->numChannels == 1) next->audio.copyFrom (1, 0, next->audio, 0, 0, len);

    // Integrated loudness of the whole reference, measured the same way as the master.
    LoudnessMeter meter;
    meter.setChannels (reader->numChannels == 1 ? 1 : 2);
    meter.prepare (reader->sampleRate, false);
    const float* l = next->audio.getReadPointer (0);
    const float* r = next->audio.getReadPointer (1);
    for (int i = 0; i < len; ++i) meter.push (l[i], r[i]);
    const double lufs = meter.integrated();

    {
        const juce::SpinLock::ScopedLockType sl (lock);
        std::swap (clip, next);   // the old clip is freed below, on this (message) thread
        restartRequested.store (true);
    }
    next.reset();
    truncated = cut;
    clipName = file.getFileNameWithoutExtension();
    clipFile = file;
    clipLufs.store ((float) lufs);
    clipLength.store (len);
    return {};
}

void ReferencePlayer::clear()
{
    active.store (false);
    std::unique_ptr<Clip> old;
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        std::swap (clip, old);
    }
    clipLength.store (0);
    clipLufs.store (-150.0f);
    progress.store (0.0f);
    clipName.clear();
    clipFile = juce::File();
    truncated = false;
}

void ReferencePlayer::prepare (double hostSampleRate) noexcept
{
    hostRate.store (hostSampleRate);
    fadeStep = (float) (1.0 / std::max (1.0, kFadeMs * 0.001 * hostSampleRate));
    gainCoeff = (float) std::exp (-1.0 / (0.05 * hostSampleRate));   // 50 ms gain glide
    mix = 0.0f;
    gainNow = std::pow (10.0f, gainDb.load() / 20.0f);
}

void ReferencePlayer::process (float* left, float* right, int numSamples, bool allowed) noexcept
{
    const bool want = allowed && active.load (std::memory_order_relaxed);
    if (! allowed) mix = 0.0f;   // offline: gone at once, not faded
    if (! want && mix <= 0.0f) { audible.store (false, std::memory_order_relaxed); return; }

    const juce::SpinLock::ScopedTryLockType tl (lock);
    if (! tl.isLocked() || clip == nullptr)
    {
        // Contended (a new file going in) or cleared: fade the master back without the reference.
        for (int i = 0; i < numSamples && mix > 0.0f; ++i)
        {
            mix = std::max (0.0f, mix - fadeStep);
            left[i] *= 1.0f - mix;   // brief dip rather than a jump
            right[i] *= 1.0f - mix;
        }
        audible.store (mix > 0.0f, std::memory_order_relaxed);
        return;
    }

    if (restartRequested.exchange (false)) position = 0.0;
    const int len = clip->audio.getNumSamples();
    const float* srcL = clip->audio.getReadPointer (0);
    const float* srcR = clip->audio.getReadPointer (1);
    const double step = clip->sampleRate / std::max (1.0, hostRate.load (std::memory_order_relaxed));
    const float target = std::pow (10.0f, gainDb.load (std::memory_order_relaxed) / 20.0f);

    for (int i = 0; i < numSamples; ++i)
    {
        mix = want ? std::min (1.0f, mix + fadeStep) : std::max (0.0f, mix - fadeStep);
        if (mix <= 0.0f) continue;   // fully back on the master: the reference holds its place
        gainNow = target + (gainNow - target) * gainCoeff;

        if (position >= (double) (len - 1)) position -= (double) (len - 1);
        const int k = (int) position;
        const float f = (float) (position - (double) k);
        const float rl = (srcL[k] + (srcL[k + 1] - srcL[k]) * f) * gainNow;
        const float rr = (srcR[k] + (srcR[k + 1] - srcR[k]) * f) * gainNow;
        position += step;

        // Equal-gain crossfade: the master and the reference are matched, so neither dips.
        left[i]  += (rl - left[i]) * mix;
        right[i] += (rr - right[i]) * mix;
    }
    progress.store ((float) (position / (double) std::max (1, len - 1)), std::memory_order_relaxed);
    audible.store (mix > 0.0f, std::memory_order_relaxed);
}
} // namespace lv
