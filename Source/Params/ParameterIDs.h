#pragma once
// Stable parameter IDs. Hosts save automation and sessions against these
// strings, so they are permanent once released: rename the display name, never
// the ID. New parameters get new IDs; old ones are never reused.

#include <juce_core/juce_core.h>

namespace lv::pid
{
// --- Levee (the limiter) ----------------------------------------------------------------------
inline constexpr const char* push         = "push";           // gain into the limiter (dB)
inline constexpr const char* ceiling      = "ceiling";        // output ceiling (dBTP / dBFS)
inline constexpr const char* style        = "style";
inline constexpr const char* truePeak     = "true_peak";

// --- Spillway (clipper) -----------------------------------------------------------------------
inline constexpr const char* spillway     = "spillway";       // %
inline constexpr const char* clipShape    = "clip_shape";     // % (hard .. soft)
inline constexpr const char* quality      = "quality";        // 2x / 4x / 8x

// --- Timing -----------------------------------------------------------------------------------
inline constexpr const char* attack       = "attack";         // ms (lookahead window)
inline constexpr const char* release      = "release";        // ms
inline constexpr const char* autoRelease  = "auto_release";
inline constexpr const char* link         = "link";           // % Transient Link (named "Stereo Link" in 1.0)
inline constexpr const char* releaseLink  = "release_link";   // % (1.1)
inline constexpr const char* stereoMode   = "stereo_mode";    // L/R | M/S (1.2)

// --- Riverbed (1.2: low-end anchor) -----------------------------------------------------------
inline constexpr const char* riverbed     = "riverbed";       // %
inline constexpr const char* riverbedFreq = "riverbed_freq";  // Hz

// --- Target -----------------------------------------------------------------------------------
inline constexpr const char* target       = "target";
inline constexpr const char* targetCustom = "target_custom";  // LUFS

// --- Output -----------------------------------------------------------------------------------
inline constexpr const char* dcFilter     = "dc_filter";
inline constexpr const char* dither       = "dither";
inline constexpr const char* noiseShaping = "noise_shaping";
inline constexpr const char* bypass       = "bypass";

/** Push depends on the mix in front of Levee, not on the sound: presets and A/B never move it
    (pick a preset, then press Fill). */
inline bool isMaterialDependent (const juce::String& id) { return id == push; }

/** The destination settings Lock Output keeps while presets and A/B change everything else. */
inline bool isOutputSetting (const juce::String& id)
{
    return id == ceiling || id == truePeak || id == dither || id == noiseShaping || id == target || id == targetCustom;
}
} // namespace lv::pid
