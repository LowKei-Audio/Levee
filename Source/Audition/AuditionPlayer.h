#pragma once
// Audition player for the standalone app: drop a loop (WAV, AIFF, FLAC, OGG,
// MP3) into the window and Levee plays it as its input, so you can hear the
// plugin without a DAW or a microphone.
//
// Threading: the file is decoded on the message thread into a Clip (up to
// kMaxSeconds, stereo, at the file's own rate). The audio thread reads the
// current clip under a try-lock (never blocks; a contended block is simply
// silent), resampling linearly to the host rate. Replacing the clip happens on
// the message thread, which also frees the old one, so the audio thread never
// allocates or frees.

#include <juce_audio_formats/juce_audio_formats.h>

#include <atomic>
#include <memory>

namespace lv
{
class AuditionPlayer
{
public:
    static constexpr double kMaxSeconds = 240.0;

    AuditionPlayer();

    // --- Message thread ---
    /** Decodes a file. Returns an error message, or an empty string on success. */
    juce::String load (const juce::File& file);
    void clear();
    void setPlaying (bool shouldPlay) noexcept { playing.store (shouldPlay && hasClip()); }
    void setLooping (bool shouldLoop) noexcept { looping.store (shouldLoop); }
    void restart() noexcept { restartRequested.store (true); }

    bool isPlaying() const noexcept   { return playing.load(); }
    bool isLooping() const noexcept   { return looping.load(); }
    bool hasClip() const noexcept     { return clipLength.load() > 0; }
    juce::String getClipName() const  { return clipName; }
    double getLengthSeconds() const noexcept { return clipSeconds.load(); }
    /** Playback position 0..1 (for the progress bar). */
    float getProgress() const noexcept { return progress.load(); }
    /** True when the last load truncated a long file to kMaxSeconds. */
    bool wasTruncated() const noexcept { return truncated; }

    juce::AudioFormatManager& getFormats() noexcept { return formats; }
    static juce::String wildcard() { return "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3"; }

    // --- Audio thread ---
    void prepare (double hostSampleRate) noexcept { hostRate.store (hostSampleRate); }
    /** Replaces the buffer contents with the clip when playing. Returns true if it did. */
    bool render (float* left, float* right, int numSamples) noexcept;

private:
    struct Clip
    {
        juce::AudioBuffer<float> audio;
        double sampleRate = 48000.0;
    };

    juce::AudioFormatManager formats;
    juce::SpinLock lock;
    std::unique_ptr<Clip> clip;            // guarded by `lock`
    juce::String clipName;
    bool truncated = false;

    std::atomic<bool> playing { false }, looping { true }, restartRequested { false };
    std::atomic<int> clipLength { 0 };
    std::atomic<double> clipSeconds { 0.0 }, hostRate { 48000.0 };
    std::atomic<float> progress { 0.0f };
    double position = 0.0;                 // audio thread only (in clip samples)
};
} // namespace lv
