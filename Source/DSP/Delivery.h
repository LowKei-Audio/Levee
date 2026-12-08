#pragma once
// Delivery Check: is this master ready for where it is going?
//
// It reads the meters Levee already has (integrated loudness, max true peak, PLR, the
// Downstream turn-down) against the chosen Target's spec, and says per item whether it
// passes, what is off, and what to do about it. No JUCE: the plugin shows the report and
// the DSP tests check every rule.
//
//   Loudness    integrated vs the target. Within 1 LU passes (EBU R128: 0.5 LU). Quieter
//               than the target by more than 3 LU fails. For Streaming and Apple Music,
//               louder than the target is only a note: the services turn it down.
//   True peak   max true peak vs the target's limit (Custom: the Ceiling). +0.05 dB passes
//               (meter rounding); up to +0.5 dB is a note; more fails.
//   Dynamics    PLR (true peak minus integrated). Under 4 LU fails as over-squashed; under
//               8 LU is a note (6 LU for the Loud and Club targets, which are dense by design).
//   Streaming   the largest Downstream turn-down. More than 1 dB beyond what a master exactly
//               on the target gets is a note for the Streaming and Apple Music targets (the
//               extra loudness is thrown away); other targets only show it.
//   Monitoring  MATCH, OVERFLOW or a PREVIEW still on: a note (a realtime bounce would
//               record it).
//
// Loudness and Dynamics wait for 10 s of programme; a failing true peak shows at once.

#include "Downstream.h"
#include "EngineParams.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <string>

namespace lv
{
enum class Verdict : int { Waiting = 0, Pass, Note, Fail };

struct DeliveryInput
{
    Target target = Target::Streaming;
    float targetLufs = -14.0f;       // the target's integrated loudness (Custom: its own)
    float ceilingParamDb = -1.0f;    // the Ceiling parameter
    bool  truePeakMode = true;       // True Peak switch
    float integrated = -150.0f;      // LUFS (<= -100: nothing yet)
    float seconds = 0.0f;            // programme measured
    float maxTruePeakDb = -150.0f;   // since the last reset
    bool  monitoring = false;        // Match, Overflow or a Preview is on
};

struct DeliveryItem
{
    std::string name, value, advice;
    Verdict verdict = Verdict::Waiting;
};

struct DeliveryReport
{
    static constexpr int kMaxItems = 5;
    std::array<DeliveryItem, kMaxItems> items {};
    int count = 0;
    Verdict overall = Verdict::Waiting;
    int notes = 0, fails = 0;

    void add (DeliveryItem i) { if (count < kMaxItems) items[(size_t) count++] = std::move (i); }
};

inline constexpr float kDeliveryMinSeconds = 10.0f;

/** The true-peak limit a target asks for (Custom: whatever the Ceiling is set to). */
inline float deliveryPeakLimitDb (Target t, float ceilingParamDb) noexcept
{
    return t == Target::Custom ? ceilingParamDb : targetDef (t).ceilingDb;
}

inline DeliveryReport checkDelivery (const DeliveryInput& in)
{
    auto fmt = [] (const char* f, auto... args)
    {
        char buf[160];
        std::snprintf (buf, sizeof buf, f, args...);
        return std::string (buf);
    };
    auto worse = [] (Verdict a, Verdict b) { return (int) a > (int) b ? a : b; };

    DeliveryReport r;
    const bool streaming = in.target == Target::Streaming || in.target == Target::AppleMusic;
    const bool dense = in.target == Target::Loud || in.target == Target::Club;
    const bool enough = in.seconds >= kDeliveryMinSeconds && in.integrated > -100.0f;

    // --- Loudness ------------------------------------------------------------------------------
    {
        DeliveryItem i { "Loudness", {}, {}, Verdict::Waiting };
        if (! enough)
        {
            i.value = fmt ("%.0f of %.0f s", (double) std::max (0.0f, in.seconds), (double) kDeliveryMinSeconds);
            i.advice = "Play the song: integrated loudness needs at least 10 s.";
        }
        else
        {
            const float d = in.integrated - in.targetLufs;   // > 0: louder than the target
            const float passBand = in.target == Target::Broadcast ? 0.5f : 1.0f;
            const float noteBand = in.target == Target::Broadcast ? 1.0f : 3.0f;
            i.value = fmt ("%.1f LUFS (%+.1f LU)", (double) in.integrated, (double) d);
            if (std::abs (d) <= passBand)
            {
                i.verdict = Verdict::Pass;
                i.advice = "On target.";
            }
            else if (d > 0.0f)
            {
                i.verdict = streaming || d <= noteBand ? Verdict::Note : Verdict::Fail;
                i.advice = streaming ? fmt ("%.1f LU louder than needed: services turn it down. Lower Push about %.1f dB, or press FILL.", (double) d, (double) d)
                                     : fmt ("%.1f LU over the target. Lower Push about %.1f dB, or press FILL.", (double) d, (double) d);
            }
            else
            {
                i.verdict = -d <= noteBand ? Verdict::Note : Verdict::Fail;
                i.advice = fmt ("%.1f LU under the target. Press FILL, or raise Push about %.1f dB.", (double) -d, (double) -d);
            }
        }
        r.add (i);
    }

    // --- True peak ------------------------------------------------------------------------------
    {
        const float limit = deliveryPeakLimitDb (in.target, in.ceilingParamDb);
        DeliveryItem i { "True peak", {}, {}, Verdict::Waiting };
        if (in.maxTruePeakDb <= -100.0f)
        {
            i.value = "-";
            i.advice = fmt ("The limit is %.1f dBTP.", (double) limit);
        }
        else
        {
            const float over = in.maxTruePeakDb - limit;
            i.value = fmt ("%.2f dBTP (limit %.1f)", (double) in.maxTruePeakDb, (double) limit);
            i.verdict = over <= 0.05f ? Verdict::Pass : over <= 0.5f ? Verdict::Note : Verdict::Fail;
            if (i.verdict == Verdict::Pass)              i.advice = "Under the limit.";
            else if (! in.truePeakMode)                  i.advice = "Turn TRUE PEAK on: peaks between the samples get through without it.";
            else if (in.ceilingParamDb > limit + 0.005f) i.advice = fmt ("Set Ceiling to %.1f dBTP or lower.", (double) limit);
            else                                         i.advice = "Peaks before Levee's settings changed? Reset the meters and play it again.";
        }
        r.add (i);
    }

    // --- Dynamics (PLR) ------------------------------------------------------------------------
    {
        DeliveryItem i { "Dynamics", {}, {}, Verdict::Waiting };
        if (! enough || in.maxTruePeakDb <= -100.0f)
        {
            i.value = "-";
            i.advice = "Peak-to-loudness ratio (PLR): measured with the loudness.";
        }
        else
        {
            const float plr = in.maxTruePeakDb - in.integrated;
            const float noteBelow = dense ? 6.0f : 8.0f;
            i.value = fmt ("PLR %.1f LU", (double) plr);
            i.verdict = plr < 4.0f ? Verdict::Fail : plr < noteBelow ? Verdict::Note : Verdict::Pass;
            i.advice = i.verdict == Verdict::Pass ? std::string ("Room to breathe.")
                     : i.verdict == Verdict::Note ? std::string ("Dense. If it sounds squashed, ease Push or use Spillway for the peaks.")
                                                  : std::string ("Over-squashed: lower Push, or let Spillway take the peaks instead.");
        }
        r.add (i);
    }

    // --- Streaming turn-down ------------------------------------------------------------------
    if (in.target != Target::Broadcast && in.target != Target::Podcast)
    {
        DeliveryItem i { "Streaming", {}, {}, Verdict::Waiting };
        if (enough)
        {
            // The biggest turn-down, and the biggest one beyond what a master exactly on the
            // target would get (a -14 LUFS master is always 2 dB down on Apple Music: not a note).
            float most = 0.0f, excess = 0.0f;
            int who = 0;
            for (int p = 0; p < kNumPlatforms; ++p)
            {
                const float g = platformGainDb (p, in.integrated, in.maxTruePeakDb);
                if (g < most) { most = g; who = p; }
                excess = std::min (excess, g - std::min (0.0f, platformGainDb (p, in.targetLufs, in.maxTruePeakDb)));
            }
            i.value = most >= -0.05f ? std::string ("full level") : fmt ("%s -%.1f dB", platform (who).name, (double) -most);
            if (excess >= -1.0f)
            {
                i.verdict = Verdict::Pass;
                i.advice = most >= -0.05f ? std::string ("Every service plays it at the level you made it.")
                                          : std::string ("No more than a master on this target gets. Hear it with PREVIEW.");
            }
            else
            {
                i.verdict = streaming ? Verdict::Note : Verdict::Pass;
                i.advice = streaming ? fmt ("%.1f dB more turn-down than needed: the extra loudness is thrown away. Hear it with PREVIEW.", (double) -excess)
                                     : std::string ("Expected for this target: streaming plays it quieter. Hear it with PREVIEW.");
            }
        }
        else
        {
            i.value = "-";
            i.advice = "How much each service turns it down: measured with the loudness.";
        }
        r.add (i);
    }

    // --- Monitoring ----------------------------------------------------------------------------
    if (in.monitoring)
        r.add ({ "Monitoring", "on", "MATCH, OVERFLOW or PREVIEW is on: switch it off before a realtime bounce.", Verdict::Note });

    // --- Overall ---------------------------------------------------------------------------------
    Verdict all = Verdict::Pass;
    for (int k = 0; k < r.count; ++k)
    {
        const auto v = r.items[(size_t) k].verdict;
        if (v == Verdict::Note) ++r.notes;
        if (v == Verdict::Fail) ++r.fails;
        if (v != Verdict::Waiting) all = worse (all, v);
    }
    // Until there is enough programme, only a failure is definite.
    r.overall = ! enough && r.fails == 0 ? Verdict::Waiting : all;
    return r;
}
} // namespace lv
