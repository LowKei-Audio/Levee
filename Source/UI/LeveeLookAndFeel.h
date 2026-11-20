#pragma once
// LookAndFeel for every standard control: dark glass knobs with a glowing
// energy arc (colour = Slider::rotarySliderFillColourId), LED toggle switches,
// space-display combo boxes and readable popup menus in both themes.

#include "Theme.h"

namespace lv::ui
{
class LeveeLookAndFeel : public juce::LookAndFeel_V4
{
public:
    LeveeLookAndFeel();

    /** Re-applies colours after a light/dark switch. */
    void refreshColours();

    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float start, float end, juce::Slider&) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int w, int h, float pos, float min, float max,
                           juce::Slider::SliderStyle, juce::Slider&) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool highlighted, bool down) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool highlighted, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool highlighted, bool down) override;
    void drawComboBox (juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override { return Theme::labelFont (13.0f); }
    /** Text uses all but a small arrow area, so narrow division selectors still read "1/16T". */
    void positionComboBoxText (juce::ComboBox& box, juce::Label& label) override
    {
        label.setBounds (2, 1, box.getWidth() - 18, box.getHeight() - 2);
        label.setFont (getComboBoxFont (box));
        label.setBorderSize ({ 1, 4, 1, 2 });
    }
    juce::Font getPopupMenuFont() override               { return Theme::labelFont (14.0f); }
    juce::Font getTextButtonFont (juce::TextButton&, int h) override { return Theme::labelFont (juce::jmin (14.0f, (float) h * 0.5f)); }
    juce::Label* createSliderTextBox (juce::Slider&) override;
    void drawBubble (juce::Graphics&, juce::BubbleComponent&, const juce::Point<float>& tip, const juce::Rectangle<float>& body) override;
    juce::Font getSliderPopupFont (juce::Slider&) override { return Theme::valueFont (14.0f); }
    int getSliderPopupPlacement (juce::Slider&) override   { return juce::BubbleComponent::above; }
};
} // namespace lv::ui
