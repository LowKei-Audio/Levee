#pragma once
// Engine -> GUI telemetry. The audio thread writes, the GUI reads at ~60 Hz.
// Everything is a relaxed atomic: no locks, no data races; a frame may mix
// values from two adjacent blocks, which is invisible on screen.
//
// Peaks and gain reductions are "taken" by the GUI (exchange), so every peak
// between two frames is shown even when the GUI runs slower than the audio.

#include <atomic>
#include <cstdint>

namespace lv
{
struct VisualState
{
    // Levels (linear), max-held until the GUI takes them.
    std::atomic<float> inPeak { 0.0f };        // raw input
    std::atomic<float> pushedPeak { 0.0f };    // after Push: the water arriving at the levee
    std::atomic<float> outPeak { 0.0f };       // output sample peak
    std::atomic<float> outTruePeak { 0.0f };   // output true peak (meter)

    // Gain reduction (dB, <= 0), deepest since the GUI last took it.
    std::atomic<float> limiterDb { 0.0f };
    std::atomic<float> spillwayDb { 0.0f };
    std::atomic<float> riverbedDb { 0.0f };    // 1.2: Riverbed's low-shelf cut

    // Loudness (LUFS / LU), published every 100 ms.
    std::atomic<float> momentary { -150.0f }, shortTerm { -150.0f }, integrated { -150.0f };
    std::atomic<float> range { 0.0f };
    std::atomic<float> maxTruePeakDb { -150.0f };            // since the last reset
    std::atomic<float> inShortTerm { -150.0f }, inIntegrated { -150.0f };
    std::atomic<float> measuredSeconds { 0.0f };
    std::atomic<uint32_t> meterResets { 0 };                  // counts resets (GUI clears its history)

    // State, for drawing.
    std::atomic<float> ceilingDb { -1.0f };
    std::atomic<float> pushDb { 0.0f };
    std::atomic<float> monitorGainDb { 0.0f };
    std::atomic<bool>  overflow { false };
    std::atomic<bool>  bypassed { false };
    std::atomic<uint32_t> clampCount { 0 };   // safety-clamp hits (should stay 0; tests read it)
};
} // namespace lv
