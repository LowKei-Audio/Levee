#pragma once
// Header: logo, preset browser, A/B compare, Easy/Pro, settings, meters.
//
//   Preset: < name > ; click the name for the full categorised menu, user
//   presets, Save and Open folder. Presets never move Push (press Fill after).
//   A / B : two complete settings to compare. "Copy" copies the active slot to
//   the other one.
//   Settings: Visual Intensity, Spillway Quality, Lock Output, MIDI.
//   Meters: input, output (true peak) and the levee's gain reduction.

#include "Controls.h"
#include "Telemetry.h"

class LeveeProcessor;

namespace lv::ui
{
class HeaderBar : public juce::Component
{
public:
    HeaderBar (LeveeProcessor& processor, ParamContext& ctx, const Telemetry& telemetry);

    void paint (juce::Graphics&) override;
    void resized() override;

    /** Called by the editor every frame (meters) and when the view mode changes. */
    void refresh();
    /** Product line in the Settings menu, built from the plug-in's own name, version and vendor. */
    static juce::String aboutText();

    std::function<void (bool pro)> onModeChange;
    std::function<void()> onThemeChange;

private:
    void showPresetMenu();
    void stepPreset (int delta);
    void savePreset();
    void showSettingsMenu();

    LeveeProcessor& proc;
    ParamContext& ctx;
    const Telemetry& tm;

    juce::TextButton prevButton { "<" }, nextButton { ">" }, presetName, saveButton { "SAVE" };
    juce::TextButton slotA { "A" }, slotB { "B" }, copyButton { "COPY" };
    juce::TextButton easyButton { "EASY" }, proButton { "PRO" }, settingsButton { "SETTINGS" };
    juce::Rectangle<float> meterArea, logoArea;
    std::unique_ptr<juce::AlertWindow> saveDialog;
    juce::String lastName;
};
} // namespace lv::ui
