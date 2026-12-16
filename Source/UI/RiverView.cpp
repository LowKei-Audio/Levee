#include "RiverView.h"
#include "PluginProcessor.h"
#include "DSP/Downstream.h"
#include "Params/ParameterIDs.h"

namespace lv::ui
{
namespace
{
    const juce::Colour kLight { 0xff8fd3ff }, kDeep { 0xff2f7fd6 }, kHeld { 0xffff7a52 }, kSpill { 0xfff0c95c };
    const juce::Colour kEarth { 0xffe2a45a }, kTarget { 0xff7fe0ff }, kText { 0xffdcefff }, kDim { 0xffa9bfcc }, kGrid { 0xff15242c };
    constexpr float kGrRangeDb = 18.0f;   // the top strip shows 0 .. 18 dB of gain reduction
}

RiverView::RiverView (LeveeProcessor& p, ParamContext& c, const Telemetry& t) : proc (p), ctx (c), tm (t)
{
    setTooltip ("Drag the amber levee for the Ceiling; drag the water up or down for Push. Double-click to reset either.");
    setRepaintsOnMouseActivity (false);
}

juce::Rectangle<float> RiverView::grArea() const
{
    auto r = getLocalBounds().toFloat().reduced (10.0f, 8.0f);
    return r.removeFromTop (r.getHeight() * 0.20f);
}

juce::Rectangle<float> RiverView::waterArea() const
{
    auto r = getLocalBounds().toFloat().reduced (10.0f, 8.0f);
    r.removeFromTop (r.getHeight() * 0.20f + 6.0f);
    return r.withTrimmedRight (58.0f);   // scale and labels on the right
}

float RiverView::yFor (float db) const
{
    const auto w = waterArea();
    return w.getBottom() - (juce::jlimit (kBottomDb, kTopDb, db) - kBottomDb) / (kTopDb - kBottomDb) * w.getHeight();
}

float RiverView::dbFor (float y) const
{
    const auto w = waterArea();
    return kBottomDb + (w.getBottom() - y) / w.getHeight() * (kTopDb - kBottomDb);
}

bool RiverView::nearLevee (float y) const { return std::abs (y - yFor (tm.ceilingDb)) <= 8.0f; }

void RiverView::setParam (const char* id, float plain, bool notify)
{
    if (auto* p = ctx.param (id))
    {
        if (notify) p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (plain));
        if (notify) p->endChangeGesture();
    }
}

void RiverView::mouseMove (const juce::MouseEvent& e)
{
    setMouseCursor (nearLevee (e.position.y) ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::DraggingHandCursor);
}

void RiverView::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
    {
        paramMenu (ctx, nearLevee (e.position.y) ? pid::ceiling : pid::push, this);
        return;
    }
    drag = nearLevee (e.position.y) ? Drag::Ceiling : Drag::Push;
    auto* p = ctx.param (drag == Drag::Ceiling ? pid::ceiling : pid::push);
    dragStartValue = p->convertFrom0to1 (p->getValue());
    p->beginChangeGesture();
}

void RiverView::mouseDrag (const juce::MouseEvent& e)
{
    if (drag == Drag::None) return;
    const float dbPerPixel = (kTopDb - kBottomDb) / waterArea().getHeight();
    const float delta = -(float) e.getDistanceFromDragStartY() * dbPerPixel * (e.mods.isShiftDown() ? 0.2f : 1.0f);
    if (drag == Drag::Ceiling) setParam (pid::ceiling, juce::jlimit (-12.0f, 0.0f, dragStartValue + delta), false);
    else                       setParam (pid::push, juce::jlimit (-12.0f, 24.0f, dragStartValue + delta), false);
    repaint();
}

void RiverView::mouseUp (const juce::MouseEvent&)
{
    if (drag != Drag::None)
        if (auto* p = ctx.param (drag == Drag::Ceiling ? pid::ceiling : pid::push)) p->endChangeGesture();
    drag = Drag::None;
}

void RiverView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (nearLevee (e.position.y)) setParam (pid::ceiling, -1.0f, true);
    else                          setParam (pid::push, 0.0f, true);
}

void RiverView::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    Theme::get().drawScreen (g, bounds);
    const auto water = waterArea();
    const auto grStrip = grArea();
    const int n = Telemetry::kHistory;
    const float colW = water.getWidth() / (float) (n - 1);
    auto xAt = [&] (int age) { return water.getRight() - (float) age * colW; };

    // Grid: every 6 dB, labelled on the right.
    g.setFont (Theme::valueFont (10.0f));
    for (int db = (int) kBottomDb; db <= (int) kTopDb; db += 6)
    {
        const float y = yFor ((float) db);
        g.setColour (db == 0 ? kGrid.brighter (0.6f) : kGrid);
        g.fillRect (water.getX(), y, water.getWidth(), 1.0f);
        g.setColour (kDim.withAlpha (0.8f));
        g.drawText (juce::String (db), juce::Rectangle<float> (water.getRight() + 4.0f, y - 6.0f, 26.0f, 12.0f), juce::Justification::centredLeft);
    }

    // The water: arriving (light) and flowing out (deep), as envelopes from the bottom.
    juce::Path arriving, outflow;
    arriving.startNewSubPath (xAt (n - 1), water.getBottom());
    outflow.startNewSubPath (xAt (n - 1), water.getBottom());
    for (int age = n - 1; age >= 0; --age)
    {
        const auto& c = tm.column (age);
        arriving.lineTo (xAt (age), yFor (c.pushed));
        outflow.lineTo (xAt (age), yFor (c.out));
    }
    arriving.lineTo (water.getRight(), water.getBottom());
    outflow.lineTo (water.getRight(), water.getBottom());
    arriving.closeSubPath();
    outflow.closeSubPath();

    {
        juce::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (water.toNearestInt());
        // Held back: everything that arrived above what flowed out, tinted red-orange.
        const float shimmer = 0.10f * Theme::get().intensity() * (0.5f + 0.5f * std::sin (tm.phase * 3.0f));
        g.setColour (kHeld.withAlpha ((tm.overflow ? 0.75f : 0.45f) + shimmer));
        g.fillPath (arriving);
        g.setGradientFill (juce::ColourGradient (kDeep.withAlpha (0.95f), 0.0f, yFor (tm.ceilingDb), kDeep.withAlpha (0.35f), 0.0f, water.getBottom(), false));
        g.fillPath (outflow);
        // Below the levee, arriving water that was not held back shows light.
        juce::Graphics::ScopedSaveState below (g);
        g.reduceClipRegion (water.withTop (yFor (tm.ceilingDb) + 1.0f).toNearestInt());
        g.setColour (kLight.withAlpha (0.18f));
        g.fillPath (arriving);
        g.setColour (kLight.withAlpha (0.7f));
        g.strokePath (outflow, juce::PathStrokeType (1.0f));
    }

    // Short-term loudness: the white line.
    {
        juce::Path loud;
        bool started = false;
        for (int age = n - 1; age >= 0; --age)
        {
            const float l = tm.column (age).loud;
            if (l < -100.0f) { started = false; continue; }
            const juce::Point<float> pt (xAt (age), yFor (l));
            if (! started) { loud.startNewSubPath (pt); started = true; }
            else loud.lineTo (pt);
        }
        g.setColour (kText.withAlpha (0.85f));
        g.strokePath (loud, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved));
    }

    // Target (dashed) and the levee (the ceiling).
    const float target = proc.targetLufs();
    const float ty = yFor (target);
    const float dashes[] { 6.0f, 4.0f };
    g.setColour (kTarget.withAlpha (0.9f));
    g.drawDashedLine (juce::Line<float> (water.getX(), ty, water.getRight(), ty), dashes, 2, 1.2f);
    g.setFont (Theme::labelFont (10.0f));
    g.drawText ("TARGET " + juce::String (target, 1), juce::Rectangle<float> (water.getX() + 6.0f, ty - 14.0f, 140.0f, 12.0f), juce::Justification::centredLeft);

    const float ly = yFor (tm.ceilingDb);
    g.setColour (kEarth.withAlpha (0.25f));
    g.fillRect (water.getX(), ly - 4.0f, water.getWidth(), 8.0f);
    g.setColour (kEarth);
    g.fillRect (water.getX(), ly - 1.5f, water.getWidth() + 6.0f, 3.0f);
    g.setFont (Theme::labelFont (10.5f));
    const bool tp = ctx.param (pid::truePeak)->getValue() >= 0.5f;
    g.drawText ("LEVEE " + juce::String (tm.ceilingDb, 2) + (tp ? " dBTP" : " dBFS"),
                juce::Rectangle<float> (water.getRight() - 160.0f, ly - 16.0f, 156.0f, 12.0f), juce::Justification::centredRight);

    // Gain reduction strip: limiter and Spillway hanging from the top, with the deepest dips labelled.
    g.setColour (kGrid.darker (0.3f));
    g.fillRect (grStrip.withRight (water.getRight()));
    auto grY = [&] (float db) { return grStrip.getY() + juce::jlimit (0.0f, 1.0f, -db / kGrRangeDb) * grStrip.getHeight(); };
    juce::Path grLim, grSp;
    grLim.startNewSubPath (xAt (n - 1), grStrip.getY());
    grSp.startNewSubPath (xAt (n - 1), grStrip.getY());
    for (int age = n - 1; age >= 0; --age)
    {
        const auto& c = tm.column (age);
        grLim.lineTo (xAt (age), grY (c.gr));
        grSp.lineTo (xAt (age), grY (c.spill));
    }
    grLim.lineTo (water.getRight(), grStrip.getY());
    grSp.lineTo (water.getRight(), grStrip.getY());
    g.setColour (kSpill.withAlpha (0.55f));
    g.fillPath (grSp);
    g.setColour (kHeld.withAlpha (0.75f));
    g.fillPath (grLim);
    g.setColour (kDim);
    g.setFont (Theme::labelFont (9.5f));
    g.drawText ("GAIN REDUCTION", grStrip.withTrimmedLeft (6.0f).withHeight (12.0f).translated (0.0f, 2.0f), juce::Justification::centredLeft);
    g.drawText ("GR", juce::Rectangle<float> (water.getRight() + 4.0f, grStrip.getY(), 40.0f, 12.0f), juce::Justification::centredLeft);
    g.drawText (juce::String ((int) -kGrRangeDb) + " dB", juce::Rectangle<float> (water.getRight() + 4.0f, grStrip.getBottom() - 26.0f, 44.0f, 12.0f), juce::Justification::centredLeft);
    {
        // Labels: the deepest point of each dip below -2 dB, at least ~1 s apart.
        g.setFont (Theme::valueFont (10.0f));
        int age = n - 1;
        int lastLabel = -1000;
        while (age >= 0)
        {
            const float gr = tm.column (age).gr;
            if (gr < -2.0f && (lastLabel - age) > 50)
            {
                int best = age;
                for (int a = age; a >= 0 && a > age - 40; --a) if (tm.column (a).gr < tm.column (best).gr) best = a;
                const float x = xAt (best);
                g.setColour (kText);
                g.drawText (juce::String (tm.column (best).gr, 1), juce::Rectangle<float> (x - 22.0f, grY (tm.column (best).gr) + 1.0f, 44.0f, 12.0f)
                                .constrainedWithin (grStrip.withRight (water.getRight())), juce::Justification::centred);
                lastLabel = best;
                age = best - 50;
                continue;
            }
            --age;
        }
    }

    // Badges.
    auto badge = [&] (juce::Rectangle<float> r, const juce::String& text, juce::Colour c)
    {
        g.setColour (c.withAlpha (0.18f));
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (c);
        g.drawRoundedRectangle (r, 4.0f, 1.0f);
        g.setFont (Theme::labelFont (11.0f));
        g.drawText (text, r, juce::Justification::centred);
    };
    auto badges = water.reduced (8.0f).removeFromBottom (24.0f);
    auto place = [&] (const juce::String& text, juce::Colour c)
    {
        const float w = (float) juce::GlyphArrangement::getStringWidthInt (Theme::labelFont (11.0f), text) + 22.0f;
        badge (badges.removeFromLeft (w), text, c);
        badges.removeFromLeft (6.0f);
    };
    if (tm.bypassed) place ("BYPASSED", juce::Colour (0xffff5f56));
    if (proc.getPreview() >= 0)
        place ("PREVIEW " + juce::String (lv::platform (proc.getPreview()).name).toUpperCase() + " " + juce::String (proc.getMonitorGainDb(), 1) + " dB", juce::Colour (0xffa595ff));
    else if (proc.isMatch()) place ("MATCH " + juce::String (proc.getMonitorGainDb(), 1) + " dB", kEarth);
    if (proc.getReference().isAudible())
        place ("REFERENCE " + proc.getReference().getName().toUpperCase().substring (0, 24)
               + (proc.isReferenceMatched() ? "  " + juce::String (proc.getReference().getGainDb(), 1) + " dB" : juce::String()),
               juce::Colour (0xff7ee8a6));
    if (tm.overflow) place ("OVERFLOW: HEARING WHAT IS HELD BACK", kHeld);
    if (proc.getFillState().phase == LeveeProcessor::FillPhase::Listening) place ("FILL IS LISTENING", kTarget);
    if (proc.getFillState().phase == LeveeProcessor::FillPhase::Analysing) place ("FILL IS ANALYSING", kTarget);

    // Readout, top right of the water: Push and the current gain reduction.
    g.setColour (kText);
    g.setFont (Theme::labelFont (11.0f));
    const auto pushText = "PUSH " + juce::String (tm.pushDb > 0.0f ? "+" : "") + juce::String (tm.pushDb, 2) + " dB";
    g.drawText (pushText, water.reduced (8.0f).removeFromTop (14.0f), juce::Justification::centredRight);
}
} // namespace lv::ui
