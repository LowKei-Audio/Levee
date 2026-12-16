#pragma once
// Everything the Levee engine needs to know, in plain units. The processor fills
// it from the parameters once per block; the engine smooths what it must.

#include <cstdint>

namespace lv
{
/** Limiting styles: release law, attack window and knee (never the ceiling).
    New styles are only ever appended: saved sessions store the index. */
enum class Style : int { Clear = 0, Punch, Loud, Glue, Safe, Smooth, Edge };
inline constexpr int kNumStyles = 7;

/** Spillway clipper oversampling. */
enum class Quality : int { X2 = 0, X4, X8 };
inline constexpr int kNumQualities = 3;
inline constexpr int qualityFactor (Quality q) noexcept { return q == Quality::X2 ? 2 : q == Quality::X4 ? 4 : 8; }

enum class Dither : int { Off = 0, Bits24, Bits16 };

/** How the levee sees the stereo signal (1.2). LR: left and right. MS: mid and side, taking
    reduction from the side first so a wide hit does not duck the centre. */
inline constexpr int kNumDithers = 3;

/** Loudness targets (LUFS integrated / recommended ceiling dBTP). */
/** 1.2: the levee's channels. MS limits mid and side (sides give way first, the centre stays). */
enum class StereoMode : int { LR = 0, MS };
inline constexpr int kNumStereoModes = 2;

enum class Target : int { Streaming = 0, AppleMusic, Loud, Club, Broadcast, Podcast, Custom };
inline constexpr int kNumTargets = 7;

struct TargetDef
{
    const char* name;
    const char* shortName;
    float lufs;          // integrated loudness target
    float ceilingDb;     // recommended true-peak ceiling
    const char* blurb;
};

inline const TargetDef& targetDef (Target t) noexcept
{
    static const TargetDef defs[kNumTargets] {
        { "Streaming",   "STREAM",  -14.0f, -1.0f, "Spotify, YouTube, TIDAL, Amazon: -14 LUFS, -1 dBTP" },
        { "Apple Music", "APPLE",   -16.0f, -1.0f, "Apple Music (Sound Check): -16 LUFS, -1 dBTP" },
        { "Loud",        "LOUD",     -9.0f, -0.5f, "A loud modern master: -9 LUFS, -0.5 dBTP" },
        { "Club",        "CLUB",     -7.0f, -0.3f, "Club and DJ files: -7 LUFS, -0.3 dBTP" },
        { "Broadcast",   "EBU R128",-23.0f, -1.0f, "TV and radio (EBU R128): -23 LUFS, -1 dBTP" },
        { "Podcast",     "PODCAST", -16.0f, -1.0f, "Podcasts and spoken word: -16 LUFS, -1 dBTP" },
        { "Custom",      "CUSTOM",  -14.0f, -1.0f, "Your own target (set it in Pro)" },
    };
    const int i = (int) t;
    return defs[i < 0 ? 0 : i >= kNumTargets ? kNumTargets - 1 : i];
}

struct EngineParams
{
    // Levee (the limiter).
    float pushDb = 0.0f;           // gain into the limiter
    float ceilingDb = -1.0f;       // output ceiling (dBTP with True Peak on, dBFS sample peak otherwise)
    Style style = Style::Clear;
    bool  truePeak = true;

    // Spillway (clipper before the limiter).
    float spillway = 0.0f;         // 0..1: how much of the peaks the clipper takes (0 = off)
    float clipShape = 0.5f;        // 0 hard .. 1 soft
    Quality quality = Quality::X4;

    // Timing.
    float attackMs = 2.0f;         // lookahead window (scaled by the style)
    float releaseMs = 150.0f;
    bool  autoRelease = true;
    float link = 1.0f;             // transient link 0..1: how much each channel's peaks pull the other down
    float releaseLink = 0.0f;      // release link 0..1: how much the channels recover together
    StereoMode stereoMode = StereoMode::LR;   // 1.2: in M/S, Transient Link 0% = side first, 100% = linked

    // Riverbed (1.2): slow low-end limiting before the Spillway and the levee.
    float riverbed = 0.0f;         // 0..1 (0 = off, bit-exact)
    float riverbedHz = 110.0f;     // 40..250 Hz

    // Output.
    bool   dcFilter = false;
    Dither dither = Dither::Off;
    bool   noiseShaping = false;
    bool   bypass = false;

    // Monitoring (realtime only; the processor switches these off in offline renders).
    bool  overflow = false;        // hear only what the clipper and the limiter removed
    float monitorGainDb = 0.0f;    // Match / Downstream preview gain, after the ceiling
    bool  previewLimiter = false;  // 1.2: Spotify Loud preview: Spotify's playback limiter after the preview gain
};

/** Host transport, read once per block. */
struct TransportInfo
{
    bool isPlaying = false;
    bool valid = false;            // false when the host gives no transport (meters never auto-reset)
};
} // namespace lv
