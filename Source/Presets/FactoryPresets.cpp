// Levee factory library. Each preset lists only what differs from the defaults,
// in displayed units (%, dB, ms, LUFS; switches as 0/1; choices as their index).
// No preset moves Push: it depends on the mix in front of Levee. Pick a preset,
// play the loudest part, press Fill.
//
// Categories follow how producers reach for them: where the song is going
// (Streaming, Club), the genre (Hip-Hop & Trap, EDM, R&B & Pop, Rock & Live,
// Lo-Fi & Chill), bus work (Mix Bus & Stems) and delivery (Utility).
//
// Choice indexes:
//   style    0 Clear, 1 Punch, 2 Loud, 3 Glue, 4 Safe, 5 Smooth, 6 Edge
//
// New presets are appended at the end (hosts and sessions refer to presets by number).
// Release Link is 100% by default; it only acts where Transient Link ("link") is below 100%.
//   quality  0 2x, 1 4x, 2 8x
//   target   0 Streaming, 1 Apple Music, 2 Loud, 3 Club, 4 Broadcast, 5 Podcast, 6 Custom
//   dither   0 Off, 1 24-bit, 2 16-bit
//   stereo_mode 0 L/R, 1 M/S   (1.2)
// Riverbed (1.2) is off unless a preset sets it; riverbed_freq defaults to 110 Hz.

#include "PresetManager.h"

namespace lv
{
const std::vector<FactoryPreset>& factoryPresets()
{
    static const std::vector<FactoryPreset> presets {
        { {}, "Init", {} },

        // --- Streaming ------------------------------------------------------------------------------
        { "Streaming", "Clean Streaming", {
            { "style", 0 }, { "target", 0 }, { "ceiling", -1.0f }, { "release", 150 } } },
        { "Streaming", "Streaming Punch", {
            { "style", 1 }, { "target", 0 }, { "ceiling", -1.0f }, { "attack", 1.5f }, { "release", 120 },
            { "spillway", 25 }, { "clip_shape", 60 } } },
        { "Streaming", "Apple Music Gentle", {
            { "style", 4 }, { "target", 1 }, { "ceiling", -1.0f }, { "release", 250 } } },
        { "Streaming", "Hi-Fi Dynamic", {
            { "style", 4 }, { "target", 0 }, { "ceiling", -1.0f }, { "attack", 3.0f }, { "release", 300 } } },

        // --- Hip-Hop & Trap -------------------------------------------------------------------------
        { "Hip-Hop & Trap", "Hip-Hop Master", {
            { "style", 1 }, { "target", 2 }, { "ceiling", -0.5f }, { "release", 120 }, { "spillway", 35 },
            { "clip_shape", 60 } } },
        { "Hip-Hop & Trap", "Trap Slam", {
            { "style", 2 }, { "target", 3 }, { "ceiling", -0.3f }, { "release", 80 }, { "spillway", 55 },
            { "clip_shape", 40 }, { "quality", 2 } } },
        { "Hip-Hop & Trap", "808 Keeper", {
            { "style", 1 }, { "target", 2 }, { "ceiling", -0.5f }, { "attack", 2.5f }, { "release", 200 },
            { "spillway", 30 }, { "clip_shape", 70 }, { "link", 80 } } },
        { "Hip-Hop & Trap", "Boom Bap Warm", {
            { "style", 3 }, { "target", 0 }, { "ceiling", -1.0f }, { "release", 250 }, { "spillway", 20 },
            { "clip_shape", 80 } } },
        { "Hip-Hop & Trap", "Drill Edge", {
            { "style", 2 }, { "target", 3 }, { "ceiling", -0.3f }, { "attack", 0.8f }, { "release", 60 },
            { "spillway", 45 }, { "clip_shape", 30 }, { "quality", 2 } } },

        // --- EDM & Club -----------------------------------------------------------------------------
        { "EDM & Club", "Club Loud", {
            { "style", 2 }, { "target", 3 }, { "ceiling", -0.3f }, { "release", 90 }, { "spillway", 60 },
            { "clip_shape", 45 }, { "quality", 2 } } },
        { "EDM & Club", "House Groove", {
            { "style", 1 }, { "target", 2 }, { "ceiling", -0.5f }, { "release", 100 }, { "spillway", 35 } } },
        { "EDM & Club", "Festival Maximum", {
            { "style", 2 }, { "target", 3 }, { "ceiling", -0.1f }, { "attack", 0.6f }, { "release", 40 },
            { "spillway", 75 }, { "clip_shape", 20 }, { "quality", 2 } } },
        { "EDM & Club", "Techno Pressure", {
            { "style", 3 }, { "target", 2 }, { "ceiling", -0.5f }, { "release", 160 }, { "spillway", 40 },
            { "clip_shape", 55 } } },

        // --- R&B & Pop -------------------------------------------------------------------------------
        { "R&B & Pop", "Pop Shine", {
            { "style", 0 }, { "target", 2 }, { "ceiling", -0.5f }, { "release", 140 }, { "spillway", 25 },
            { "clip_shape", 65 } } },
        { "R&B & Pop", "R&B Smooth", {
            { "style", 3 }, { "target", 0 }, { "ceiling", -1.0f }, { "release", 300 }, { "spillway", 15 },
            { "clip_shape", 90 } } },
        { "R&B & Pop", "Vocal Forward", {
            { "style", 0 }, { "target", 0 }, { "ceiling", -1.0f }, { "release", 200 }, { "link", 70 } } },

        // --- Rock & Live -----------------------------------------------------------------------------
        { "Rock & Live", "Rock Wall", {
            { "style", 2 }, { "target", 2 }, { "ceiling", -0.5f }, { "release", 120 }, { "spillway", 40 },
            { "clip_shape", 50 } } },
        { "Rock & Live", "Acoustic Natural", {
            { "style", 4 }, { "target", 1 }, { "ceiling", -1.0f }, { "release", 400 } } },
        { "Rock & Live", "Live Room", {
            { "style", 4 }, { "target", 0 }, { "ceiling", -1.0f }, { "attack", 3.0f }, { "release", 250 } } },

        // --- Lo-Fi & Chill ---------------------------------------------------------------------------
        { "Lo-Fi & Chill", "Lo-Fi Soft", {
            { "style", 3 }, { "target", 1 }, { "ceiling", -1.0f }, { "release", 400 }, { "spillway", 20 },
            { "clip_shape", 100 } } },
        { "Lo-Fi & Chill", "Chill Bed", {
            { "style", 4 }, { "target", 1 }, { "ceiling", -1.0f }, { "release", 500 } } },

        // --- Mix Bus & Stems ---------------------------------------------------------------------------
        { "Mix Bus & Stems", "Mix Bus Catch", {
            { "style", 3 }, { "target", 6 }, { "target_custom", -18.0f }, { "ceiling", -3.0f }, { "release", 200 } } },
        { "Mix Bus & Stems", "Drum Bus Glue", {
            { "style", 3 }, { "target", 6 }, { "target_custom", -16.0f }, { "ceiling", -2.0f }, { "release", 80 },
            { "spillway", 40 }, { "clip_shape", 60 } } },
        { "Mix Bus & Stems", "Beat Bus Safety", {
            { "style", 0 }, { "ceiling", -0.5f }, { "true_peak", 0 }, { "release", 100 } } },
        { "Mix Bus & Stems", "Vocal Peak Catch", {
            { "style", 0 }, { "target", 6 }, { "target_custom", -20.0f }, { "ceiling", -3.0f }, { "attack", 0.5f },
            { "release", 50 }, { "true_peak", 0 } } },

        // --- Utility -----------------------------------------------------------------------------------
        { "Utility", "Safety Brickwall", {
            { "style", 0 }, { "ceiling", -0.3f } } },
        { "Utility", "Broadcast EBU R128", {
            { "style", 4 }, { "target", 4 }, { "ceiling", -1.0f }, { "release", 300 } } },
        { "Utility", "Podcast", {
            { "style", 4 }, { "target", 5 }, { "ceiling", -1.0f }, { "release", 250 }, { "dc_filter", 1 } } },
        { "Utility", "CD 16-bit Master", {
            { "style", 0 }, { "ceiling", -0.3f }, { "dither", 2 }, { "noise_shaping", 1 } } },
        { "Utility", "Delivery 24-bit", {
            { "style", 0 }, { "target", 0 }, { "ceiling", -1.0f }, { "dither", 1 } } },

        // --- 1.1: the Smooth and Edge styles, split stereo link -------------------------------------
        { "R&B & Pop", "Smooth Vocal Master", {
            { "style", 5 }, { "target", 0 }, { "ceiling", -1.0f }, { "release", 220 }, { "spillway", 10 },
            { "clip_shape", 85 } } },
        { "Hip-Hop & Trap", "Edge Knock", {
            { "style", 6 }, { "target", 2 }, { "ceiling", -0.5f }, { "release", 110 }, { "spillway", 30 },
            { "clip_shape", 55 }, { "quality", 2 } } },
        { "EDM & Club", "Edge Club", {
            { "style", 6 }, { "target", 3 }, { "ceiling", -0.3f }, { "release", 70 }, { "spillway", 50 },
            { "clip_shape", 40 }, { "quality", 2 } } },
        { "Rock & Live", "Wide Live Mix", {
            { "style", 0 }, { "target", 0 }, { "ceiling", -1.0f }, { "release", 220 }, { "link", 40 } } },

        // --- 1.2: Mid/Side and Riverbed -------------------------------------------------------------
        { "Streaming", "M/S Wide Master", {
            { "style", 0 }, { "target", 0 }, { "ceiling", -1.0f }, { "release", 180 }, { "stereo_mode", 1 },
            { "link", 30 } } },
        { "Streaming", "Spotify Loud Ready", {
            { "style", 1 }, { "target", 2 }, { "ceiling", -1.0f }, { "release", 110 }, { "spillway", 30 },
            { "clip_shape", 60 }, { "riverbed", 40 } } },
        { "Hip-Hop & Trap", "808 Anchor", {
            { "style", 1 }, { "target", 2 }, { "ceiling", -0.5f }, { "release", 140 }, { "spillway", 30 },
            { "clip_shape", 65 }, { "riverbed", 70 }, { "riverbed_freq", 90 } } },
        { "Hip-Hop & Trap", "Trap Sub Lock", {
            { "style", 2 }, { "target", 3 }, { "ceiling", -0.3f }, { "release", 80 }, { "spillway", 50 },
            { "clip_shape", 45 }, { "quality", 2 }, { "riverbed", 85 }, { "riverbed_freq", 70 } } },
        { "EDM & Club", "Club Mono Low", {
            { "style", 2 }, { "target", 3 }, { "ceiling", -0.3f }, { "release", 90 }, { "spillway", 55 },
            { "quality", 2 }, { "stereo_mode", 1 }, { "link", 50 }, { "riverbed", 60 }, { "riverbed_freq", 120 } } },
        { "EDM & Club", "Wide Supersaw", {
            { "style", 1 }, { "target", 2 }, { "ceiling", -0.5f }, { "release", 120 }, { "spillway", 35 },
            { "stereo_mode", 1 }, { "link", 20 }, { "release_link", 60 } } },
        { "R&B & Pop", "Centre Vocal M/S", {
            { "style", 5 }, { "target", 0 }, { "ceiling", -1.0f }, { "release", 220 }, { "stereo_mode", 1 },
            { "link", 0 }, { "release_link", 80 } } },
        { "R&B & Pop", "Pop Low-End Glue", {
            { "style", 3 }, { "target", 2 }, { "ceiling", -0.5f }, { "release", 160 }, { "spillway", 20 },
            { "clip_shape", 75 }, { "riverbed", 45 }, { "riverbed_freq", 130 } } },
        { "Rock & Live", "Wide Guitars", {
            { "style", 0 }, { "target", 2 }, { "ceiling", -0.5f }, { "release", 150 }, { "spillway", 35 },
            { "stereo_mode", 1 }, { "link", 25 } } },
        { "Lo-Fi & Chill", "Lo-Fi Warm Bottom", {
            { "style", 3 }, { "target", 1 }, { "ceiling", -1.0f }, { "release", 400 }, { "spillway", 20 },
            { "clip_shape", 100 }, { "riverbed", 50 }, { "riverbed_freq", 160 } } },
        { "Mix Bus & Stems", "Bass Bus Anchor", {
            { "style", 3 }, { "target", 6 }, { "target_custom", -16.0f }, { "ceiling", -2.0f }, { "release", 120 },
            { "riverbed", 80 }, { "riverbed_freq", 100 } } },
        { "Utility", "Mastering M/S Safe", {
            { "style", 4 }, { "target", 0 }, { "ceiling", -1.0f }, { "attack", 3.0f }, { "release", 300 },
            { "stereo_mode", 1 }, { "link", 60 } } },
    };
    return presets;
}
} // namespace lv
