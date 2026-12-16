#pragma once
// What the GUI reads from the engine, once per frame (~60 Hz), smoothed for the
// eye and kept as a short history for the River display.
//
// Peaks and gain reduction are *taken* from the engine (exchange), so nothing
// between two frames is lost; meter bars then fall back at a steady rate.

#include "DSP/VisualState.h"

#include <array>
#include <cmath>

namespace lv::ui
{
struct Telemetry
{
    static constexpr int kHistory = 480;            // 8 s at 60 frames per second
    static constexpr float kFloorDb = -60.0f;

    // Meters (dB), with fall-back.
    float inDb = kFloorDb, outDb = kFloorDb, outTpDb = kFloorDb;
    float grDb = 0.0f, spillDb = 0.0f;              // <= 0, held then released
    float riverbedDb = 0.0f;                        // 1.2: Riverbed's low-shelf cut (<= 0)

    // Loudness (from the engine, every 100 ms).
    float momentary = -150.0f, shortTerm = -150.0f, integrated = -150.0f, range = 0.0f;
    float maxTpDb = -150.0f, inIntegrated = -150.0f, inShortTerm = -150.0f, seconds = 0.0f;

    // State for drawing.
    float ceilingDb = -1.0f, pushDb = 0.0f, monitorDb = 0.0f;
    bool overflow = false, bypassed = false;
    uint32_t resets = 0;

    /** One column of the River per frame. */
    struct Column { float pushed = kFloorDb, out = kFloorDb, gr = 0.0f, spill = 0.0f, loud = -150.0f; };
    std::array<Column, kHistory> history {};
    int head = 0;                                   // index of the newest column
    float phase = 0.0f;                             // ripple animation

    const Column& column (int age) const noexcept   // 0 = newest
    {
        return history[(size_t) ((head - age + kHistory * 2) % kHistory)];
    }

    void update (VisualState& v, float dtSeconds) noexcept
    {
        constexpr auto rl = std::memory_order_relaxed;
        auto db = [] (float g) { return g > 1.0e-6f ? 20.0f * std::log10 (g) : -120.0f; };

        const float in = db (v.inPeak.exchange (0.0f, rl));
        const float pushed = db (v.pushedPeak.exchange (0.0f, rl));
        const float out = db (v.outPeak.exchange (0.0f, rl));
        const float tp = db (v.outTruePeak.exchange (0.0f, rl));
        const float gr = v.limiterDb.exchange (0.0f, rl);
        const float sp = v.spillwayDb.exchange (0.0f, rl);
        const float rb = v.riverbedDb.exchange (0.0f, rl);

        const float fall = 24.0f * dtSeconds;       // meters fall 24 dB/s
        auto meter = [fall] (float& m, float now) { m = now >= m ? now : std::max (now, m - fall); m = std::max (m, kFloorDb); };
        meter (inDb, in);
        meter (outDb, out);
        meter (outTpDb, tp);
        const float rise = 20.0f * dtSeconds;       // gain reduction releases 20 dB/s on screen
        grDb = gr <= grDb ? gr : std::min (gr, grDb + rise);
        spillDb = sp <= spillDb ? sp : std::min (sp, spillDb + rise);
        riverbedDb = rb <= riverbedDb ? rb : std::min (rb, riverbedDb + rise);

        momentary = v.momentary.load (rl);
        shortTerm = v.shortTerm.load (rl);
        integrated = v.integrated.load (rl);
        range = v.range.load (rl);
        maxTpDb = v.maxTruePeakDb.load (rl);
        inIntegrated = v.inIntegrated.load (rl);
        inShortTerm = v.inShortTerm.load (rl);
        seconds = v.measuredSeconds.load (rl);
        ceilingDb = v.ceilingDb.load (rl);
        pushDb = v.pushDb.load (rl);
        monitorDb = v.monitorGainDb.load (rl);
        overflow = v.overflow.load (rl);
        bypassed = v.bypassed.load (rl);
        resets = v.meterResets.load (rl);

        head = (head + 1) % kHistory;
        history[(size_t) head] = { std::max (kFloorDb, pushed), std::max (kFloorDb, out), gr, sp, shortTerm };
        phase += dtSeconds;
    }

    bool hasIntegrated() const noexcept { return integrated > -100.0f && seconds >= 3.0f; }
    /** Best current loudness: integrated once there is enough of it, else short-term. */
    float loudness() const noexcept { return hasIntegrated() ? integrated : shortTerm; }
};
} // namespace lv::ui
