#pragma once
// Levee visual theme: a river at dusk held by an earthen levee.
//
// Two palettes that follow the OS light/dark setting:
//   Dark  - wet-earth panels, a night river in the displays, river blue (water,
//           loudness), earth amber (the levee: the ceiling), gold (Spillway),
//           red-orange (what the levee holds back), violet (Downstream).
//   Light - pale clay panels with dark text (never light grey on light:
//           secondary labels are gray-700 equivalent or darker); the displays
//           (the River, the gauge) stay dark, like real screens; accents are
//           deepened for contrast.
//
// Accent names are shared with the rest of the LowKei family code: `teal` is the
// river surface (the Levee panel), `cyan` deep water (target and loudness), `fire`
// the levee earth (ceiling), `gold` the Spillway, `magenta` the held-back water
// (gain reduction, Overflow), `violet` Downstream.
//
// Visual Intensity (a per-user preference, 0..1) scales the ripples on the water.
// Calm (low) is the default; the River still shows every level change.

#include <juce_gui_basics/juce_gui_basics.h>

namespace lv::ui
{
struct Palette
{
    juce::Colour background, panel, panelEdge, panelHighlight;
    juce::Colour screen, screenGrid, screenText;    // space displays
    juce::Colour text, textDim, title;               // on panels
    juce::Colour fire, cyan, magenta, gold, violet, red, teal;
    juce::Colour knobBody, knobEdge, knobTrack;
    bool dark = true;
};

// A JUCE DeletedAtShutdown singleton (not a function-local static): it owns a
// PropertiesFile (Timer + ChangeBroadcaster) that must be destroyed while JUCE is
// still alive, not by static destructors when the host unloads the plug-in.
class Theme : private juce::DeletedAtShutdown
{
public:
    static Theme& get();
    ~Theme() override;
    JUCE_DECLARE_SINGLETON_SINGLETHREADED_MINIMAL (Theme)

    const Palette& pal() const noexcept { return dark ? darkPal : lightPal; }
    bool isDark() const noexcept        { return dark; }
    void setDark (bool d) noexcept      { dark = d; }

    float intensity() const noexcept    { return visualIntensity; }
    void  setIntensity (float v);       // persisted per user
    void  loadSettings();

    // Fonts.
    static juce::Font titleFont (float h)  { return juce::Font (juce::FontOptions (h, juce::Font::bold)).withExtraKerningFactor (0.10f); }
    static juce::Font labelFont (float h)  { return juce::Font (juce::FontOptions (h, juce::Font::bold)).withExtraKerningFactor (0.04f); }
    static juce::Font valueFont (float h)  { return juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), h, juce::Font::bold)); }

    // Drawing helpers shared by every component.
    void drawPanel (juce::Graphics&, juce::Rectangle<float> r, const juce::String& title, juce::Colour accent) const;
    void drawScreen (juce::Graphics&, juce::Rectangle<float> r) const;
    /** The Levee logo mark: an earthen embankment holding back a river. */
    static void drawLogoMark (juce::Graphics&, juce::Rectangle<float> r, juce::Colour stone, juce::Colour water);

private:
    Theme();
    Palette darkPal, lightPal;
    bool dark = true;
    float visualIntensity = 0.25f;
    std::unique_ptr<juce::PropertiesFile> settings;
};

inline const Palette& pal() { return Theme::get().pal(); }
} // namespace lv::ui
