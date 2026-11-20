#include "Controls.h"

namespace lv::ui
{
int ParamContext::indexOf (const juce::String& id) const
{
    if (auto* p = param (id)) return p->getParameterIndex();
    return -1;
}

void paramMenu (ParamContext& ctx, const juce::String& paramId, juce::Component* target)
{
    auto* p = ctx.param (paramId);
    if (p == nullptr) return;
    const int index = p->getParameterIndex();
    const int cc = ctx.midi.ccForParam (index);

    juce::PopupMenu m;
    m.addSectionHeader (p->getName (64));
    const bool learning = ctx.midi.learningParam() == index;
    m.addItem (1, learning ? "Cancel MIDI Learn" : "MIDI Learn (move a controller)");
    m.addItem (2, cc >= 0 ? "Clear MIDI (CC " + juce::String (cc) + ")" : "Clear MIDI", cc >= 0);
    m.addSeparator();
    m.addItem (3, "Reset to default");

    juce::Component::SafePointer<juce::Component> safe (target);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target).withMousePosition(),
                     [&ctx, index, p, learning, safe] (int result)
                     {
                         if (result == 1)
                         {
                             if (learning) ctx.midi.cancelLearning();
                             else          ctx.midi.startLearning (index);
                         }
                         else if (result == 2) ctx.midi.clearParam (index);
                         else if (result == 3)
                         {
                             p->beginChangeGesture();
                             p->setValueNotifyingHost (p->getDefaultValue());
                             p->endChangeGesture();
                         }
                         if (safe != nullptr) safe->repaint();
                     });
}

// --- Knob ------------------------------------------------------------------------------------
Knob::Knob (ParamContext& c, const juce::String& id, const juce::String& l, juce::Colour accent, Size s)
    : ctx (c), paramId (id), label (l), size (s)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    slider.setRotaryParameters (juce::degreesToRadians (225.0f), juce::degreesToRadians (495.0f), true);
    slider.setMouseDragSensitivity (s == Size::Large ? 320 : 220);
    slider.setVelocityBasedMode (false);
    slider.setColour (juce::Slider::rotarySliderFillColourId, accent);
    slider.onRightClick = [this] { paramMenu (ctx, paramId, this); };
    slider.addListener (this);
    addAndMakeVisible (slider);

    attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (ctx.apvts, id, slider);
    if (auto* p = ctx.param (id))
    {
        slider.setDoubleClickReturnValue (true, p->convertFrom0to1 (p->getDefaultValue()));
        const auto range = p->getNormalisableRange();
        slider.getProperties().set ("bipolar", range.start < 0.0f && range.end > 0.0f);
        slider.setTooltip (p->getName (64) + "  (double-click: reset, right-click: MIDI learn)");
        setTitle (p->getName (64));
        slider.setTitle (p->getName (64));
    }
}

Knob::~Knob() { slider.removeListener (this); }

void Knob::setAccent (juce::Colour c)
{
    slider.setColour (juce::Slider::rotarySliderFillColourId, c);
    repaint();
}

void Knob::setGlow (float g)
{
    g = juce::jlimit (0.0f, 1.0f, g);
    if (std::abs (g - glow) < 0.01f) return;
    glow = g;
    repaint();
}

void Knob::resized()
{
    auto r = getLocalBounds();
    const int labelH = size == Size::Large ? 22 : size == Size::Medium ? 18 : 15;
    r.removeFromBottom (labelH);
    const int d = juce::jmin (r.getWidth(), r.getHeight());
    slider.setBounds (r.withSizeKeepingCentre (d, d));
}

void Knob::paint (juce::Graphics& g)
{
    const auto& p = pal();
    const int labelH = size == Size::Large ? 22 : size == Size::Medium ? 18 : 15;
    auto area = getLocalBounds().removeFromBottom (labelH).toFloat();
    const float fh = size == Size::Large ? 14.0f : size == Size::Medium ? 12.0f : 10.5f;

    // Activity halo (macros): soft rings in the accent colour behind the dial.
    if (glow > 0.01f)
    {
        const auto sb = slider.getBounds().toFloat();
        const auto accent = slider.findColour (juce::Slider::rotarySliderFillColourId);
        for (int k = 3; k >= 1; --k)
        {
            g.setColour (accent.withAlpha (glow * (p.dark ? 0.16f : 0.12f) / (float) k));
            g.fillEllipse (sb.expanded ((float) k * 4.0f * glow));
        }
    }

    const auto* param = ctx.param (paramId);
    const bool learning = param != nullptr && ctx.midi.learningParam() == param->getParameterIndex();
    if (learning)
    {
        g.setColour (p.gold);
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), 4.0f, 1.5f);
    }

    if ((hovered || dragging) && param != nullptr)
    {
        g.setColour (p.dark ? p.fire : p.text);
        g.setFont (Theme::valueFont (fh));
        g.drawFittedText (param->getCurrentValueAsText(), area.toNearestInt(), juce::Justification::centred, 1, 0.7f);
    }
    else
    {
        g.setColour (learning ? p.gold : p.textDim);
        g.setFont (Theme::labelFont (fh));
        g.drawFittedText (learning ? "LEARN..." : label.toUpperCase(), area.toNearestInt(), juce::Justification::centred, 1, 0.7f);
    }
}

// --- LedToggle ---------------------------------------------------------------------------------
LedToggle::LedToggle (ParamContext& c, const juce::String& id, const juce::String& label, juce::Colour accent)
    : juce::ToggleButton (label), ctx (c), paramId (id)
{
    setColour (tickColourId, accent);
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (ctx.apvts, id, *this);
    if (auto* p = ctx.param (id)) { setTooltip (p->getName (64)); setTitle (p->getName (64)); }
}

void LedToggle::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) { paramMenu (ctx, paramId, this); return; }
    juce::ToggleButton::mouseDown (e);
}

// --- SwitchButton -------------------------------------------------------------------------------
SwitchButton::SwitchButton (ParamContext& c, const juce::String& id, const juce::String& caption, juce::Colour onColour, bool isMomentary)
    : juce::TextButton (caption), ctx (c), paramId (id), momentary (isMomentary)
{
    setColour (buttonOnColourId, onColour);
    if (! momentary)
    {
        setClickingTogglesState (true);
        attachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (ctx.apvts, id, *this);
    }
    else if (auto* p = ctx.param (id))
    {
        momentaryAttachment = std::make_unique<juce::ParameterAttachment> (*p, [this] (float v)
        {
            setToggleState (v >= 0.5f, juce::dontSendNotification);
        });
        momentaryAttachment->sendInitialUpdate();
    }
    if (auto* p = ctx.param (id)) { setTooltip (p->getName (64)); setTitle (p->getName (64)); }
}

SwitchButton::~SwitchButton() = default;

void SwitchButton::set (bool on)
{
    if (momentaryAttachment == nullptr) return;
    if (on) momentaryAttachment->beginGesture();
    momentaryAttachment->setValueAsPartOfGesture (on ? 1.0f : 0.0f);
    if (! on) momentaryAttachment->endGesture();
}

void SwitchButton::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) { paramMenu (ctx, paramId, this); return; }
    if (momentary) { set (true); setState (buttonDown); return; }
    juce::TextButton::mouseDown (e);
}

void SwitchButton::mouseUp (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) return;
    if (momentary) { set (false); setState (buttonNormal); return; }
    juce::TextButton::mouseUp (e);
}

// --- MiniSlider -----------------------------------------------------------------------------------
MiniSlider::MiniSlider (ParamContext& c, const juce::String& id, const juce::String& l, juce::Colour accent)
    : ctx (c), paramId (id), label (l)
{
    slider.setSliderStyle (juce::Slider::LinearHorizontal);
    slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    slider.setColour (juce::Slider::trackColourId, accent);
    slider.onRightClick = [this] { paramMenu (ctx, paramId, this); };
    slider.onValueChange = [this] { repaint(); };
    addAndMakeVisible (slider);
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (ctx.apvts, id, slider);
    if (auto* p = ctx.param (id))
    {
        slider.setDoubleClickReturnValue (true, p->convertFrom0to1 (p->getDefaultValue()));
        slider.setTooltip (p->getName (64) + "  (double-click: reset, right-click: MIDI learn)");
        slider.setTitle (p->getName (64));
    }
}

void MiniSlider::resized()
{
    auto r = getLocalBounds();
    r.removeFromLeft (58);
    r.removeFromRight (56);
    slider.setBounds (r);
}

void MiniSlider::paint (juce::Graphics& g)
{
    const auto& p = pal();
    auto r = getLocalBounds().toFloat();
    g.setColour (p.textDim);
    g.setFont (Theme::labelFont (11.0f));
    g.drawText (label.toUpperCase(), r.removeFromLeft (56.0f), juce::Justification::centredLeft);
    if (auto* param = ctx.param (paramId))
    {
        g.setColour (p.text);
        g.setFont (Theme::valueFont (11.0f));
        g.drawText (param->getCurrentValueAsText(), r.removeFromRight (56.0f), juce::Justification::centredRight);
    }
}

// --- Selector -------------------------------------------------------------------------------------
Selector::Selector (ParamContext& c, const juce::String& id) : ctx (c), paramId (id)
{
    if (auto* p = dynamic_cast<juce::AudioParameterChoice*> (ctx.param (id)))
    {
        addItemList (p->choices, 1);
        setTooltip (p->getName (64));
        setTitle (p->getName (64));
    }
    attachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (ctx.apvts, id, *this);
}

void Selector::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) { paramMenu (ctx, paramId, this); return; }
    juce::ComboBox::mouseDown (e);
}
} // namespace lv::ui
