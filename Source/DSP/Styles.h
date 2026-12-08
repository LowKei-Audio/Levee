#pragma once
// Limiting styles. A style shapes how the levee holds the water, never how high
// it is: the ceiling is always respected.
//
//   attackScale    multiplies the Attack (lookahead window)
//   fastScale      auto release, fast stage = Release x fastScale (recovery from single hits)
//   slowScale      auto release, slow stage = Release x slowScale (sustained limiting)
//   slowAttackMs   how quickly the slow stage follows dense passages
//   kneeDb         soft knee below the ceiling (Glue, Smooth: gentle compression into the limit)
//
// Smooth and Edge arrived in 1.1 and are appended (sessions store the index).

#include "EngineParams.h"

namespace lv
{
struct StyleDef
{
    const char* name;
    float attackScale, fastScale, slowScale, slowAttackMs, kneeDb;
    const char* blurb;
};

inline const StyleDef& styleDef (Style s) noexcept
{
    static const StyleDef defs[kNumStyles] {
        { "Clear", 1.00f, 0.25f, 2.5f, 250.0f, 0.0f, "Clean and transparent: the all-round default." },
        { "Punch", 0.40f, 0.15f, 1.5f, 300.0f, 0.0f, "Short attack, quick recovery: drums and 808s keep their hit." },
        { "Loud",  0.50f, 0.10f, 1.2f, 350.0f, 0.0f, "Fast and dense for maximum level. Pair it with Spillway." },
        { "Glue",  1.00f, 0.40f, 3.0f, 150.0f, 4.0f, "A soft knee under the levee: denser, glued, bus-friendly." },
        { "Safe",  1.60f, 0.50f, 4.0f, 200.0f, 0.0f, "Long and gentle: the least distortion, the least loud." },
        { "Smooth", 1.30f, 0.60f, 3.5f, 400.0f, 2.0f, "A light knee and an easy recovery: vocals and acoustic pop." },
        { "Edge",  0.25f, 0.20f, 2.0f, 150.0f, 0.0f, "The shortest attack: transients stay sharp and forward." },
    };
    const int i = (int) s;
    return defs[i < 0 ? 0 : i >= kNumStyles ? kNumStyles - 1 : i];
}

/** Attack window limits after the style scale (ms). */
inline constexpr float kMinWindowMs = 0.2f;
inline constexpr float kMaxWindowMs = 5.0f;
} // namespace lv
