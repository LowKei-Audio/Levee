#pragma once
// Builds every automatable parameter, grouped by panel for hosts that show
// groups (Levee, Spillway, Timing, Riverbed, Target, Output).

#include "ParameterIDs.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace lv
{
/** Bump only when parameter semantics change (VST3/AU version hint). */
inline constexpr int kParamVersion = 1;

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

/** Choice labels shared by the layout and the GUI. */
juce::StringArray styleNames();
juce::StringArray qualityNames();
juce::StringArray targetNames();
juce::StringArray ditherNames();
juce::StringArray stereoModeNames();
} // namespace lv
