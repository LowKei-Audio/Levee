#pragma once
// Factory presets (built into the plugin, also exposed to the host as programs)
// and user presets (.lvpreset XML files in Documents/Levee Presets).
//
// A preset is a way of limiting: style, timing, Spillway and destination. It never
// moves Push (that depends on the mix in front of Levee: pick a preset, then press
// Fill) and never bypasses. With Lock Output on, presets also keep the destination
// settings (Target, Ceiling, True Peak, Dither, Noise Shaping). The Easy/Pro view,
// Lock Output, MIDI map and A/B slots are never stored in a preset.

#include "State/SoundChangeGate.h"
#include "State/StateSchema.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <functional>

namespace lv
{
struct FactoryPreset
{
    juce::String category, name;
    std::vector<std::pair<juce::String, float>> values; // plain (displayed) units; unlisted params = default
};

/** The built-in library, in browser order. Index 0 is "Init". */
const std::vector<FactoryPreset>& factoryPresets();

class PresetManager
{
public:
    /** `gate` (optional) makes every load a click-free sound change (see SoundChangeGate.h). */
    explicit PresetManager (juce::AudioProcessorValueTreeState& state, lowkei::SoundChangeGate* gate = nullptr)
        : apvts (state), soundGate (gate) {}

    /** Parameters a load must leave alone (beyond Push and Bypass, always kept). */
    std::function<bool (const juce::String& paramId)> keepParameter;

    int          numFactoryPresets() const;
    juce::String factoryName (int index) const;      // "Category / Name"
    int          currentFactoryIndex() const;        // -1 when a user preset is loaded

    /** Resets every parameter a preset owns to its default, then applies the preset. */
    void loadFactory (int index);

    juce::String currentPresetName() const;

    juce::File userPresetDirectory() const;
    void setUserPresetDirectory (const juce::File& dir) { userDirOverride = dir; } // tests / custom location
    juce::Array<juce::File> userPresets() const;
    bool saveUser (const juce::String& name);
    bool loadUser (const juce::File& file);

    static constexpr const char* kExtension = ".lvpreset";

    /** After replaceState(): snaps each parameter's own value to the saved one.
        JUCE skips parameters whose rounded value already matches, leaving the
        raw value reported to the host; this makes restored values exact. */
    static void syncParametersToState (juce::AudioProcessorValueTreeState&);

    /** True for parameters every load leaves alone (Push, Bypass, and keepParameter's). */
    bool isKept (const juce::String& paramId) const;

private:
    void setPresetInfo (const juce::String& name, int factoryIndex);

    juce::AudioProcessorValueTreeState& apvts;
    lowkei::SoundChangeGate* soundGate = nullptr;
    juce::File userDirOverride;
};
} // namespace lv
