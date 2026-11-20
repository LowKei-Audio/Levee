#include "ModuleViews.h"
#include "PluginProcessor.h"
#include "DSP/Downstream.h"
#include "Params/ParameterIDs.h"

namespace lv::ui
{
namespace
{
    const juce::Colour kScreenText { 0xffdcefff }, kScreenDim { 0xffa9bfcc }, kGrid { 0xff16252e };
    const juce::Colour kWater { 0xff58b4ff }, kTarget { 0xff7fe0ff }, kEarth { 0xffe2a45a }, kHeld { 0xffff7a52 }, kSpill { 0xfff0c95c };

    juce::String signedDb (float v, int decimals = 1)
    {
        return (v > 0.0f ? "+" : v < 0.0f ? "-" : "") + juce::String (std::abs (v), decimals);
    }
    juce::String lufsText (float v) { return v > -100.0f ? juce::String (v, 1) : juce::String::fromUTF8 ("\xe2\x80\x94"); }   // em dash
}

// --- ChoiceGrid -------------------------------------------------------------------------------
ChoiceGrid::ChoiceGrid (ParamContext& c, const juce::String& id, juce::StringArray b) : ctx (c), paramId (id), blurbs (std::move (b))
{
    auto* choice = dynamic_cast<juce::AudioParameterChoice*> (ctx.param (paramId));
    jassert (choice != nullptr);
    const int n = choice != nullptr ? choice->choices.size() : 0;
    for (int i = 0; i < n; ++i)
    {
        auto btn = std::make_unique<juce::TextButton> (choice->choices[i].toUpperCase());
        btn->setClickingTogglesState (false);
        if (i < blurbs.size()) btn->setTooltip (blurbs[i]);
        btn->onClick = [this, i]
        {
            if (onChoose) { onChoose (i); return; }
            if (auto* p = ctx.param (paramId))
            {
                p->beginChangeGesture();
                p->setValueNotifyingHost (p->convertTo0to1 ((float) i));
                p->endChangeGesture();
            }
        };
        addAndMakeVisible (*btn);
        buttons.push_back (std::move (btn));
    }
    if (auto* p = ctx.param (paramId))
        attachment = std::make_unique<juce::ParameterAttachment> (*p, [this] (float) { update(); });
    setAccent (accent);
    update();
}

ChoiceGrid::~ChoiceGrid() = default;

void ChoiceGrid::setAccent (juce::Colour c)
{
    accent = c;
    for (auto& b : buttons) b->setColour (juce::TextButton::buttonOnColourId, accent);
    repaint();
}

void ChoiceGrid::setButtonText (int index, const juce::String& text)
{
    if (juce::isPositiveAndBelow (index, (int) buttons.size())) buttons[(size_t) index]->setButtonText (text);
}

void ChoiceGrid::update()
{
    auto* p = ctx.param (paramId);
    current = juce::roundToInt (p->convertFrom0to1 (p->getValue()));
    for (int i = 0; i < (int) buttons.size(); ++i) buttons[(size_t) i]->setToggleState (i == current, juce::dontSendNotification);
    repaint();
}

void ChoiceGrid::resized()
{
    auto r = getLocalBounds();
    if (showBlurb) r.removeFromBottom (32);
    const int n = (int) buttons.size();
    const int rows = (n + columns - 1) / columns;
    const float h = (float) r.getHeight() / (float) std::max (1, rows);
    for (int i = 0; i < n; ++i)
    {
        const int row = i / columns;
        // The last row centres its buttons when it is not full.
        const int inRow = std::min (columns, n - row * columns);
        const float w = (float) r.getWidth() / (float) columns;
        const float offset = (float) (columns - inRow) * w * 0.5f;
        buttons[(size_t) i]->setBounds (juce::Rectangle<float> ((float) r.getX() + offset + (float) (i % columns) * w, (float) r.getY() + (float) row * h, w, h)
                                            .reduced (2.0f).toNearestInt());
    }
}

void ChoiceGrid::paint (juce::Graphics& g)
{
    if (! showBlurb || ! juce::isPositiveAndBelow (current, blurbs.size())) return;
    auto r = getLocalBounds().removeFromBottom (30).reduced (4, 0);
    g.setColour (pal().textDim);
    g.setFont (Theme::labelFont (11.0f));
    g.drawFittedText (blurbs[current], r, juce::Justification::centred, 2);
}

// --- FillPanel --------------------------------------------------------------------------------
FillPanel::FillPanel (LeveeProcessor& p) : proc (p)
{
    fillButton.setTooltip ("Play the loudest part, press FILL, then press again (or wait): Levee sets Push to land on the target");
    fillButton.setColour (juce::TextButton::buttonColourId, pal().cyan.withAlpha (0.25f));
    fillButton.onClick = [this] { proc.toggleFill(); refresh(); };
    undoButton.setTooltip ("Put Push back where it was before this Fill");
    undoButton.onClick = [this] { proc.undoFill(); refresh(); };
    addAndMakeVisible (fillButton);
    addChildComponent (undoButton);
    refresh();
}

juce::String FillPanel::describe (LeveeProcessor& p)
{
    using Phase = LeveeProcessor::FillPhase;
    using S = lv::FillResult::Status;
    const auto st = p.getFillState();
    const auto target = juce::String (p.targetLufs(), 1) + " LUFS";
    switch (st.phase)
    {
        case Phase::Idle:
            return "Play the loudest part of the song, then press FILL to land on " + target + ".";
        case Phase::Listening:
            if (st.seconds < lv::FillLimits::kMinSeconds)
                return "Listening... keep the loudest part playing (" + juce::String (st.seconds, 0) + " s).";
            return "Listening: " + juce::String (st.seconds, 0) + " s. Press FINISH when the loudest part has played.";
        case Phase::Analysing:
            return "Finding the Push for " + juce::String (st.targetLufs, 1) + " LUFS (pass " + juce::String (juce::jmax (1, st.renders)) + ")...";
        case Phase::Done:
        {
            auto s = "Push " + signedDb (st.result.pushDb, 2) + " dB puts this passage at " + juce::String (st.result.outputLufs, 1)
                   + " LUFS. Levee holds back " + juce::String (-st.result.averageGrDb, 1) + " dB on average ("
                   + juce::String (-st.result.maxGrDb, 1) + " dB at the peaks).";
            if (st.result.averageGrDb < -8.0) s << " That is heavy: try Spillway or a softer target.";
            return s;
        }
        case Phase::Failed:
            switch (st.result.status)
            {
                case S::TooShort:    return "Not enough audio yet: play at least 3 seconds of the song, then FILL.";
                case S::TooQuiet:    return "Too quiet to measure: play the song through Levee, then press FILL.";
                case S::Unreachable: return "Out of reach: at the most Push, this passage reaches " + juce::String (st.result.outputLufs, 1)
                                          + " LUFS under this ceiling. Push is set as far as it goes.";
                case S::Ok:
                case S::Cancelled:   return "Fill stopped.";
            }
    }
    return {};
}

void FillPanel::refresh()
{
    using Phase = LeveeProcessor::FillPhase;
    const auto st = proc.getFillState();
    fillButton.setButtonText (st.phase == Phase::Listening ? "FINISH" : st.phase == Phase::Analysing ? "CANCEL" : "FILL");
    fillButton.setToggleState (st.phase == Phase::Listening || st.phase == Phase::Analysing, juce::dontSendNotification);
    fillButton.setColour (juce::TextButton::buttonOnColourId, st.phase == Phase::Listening ? pal().red : pal().cyan);
    const bool undo = st.phase == Phase::Done
                   || (st.phase == Phase::Failed && st.result.status == lv::FillResult::Status::Unreachable);
    if (undo != undoButton.isVisible()) { undoButton.setVisible (undo); resized(); }
    progress = st.phase == Phase::Listening ? (float) (st.seconds / LeveeProcessor::kFillSeconds)
             : st.phase == Phase::Analysing ? (float) st.renders / (float) lv::FillLimits::kMaxRenders : 0.0f;
    const auto text = describe (proc);
    if (text != status) { status = text; }
    repaint();
}

void FillPanel::resized()
{
    auto r = getLocalBounds();
    auto top = r.removeFromTop (44);
    if (undoButton.isVisible())
    {
        undoButton.setBounds (top.removeFromRight (64).reduced (2, 6));
        top.removeFromRight (6);
    }
    fillButton.setBounds (top.reduced (2, 2));
    r.removeFromTop (6);
    progressArea = r.removeFromTop (4).toFloat();
    r.removeFromTop (4);
    statusArea = r.toFloat();
}

void FillPanel::paint (juce::Graphics& g)
{
    const auto& p = pal();
    g.setColour (p.panelEdge.withAlpha (0.6f));
    g.fillRoundedRectangle (progressArea, 2.0f);
    if (progress > 0.0f)
    {
        g.setColour (p.cyan);
        g.fillRoundedRectangle (progressArea.withWidth (progressArea.getWidth() * juce::jlimit (0.0f, 1.0f, progress)), 2.0f);
    }
    g.setColour (p.text);
    g.setFont (Theme::labelFont (11.5f));
    g.drawFittedText (status, statusArea.toNearestInt(), juce::Justification::topLeft, 4);
}

// --- LoudnessGauge ----------------------------------------------------------------------------
void LoudnessGauge::mouseDown (const juce::MouseEvent&)
{
    proc.resetMeters();
}

void LoudnessGauge::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    Theme::get().drawScreen (g, r);
    r = r.reduced (10.0f, 10.0f);

    // The staff: -30 .. -4 LUFS, like a river gauge board.
    constexpr float lo = -30.0f, hi = -4.0f;
    auto staff = r.removeFromLeft (64.0f);
    auto y = [&] (float lufs) { return staff.getBottom() - (juce::jlimit (lo, hi, lufs) - lo) / (hi - lo) * staff.getHeight(); };
    const auto board = staff.withTrimmedLeft (30.0f).withWidth (14.0f);
    g.setColour (kGrid);
    g.fillRect (board);
    g.setFont (Theme::valueFont (10.0f));
    for (int l = -30; l <= -4; l += 2)
    {
        const float yy = y ((float) l);
        const bool major = l % 6 == 0;
        g.setColour (major ? kScreenDim : kScreenDim.withAlpha (0.5f));
        g.fillRect (board.getX(), yy - 0.5f, major ? board.getWidth() : board.getWidth() * 0.5f, 1.0f);
        if (major) g.drawText (juce::String (l), juce::Rectangle<float> (staff.getX(), yy - 6.0f, 27.0f, 12.0f), juce::Justification::centredRight);
    }

    // Water up to the integrated level (or the short-term while it builds).
    const float loud = tm.loudness();
    if (loud > -100.0f)
    {
        const float wy = y (loud);
        g.setGradientFill (juce::ColourGradient (kWater.withAlpha (0.85f), 0.0f, wy, kWater.withAlpha (0.25f), 0.0f, board.getBottom(), false));
        g.fillRect (board.withTop (wy));
    }
    // Short-term needle.
    if (tm.shortTerm > -100.0f)
    {
        const float sy = y (tm.shortTerm);
        juce::Path needle;
        needle.addTriangle (board.getRight() + 2.0f, sy, board.getRight() + 10.0f, sy - 5.0f, board.getRight() + 10.0f, sy + 5.0f);
        g.setColour (kScreenText);
        g.fillPath (needle);
    }
    // Target mark.
    const float target = proc.targetLufs();
    const float ty = y (target);
    g.setColour (kTarget);
    const float dashes[] { 4.0f, 3.0f };
    g.drawDashedLine (juce::Line<float> (board.getX() - 6.0f, ty, board.getRight() + 14.0f, ty), dashes, 2, 1.5f);

    // Readouts.
    r.removeFromLeft (12.0f);
    auto line = [&] (float h) { return r.removeFromTop (h); };
    g.setColour (kScreenDim);
    g.setFont (Theme::labelFont (10.5f));
    g.drawText (tm.hasIntegrated() ? "INTEGRATED" : "SHORT-TERM (INTEGRATED BUILDING)", line (14.0f), juce::Justification::centredLeft);
    g.setColour (kScreenText);
    g.setFont (Theme::valueFont (30.0f));
    g.drawText (lufsText (loud), line (34.0f), juce::Justification::centredLeft);
    g.setFont (Theme::labelFont (11.0f));
    g.setColour (kScreenDim);
    g.drawText ("LUFS", line (14.0f), juce::Justification::centredLeft);
    line (6.0f);

    g.setColour (kTarget);
    g.setFont (Theme::labelFont (12.0f));
    g.drawText ("TARGET " + juce::String (target, 1) + " LUFS", line (16.0f), juce::Justification::centredLeft);
    if (loud > -100.0f)
    {
        const float diff = target - loud;
        g.setColour (std::abs (diff) <= 0.5f ? juce::Colour (0xff7ee8a6) : kScreenText);
        g.drawText (std::abs (diff) <= 0.5f ? juce::String ("On target") : signedDb (diff) + " LU to go", line (16.0f), juce::Justification::centredLeft);
    }
    else line (16.0f);
    line (6.0f);

    auto row = [&] (const juce::String& k, const juce::String& v, juce::Colour c)
    {
        auto rr = line (16.0f);
        g.setColour (kScreenDim);
        g.setFont (Theme::labelFont (10.5f));
        g.drawText (k, rr.removeFromLeft (rr.getWidth() * 0.5f), juce::Justification::centredLeft);
        g.setColour (c);
        g.setFont (Theme::valueFont (12.0f));
        g.drawText (v, rr, juce::Justification::centredRight);
    };
    row ("SHORT-TERM", lufsText (tm.shortTerm), kScreenText);
    row ("MOMENTARY", lufsText (tm.momentary), kScreenText);
    const bool tpOver = tm.maxTpDb > tm.ceilingDb + 0.05f;
    row ("TRUE PEAK", tm.maxTpDb > -100.0f ? juce::String (tm.maxTpDb, 2) + " dBTP" : lufsText (tm.maxTpDb), tpOver ? kHeld : kScreenText);
    if (detailed)
    {
        row ("RANGE (LRA)", tm.range > 0.0f ? juce::String (tm.range, 1) + " LU" : lufsText (-150.0f), kScreenText);
        row ("PLR", tm.hasIntegrated() && tm.maxTpDb > -100.0f ? juce::String (tm.maxTpDb - tm.integrated, 1) + " LU" : lufsText (-150.0f), kScreenText);
        row ("INPUT", lufsText (tm.inIntegrated > -100.0f ? tm.inIntegrated : tm.inShortTerm), kScreenText);
    }
    g.setColour (kScreenDim.withAlpha (0.8f));
    g.setFont (Theme::labelFont (9.5f));
    g.drawText ("Click to reset (" + juce::String (tm.seconds, 0) + " s measured)", r.removeFromBottom (12.0f), juce::Justification::bottomLeft);
}

// --- DownstreamPanel --------------------------------------------------------------------------
DownstreamPanel::DownstreamPanel (LeveeProcessor& p, const Telemetry& t) : proc (p), tm (t)
{
    for (int i = 0; i < lv::kNumPlatforms; ++i)
    {
        auto b = std::make_unique<juce::TextButton> ("PREVIEW");
        b->setClickingTogglesState (false);
        b->setTooltip ("Hear the song as " + juce::String (lv::platform (i).name) + " would play it (monitoring only: never in a bounce)");
        b->setColour (juce::TextButton::buttonOnColourId, pal().violet);
        b->onClick = [this, i] { proc.setPreview (proc.getPreview() == i ? -1 : i); refresh(); };
        addAndMakeVisible (*b);
        previews.push_back (std::move (b));
    }
}

void DownstreamPanel::resized()
{
    auto r = getLocalBounds().toFloat();
    note = r.removeFromBottom (30.0f);
    rows.clear();
    const float h = r.getHeight() / (float) lv::kNumPlatforms;
    for (int i = 0; i < lv::kNumPlatforms; ++i)
    {
        auto row = r.removeFromTop (h);
        rows.push_back (row);
        previews[(size_t) i]->setBounds (row.removeFromRight (72.0f).reduced (2.0f, juce::jmax (2.0f, (h - 26.0f) * 0.5f)).toNearestInt());
    }
}

void DownstreamPanel::refresh()
{
    for (int i = 0; i < (int) previews.size(); ++i)
        previews[(size_t) i]->setToggleState (proc.getPreview() == i, juce::dontSendNotification);
    repaint();
}

void DownstreamPanel::paint (juce::Graphics& g)
{
    const auto& p = pal();
    const float loud = tm.loudness();
    for (int i = 0; i < (int) rows.size(); ++i)
    {
        auto row = rows[(size_t) i].withTrimmedRight (76.0f);
        const auto& pl = lv::platform (i);
        if (i > 0)
        {
            g.setColour (p.panelEdge.withAlpha (0.5f));
            g.fillRect (row.getX(), row.getY(), rows[(size_t) i].getWidth(), 1.0f);
        }
        const bool compact = row.getWidth() < 220.0f;   // Pro column: the verdict goes under the name
        auto name = compact ? row.withSizeKeepingCentre (row.getWidth(), juce::jmin (row.getHeight(), 48.0f))
                            : row.removeFromLeft (row.getWidth() * 0.46f);
        g.setColour (p.text);
        g.setFont (Theme::labelFont (12.0f));
        g.drawText (pl.name, name.removeFromTop (compact ? 16.0f : name.getHeight() * 0.52f), juce::Justification::bottomLeft);
        g.setColour (p.textDim);
        g.setFont (Theme::labelFont (10.0f));
        const auto ref = juce::String (pl.referenceLufs, 0) + " LUFS";

        juce::String what;
        juce::Colour c = p.text;
        if (loud <= -100.0f) { what = "play to measure"; c = p.textDim; }
        else
        {
            const float gain = lv::platformGainDb (i, loud, tm.maxTpDb);
            if (gain < -0.05f)     { what = "turned down " + juce::String (-gain, 1) + " dB"; c = gain < -3.0f ? p.magenta : p.text; }
            else if (gain > 0.05f) { what = "turned up " + juce::String (gain, 1) + " dB"; c = p.teal; }
            else                   what = "plays as is";
        }
        if (compact)
        {
            g.drawText (ref, name.removeFromTop (14.0f), juce::Justification::centredLeft);
            g.setColour (c);
            g.setFont (Theme::labelFont (10.5f));
            g.drawText (what, name.removeFromTop (16.0f), juce::Justification::centredLeft);
        }
        else
        {
            g.drawText (ref, name, juce::Justification::topLeft);
            g.setColour (c);
            g.setFont (Theme::labelFont (11.5f));
            g.drawFittedText (what, row.toNearestInt(), juce::Justification::centredRight, 2);
        }
    }
    g.setColour (p.textDim);
    g.setFont (Theme::labelFont (9.5f));
    g.drawFittedText ("Approximate published levels (Nov 2026); services can change them. Louder than the reference "
                      "is simply turned down.", note.toNearestInt(), juce::Justification::centredLeft, 3);
}

// --- MeterBars --------------------------------------------------------------------------------
void MeterBars::paint (juce::Graphics& g)
{
    const auto& p = pal();
    auto r = getLocalBounds().toFloat();
    Theme::get().drawScreen (g, r);
    r = r.reduced (8.0f);
    auto labels = r.removeFromBottom (14.0f);
    const float w = r.getWidth() / 4.0f;

    auto level = [&] (int i, const juce::String& name, float db, float tpDb, juce::Colour c)
    {
        auto bar = juce::Rectangle<float> (r.getX() + w * (float) i, r.getY(), w, r.getHeight()).reduced (w * 0.28f, 0.0f);
        g.setColour (kGrid);
        g.fillRect (bar);
        const float n = juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 66.0f);
        g.setGradientFill (juce::ColourGradient (c, 0.0f, bar.getBottom(), c.brighter (0.4f), 0.0f, bar.getY(), false));
        g.fillRect (bar.withTop (bar.getBottom() - bar.getHeight() * n));
        // Ceiling and 0 dB marks.
        const float cy = bar.getBottom() - bar.getHeight() * (tm.ceilingDb + 60.0f) / 66.0f;
        g.setColour (kEarth);
        g.fillRect (bar.getX() - 3.0f, cy - 1.0f, bar.getWidth() + 6.0f, 2.0f);
        if (tpDb > -100.0f)
        {
            const float ty = bar.getBottom() - bar.getHeight() * juce::jlimit (0.0f, 1.0f, (tpDb + 60.0f) / 66.0f);
            g.setColour (kScreenText);
            g.fillRect (bar.getX(), ty - 1.0f, bar.getWidth(), 2.0f);
        }
        g.setColour (p.dark ? kScreenDim : kScreenDim);
        g.setFont (Theme::labelFont (9.5f));
        g.drawText (name, juce::Rectangle<float> (r.getX() + w * (float) i, labels.getY(), w, labels.getHeight()), juce::Justification::centred);
    };
    auto reduction = [&] (int i, const juce::String& name, float db, juce::Colour c)
    {
        auto bar = juce::Rectangle<float> (r.getX() + w * (float) i, r.getY(), w, r.getHeight()).reduced (w * 0.28f, 0.0f);
        g.setColour (kGrid);
        g.fillRect (bar);
        const float n = juce::jlimit (0.0f, 1.0f, -db / 24.0f);   // 0 .. 24 dB, hanging from the top
        g.setColour (c);
        g.fillRect (bar.withHeight (bar.getHeight() * n));
        g.setColour (kScreenText);
        g.setFont (Theme::valueFont (9.5f));
        g.drawText (db < -0.05f ? juce::String (db, 1) : juce::String ("0"), bar.withHeight (14.0f).translated (0.0f, 2.0f).expanded (8.0f, 0.0f), juce::Justification::centredTop);
        g.setColour (kScreenDim);
        g.setFont (Theme::labelFont (9.5f));
        g.drawText (name, juce::Rectangle<float> (r.getX() + w * (float) i, labels.getY(), w, labels.getHeight()), juce::Justification::centred);
    };
    level (0, "IN", tm.inDb, -150.0f, kWater);
    level (1, "OUT", tm.outDb, tm.outTpDb, kWater.withSaturation (0.4f));
    reduction (2, "LEVEE", tm.grDb, kHeld);
    reduction (3, "SPILL", tm.spillDb, kSpill);
}

// --- MonitorStrip -----------------------------------------------------------------------------
MonitorStrip::MonitorStrip (LeveeProcessor& p, ParamContext& ctx)
    : proc (p), bypassButton (ctx, pid::bypass, "BYPASS", pal().red, false)
{
    matchButton.setTooltip ("Match: turn the output down to the input's measured loudness, so bypass compares sound, not volume");
    overflowButton.setTooltip ("Overflow: hear only what goes over the levee (what the Spillway and the limiter remove)");
    resetButton.setTooltip ("Reset the loudness meters (they also reset when the host starts playing)");
    matchButton.setColour (juce::TextButton::buttonOnColourId, pal().fire);
    overflowButton.setColour (juce::TextButton::buttonOnColourId, pal().magenta);
    matchButton.onClick = [this] { proc.setMatch (! proc.isMatch()); refresh(); };
    overflowButton.onClick = [this] { proc.setOverflow (! proc.isOverflow()); refresh(); };
    resetButton.onClick = [this] { proc.resetMeters(); };
    for (auto* b : { &matchButton, &overflowButton, &resetButton }) { b->setClickingTogglesState (false); addAndMakeVisible (b); }
    addAndMakeVisible (bypassButton);
    refresh();
}

void MonitorStrip::resized()
{
    auto r = getLocalBounds();
    auto buttons = r.removeFromTop (34);
    const int w = buttons.getWidth() / 4;
    for (auto* b : std::initializer_list<juce::Component*> { &matchButton, &overflowButton, &resetButton, &bypassButton })
        b->setBounds (buttons.removeFromLeft (w).reduced (3, 2));
    info = r.toFloat().reduced (4.0f, 4.0f);
}

void MonitorStrip::refresh()
{
    matchButton.setToggleState (proc.isMatch(), juce::dontSendNotification);
    overflowButton.setToggleState (proc.isOverflow(), juce::dontSendNotification);
    repaint();
}

void MonitorStrip::paint (juce::Graphics& g)
{
    const auto& p = pal();
    juce::String text;
    if (proc.getPreview() >= 0)
        text = "Previewing " + juce::String (lv::platform (proc.getPreview()).name) + ": " + signedDb (proc.getMonitorGainDb()) + " dB.";
    else if (proc.isMatch())
        text = "Match: output " + signedDb (proc.getMonitorGainDb()) + " dB, at the input's loudness. Toggle BYPASS to compare.";
    if (proc.isOverflow()) text = (text.isEmpty() ? juce::String() : text + " ") + "Overflow: hearing only what the levee holds back.";
    if (text.isEmpty())
        text = "MATCH compares at equal loudness. OVERFLOW plays what the levee holds back. Neither ever reaches a bounce.";
    g.setColour (proc.isMonitoring() ? p.fire : p.textDim);
    g.setFont (Theme::labelFont (11.0f));
    g.drawFittedText (text, info.toNearestInt(), juce::Justification::centredLeft, 2);
}
} // namespace lv::ui
