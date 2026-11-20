#pragma once
// The River: Levee's main display. The last eight seconds scroll right to left.
//
//   light water   the level arriving at the levee (after Push)
//   deep water    what flows out (after the Spillway and the limiter)
//   red-orange    the water the levee holds back (the gap between the two)
//   the levee     the ceiling: an earth-amber line. Drag it to set the Ceiling.
//   white line    short-term loudness;  dashed blue: the loudness target
//   top strip     gain reduction: the limiter (red-orange) and the Spillway (gold),
//                 with the deepest recent dips labelled
//
// Drag anywhere else up or down for Push. Double-click the levee for -1.0 dB,
// double-click the water for Push 0. Badges show Bypass, monitoring (Match,
// Preview, Overflow) and Fill while it listens.

#include "Controls.h"
#include "Telemetry.h"

class LeveeProcessor;

namespace lv::ui
{
class RiverView : public juce::Component, public juce::SettableTooltipClient
{
public:
    RiverView (LeveeProcessor& p, ParamContext& ctx, const Telemetry& tm);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;

    /** dB shown at the top and bottom of the water area. */
    static constexpr float kTopDb = 12.0f, kBottomDb = -36.0f;

private:
    juce::Rectangle<float> waterArea() const;
    juce::Rectangle<float> grArea() const;
    float yFor (float db) const;
    float dbFor (float y) const;
    bool nearLevee (float y) const;
    void setParam (const char* id, float plain, bool notify);

    LeveeProcessor& proc;
    ParamContext& ctx;
    const Telemetry& tm;
    enum class Drag { None, Ceiling, Push } drag = Drag::None;
    float dragStartValue = 0.0f;
};
} // namespace lv::ui
