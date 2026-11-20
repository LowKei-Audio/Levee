#include "HeaderBar.h"
#include "PluginProcessor.h"
#include "Params/ParameterIDs.h"

namespace lv::ui
{
juce::String HeaderBar::aboutText()
{
    return juce::String (JucePlugin_Name) + " " + JucePlugin_VersionString + "  by " + JucePlugin_Manufacturer;
}

HeaderBar::HeaderBar (LeveeProcessor& p, ParamContext& c, const Telemetry& t) : proc (p), ctx (c), tm (t)
{
    for (auto* b : { &prevButton, &nextButton, &presetName, &saveButton, &slotA, &slotB, &copyButton,
                     &easyButton, &proButton, &settingsButton })
        addAndMakeVisible (b);

    prevButton.setTooltip ("Previous preset");
    nextButton.setTooltip ("Next preset");
    presetName.setTooltip ("Browse presets (presets never move Push: press FILL after choosing one)");
    saveButton.setTooltip ("Save the current settings as a user preset");
    prevButton.onClick = [this] { stepPreset (-1); };
    nextButton.onClick = [this] { stepPreset (1); };
    presetName.onClick = [this] { showPresetMenu(); };
    saveButton.onClick = [this] { savePreset(); };

    const auto accent = pal().teal;
    for (auto* b : { &slotA, &slotB, &easyButton, &proButton })
    {
        b->setClickingTogglesState (false);
        b->setColour (juce::TextButton::buttonOnColourId, accent);
    }
    slotA.setTooltip ("Compare: settings A");
    slotB.setTooltip ("Compare: settings B");
    copyButton.setTooltip ("Copy the active settings to the other slot");
    slotA.onClick = [this] { proc.selectSlot (0); refresh(); };
    slotB.onClick = [this] { proc.selectSlot (1); refresh(); };
    copyButton.onClick = [this] { proc.copyActiveToOtherSlot(); };

    easyButton.setTooltip ("Easy view: target, Fill and the essentials");
    proButton.setTooltip ("Pro view: every control and meter");
    easyButton.onClick = [this] { if (onModeChange) onModeChange (false); };
    proButton.onClick  = [this] { if (onModeChange) onModeChange (true); };
    settingsButton.onClick = [this] { showSettingsMenu(); };
    settingsButton.setTooltip ("Visual intensity, Spillway quality, Lock Output and MIDI");

    refresh();
}

void HeaderBar::refresh()
{
    const auto name = proc.getPresets().currentPresetName();
    if (name != lastName) { presetName.setButtonText (name); lastName = name; }
    slotA.setToggleState (proc.getActiveSlot() == 0, juce::dontSendNotification);
    slotB.setToggleState (proc.getActiveSlot() == 1, juce::dontSendNotification);
    easyButton.setToggleState (! proc.isProMode(), juce::dontSendNotification);
    proButton.setToggleState (proc.isProMode(), juce::dontSendNotification);
    repaint (meterArea.toNearestInt().expanded (2));
}

void HeaderBar::resized()
{
    auto r = getLocalBounds().reduced (10, 11);
    logoArea = r.removeFromLeft (256).toFloat();   // room for LEVEE and its subtitle

    meterArea = r.removeFromRight (160).toFloat();
    r.removeFromRight (12);
    settingsButton.setBounds (r.removeFromRight (84));
    r.removeFromRight (8);
    proButton.setBounds (r.removeFromRight (48));
    easyButton.setBounds (r.removeFromRight (50));
    r.removeFromRight (16);

    copyButton.setBounds (r.removeFromRight (52));
    r.removeFromRight (4);
    slotB.setBounds (r.removeFromRight (28));
    slotA.setBounds (r.removeFromRight (28));
    r.removeFromRight (12);

    prevButton.setBounds (r.removeFromLeft (28));
    saveButton.setBounds (r.removeFromRight (56));
    r.removeFromRight (6);
    nextButton.setBounds (r.removeFromRight (28));
    r.reduce (4, 0);
    presetName.setBounds (r);
}

void HeaderBar::paint (juce::Graphics& g)
{
    const auto& p = pal();
    auto r = getLocalBounds().toFloat();
    g.setGradientFill (juce::ColourGradient (p.panelHighlight, 0.0f, 0.0f, p.panel, 0.0f, r.getBottom(), false));
    g.fillRect (r);
    auto line = r.removeFromBottom (3.0f);
    // The waterline: river blue running into the earth of the levee.
    g.setGradientFill (juce::ColourGradient (p.cyan, line.getX(), 0.0f, p.teal, line.getRight() * 0.7f, 0.0f, false));
    g.fillRect (line);
    g.setGradientFill (juce::ColourGradient (p.fire.withAlpha (0.0f), line.getRight() * 0.55f, 0.0f, p.fire, line.getRight(), 0.0f, false));
    g.fillRect (line);

    // Logo.
    auto logo = logoArea;
    Theme::drawLogoMark (g, logo.removeFromLeft (logo.getHeight()).reduced (2.0f), p.fire, p.cyan);
    logo.removeFromLeft (10.0f);
    g.setColour (p.title);
    g.setFont (Theme::titleFont (22.0f));
    g.drawText ("LEVEE", logo.removeFromTop (logo.getHeight() * 0.66f), juce::Justification::bottomLeft);
    g.setColour (p.textDim);
    g.setFont (Theme::labelFont (10.5f));
    g.drawText ("LOWKEI AUDIO  |  TRUE-PEAK LIMITER", logo, juce::Justification::topLeft);

    // Meters: IN, OUT and the levee's gain reduction.
    auto m = meterArea;
    g.setFont (Theme::labelFont (10.0f));
    auto drawMeter = [&] (juce::Rectangle<float> row, const juce::String& label, float db)
    {
        g.setColour (p.textDim);
        g.drawText (label, row.removeFromLeft (32.0f), juce::Justification::centredLeft);
        Theme::get().drawScreen (g, row);
        const float n = juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 66.0f);
        auto bar = row.reduced (2.0f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff2f7fd6), bar.getX(), 0.0f, juce::Colour (0xff8fd3ff), bar.getRight(), 0.0f, false));
        g.fillRect (bar.withWidth (bar.getWidth() * n));
        const float cx = bar.getX() + bar.getWidth() * juce::jlimit (0.0f, 1.0f, (tm.ceilingDb + 60.0f) / 66.0f);
        g.setColour (juce::Colour (0xffe2a45a));
        g.fillRect (cx - 1.0f, bar.getY(), 2.0f, bar.getHeight());
    };
    drawMeter (m.removeFromTop (9.0f), "IN", tm.inDb);
    m.removeFromTop (2.0f);
    drawMeter (m.removeFromTop (9.0f), "OUT", tm.outDb);
    m.removeFromTop (2.0f);

    // Gain reduction: hangs from the left, 0 .. 18 dB.
    auto grRow = m.removeFromTop (9.0f);
    g.setColour (p.textDim);
    g.drawText ("GR", grRow.removeFromLeft (32.0f), juce::Justification::centredLeft);
    Theme::get().drawScreen (g, grRow);
    const auto gb = grRow.reduced (2.0f);
    g.setColour (juce::Colour (0xffff7a52));
    g.fillRect (gb.withWidth (gb.getWidth() * juce::jlimit (0.0f, 1.0f, -tm.grDb / 18.0f)));
    m.removeFromTop (2.0f);

    const bool over = tm.outTpDb > tm.ceilingDb + 0.05f;
    g.setColour (over ? p.red : p.textDim);
    g.drawText ("TP " + (tm.outTpDb > -59.0f ? juce::String (tm.outTpDb, 1) + " dB" : juce::String ("-inf"))
                    + "   GR " + juce::String (tm.grDb, 1) + " dB",
                m, juce::Justification::centredLeft);
}

void HeaderBar::stepPreset (int delta)
{
    auto& presets = proc.getPresets();
    const int n = presets.numFactoryPresets();
    const int current = juce::jmax (0, presets.currentFactoryIndex());
    proc.setCurrentProgram ((current + delta + n) % n);
    refresh();
}

void HeaderBar::showPresetMenu()
{
    auto& presets = proc.getPresets();
    juce::PopupMenu menu;
    std::map<juce::String, juce::PopupMenu> categories;
    juce::StringArray order;
    const auto& all = factoryPresets();
    for (int i = 0; i < (int) all.size(); ++i)
    {
        const auto& fp = all[(size_t) i];
        const bool ticked = presets.currentFactoryIndex() == i;
        if (fp.category.isEmpty()) { menu.addItem (1 + i, fp.name, true, ticked); continue; }
        if (! order.contains (fp.category)) order.add (fp.category);
        categories[fp.category].addItem (1 + i, fp.name, true, ticked);
    }
    for (const auto& c : order) menu.addSubMenu (c, categories[c]);

    const auto user = presets.userPresets();
    juce::PopupMenu userMenu;
    for (int i = 0; i < user.size(); ++i) userMenu.addItem (1000 + i, user[i].getFileNameWithoutExtension());
    menu.addSeparator();
    menu.addSubMenu ("User presets", userMenu, ! user.isEmpty());
    menu.addItem (2000, "Save preset...");
    menu.addItem (2001, "Open preset folder");

    juce::Component::SafePointer<HeaderBar> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&presetName), [safe, user] (int r)
    {
        if (safe == nullptr || r == 0) return;
        auto& self = *safe;
        if (r >= 1 && r < 1000) self.proc.setCurrentProgram (r - 1);
        else if (r >= 1000 && r < 2000) self.proc.loadUserPreset (user[r - 1000]);
        else if (r == 2000) self.savePreset();
        else if (r == 2001)
        {
            auto dir = self.proc.getPresets().userPresetDirectory();
            dir.createDirectory();
            dir.startAsProcess();
        }
        self.refresh();
    });
}

void HeaderBar::savePreset()
{
    saveDialog = std::make_unique<juce::AlertWindow> ("Save preset", "Name your settings:", juce::MessageBoxIconType::NoIcon, this);
    saveDialog->addTextEditor ("name", proc.getPresets().currentPresetName());
    saveDialog->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
    saveDialog->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<HeaderBar> safe (this);
    saveDialog->enterModalState (true, juce::ModalCallbackFunction::create ([safe] (int result)
    {
        if (safe == nullptr) return;
        if (result == 1)
            safe->proc.getPresets().saveUser (safe->saveDialog->getTextEditorContents ("name"));
        safe->saveDialog.reset();
        safe->refresh();
    }), false);
}

void HeaderBar::showSettingsMenu()
{
    auto& theme = Theme::get();
    juce::PopupMenu menu;

    juce::PopupMenu intensity;
    const float now = theme.intensity();
    intensity.addItem (1, "Calm (default)", true, now < 0.4f);
    intensity.addItem (2, "Lively", true, now >= 0.4f && now < 0.8f);
    intensity.addItem (3, "Full (more shimmer on the water)", true, now >= 0.8f);
    menu.addSubMenu ("Visual intensity", intensity);

    auto* quality = dynamic_cast<juce::AudioParameterChoice*> (ctx.param (pid::quality));
    juce::PopupMenu qualityMenu;
    for (int i = 0; i < quality->choices.size(); ++i) qualityMenu.addItem (10 + i, quality->choices[i], true, quality->getIndex() == i);
    menu.addSubMenu ("Spillway oversampling (smoothness / CPU)", qualityMenu);

    menu.addSeparator();
    menu.addItem (27, "Lock Output (presets keep Target, Ceiling, True Peak, Dither)", true, proc.isOutputLocked());

    menu.addSeparator();
    menu.addItem (30, "Clear all MIDI assignments");
    menu.addItem (31, "Cancel MIDI learn", ctx.midi.learningParam() >= 0);
    menu.addSeparator();
    menu.addItem (40, aboutText(), false);

    juce::Component::SafePointer<HeaderBar> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&settingsButton), [safe] (int r)
    {
        if (safe == nullptr || r == 0) return;
        auto& self = *safe;
        if (r == 1) Theme::get().setIntensity (0.25f);
        else if (r == 2) Theme::get().setIntensity (0.6f);
        else if (r == 3) Theme::get().setIntensity (1.0f);
        else if (r >= 10 && r < 20)
        {
            auto* p = self.ctx.param (pid::quality);
            p->beginChangeGesture();
            p->setValueNotifyingHost (p->convertTo0to1 ((float) (r - 10)));
            p->endChangeGesture();
        }
        else if (r == 27) self.proc.setOutputLocked (! self.proc.isOutputLocked());
        else if (r == 30) self.ctx.midi.clearAll();
        else if (r == 31) self.ctx.midi.cancelLearning();
        if (self.onThemeChange) self.onThemeChange();
    });
}
} // namespace lv::ui
