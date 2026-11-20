#include "LeveeLookAndFeel.h"

namespace lv::ui
{
LeveeLookAndFeel::LeveeLookAndFeel() { refreshColours(); }

void LeveeLookAndFeel::refreshColours()
{
    const auto& p = pal();
    setColour (juce::ResizableWindow::backgroundColourId, p.background);
    setColour (juce::PopupMenu::backgroundColourId, p.panel);
    setColour (juce::PopupMenu::textColourId, p.text);
    setColour (juce::PopupMenu::headerTextColourId, p.textDim);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, p.fire.withAlpha (p.dark ? 0.25f : 0.3f));
    setColour (juce::PopupMenu::highlightedTextColourId, p.text);
    setColour (juce::ComboBox::backgroundColourId, p.screen);
    setColour (juce::ComboBox::textColourId, p.screenText);
    setColour (juce::ComboBox::outlineColourId, p.panelEdge);
    setColour (juce::ComboBox::arrowColourId, p.screenText);
    setColour (juce::Label::textColourId, p.text);
    setColour (juce::TextButton::buttonColourId, p.knobBody);
    setColour (juce::TextButton::textColourOffId, p.text);
    setColour (juce::TextButton::textColourOnId, p.dark ? juce::Colours::black : juce::Colours::white);
    setColour (juce::TextEditor::backgroundColourId, p.screen);
    setColour (juce::TextEditor::textColourId, p.screenText);
    setColour (juce::TextEditor::outlineColourId, p.panelEdge);
    setColour (juce::TextEditor::highlightColourId, p.fire.withAlpha (0.3f));
    setColour (juce::CaretComponent::caretColourId, p.screenText);
    setColour (juce::Slider::textBoxTextColourId, p.text);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::BubbleComponent::backgroundColourId, p.screen);
    setColour (juce::BubbleComponent::outlineColourId, p.fire.withAlpha (0.6f));
    setColour (juce::TooltipWindow::backgroundColourId, p.screen);
    setColour (juce::TooltipWindow::textColourId, p.screenText);
    setColour (juce::TooltipWindow::outlineColourId, p.panelEdge);
    setColour (juce::AlertWindow::backgroundColourId, p.panel);
    setColour (juce::AlertWindow::textColourId, p.text);
    setColour (juce::AlertWindow::outlineColourId, p.panelEdge);
}

void LeveeLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                                           float start, float end, juce::Slider& s)
{
    const auto& p = pal();
    const auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (2.0f);
    const float size = juce::jmin (bounds.getWidth(), bounds.getHeight());
    const auto r = bounds.withSizeKeepingCentre (size, size);
    const auto c = r.getCentre();
    const float arcR = size * 0.5f - 2.0f;
    const float thick = juce::jmax (2.5f, size * 0.075f);
    const auto accent = s.findColour (juce::Slider::rotarySliderFillColourId);
    const bool enabled = s.isEnabled();

    // Track.
    juce::Path track;
    track.addCentredArc (c.x, c.y, arcR, arcR, 0.0f, start, end, true);
    g.setColour (p.knobTrack);
    g.strokePath (track, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Energy arc (from the centre for bipolar parameters).
    const bool bipolar = s.getProperties().getWithDefault ("bipolar", false);
    const float angle = start + pos * (end - start);
    const float from = bipolar ? (start + end) * 0.5f : start;
    juce::Path arc;
    arc.addCentredArc (c.x, c.y, arcR, arcR, 0.0f, juce::jmin (from, angle), juce::jmax (from, angle), true);
    const auto arcCol = enabled ? accent : p.textDim;
    if (p.dark && enabled)
    {
        g.setColour (arcCol.withAlpha (0.25f));
        g.strokePath (arc, juce::PathStrokeType (thick * 2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    g.setColour (arcCol);
    g.strokePath (arc, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Machined cap.
    const float capR = arcR - thick - 3.0f;
    auto cap = juce::Rectangle<float> (capR * 2.0f, capR * 2.0f).withCentre (c);
    g.setGradientFill (juce::ColourGradient (p.knobBody.brighter (0.25f), cap.getX(), cap.getY(),
                                             p.knobBody.darker (0.35f), cap.getRight(), cap.getBottom(), false));
    g.fillEllipse (cap);
    g.setColour (p.knobEdge);
    g.drawEllipse (cap, 1.2f);

    // Pointer.
    const auto tip = c.getPointOnCircumference (capR * 0.85f, angle);
    const auto base = c.getPointOnCircumference (capR * 0.25f, angle);
    g.setColour (enabled ? (p.dark ? p.text : p.text) : p.textDim);
    g.drawLine ({ base, tip }, juce::jmax (2.0f, size * 0.045f));
}

void LeveeLookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float, float,
                                           juce::Slider::SliderStyle style, juce::Slider& s)
{
    const auto& p = pal();
    const auto accent = s.findColour (juce::Slider::trackColourId);
    const auto r = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h);
    if (style == juce::Slider::LinearHorizontal)
    {
        auto track = r.withSizeKeepingCentre (r.getWidth(), 5.0f);
        g.setColour (p.knobTrack);
        g.fillRoundedRectangle (track, 2.5f);
        g.setColour (accent);
        g.fillRoundedRectangle (track.withRight (pos), 2.5f);
        auto thumb = juce::Rectangle<float> (10.0f, juce::jmin (18.0f, r.getHeight())).withCentre ({ pos, r.getCentreY() });
        g.setColour (p.knobBody.brighter (0.2f));
        g.fillRoundedRectangle (thumb, 2.0f);
        g.setColour (p.knobEdge);
        g.drawRoundedRectangle (thumb, 2.0f, 1.0f);
    }
    else
    {
        auto track = r.withSizeKeepingCentre (5.0f, r.getHeight());
        g.setColour (p.knobTrack);
        g.fillRoundedRectangle (track, 2.5f);
        g.setColour (accent);
        g.fillRoundedRectangle (track.withTop (pos), 2.5f);
        auto thumb = juce::Rectangle<float> (juce::jmin (22.0f, r.getWidth()), 10.0f).withCentre ({ r.getCentreX(), pos });
        g.setColour (p.knobBody.brighter (0.2f));
        g.fillRoundedRectangle (thumb, 2.0f);
        g.setColour (p.knobEdge);
        g.drawRoundedRectangle (thumb, 2.0f, 1.0f);
    }
}

void LeveeLookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool highlighted, bool)
{
    const auto& p = pal();
    auto r = b.getLocalBounds().toFloat().reduced (1.0f);
    const bool on = b.getToggleState();
    const auto accent = b.findColour (juce::ToggleButton::tickColourId);

    // LED lamp.
    const float d = juce::jmin (12.0f, r.getHeight() - 4.0f);
    auto led = juce::Rectangle<float> (d, d).withCentre ({ r.getX() + d * 0.5f + 3.0f, r.getCentreY() });
    if (on && p.dark)
    {
        g.setColour (accent.withAlpha (0.35f));
        g.fillEllipse (led.expanded (4.0f));
    }
    g.setColour (on ? accent : p.knobTrack);
    g.fillEllipse (led);
    g.setColour (p.knobEdge);
    g.drawEllipse (led, 1.0f);

    g.setColour (highlighted ? p.text : p.text.withAlpha (0.92f));
    g.setFont (Theme::labelFont (juce::jmin (13.0f, r.getHeight() * 0.62f)));
    g.drawText (b.getButtonText(), r.withTrimmedLeft (d + 9.0f), juce::Justification::centredLeft);
}

void LeveeLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool highlighted, bool down)
{
    const auto& p = pal();
    auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    const bool on = b.getToggleState();
    const auto accent = b.findColour (juce::TextButton::buttonOnColourId);

    auto base = on ? accent : p.knobBody;
    if (down) base = base.darker (0.2f);
    else if (highlighted) base = base.brighter (0.08f);
    g.setGradientFill (juce::ColourGradient (base.brighter (0.12f), r.getX(), r.getY(), base.darker (0.12f), r.getX(), r.getBottom(), false));
    g.fillRoundedRectangle (r, 4.0f);
    g.setColour (on ? accent.darker (0.3f) : p.knobEdge);
    g.drawRoundedRectangle (r, 4.0f, 1.0f);
}

void LeveeLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    const auto& p = pal();
    const bool on = b.getToggleState();
    const auto accent = b.findColour (juce::TextButton::buttonOnColourId);
    // On: dark text on a bright fill (readable in both themes).
    g.setColour (on ? (accent.getPerceivedBrightness() > 0.5f ? juce::Colour (0xff0b0e11) : juce::Colours::white) : p.text);
    g.setFont (getTextButtonFont (b, b.getHeight()));
    g.drawFittedText (b.getButtonText(), b.getLocalBounds().reduced (3, 2), juce::Justification::centred, 1, 0.65f);
}

void LeveeLookAndFeel::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    const auto& p = pal();
    auto r = juce::Rectangle<float> (0.0f, 0.0f, (float) w, (float) h).reduced (0.5f);
    g.setColour (p.screen);
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (box.hasKeyboardFocus (true) ? p.fire : p.panelEdge);
    g.drawRoundedRectangle (r, 3.0f, 1.0f);

    juce::Path arrow;
    const float ax = (float) w - 12.0f, ay = (float) h * 0.5f;
    arrow.addTriangle (ax - 4.0f, ay - 2.0f, ax + 4.0f, ay - 2.0f, ax, ay + 3.0f);
    g.setColour (p.screenText);
    g.fillPath (arrow);
}

juce::Label* LeveeLookAndFeel::createSliderTextBox (juce::Slider& s)
{
    auto* l = LookAndFeel_V4::createSliderTextBox (s);
    l->setFont (Theme::valueFont (12.0f));
    l->setColour (juce::Label::textColourId, pal().text);
    l->setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
    l->setColour (juce::Label::outlineColourId, juce::Colours::transparentBlack);
    return l;
}

void LeveeLookAndFeel::drawBubble (juce::Graphics& g, juce::BubbleComponent&, const juce::Point<float>&, const juce::Rectangle<float>& body)
{
    const auto& p = pal();
    g.setColour (p.screen);
    g.fillRoundedRectangle (body, 4.0f);
    g.setColour (p.fire.withAlpha (0.7f));
    g.drawRoundedRectangle (body, 4.0f, 1.0f);
}
} // namespace lv::ui
