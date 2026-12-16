#pragma once
// Non-parameter state stored in the APVTS tree, saved with sessions:
//
//   <Levee stateVersion="1" uiMode="pro" lockOutput="0" presetName=... factoryIndex=...>
//     <PARAM id=... value=.../>                      (APVTS parameters)
//     <MidiMap><Map cc="21" param="push"/></MidiMap>
//     <Compare active="0"><Slot index="1"><PARAM .../></Slot></Compare>
//   </Levee>
//
// The monitoring tools (Match, Overflow, Downstream preview, the REF switch) are never
// saved: a session always opens hearing the real output. The reference track's file is
// remembered with the session (so it is there to compare against) but never in a preset.
//
// Everything is keyed by stable strings (parameter IDs), so later versions can
// add parameters without breaking old sessions. Readers are tolerant: unknown
// or missing entries fall back to defaults.

#include <juce_data_structures/juce_data_structures.h>

namespace lv::state
{
// 1: Levee 1.0.   2: Levee 1.1 (Release Link).   3: Levee 1.2 (Stereo, Riverbed, reference track).
inline constexpr int kCurrentVersion = 3;

inline const juce::Identifier kRootType     ("Levee");
inline const juce::Identifier kStateVersion ("stateVersion");
inline const juce::Identifier kUiMode       ("uiMode");        // "easy" | "pro": a view choice, not part of a sound
inline const juce::Identifier kLockOutput   ("lockOutput");    // presets keep the destination settings: a session choice
inline const juce::Identifier kPresetName   ("presetName");
inline const juce::Identifier kFactoryIndex ("factoryIndex");
inline const juce::Identifier kReference    ("reference");     // 1.2: the reference track's file (session only)
inline const juce::Identifier kRefMatch     ("referenceMatch"); // 1.2: reference level match on/off (session only)

inline const juce::Identifier kMidiMap      ("MidiMap");
inline const juce::Identifier kMap          ("Map");
inline const juce::Identifier kCc           ("cc");
inline const juce::Identifier kParam        ("param");

inline const juce::Identifier kCompare      ("Compare");
inline const juce::Identifier kActive       ("active");
inline const juce::Identifier kSlot         ("Slot");
inline const juce::Identifier kIndex        ("index");


/** Upgrades a tree saved by an older version in place and stamps the current version. */
void migrate (juce::ValueTree& root);

/** Children that describe the session rather than the sound (presets strip them). */
void stripSessionOnly (juce::ValueTree& root);
} // namespace lv::state
