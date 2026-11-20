#include "AuditionPlayer.h"

namespace lv
{
AuditionPlayer::AuditionPlayer()
{
    formats.registerBasicFormats();
}

juce::String AuditionPlayer::load (const juce::File& file)
{
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr) return "That file could not be opened. Try WAV, AIFF, FLAC, OGG or MP3.";
    if (reader->sampleRate <= 0.0 || reader->lengthInSamples <= 0) return "That file contains no audio.";

    auto next = std::make_unique<Clip>();
    next->sampleRate = reader->sampleRate;
    const auto maxLen = (juce::int64) (kMaxSeconds * reader->sampleRate);
    truncated = reader->lengthInSamples > maxLen;
    const int len = (int) std::min (reader->lengthInSamples, maxLen);
    if (len < 2) return "That file is too short to play.";
    next->audio.setSize (2, len);
    // Mono files play on both sides; anything wider uses the first two channels.
    reader->read (&next->audio, 0, len, 0, true, reader->numChannels > 1);
    if (reader->numChannels == 1) next->audio.copyFrom (1, 0, next->audio, 0, 0, len);

    {
        const juce::SpinLock::ScopedLockType sl (lock);
        std::swap (clip, next);   // the old clip is freed below, on this (message) thread
        restartRequested.store (true);
    }
    next.reset();
    clipName = file.getFileNameWithoutExtension();
    clipLength.store (len);
    clipSeconds.store ((double) len / reader->sampleRate);
    playing.store (true);
    return {};
}

void AuditionPlayer::clear()
{
    playing.store (false);
    std::unique_ptr<Clip> old;
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        std::swap (clip, old);
    }
    clipLength.store (0);
    clipSeconds.store (0.0);
    progress.store (0.0f);
    clipName.clear();
}

bool AuditionPlayer::render (float* left, float* right, int numSamples) noexcept
{
    if (! playing.load (std::memory_order_relaxed)) return false;

    const juce::SpinLock::ScopedTryLockType tl (lock);
    if (! tl.isLocked() || clip == nullptr)
    {
        std::fill (left, left + numSamples, 0.0f);
        std::fill (right, right + numSamples, 0.0f);
        return true;
    }

    if (restartRequested.exchange (false)) position = 0.0;
    const int len = clip->audio.getNumSamples();
    const float* srcL = clip->audio.getReadPointer (0);
    const float* srcR = clip->audio.getReadPointer (1);
    const double step = clip->sampleRate / std::max (1.0, hostRate.load (std::memory_order_relaxed));
    const bool loop = looping.load (std::memory_order_relaxed);

    for (int i = 0; i < numSamples; ++i)
    {
        if (position >= (double) (len - 1))
        {
            if (! loop) { std::fill (left + i, left + numSamples, 0.0f); std::fill (right + i, right + numSamples, 0.0f); playing.store (false); position = 0.0; break; }
            position -= (double) (len - 1);
        }
        const int k = (int) position;
        const float f = (float) (position - (double) k);
        left[i]  = srcL[k] + (srcL[k + 1] - srcL[k]) * f;
        right[i] = srcR[k] + (srcR[k + 1] - srcR[k]) * f;
        position += step;
    }
    progress.store ((float) (position / (double) std::max (1, len - 1)), std::memory_order_relaxed);
    return true;
}
} // namespace lv
