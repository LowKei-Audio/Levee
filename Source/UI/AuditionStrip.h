#pragma once
// Standalone only: the audition strip. Drop an audio file anywhere on the
// window (or press LOAD) and Levee plays it as its input, looping, so you
// can hear every effect without a DAW or a microphone.

#include "Controls.h"
#include "Audition/AuditionPlayer.h"

namespace lv::ui
{
class AuditionStrip : public juce::Component
{
public:
    explicit AuditionStrip (AuditionPlayer& player);
    void paint (juce::Graphics&) override;
    void resized() override;

    /** Called by the editor (which is the drop target for the whole window). */
    void loadFile (const juce::File& file);
    void refresh();

private:
    AuditionPlayer& player;
    juce::TextButton loadButton { "LOAD" }, playButton { "PLAY" }, loopButton { "LOOP" };
    std::unique_ptr<juce::FileChooser> chooser;
    juce::String message;
    juce::Rectangle<float> info;
};
} // namespace lv::ui
