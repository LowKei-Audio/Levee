#pragma once
// Reference track (1.2): load a finished song you trust and flip between it and
// your master with one button, at the same loudness, without leaving the plugin.
//
// - The file is decoded on the message thread into a Clip (stereo, up to
//   kMaxSeconds at the file's own rate) and its integrated loudness (BS.1770,
//   gated) is measured once, there and then.
// - The audio thread mixes the reference over the master's output under a
//   try-lock (never blocks, never allocates): a 20 ms crossfade each way, linear
//   resampling to the host rate, looping. The reference only moves while it is
//   heard, so it picks up where you left it.
// - Level match: the reference plays at the loudness you are hearing the master
//   at (its measured integrated output plus any Match / Downstream gain). Until
//   the master has been measured for 3 s it plays at its own level.
// - Monitoring only, like Match: never saved as sound, never automatable, and
//   switched off for offline renders so it can never end up in a bounce. The
//   engine keeps running underneath, so meters and the limiter stay current.

#include <juce_audio_formats/juce_audio_formats.h>

#include <atomic>
#include <memory>

namespace lv
{
class ReferencePlayer
{
public:
    static constexpr double kMaxSeconds = 420.0;   // 7 minutes: a long song (longer files are cut, and say so)
    static constexpr double kFadeMs = 20.0;

    ReferencePlayer();

    // --- Message thread ---
    /** Decodes and measures a file. Returns an error message, or an empty string on success. */
    juce::String load (const juce::File& file);
    void clear();

    bool hasClip() const noexcept            { return clipLength.load() > 0; }
    juce::String getName() const             { return clipName; }
    juce::File getFile() const               { return clipFile; }
    /** Integrated loudness of the whole reference (LUFS), or below -100 when silent. */
    float getLufs() const noexcept           { return clipLufs.load(); }
    bool wasTruncated() const noexcept       { return truncated; }
    /** Playback position 0..1. */
    float getProgress() const noexcept       { return progress.load(); }

    /** On/off (crossfaded). Turning on with no clip does nothing. */
    void setActive (bool on) noexcept        { active.store (on && hasClip()); }
    bool isActive() const noexcept           { return active.load(); }
    /** Level match on (default) or the reference at its own level. */
    void setMatching (bool on) noexcept      { matching.store (on); }
    bool isMatching() const noexcept         { return matching.load(); }
    /** The gain the reference is played at (dB), set by the processor's timer. */
    void setGainDb (float db) noexcept       { gainDb.store (db); }
    float getGainDb() const noexcept         { return gainDb.load(); }

    juce::AudioFormatManager& getFormats() noexcept { return formats; }
    static juce::String wildcard() { return "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3"; }

    // --- Audio thread ---
    void prepare (double hostSampleRate) noexcept;
    /** Crossfades the reference over the buffer (the master's output). `allowed` false (an
        offline render) silences it at once. */
    void process (float* left, float* right, int numSamples, bool allowed) noexcept;
    /** True while any of the reference is heard (for the display). */
    bool isAudible() const noexcept { return audible.load (std::memory_order_relaxed); }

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
    juce::File clipFile;
    bool truncated = false;

    std::atomic<bool> active { false }, matching { true }, audible { false }, restartRequested { false };
    std::atomic<int> clipLength { 0 };
    std::atomic<float> clipLufs { -150.0f }, gainDb { 0.0f }, progress { 0.0f };
    std::atomic<double> hostRate { 48000.0 };

    // Audio thread only.
    double position = 0.0;                 // in clip samples
    float mix = 0.0f;                      // 0 master .. 1 reference
    float gainNow = 1.0f;                  // smoothed linear gain
    float fadeStep = 1.0f / 960.0f;
    float gainCoeff = 0.999f;
};
} // namespace lv
