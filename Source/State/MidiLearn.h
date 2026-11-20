#pragma once
// MIDI learn: right-click any control -> "MIDI Learn", move a hardware knob,
// and that CC now drives the parameter.
//
// Threading: the audio thread only reads/writes atomics (handleCc). The
// message thread applies pending values to the parameters (so hosts see a
// normal parameter change and record automation) via applyPending(), called
// from the processor's timer. A CC can control one parameter; learning a CC
// that is already mapped moves it.

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>
#include <vector>

namespace lv
{
class MidiLearn
{
public:
    static constexpr int kNumCc = 128;

    explicit MidiLearn (juce::AudioProcessor& processor);

    // --- Message thread ---
    void startLearning (int paramIndex) noexcept { learning.store (paramIndex); }
    void cancelLearning() noexcept               { learning.store (-1); }
    int  learningParam() const noexcept          { return learning.load(); }
    void clearParam (int paramIndex) noexcept;
    void clearAll() noexcept;
    int  ccForParam (int paramIndex) const noexcept;

    /** Applies CC values received since the last call; returns true when something changed. */
    bool applyPending();

    void writeState (juce::ValueTree& root) const;
    void readState (const juce::ValueTree& root);

    // --- Audio thread ---
    void handleCc (int cc, int value) noexcept;

private:
    juce::AudioProcessor& proc;
    std::array<std::atomic<int>, kNumCc> ccToParam;
    std::atomic<int> learning { -1 };
    std::atomic<bool> mapChanged { false };
    std::vector<std::atomic<float>> pending;   // per parameter: latest normalised value, < 0 = none
};
} // namespace lv
