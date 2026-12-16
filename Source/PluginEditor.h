#pragma once
// Levee editor.
//
// The whole UI is laid out on a fixed 1280 x 820 canvas and scaled to the window
// (fixed aspect, resizable 50%..200%), so it looks identical at every size and DPI.
// Two layouts share the same components:
//   Easy - Target and FILL, the loudness gauge with the Delivery badge (its card
//          pops up on a click), the River, MATCH / OVERFLOW / REF and the reference
//          track, Push, Ceiling, Style, Spillway, True Peak, Stereo (L/R | M/S), and
//          Downstream.
//   Pro  - everything in Easy plus Spillway Shape and Quality, Timing (Attack,
//          Release, Auto, Transient and Release Link), Riverbed (amount and
//          frequency), Output (DC filter, dither, noise shaping, Lock Output), the
//          custom target, LRA / PLR, and a tabbed panel: METERS (bars), HISTORY (the
//          last minute) and DELIVERY (the card).
//
// The theme follows the OS light/dark setting live. A 60 Hz timer samples the
// engine telemetry and repaints only the animated views. In the standalone app
// the footer carries the audition player and the window accepts dropped files.

#include "PluginProcessor.h"
#include "UI/AuditionStrip.h"
#include "UI/Controls.h"
#include "UI/HeaderBar.h"
#include "UI/LeveeLookAndFeel.h"
#include "UI/ModuleViews.h"
#include "UI/RiverView.h"
#include "UI/Telemetry.h"

#include <juce_audio_processors/juce_audio_processors.h>

class LeveeEditor final : public juce::AudioProcessorEditor,
                          public juce::FileDragAndDropTarget,
                          private juce::Timer,
                          private juce::DarkModeSettingListener
{
public:
    static constexpr int kCanvasW = 1280, kCanvasH = 820;

    explicit LeveeEditor (LeveeProcessor&);
    ~LeveeEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    // Standalone: drop a file anywhere to audition it.
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int, int) override;

    /** For tests and screenshots: switch layout and theme without the OS. */
    void setProMode (bool pro);
    void setDarkTheme (bool dark);
    juce::Component& getCanvas() noexcept { return canvas; }
    /** Tests: advance the telemetry and views by one frame (of `dtSeconds`, or real time if 0). */
    void tickForTests (float dtSeconds = 0.0f) { forcedDt = dtSeconds; timerCallback(); forcedDt = 0.0f; }

private:
    void timerCallback() override;
    void darkModeSettingChanged() override;
    void applyTheme();
    void layout();
    void layoutEasy();
    void layoutPro();
    void updateContextVisibility();
    void showMeterTab (int tab);
    void showDeliveryPopup();

    /** Canvas: hosts every control and paints the panel plates. */
    struct Canvas : public juce::Component
    {
        struct Panel { juce::Rectangle<float> r; juce::String title; juce::Colour accent; };
        std::vector<Panel> panels;
        std::function<void (juce::Graphics&)> paintExtras;
        void paint (juce::Graphics&) override;
    };

    /** Lock Output toggle (a session setting of the processor, not a parameter). */
    struct LockOutputToggle : public juce::ToggleButton
    {
        explicit LockOutputToggle (LeveeProcessor& p);
        using juce::ToggleButton::clicked;
        void clicked() override;
        LeveeProcessor& proc;
    };

    lv::ui::Knob& knob (const juce::String& id, const juce::String& label, lv::ui::Knob::Size size = lv::ui::Knob::Size::Small);
    void place (juce::Component& c, juce::Rectangle<int> r);
    void placeKnobRow (std::initializer_list<const char*> ids, juce::Rectangle<int> row);
    juce::Rectangle<int> panel (int x, int y, int w, int h, const juce::String& title, juce::Colour accent);
    juce::Colour accentFor (const juce::String& id) const;

    LeveeProcessor& proc;
    lv::ui::LeveeLookAndFeel lnf;
    lv::ui::ParamContext ctx;
    lv::ui::Telemetry telemetry;

    Canvas canvas;
    lv::ui::HeaderBar header;
    lv::ui::RiverView river;
    lv::ui::ChoiceGrid targets, styles, stereo;
    lv::ui::FillPanel fill;
    lv::ui::LoudnessGauge gauge;
    lv::ui::DownstreamPanel downstream;
    lv::ui::MeterBars meters;
    lv::ui::MonitorStrip monitor;
    LockOutputToggle lockOutput;
    lv::ui::DeliveryBadge delivery;
    lv::ui::DeliveryCard deliveryCard;                 // Pro: the DELIVERY tab
    lv::ui::LoudnessHistory history;                   // Pro: the HISTORY tab
    std::array<juce::TextButton, 3> meterTabs;
    int meterTab = 0;                                  // 0 meters, 1 history, 2 delivery (a view choice)
    int frame = 0;
    float forcedDt = 0.0f;                             // tests: a fixed frame time
    std::unique_ptr<lv::ui::AuditionStrip> audition;   // standalone only

    std::map<juce::String, std::unique_ptr<lv::ui::Knob>> knobs;
    std::vector<std::unique_ptr<juce::Component>> others;   // toggles, selectors
    lv::ui::Selector *quality = nullptr, *dither = nullptr;
    lv::ui::MiniSlider *riverbed = nullptr, *riverbedFreq = nullptr;   // Pro (1.2)
public:
    /** Tests: the tabbed Pro panel and the Delivery badge. */
    int getMeterTab() const noexcept { return meterTab; }
    void selectMeterTab (int tab) { showMeterTab (tab); }
    lv::ui::DeliveryBadge& getDeliveryBadge() noexcept { return delivery; }
    lv::ui::LoudnessHistory& getHistory() noexcept { return history; }
    lv::ui::MonitorStrip& getMonitor() noexcept { return monitor; }
    lv::ui::ChoiceGrid& getStereoSwitch() noexcept { return stereo; }
private:
    lv::ui::LedToggle *truePeak = nullptr, *autoRelease = nullptr, *dcFilter = nullptr, *noiseShaping = nullptr;

    juce::TooltipWindow tooltips { this, 600 };
    bool proMode = false;
    float scale = 1.0f;
    double lastTick = 0.0;
    bool themeOverridden = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LeveeEditor)
};
