#pragma once
// Levee audio processor: bridges JUCE (parameters, buses, state, presets, MIDI,
// host transport) to the JUCE-free LeveeEngine, and runs Fill.
//
// Threading: parameters reach the audio thread through APVTS atomics, bound once
// into a table of plain function pointers. MIDI-learned CC values are applied on
// the message thread so hosts record them as normal automation. The ValueTree is
// only touched on the message thread (StateGuard).
//
// Sound changes (preset, program, A/B, state load) are bracketed by a
// SoundChangeGate: the audio thread keeps the old settings until every new value
// is written, then takes them all at once (the engine glides to them).
//
// Monitoring (Match, Overflow, Downstream preview, the reference track) is
// session-only, never saved as sound and never automatable, and is switched off
// whenever the host renders offline, so it can never end up in a bounce.
//
// Fill: the message thread allocates a capture buffer; the audio thread copies the
// raw input into it (try-lock, never blocks); a worker thread then renders it
// through a private engine (lv::computeFill) and the message thread sets Push as
// one host gesture.

#include "Audition/AuditionPlayer.h"
#include "Audition/ReferencePlayer.h"
#include "DSP/Fill.h"
#include "DSP/LeveeEngine.h"
#include "Presets/PresetManager.h"
#include "State/MidiLearn.h"
#include "State/SoundChangeGate.h"
#include "State/StateGuard.h"
#include "State/StateSchema.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <thread>

class LeveeProcessor final : public juce::AudioProcessor,
                             private juce::Timer
{
public:
    LeveeProcessor();
    ~LeveeProcessor() override;

    // Audio
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    /** Host bypass drives the engine's soft bypass (no click). */
    juce::AudioProcessorParameter* getBypassParameter() const override { return bypassParam; }

    // Editor
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    // Info
    const juce::String getName() const override { return JucePlugin_Name; }
    bool   acceptsMidi() const override  { return true; }    // MIDI learn
    bool   producesMidi() const override { return false; }
    bool   isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    // Programs = factory presets, so hosts' own preset menus list them too.
    int  getNumPrograms() override;
    int  getCurrentProgram() override;
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int, const juce::String&) override {}

    // State
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState& getState() noexcept { return apvts; }
    lv::PresetManager& getPresets() noexcept               { return presets; }
    lv::MidiLearn& getMidiLearn() noexcept                 { return midiLearn; }
    lv::VisualState& getVisualState() noexcept             { return engine.getVisualState(); }
    const lv::LeveeEngine& getEngine() const noexcept      { return engine; }
    lv::AuditionPlayer& getAudition() noexcept             { return audition; }
    lv::ReferencePlayer& getReference() noexcept           { return reference; }

    /** True when running as the standalone app (enables the audition player). */
    bool isStandalone() const noexcept { return wrapperType == wrapperType_Standalone || forceAudition; }
    void enableAuditionForTests() noexcept { forceAudition = true; }

    /** Easy/Pro is a view choice, saved with the session but not automatable. */
    bool isProMode() const;
    void setProMode (bool pro);

    /** Lock Output: presets keep Target, Ceiling, True Peak, Dither and Noise Shaping. */
    bool isOutputLocked() const noexcept { return lockOutput.load(); }
    void setOutputLocked (bool locked);

    bool loadUserPreset (const juce::File& file);
    void loadFactoryPreset (int index);

    // --- A/B compare (message thread) ---
    int  getActiveSlot() const noexcept { return activeSlot.load(); }
    void selectSlot (int slot);
    void copyActiveToOtherSlot();

    // --- Target ---
    /** The current target (LUFS integrated) and its recommended ceiling. */
    float targetLufs() const;
    /** Picks a target and, unless it is Custom, its recommended ceiling (one gesture each). */
    void chooseTarget (int targetIndex);

    // --- Monitoring (session only, realtime only) ---
    void setMatch (bool on) noexcept     { match.store (on); if (on) previewPlatform.store (-1); }
    bool isMatch() const noexcept        { return match.load(); }
    void setOverflow (bool on) noexcept  { overflow.store (on); }
    bool isOverflow() const noexcept     { return overflow.load(); }
    /** -1 = off, else a Downstream platform index (overrides Match while on). */
    void setPreview (int platformIndex) noexcept { previewPlatform.store (platformIndex); if (platformIndex >= 0) match.store (false); }
    int  getPreview() const noexcept     { return previewPlatform.load(); }
    /** The monitoring gain in use (dB), for the display. */
    float getMonitorGainDb() const noexcept { return monitorGainDb.load(); }
    bool isMonitoring() const noexcept   { return match.load() || overflow.load() || previewPlatform.load() >= 0 || reference.isActive(); }
    void resetMeters() noexcept          { engine.requestMeterReset(); }

    // --- Reference track (1.2; session only, realtime only) ---
    /** Loads a reference (message thread). Returns an error message, or empty on success. */
    juce::String loadReference (const juce::File& file);
    void clearReference();
    /** REF: hear the reference instead of the master (crossfaded, level-matched). */
    void setReferenceOn (bool on) noexcept { reference.setActive (on); }
    bool isReferenceOn() const noexcept    { return reference.isActive(); }
    void setReferenceMatch (bool on);
    /** True once the master has been measured long enough to match the reference to it. */
    bool isReferenceMatched() const noexcept { return referenceMatched.load(); }

    // --- Fill ---
    enum class FillPhase { Idle, Listening, Analysing, Done, Failed };
    struct FillState
    {
        FillPhase phase = FillPhase::Idle;
        double seconds = 0.0;        // captured so far (Listening)
        int renders = 0;             // done so far (Analysing)
        lv::FillResult result;       // Done / Failed
        float targetLufs = -14.0f;
        float previousPushDb = 0.0f; // Push before the last Fill (Undo)
    };
    static constexpr double kFillSeconds = 30.0;
    /** Starts listening (or, while listening, stops and analyses what was heard). */
    void toggleFill();
    void startFill();
    void finishListening();
    void cancelFill();
    /** Puts Push back where it was before the last Fill. */
    void undoFill();
    FillState getFillState() const;

    /** Number of parameter -> engine bindings (tests check it matches every parameter). */
    int getNumBindings() const noexcept { return (int) bindings.size(); }
    /** Tests: waits for a running Fill analysis to finish (pumps nothing; call timer yourself). */
    void waitForFillWorker();
    /** Tests: runs one timer tick (MIDI learn, Fill completion, monitoring gain). */
    void tickForTests() { timerCallback(); }

private:
    void timerCallback() override;
    void updateEngineParams() noexcept;
    void updateSound() noexcept;
    void updateMonitorGain();
    void updateReferenceGain();
    void loadPendingReference();
    void pollFill();
    void captureInput (const float* left, const float* right, int n) noexcept;
    void joinWorker();

    std::vector<float> captureValues() const;
    void applyValues (const std::vector<float>& values);
    bool isSoundParameter (int index) const;
    void writeSessionState (juce::ValueTree& root) const;
    void readSessionState (const juce::ValueTree& root);
    void setParam (const char* id, float plainValue);

    juce::AudioProcessorValueTreeState apvts;
    lowkei::StateGuard stateGuard { apvts };   // host save/load off the message thread
    lowkei::SoundChangeGate soundGate;         // before presets: they hold a pointer to it
    lv::PresetManager presets;
    lv::MidiLearn midiLearn;   // after apvts: sized from the parameter list
    lv::LeveeEngine engine;
    lv::AuditionPlayer audition;
    lv::ReferencePlayer reference;
    std::atomic<bool> referenceMatched { false };
    juce::File pendingReference;               // (sessionLock) from a state load; the timer loads it
    juce::AudioBuffer<float> monoScratch; // right channel for mono layouts

    /** One parameter -> engine field mapping. Built once; read lock-free per block. */
    struct Binding
    {
        std::atomic<float>* value = nullptr;
        void (*apply) (lv::EngineParams&, float) = nullptr;
    };
    std::vector<Binding> bindings;
    uint32_t seenSoundChange = 0;   // audio thread: soundGate counter at the last take
    bool holdingSound = false;      // audio thread: waiting to take a new sound
    lv::EngineParams engineParams;
    juce::AudioProcessorParameter* bypassParam = nullptr;
    bool forceAudition = false;
    std::atomic<bool> lockOutput { false };
    double currentSampleRate = 48000.0;

    // Monitoring.
    std::atomic<bool> match { false }, overflow { false };
    std::atomic<int> previewPlatform { -1 };
    std::atomic<float> monitorGainDb { 0.0f };

    // A/B: a host may save or load on a background thread while the editor uses them, so the
    // slot vectors sit behind sessionLock and the rest is atomic.
    mutable juce::CriticalSection sessionLock;
    std::array<std::vector<float>, 2> slots;
    std::array<bool, 2> slotUsed { true, false };
    std::atomic<int> activeSlot { 0 };

    // Fill.
    juce::SpinLock captureLock;                // audio thread: try-lock only
    std::vector<float> captureL, captureR;     // (captureLock) allocated on the message thread
    bool captureActive = false;                // (captureLock)
    std::atomic<int> captured { 0 };
    std::atomic<FillPhase> fillPhase { FillPhase::Idle };
    std::atomic<int> fillRenders { 0 };
    std::atomic<bool> fillCancel { false }, workerDone { false };
    std::thread worker;
    lv::FillResult fillResult;                 // written by the worker before workerDone, read after
    lv::FillResult lastFillResult;             // message thread: the last finished Fill
    float fillTarget = -14.0f, pushBeforeFill = 0.0f;
    double captureRate = 48000.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LeveeProcessor)
};
