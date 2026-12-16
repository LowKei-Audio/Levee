#pragma once
// Downstream: what streaming services do to a song's level on playback.
//
// Each service measures a song's loudness and plays it at its own reference level:
// louder songs are turned down. Spotify (Normal setting) also turns quieter songs up,
// but only until the true peak would pass -1 dBTP; the others shown here only turn
// down. Spotify's Loud setting (1.2) aims at -11 LUFS and turns quiet songs up
// regardless of peaks, catching them with a playback limiter (engages at -1 dB, 5 ms
// attack, 100 ms decay): the preview runs the same limiter (LeveeEngine). Reference levels are the published November 2026 figures; services can and
// do change them, and listeners can switch normalisation off, so the UI calls these
// figures approximate.

namespace lv
{
struct Platform
{
    const char* name;
    float referenceLufs;
    bool turnsUp;           // turns quiet songs up (limited by true-peak headroom, unless `limiter`)
    bool limiter = false;   // turns up freely and limits playback instead (Spotify Loud)
};

inline constexpr int kNumPlatforms = 7;

inline const Platform& platform (int i) noexcept
{
    static const Platform list[kNumPlatforms] {
        { "Spotify",      -14.0f, true  },
        { "Apple Music",  -16.0f, false },
        { "YouTube",      -14.0f, false },
        { "TIDAL",        -14.0f, false },
        { "Amazon Music", -14.0f, false },
        { "Deezer",       -15.0f, false },
        { "Spotify Loud", -11.0f, true, true },   // 1.2 (appended: platform indices are stable)
    };
    return list[i < 0 ? 0 : i >= kNumPlatforms ? kNumPlatforms - 1 : i];
}

/** Gain (dB) the platform applies to a song of this loudness: < 0 turned down, > 0 up. */
inline float platformGainDb (int i, float integratedLufs, float maxTruePeakDb) noexcept
{
    if (integratedLufs <= -100.0f) return 0.0f;   // nothing measured yet
    const auto& p = platform (i);
    float gain = p.referenceLufs - integratedLufs;
    if (gain > 0.0f)
    {
        if (! p.turnsUp) return 0.0f;
        if (p.limiter) return gain;                     // its playback limiter catches the peaks
        const float headroom = -1.0f - maxTruePeakDb;   // up only as far as -1 dBTP
        gain = headroom > 0.0f ? (gain < headroom ? gain : headroom) : 0.0f;
    }
    return gain;
}
} // namespace lv
