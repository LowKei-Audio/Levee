#include "ParameterLayout.h"
#include "DSP/EngineParams.h"
#include "DSP/Styles.h"

namespace lv
{
namespace
{
    using Range = juce::NormalisableRange<float>;
    using Attr = juce::AudioParameterFloatAttributes;

    /** A range with its centre (skew) at `centre`. */
    Range skewed (float lo, float hi, float step, float centre)
    {
        Range r (lo, hi, step);
        r.setSkewForCentre (centre);
        return r;
    }

    juce::String fmtDb (float v, int)
    {
        if (std::abs (v) < 0.005f) return "0.00 dB";
        return (v > 0.0f ? "+" : "") + juce::String (v, 2) + " dB";
    }
    juce::String fmtCeiling (float v, int)  { return juce::String (v, 2) + " dB"; }
    juce::String fmtPct (float v, int)      { return juce::String (juce::roundToInt (v)) + "%"; }
    juce::String fmtMs (float v, int)       { return v < 10.0f ? juce::String (v, 2) + " ms" : juce::String (juce::roundToInt (v)) + " ms"; }
    juce::String fmtLufs (float v, int)     { return juce::String (v, 1) + " LUFS"; }
    juce::String fmtHz (float v, int)       { return juce::String (juce::roundToInt (v)) + " Hz"; }

    /** Text -> value for dB, %, ms, LUFS: strips the unit, keeps the sign. */
    float parseNumber (const juce::String& t) { return t.retainCharacters ("0123456789.-+").getFloatValue(); }

    std::unique_ptr<juce::AudioParameterFloat> number (const char* id, const juce::String& name, Range range, float def,
                                                       juce::String (*fmt) (float, int), const juce::String& label = {})
    {
        return std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { id, kParamVersion }, name, range, def,
            Attr().withLabel (label).withStringFromValueFunction (fmt).withValueFromStringFunction (parseNumber));
    }

    std::unique_ptr<juce::AudioParameterBool> toggle (const char* id, const juce::String& name, bool def)
    {
        return std::make_unique<juce::AudioParameterBool> (juce::ParameterID { id, kParamVersion }, name, def);
    }

    std::unique_ptr<juce::AudioParameterChoice> choice (const char* id, const juce::String& name, const juce::StringArray& items, int def)
    {
        return std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { id, kParamVersion }, name, items, def);
    }
}

juce::StringArray styleNames()
{
    juce::StringArray s;
    for (int i = 0; i < kNumStyles; ++i) s.add (styleDef ((Style) i).name);
    return s;
}

juce::StringArray qualityNames() { return { "2x", "4x", "8x" }; }

juce::StringArray targetNames()
{
    juce::StringArray s;
    for (int i = 0; i < kNumTargets; ++i) s.add (targetDef ((Target) i).name);
    return s;
}

juce::StringArray ditherNames() { return { "Off", "24-bit", "16-bit" }; }

juce::StringArray stereoModeNames() { return { "L/R", "M/S" }; }

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    namespace P = pid;
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    auto levee = std::make_unique<juce::AudioProcessorParameterGroup> ("levee", "Levee", " | ");
    levee->addChild (number (P::push, "Push", Range (-12.0f, 24.0f, 0.01f), 0.0f, fmtDb, "dB"),
                     number (P::ceiling, "Ceiling", Range (-12.0f, 0.0f, 0.01f), -1.0f, fmtCeiling, "dB"),
                     choice (P::style, "Style", styleNames(), (int) Style::Clear),
                     toggle (P::truePeak, "True Peak", true));

    auto spill = std::make_unique<juce::AudioProcessorParameterGroup> ("spillway", "Spillway", " | ");
    spill->addChild (number (P::spillway, "Spillway", Range (0.0f, 100.0f, 0.1f), 0.0f, fmtPct, "%"),
                     number (P::clipShape, "Spillway Shape", Range (0.0f, 100.0f, 0.1f), 50.0f, fmtPct, "%"),
                     choice (P::quality, "Spillway Quality", qualityNames(), (int) Quality::X4));

    auto timing = std::make_unique<juce::AudioProcessorParameterGroup> ("timing", "Timing", " | ");
    timing->addChild (number (P::attack, "Attack", skewed (0.5f, 5.0f, 0.01f, 1.5f), 1.5f, fmtMs, "ms"),
                      number (P::release, "Release", skewed (10.0f, 2000.0f, 1.0f, 150.0f), 150.0f, fmtMs, "ms"),
                      toggle (P::autoRelease, "Auto Release", true),
                      number (P::link, "Transient Link", Range (0.0f, 100.0f, 0.1f), 100.0f, fmtPct, "%"),
                      // 1.1. Sessions and presets from 1.0 open with 0% (their sound: see StateSchema).
                      number (P::releaseLink, "Release Link", Range (0.0f, 100.0f, 0.1f), 100.0f, fmtPct, "%"),
                      // 1.2. Older sessions and presets open in L/R (StateSchema).
                      choice (P::stereoMode, "Stereo", stereoModeNames(), (int) StereoMode::LR));

    // 1.2. Off by default and in every older session and preset (bit-exact when off).
    auto riverbed = std::make_unique<juce::AudioProcessorParameterGroup> ("riverbed", "Riverbed", " | ");
    riverbed->addChild (number (P::riverbed, "Riverbed", Range (0.0f, 100.0f, 0.1f), 0.0f, fmtPct, "%"),
                        number (P::riverbedFreq, "Riverbed Freq", skewed (40.0f, 250.0f, 1.0f, 100.0f), 110.0f, fmtHz, "Hz"));

    auto target = std::make_unique<juce::AudioProcessorParameterGroup> ("target", "Target", " | ");
    target->addChild (choice (P::target, "Target", targetNames(), (int) Target::Streaming),
                      number (P::targetCustom, "Custom Target", Range (-30.0f, -4.0f, 0.1f), -14.0f, fmtLufs, "LUFS"));

    auto output = std::make_unique<juce::AudioProcessorParameterGroup> ("output", "Output", " | ");
    output->addChild (toggle (P::dcFilter, "DC Filter", false),
                      choice (P::dither, "Dither", ditherNames(), (int) Dither::Off),
                      toggle (P::noiseShaping, "Noise Shaping", false),
                      toggle (P::bypass, "Bypass", false));

    layout.add (std::move (levee), std::move (spill), std::move (timing), std::move (riverbed), std::move (target), std::move (output));
    return layout;
}
} // namespace lv
