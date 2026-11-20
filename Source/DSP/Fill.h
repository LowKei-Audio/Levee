#pragma once
// Fill: finds the Push that puts a captured passage on a loudness target.
//
// It renders the captured audio through a private LeveeEngine with the current
// settings (the real limiter, not a model of it) and searches Push with a
// safeguarded secant method: output loudness rises monotonically with Push, more
// slowly the harder the limiter works. Each render is the whole capture, so the
// result is exactly what the plugin will do with that passage.
//
// Runs on a worker thread. Allocates (an engine and scratch buffers) and may take
// a few seconds for a long capture; never call it from the audio thread.

#include "EngineParams.h"

#include <atomic>
#include <cstdint>

namespace lv
{
struct FillResult
{
    enum class Status { Ok, TooShort, TooQuiet, Unreachable, Cancelled };
    Status status = Status::Cancelled;
    float pushDb = 0.0f;            // the Push to set
    double outputLufs = -150.0;     // integrated loudness of the capture after Levee at that Push
    double inputLufs = -150.0;      // integrated loudness of the capture as it came in
    double averageGrDb = 0.0;       // average gain reduction (limiter) over the loud parts
    double maxGrDb = 0.0;           // deepest gain reduction
    int renders = 0;
};

struct FillLimits
{
    static constexpr float kMinPushDb = -12.0f, kMaxPushDb = 24.0f;
    static constexpr double kToleranceLu = 0.1;
    static constexpr int kMaxRenders = 8;
    static constexpr double kMinSeconds = 3.0;
    static constexpr double kMinInputLufs = -50.0;
};

/** `progress` (optional) receives the number of renders done; `cancel` (optional) stops early. */
FillResult computeFill (const float* left, const float* right, int numSamples, double sampleRate, int channels,
                        EngineParams params, double targetLufs,
                        std::atomic<int>* progress = nullptr, const std::atomic<bool>* cancel = nullptr);
} // namespace lv
