#pragma once
// Parameter-bound controls used across the editor.
//
//   Knob       - rotary with a name under it; shows the value while hovered or
//                dragged; double-click resets; right-click: MIDI Learn, Clear
//                MIDI, Reset.
//   LedToggle  - on/off switch with a lamp (bool parameters).
//   SwitchButton - latching or momentary push button (bool parameters).
//   Selector   - drop-down for choice parameters.
//
// Every control shares the same right-click parameter menu (paramMenu), so
// MIDI learn works identically on custom views (star core, pads, XY pads...).

#include "Theme.h"
#include "State/MidiLearn.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace lv::ui
{
/** What a control needs to bind to a parameter and offer MIDI learn. */
struct ParamContext
{
    juce::AudioProcessorValueTreeState& apvts;
    MidiLearn& midi;

    juce::RangedAudioParameter* param (const juce::String& id) const { return apvts.getParameter (id); }
    int indexOf (const juce::String& id) const;
};

/** Shows the right-click menu for a parameter (MIDI Learn / Clear / Reset) at the mouse. */
void paramMenu (ParamContext& ctx, const juce::String& paramId, juce::Component* target);

/** Slider that routes right-clicks to the parameter menu instead of dragging. */
class StarSlider : public juce::Slider
{
public:
    std::function<void()> onRightClick;
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu() && onRightClick) { onRightClick(); return; }
        Slider::mouseDown (e);
    }
};

class Knob : public juce::Component, private juce::Slider::Listener
{
public:
    enum class Size { Small, Medium, Large };

    Knob (ParamContext& ctx, const juce::String& paramId, const juce::String& label,
          juce::Colour accent, Size size = Size::Medium);
    ~Knob() override;

    void resized() override;
    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override  { hovered = false; repaint(); }

    void setAccent (juce::Colour c);
    void setLabel (const juce::String& l) { label = l; repaint(); }
    /** 0..1 activity halo behind the knob (macros glow brighter as their effect works). */
    void setGlow (float g);
    juce::Slider& getSlider() noexcept { return slider; }
    const juce::String& getParamId() const noexcept { return paramId; }

private:
    void sliderValueChanged (juce::Slider*) override { repaint(); }
    void sliderDragStarted (juce::Slider*) override  { dragging = true; repaint(); }
    void sliderDragEnded (juce::Slider*) override    { dragging = false; repaint(); }

    ParamContext& ctx;
    juce::String paramId, label;
    StarSlider slider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    Size size;
    bool hovered = false, dragging = false;
    float glow = 0.0f;
};

class LedToggle : public juce::ToggleButton
{
public:
    LedToggle (ParamContext& ctx, const juce::String& paramId, const juce::String& label, juce::Colour accent);
    void mouseDown (const juce::MouseEvent& e) override;
    void setAccent (juce::Colour c) { setColour (tickColourId, c); }

private:
    ParamContext& ctx;
    juce::String paramId;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachment;
};

/** Push button bound to a bool parameter. Latching toggles; momentary is on while held. */
class SwitchButton : public juce::TextButton
{
public:
    SwitchButton (ParamContext& ctx, const juce::String& paramId, const juce::String& text, juce::Colour onColour, bool momentary);
    ~SwitchButton() override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;

private:
    void set (bool on);

    ParamContext& ctx;
    juce::String paramId;
    bool momentary;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachment;  // latching only
    std::unique_ptr<juce::ParameterAttachment> momentaryAttachment;                    // momentary only
};

/** Footer control: label, horizontal slider, value text. */
class MiniSlider : public juce::Component
{
public:
    MiniSlider (ParamContext& ctx, const juce::String& paramId, const juce::String& label, juce::Colour accent);
    void resized() override;
    void paint (juce::Graphics&) override;
    /** Replaces the slider's default tooltip (its name and the gestures). */
    void setTooltip (const juce::String& text) { slider.setTooltip (text + "  (double-click: reset, right-click: MIDI learn)"); }

private:
    ParamContext& ctx;
    juce::String paramId, label;
    StarSlider slider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
};

class Selector : public juce::ComboBox
{
public:
    Selector (ParamContext& ctx, const juce::String& paramId);
    void mouseDown (const juce::MouseEvent& e) override;

private:
    ParamContext& ctx;
    juce::String paramId;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attachment;
};
} // namespace lv::ui
