#include "PluginEditor.h"
#include "DSP/EngineParams.h"
#include "DSP/Styles.h"
#include "Params/ParameterIDs.h"

using namespace lv::ui;
namespace P = lv::pid;

namespace
{
    constexpr int kHeaderH = 64;
    constexpr int kFooterY = 776;

    juce::StringArray styleBlurbs()
    {
        juce::StringArray b;
        for (int i = 0; i < lv::kNumStyles; ++i) b.add (lv::styleDef ((lv::Style) i).blurb);
        return b;
    }

    juce::StringArray targetBlurbs()
    {
        juce::StringArray b;
        for (int i = 0; i < lv::kNumTargets; ++i) b.add (lv::targetDef ((lv::Target) i).blurb);
        return b;
    }

    juce::String targetLabel (int i)
    {
        const auto& t = lv::targetDef ((lv::Target) i);
        if ((lv::Target) i == lv::Target::Custom) return "CUSTOM";
        return juce::String (t.shortName) + "  " + juce::String (juce::roundToInt (t.lufs));
    }
}

void LeveeEditor::Canvas::paint (juce::Graphics& g)
{
    g.fillAll (pal().background);
    for (const auto& p : panels) Theme::get().drawPanel (g, p.r, p.title, p.accent);
    if (paintExtras) paintExtras (g);
}

LeveeEditor::LockOutputToggle::LockOutputToggle (LeveeProcessor& p) : juce::ToggleButton ("LOCK OUTPUT"), proc (p)
{
    setToggleState (proc.isOutputLocked(), juce::dontSendNotification);
    setTooltip ("Lock Output: presets keep your Target, Ceiling, True Peak, Dither and Noise Shaping");
}

void LeveeEditor::LockOutputToggle::clicked()
{
    proc.setOutputLocked (getToggleState());
}

LeveeEditor::LeveeEditor (LeveeProcessor& p)
    : AudioProcessorEditor (p), proc (p),
      ctx { p.getState(), p.getMidiLearn() },
      header (p, ctx, telemetry),
      river (p, ctx, telemetry),
      targets (ctx, P::target, targetBlurbs()),
      styles (ctx, P::style, styleBlurbs()),
      stereo (ctx, P::stereoMode),
      fill (p),
      gauge (p, telemetry),
      downstream (p, telemetry),
      meters (telemetry),
      monitor (p, ctx),
      lockOutput (p),
      delivery (p, telemetry),
      deliveryCard (p, telemetry),
      history (p)
{
    setLookAndFeel (&lnf);
    lastTick = juce::Time::getMillisecondCounterHiRes() * 0.001;

    addAndMakeVisible (canvas);
    for (juce::Component* c : std::initializer_list<juce::Component*> { &header, &river, &targets, &styles, &stereo, &fill, &gauge,
                                                                         &downstream, &meters, &monitor, &lockOutput,
                                                                         &delivery, &deliveryCard, &history })
        canvas.addChildComponent (c);

    // Pro: METERS / HISTORY / DELIVERY share one panel.
    const char* tabNames[] { "METERS", "HISTORY", "DELIVERY" };
    for (int i = 0; i < 3; ++i)
    {
        auto& b = meterTabs[(size_t) i];
        b.setButtonText (tabNames[i]);
        b.setClickingTogglesState (false);
        b.onClick = [this, i] { showMeterTab (i); };
        canvas.addChildComponent (b);
    }
    // The badge: Pro switches to the DELIVERY tab, Easy pops the card up.
    delivery.onClick = [this] { if (proMode) showMeterTab (2); else showDeliveryPopup(); };

    // A target sets its recommended ceiling too (one click, two gestures).
    for (int i = 0; i < lv::kNumTargets; ++i) targets.setButtonText (i, targetLabel (i));
    targets.onChoose = [this] (int i) { proc.chooseTarget (i); };

    // Stereo (1.2): one levee per side, or mid and side.
    stereo.setColumns (2);
    for (auto* c : stereo.getChildren())
        if (auto* b = dynamic_cast<juce::TextButton*> (c))
            b->setTooltip (b->getButtonText() == "M/S"
                               ? "M/S: limit mid and side. The sides give way first, so the centre (kick, bass, vocal) keeps its punch"
                               : "L/R: limit left and right (Transient Link sets how much each side pulls the other down)");

    // --- Knobs (created once, placed by the active layout) ---
    knob (P::push, "Push", Knob::Size::Large);
    knob (P::ceiling, "Ceiling", Knob::Size::Large);
    knob (P::spillway, "Spillway", Knob::Size::Medium);
    knob (P::clipShape, "Shape");
    knob (P::attack, "Attack");
    knob (P::release, "Release");
    knob (P::link, "Transients");
    knob (P::releaseLink, "Release");
    knob (P::targetCustom, "Custom");

    // --- Toggles and selectors ---
    auto add = [this] (auto* c) { others.emplace_back (c); canvas.addChildComponent (c); return c; };
    const auto& pl = pal();
    quality      = add (new Selector (ctx, P::quality));
    dither       = add (new Selector (ctx, P::dither));
    truePeak     = add (new LedToggle (ctx, P::truePeak, "TRUE PEAK", pl.fire));
    autoRelease  = add (new LedToggle (ctx, P::autoRelease, "AUTO RELEASE", pl.teal));
    dcFilter     = add (new LedToggle (ctx, P::dcFilter, "DC FILTER", pl.textDim));
    noiseShaping = add (new LedToggle (ctx, P::noiseShaping, "NOISE SHAPING", pl.textDim));
    truePeak->setTooltip ("True Peak: catch the peaks between samples (what streaming services and DACs see)");
    autoRelease->setTooltip ("Auto Release: quick after single hits, slower on dense passages (less pumping)");
    quality->setTooltip ("Spillway oversampling: higher is smoother clipping, more CPU");
    dither->setTooltip ("Dither for the final export: 16-bit for CD, 24-bit for delivery, Off when Levee is not last");
    riverbed     = add (new MiniSlider (ctx, P::riverbed, "AMOUNT", pl.teal));
    riverbedFreq = add (new MiniSlider (ctx, P::riverbedFreq, "FREQ", pl.teal));
    riverbed->setTooltip ("Riverbed: hold the low end steady under heavy limiting (a slow low-shelf limiter before the levee), so bass and 808s stop pumping and distorting");
    riverbedFreq->setTooltip ("Riverbed frequency: the top of the low end it holds (40 to 250 Hz)");

    if (proc.isStandalone())
    {
        audition = std::make_unique<AuditionStrip> (proc.getAudition());
        canvas.addChildComponent (*audition);
    }

    header.onModeChange = [this] (bool pro) { setProMode (pro); };
    header.onThemeChange = [this] { lockOutput.setToggleState (proc.isOutputLocked(), juce::dontSendNotification); applyTheme(); };

    canvas.paintExtras = [this] (juce::Graphics& g)
    {
        const auto& colours = pal();
        g.setColour (colours.textDim);
        g.setFont (Theme::labelFont (10.5f));
        const auto hint = juce::String ("Right-click: MIDI learn  |  Double-click: reset\nPick a preset, play the loudest part, press FILL");
        if (audition == nullptr)
            g.drawFittedText (hint, juce::Rectangle<int> (12, kFooterY + 4, kCanvasW - 24, 34), juce::Justification::centredRight, 2);
        else
            g.drawFittedText (hint, juce::Rectangle<int> (12, kFooterY + 4, 600, 34), juce::Justification::centredLeft, 2);

        if (proMode)   // labels for the Pro selectors
        {
            g.setFont (Theme::labelFont (11.0f));
            g.drawText ("QUALITY", quality->getBounds().translated (-60, 0).withWidth (56), juce::Justification::centredLeft);
            g.drawText ("DITHER", dither->getBounds().translated (-60, 0).withWidth (56), juce::Justification::centredLeft);
            // Riverbed's cut, live, in the panel title row.
            const auto rb = riverbed->getBounds();
            g.setColour (telemetry.riverbedDb < -0.05f ? colours.teal : colours.textDim);
            g.setFont (Theme::valueFont (10.5f));
            g.drawText (telemetry.riverbedDb < -0.05f ? "-" + juce::String (-telemetry.riverbedDb, 1) + " dB LOW" : juce::String ("HOLDING NOTHING"),
                        juce::Rectangle<int> (rb.getX(), rb.getY() - 30, rb.getWidth() - 4, 18), juce::Justification::centredRight);
            g.setColour (colours.textDim);
            // Timing: the two halves of the stereo link.
            const auto t = knobs[P::link]->getBounds().getUnion (knobs[P::releaseLink]->getBounds());
            g.setFont (Theme::labelFont (10.0f));
            g.drawText ("STEREO LINK", t.withY (t.getY() - 16).withHeight (14), juce::Justification::centred);
            g.fillRect (juce::Rectangle<int> (t.getX() + 6, t.getY() - 9, 30, 1));
            g.fillRect (juce::Rectangle<int> (t.getRight() - 36, t.getY() - 9, 30, 1));
        }
        else
        {
            g.setFont (Theme::labelFont (10.0f));
            g.drawText ("STEREO", stereo.getBounds().withY (stereo.getY() - 15).withHeight (14), juce::Justification::centredLeft);
        }
    };

    juce::Desktop::getInstance().addDarkModeSettingListener (this);
    proMode = proc.isProMode();
    applyTheme();

    setResizable (true, true);
    setResizeLimits (kCanvasW / 2, kCanvasH / 2, kCanvasW * 2, kCanvasH * 2);
    getConstrainer()->setFixedAspectRatio ((double) kCanvasW / (double) kCanvasH);
    setSize (1120, (int) std::round (1120.0 * kCanvasH / kCanvasW));
    startTimerHz (60);
}

LeveeEditor::~LeveeEditor()
{
    stopTimer();
    juce::Desktop::getInstance().removeDarkModeSettingListener (this);
    setLookAndFeel (nullptr);
}

Knob& LeveeEditor::knob (const juce::String& id, const juce::String& label, Knob::Size size)
{
    auto k = std::make_unique<Knob> (ctx, id, label, accentFor (id), size);
    canvas.addChildComponent (*k);
    auto& ref = *k;
    knobs[id] = std::move (k);
    return ref;
}

void LeveeEditor::place (juce::Component& c, juce::Rectangle<int> r)
{
    c.setBounds (r);
    c.setVisible (true);
}

void LeveeEditor::placeKnobRow (std::initializer_list<const char*> ids, juce::Rectangle<int> row)
{
    const int w = row.getWidth() / (int) ids.size();
    for (auto* id : ids)
    {
        auto it = knobs.find (id);
        jassert (it != knobs.end());
        if (it != knobs.end()) place (*it->second, row.removeFromLeft (w).reduced (2, 0));
    }
}

juce::Rectangle<int> LeveeEditor::panel (int x, int y, int w, int h, const juce::String& title, juce::Colour accent)
{
    canvas.panels.push_back ({ juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h), title, accent });
    return { x, y, w, h };
}

juce::Colour LeveeEditor::accentFor (const juce::String& id) const
{
    const auto& p = pal();
    if (id == P::ceiling) return p.fire;
    if (id == P::spillway || id == P::clipShape) return p.gold;
    if (id == P::targetCustom) return p.cyan;
    return p.teal;
}

void LeveeEditor::setProMode (bool pro)
{
    proMode = pro;
    proc.setProMode (pro);
    layout();
    header.refresh();
}

void LeveeEditor::setDarkTheme (bool dark)
{
    themeOverridden = true;
    Theme::get().setDark (dark);
    applyTheme();
}

void LeveeEditor::darkModeSettingChanged()
{
    if (themeOverridden) return;
    Theme::get().setDark (juce::Desktop::getInstance().isDarkModeActive());
    applyTheme();
}

void LeveeEditor::applyTheme()
{
    lnf.refreshColours();
    const auto& p = pal();
    for (auto& [id, k] : knobs) k->setAccent (accentFor (id));
    truePeak->setAccent (p.fire);
    autoRelease->setAccent (p.teal);
    dcFilter->setAccent (p.teal);
    noiseShaping->setAccent (p.teal);
    lockOutput.setColour (juce::ToggleButton::tickColourId, p.fire);
    targets.setAccent (p.cyan);
    styles.setAccent (p.teal);
    stereo.setAccent (p.teal);
    sendLookAndFeelChange();
    layout();
    repaint();
    canvas.repaint();
}

void LeveeEditor::resized()
{
    scale = juce::jmin ((float) getWidth() / (float) kCanvasW, (float) getHeight() / (float) kCanvasH);
    canvas.setBounds (0, 0, kCanvasW, kCanvasH);
    canvas.setTransform (juce::AffineTransform::scale (scale));
}

void LeveeEditor::paint (juce::Graphics& g)
{
    g.fillAll (pal().background);
}

void LeveeEditor::layout()
{
    for (auto* c : canvas.getChildren()) c->setVisible (false);
    canvas.panels.clear();
    place (header, { 0, 0, kCanvasW, kHeaderH });

    if (proMode) layoutPro(); else layoutEasy();

    if (audition != nullptr) place (*audition, { kCanvasW - 314, kFooterY + 8, 302, 26 });

    updateContextVisibility();
    canvas.repaint();
}

void LeveeEditor::layoutEasy()
{
    const auto& p = pal();

    // Left: where the song is going, and how loud it is now.
    auto t = panel (10, 72, 316, 330, "Target", p.cyan);
    targets.setColumns (2);
    targets.setShowBlurb (true);
    place (targets, { t.getX() + 10, t.getY() + 32, t.getWidth() - 20, 200 });
    place (fill, { t.getX() + 12, t.getY() + 238, t.getWidth() - 24, 86 });

    auto l = panel (10, 410, 316, 358, "Loudness", p.cyan);
    gauge.setDetailed (false);
    place (gauge, l.reduced (10, 0).withTrimmedTop (32).withTrimmedBottom (52));
    place (delivery, { l.getX() + 10, l.getBottom() - 46, l.getWidth() - 20, 36 });

    // Centre: the River, and the listening tools.
    auto r = panel (334, 72, 612, 560, "River", p.teal);
    place (river, r.reduced (10, 0).withTrimmedTop (32).withTrimmedBottom (10));
    auto m = panel (334, 640, 612, 128, "Listen", p.fire);
    place (monitor, m.reduced (12, 0).withTrimmedTop (34).withTrimmedBottom (8));

    // Right: the levee, and what streaming services will do.
    auto v = panel (954, 72, 316, 410, "Levee", p.teal);
    placeKnobRow ({ P::push, P::ceiling }, { v.getX() + 12, v.getY() + 34, v.getWidth() - 24, 128 });
    styles.setColumns (4);
    styles.setShowBlurb (true);
    place (styles, { v.getX() + 10, v.getY() + 170, v.getWidth() - 20, 112 });
    place (*knobs[P::spillway], { v.getX() + 18, v.getY() + 292, 120, 108 });
    place (*truePeak, { v.getX() + 160, v.getY() + 300, 140, 26 });
    place (stereo, { v.getX() + 160, v.getY() + 358, 140, 30 });

    auto d = panel (954, 490, 316, 278, "Downstream", p.violet);
    place (downstream, d.reduced (12, 0).withTrimmedTop (32).withTrimmedBottom (6));
}

void LeveeEditor::layoutPro()
{
    const auto& p = pal();

    // Column A: target, Fill, loudness in detail.
    auto t = panel (8, 72, 300, 366, "Target", p.cyan);
    targets.setColumns (2);
    targets.setShowBlurb (false);
    place (targets, { t.getX() + 10, t.getY() + 32, t.getWidth() - 20, 148 });
    place (*knobs[P::targetCustom], { t.getX() + 10, t.getY() + 182, 96, 80 });
    place (fill, { t.getX() + 12, t.getY() + 266, t.getWidth() - 24, 94 });

    auto l = panel (8, 446, 300, 322, "Loudness", p.cyan);
    gauge.setDetailed (true);
    place (gauge, l.reduced (10, 0).withTrimmedTop (32).withTrimmedBottom (52));
    place (delivery, { l.getX() + 10, l.getBottom() - 46, l.getWidth() - 20, 36 });

    // Column B: the River; METERS / HISTORY / DELIVERY; listening.
    auto r = panel (316, 72, 476, 380, "River", p.teal);
    place (river, r.reduced (10, 0).withTrimmedTop (32).withTrimmedBottom (10));
    auto mt = panel (316, 460, 476, 172, "", p.teal);
    for (int i = 0; i < 3; ++i)
        place (meterTabs[(size_t) i], { mt.getX() + 10 + i * 100, mt.getY() + 6, 96, 22 });
    const auto content = mt.reduced (10, 0).withTrimmedTop (34).withTrimmedBottom (10);
    place (meters, content);
    place (history, content);
    place (deliveryCard, content);
    showMeterTab (meterTab);
    auto m = panel (316, 640, 476, 128, "Listen", p.fire);
    place (monitor, m.reduced (10, 0).withTrimmedTop (30).withTrimmedBottom (4));

    // Column C: the levee, the Spillway, the output stage.
    auto v = panel (800, 72, 232, 310, "Levee", p.teal);
    placeKnobRow ({ P::push, P::ceiling }, { v.getX() + 8, v.getY() + 32, v.getWidth() - 16, 112 });
    styles.setColumns (3);
    styles.setShowBlurb (false);
    place (styles, { v.getX() + 10, v.getY() + 150, v.getWidth() - 20, 114 });
    place (*truePeak, { v.getX() + 10, v.getY() + 272, 112, 26 });
    place (stereo, { v.getX() + 126, v.getY() + 270, v.getWidth() - 136, 30 });

    auto s = panel (800, 390, 232, 180, "Spillway", p.gold);
    placeKnobRow ({ P::spillway, P::clipShape }, { s.getX() + 8, s.getY() + 32, s.getWidth() - 16, 100 });
    place (*quality, { s.getX() + 60, s.getY() + 140, s.getWidth() - 74, 26 });

    auto o = panel (800, 578, 232, 190, "Output", p.fire);
    place (*dcFilter, { o.getX() + 14, o.getY() + 34, o.getWidth() - 28, 26 });
    place (*dither, { o.getX() + 74, o.getY() + 68, o.getWidth() - 88, 26 });
    place (*noiseShaping, { o.getX() + 14, o.getY() + 102, o.getWidth() - 28, 26 });
    place (lockOutput, { o.getX() + 14, o.getY() + 140, o.getWidth() - 28, 26 });

    // Column D: timing and Downstream.
    auto tm = panel (1040, 72, 232, 290, "Timing", p.teal);
    placeKnobRow ({ P::attack, P::release }, { tm.getX() + 8, tm.getY() + 32, tm.getWidth() - 16, 96 });
    place (*autoRelease, { tm.getX() + 14, tm.getY() + 134, tm.getWidth() - 28, 26 });
    placeKnobRow ({ P::link, P::releaseLink }, { tm.getX() + 8, tm.getY() + 190, tm.getWidth() - 16, 92 });

    auto rb = panel (1040, 370, 232, 100, "Riverbed", p.teal);
    place (*riverbed, { rb.getX() + 10, rb.getY() + 34, rb.getWidth() - 20, 26 });
    place (*riverbedFreq, { rb.getX() + 10, rb.getY() + 66, rb.getWidth() - 20, 26 });

    auto d = panel (1040, 478, 232, 290, "Downstream", p.violet);
    place (downstream, d.reduced (10, 0).withTrimmedTop (32).withTrimmedBottom (6));

}

void LeveeEditor::updateContextVisibility()
{
    // Controls that only act in some states are dimmed (still usable, still automatable).
    const auto dim = [] (juce::Component* c, bool active) { c->setAlpha (active ? 1.0f : 0.38f); };
    const bool spill = ctx.param (P::spillway)->getValue() > 0.0f;
    dim (knobs[P::clipShape].get(), spill);
    dim (quality, spill);
    const int target = juce::roundToInt (ctx.param (P::target)->convertFrom0to1 (ctx.param (P::target)->getValue()));
    dim (knobs[P::targetCustom].get(), target == (int) lv::Target::Custom);
    dim (noiseShaping, ctx.param (P::dither)->getValue() > 0.0f);
    // Release Link only acts when the transients are not fully linked.
    dim (knobs[P::releaseLink].get(), ctx.param (P::link)->getValue() < 0.9995f);
    dim (riverbedFreq, ctx.param (P::riverbed)->getValue() > 0.0f);
}

void LeveeEditor::showMeterTab (int tab)
{
    meterTab = juce::jlimit (0, 2, tab);
    const auto& p = pal();
    for (int i = 0; i < 3; ++i)
    {
        auto& b = meterTabs[(size_t) i];
        b.setToggleState (i == meterTab, juce::dontSendNotification);
        b.setColour (juce::TextButton::buttonOnColourId, p.teal);
    }
    if (! proMode) return;
    meters.setVisible (meterTab == 0);
    history.setVisible (meterTab == 1);
    deliveryCard.setVisible (meterTab == 2);
    if (meterTab == 2) deliveryCard.refresh();
}

void LeveeEditor::showDeliveryPopup()
{
    auto card = std::make_unique<DeliveryCard> (proc, telemetry, true);
    card->setSize (440, 64 * card->report().count + 12);
    juce::CallOutBox::launchAsynchronously (std::move (card), delivery.getBounds(), &canvas);
}

bool LeveeEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    if (audition == nullptr) return false;
    for (const auto& f : files)
        if (juce::File (f).hasFileExtension ("wav;aif;aiff;flac;ogg;mp3")) return true;
    return false;
}

void LeveeEditor::filesDropped (const juce::StringArray& files, int, int)
{
    if (audition == nullptr) return;
    for (const auto& f : files)
        if (juce::File (f).hasFileExtension ("wav;aif;aiff;flac;ogg;mp3")) { audition->loadFile (juce::File (f)); break; }
}

void LeveeEditor::timerCallback()
{
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const float dt = forcedDt > 0.0f ? forcedDt : (float) juce::jlimit (0.0, 0.1, now - lastTick);
    lastTick = now;
    telemetry.update (proc.getVisualState(), dt > 0.0f ? dt : 1.0f / 60.0f);

    // Push glows with how hard the levee is holding.
    knobs[P::push]->setGlow (juce::jlimit (0.0f, 1.0f, -telemetry.grDb / 8.0f));
    knobs[P::spillway]->setGlow (juce::jlimit (0.0f, 1.0f, -telemetry.spillDb / 4.0f));

    updateContextVisibility();
    history.accumulate (telemetry, dt > 0.0f ? dt : 1.0f / 60.0f);
    if (++frame % 6 == 0)   // 10 per second is plenty for the Delivery Check
    {
        delivery.refresh();
        if (deliveryCard.isVisible()) deliveryCard.refresh();
    }
    header.refresh();
    fill.refresh();
    downstream.refresh();
    monitor.refresh();
    if (audition != nullptr && audition->isVisible()) audition->refresh();
    for (juce::Component* c : std::initializer_list<juce::Component*> { &river, &gauge, &meters })
        if (c->isVisible()) c->repaint();
    if (history.isVisible() && frame % 3 == 0) history.repaint();
}
