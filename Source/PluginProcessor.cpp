#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "DSP/Downstream.h"
#include "Params/ParameterLayout.h"

namespace
{
    // Helpers for the binding table (plain function pointers: no allocation, no captures).
    float pct (float v) noexcept { return v * 0.01f; }
    bool  on  (float v) noexcept { return v >= 0.5f; }
    int   idx (float v) noexcept { return (int) std::lround (v); }
}

LeveeProcessor::LeveeProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, lv::state::kRootType, lv::createParameterLayout()),
      presets (apvts, &soundGate),
      midiLearn (*this)
{
    using E = lv::EngineParams;
    auto bind = [this] (const juce::String& id, void (*apply) (E&, float))
    {
        auto* v = apvts.getRawParameterValue (id);
        jassert (v != nullptr); // every ID used here must exist in the layout
        bindings.push_back ({ v, apply });
    };
    namespace P = lv::pid;

    bind (P::push,         [] (E& e, float v) { e.pushDb = v; });
    bind (P::ceiling,      [] (E& e, float v) { e.ceilingDb = v; });
    bind (P::style,        [] (E& e, float v) { e.style = (lv::Style) juce::jlimit (0, lv::kNumStyles - 1, idx (v)); });
    bind (P::truePeak,     [] (E& e, float v) { e.truePeak = on (v); });
    bind (P::spillway,     [] (E& e, float v) { e.spillway = pct (v); });
    bind (P::clipShape,    [] (E& e, float v) { e.clipShape = pct (v); });
    bind (P::quality,      [] (E& e, float v) { e.quality = (lv::Quality) juce::jlimit (0, lv::kNumQualities - 1, idx (v)); });
    bind (P::attack,       [] (E& e, float v) { e.attackMs = v; });
    bind (P::release,      [] (E& e, float v) { e.releaseMs = v; });
    bind (P::autoRelease,  [] (E& e, float v) { e.autoRelease = on (v); });
    bind (P::link,         [] (E& e, float v) { e.link = pct (v); });
    bind (P::releaseLink,  [] (E& e, float v) { e.releaseLink = pct (v); });
    bind (P::stereoMode,   [] (E& e, float v) { e.stereoMode = (lv::StereoMode) juce::jlimit (0, lv::kNumStereoModes - 1, idx (v)); });
    bind (P::riverbed,     [] (E& e, float v) { e.riverbed = pct (v); });
    bind (P::riverbedFreq, [] (E& e, float v) { e.riverbedHz = v; });
    bind (P::target,       [] (E&, float) {});   // read by Fill and the display, not by the engine
    bind (P::targetCustom, [] (E&, float) {});
    bind (P::dcFilter,     [] (E& e, float v) { e.dcFilter = on (v); });
    bind (P::dither,       [] (E& e, float v) { e.dither = (lv::Dither) juce::jlimit (0, lv::kNumDithers - 1, idx (v)); });
    bind (P::noiseShaping, [] (E& e, float v) { e.noiseShaping = on (v); });
    bind (P::bypass,       [] (E& e, float v) { e.bypass = on (v); });

    // Every automatable parameter must be bound, or it would silently do nothing.
    jassert ((int) bindings.size() == getParameters().size());

    bypassParam = apvts.getParameter (P::bypass);
    presets.keepParameter = [this] (const juce::String& id) { return isOutputLocked() && lv::pid::isOutputSetting (id); };

    lv::state::migrate (apvts.state);
    apvts.state.setProperty (lv::state::kUiMode, "easy", nullptr);
    apvts.state.setProperty (lv::state::kPresetName, "Init", nullptr);

    slots[0] = slots[1] = captureValues();

    // After a host load: snap each parameter to its exact saved value (see PresetManager).
    stateGuard.onApplied = [this] { lv::PresetManager::syncParametersToState (apvts); };
    startTimerHz (30);
}

LeveeProcessor::~LeveeProcessor()
{
    stopTimer();
    fillCancel.store (true);
    joinWorker();
}

bool LeveeProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    // Stereo in/out, or mono in/out (processed as dual-mono, metered as one channel).
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::stereo() && out != juce::AudioChannelSet::mono()) return false;
    return layouts.getMainInputChannelSet() == out;
}

void LeveeProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    // A Fill in progress belongs to the old configuration.
    if (fillPhase.load() == FillPhase::Listening || fillPhase.load() == FillPhase::Analysing)
    {
        fillCancel.store (true);
        joinWorker();
        const juce::SpinLock::ScopedLockType sl (captureLock);
        captureActive = false;
        fillPhase.store (FillPhase::Idle);
    }

    currentSampleRate = sampleRate;
    monoScratch.setSize (2, juce::jmax (1, samplesPerBlock));
    updateEngineParams();
    seenSoundChange = soundGate.current();   // a change made while stopped is simply current now
    holdingSound = false;
    engine.setChannels (getMainBusNumOutputChannels() == 1 ? 1 : 2);
    engine.prepare (sampleRate);
    audition.prepare (sampleRate);
    reference.prepare (sampleRate);
    setLatencySamples (engine.getLatencySamples());
}

void LeveeProcessor::updateEngineParams() noexcept
{
    auto& p = engineParams;   // every bound field is overwritten below
    for (const auto& b : bindings)
        b.apply (p, b.value->load (std::memory_order_relaxed));

    // Monitoring never reaches an offline render (a bounce, a freeze, an export).
    const bool live = ! isNonRealtime();
    p.overflow = live && overflow.load (std::memory_order_relaxed);
    p.monitorGainDb = live ? monitorGainDb.load (std::memory_order_relaxed) : 0.0f;
    const int pv = previewPlatform.load (std::memory_order_relaxed);
    p.previewLimiter = live && pv >= 0 && lv::platform (pv).limiter;
    engine.setParams (p);
}

void LeveeProcessor::updateSound() noexcept
{
    // A sound change (preset, program, A/B, state load) was started or made since the last
    // take: keep the old settings until every new value is written, then take them all at once.
    const uint32_t change = soundGate.current();
    if (! holdingSound && change != seenSoundChange) holdingSound = true;
    if (holdingSound)
    {
        if (soundGate.busy()) return;
        seenSoundChange = soundGate.current();
        holdingSound = false;
    }
    updateEngineParams();
}

void LeveeProcessor::captureInput (const float* left, const float* right, int n) noexcept
{
    const juce::SpinLock::ScopedTryLockType sl (captureLock);
    if (! sl.isLocked() || ! captureActive) return;
    const int have = captured.load (std::memory_order_relaxed);
    const int cap = (int) captureL.size();
    const int take = juce::jmin (n, cap - have);
    if (take > 0)
    {
        std::copy (left, left + take, captureL.data() + have);
        std::copy (right, right + take, captureR.data() + have);
        captured.store (have + take, std::memory_order_release);
    }
    if (have + take >= cap) captureActive = false;   // full: the timer analyses it
}

void LeveeProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();

    for (const auto meta : midi)
    {
        const auto m = meta.getMessage();
        if (m.isController()) midiLearn.handleCc (m.getControllerNumber(), m.getControllerValue());
    }

    if (n == 0) return;

    auto mainIn = getBusBuffer (buffer, true, 0);
    auto mainOut = getBusBuffer (buffer, false, 0);
    const int channels = mainOut.getNumChannels();
    for (int c = mainIn.getNumChannels(); c < channels; ++c) mainOut.clear (c, 0, n);

    updateSound();

    lv::TransportInfo transport;
    if (auto* head = getPlayHead())
        if (const auto pos = head->getPosition())
        {
            transport.isPlaying = pos->getIsPlaying();
            transport.valid = true;
        }

    if (channels >= 2)
    {
        auto* l = mainOut.getWritePointer (0);
        auto* r = mainOut.getWritePointer (1);
        if (isStandalone() && audition.render (l, r, n)) transport = { audition.isPlaying(), true };
        captureInput (l, r, n);
        engine.process (l, r, n, transport);
        reference.process (l, r, n, ! isNonRealtime());
        return;
    }
    if (channels == 0) return;

    // Mono: process as dual-mono, return the left (both are identical). Grow scratch only if a
    // host exceeds its announced block size (rare, but some do).
    if (monoScratch.getNumSamples() < n) monoScratch.setSize (2, n, false, false, true);
    auto* l = mainOut.getWritePointer (0);
    auto* r = monoScratch.getWritePointer (0);
    std::copy (l, l + n, r);
    if (isStandalone()) audition.render (l, r, n);
    captureInput (l, r, n);
    engine.process (l, r, n, transport);
    reference.process (l, r, n, ! isNonRealtime());   // the left carries the mono output
}

void LeveeProcessor::timerCallback()
{
    midiLearn.applyPending();
    pollFill();
    updateMonitorGain();
    loadPendingReference();
    updateReferenceGain();
}

juce::AudioProcessorEditor* LeveeProcessor::createEditor()
{
    return new LeveeEditor (*this);
}

// --- Monitoring -------------------------------------------------------------------------------
void LeveeProcessor::updateMonitorGain()
{
    auto& v = engine.getVisualState();
    constexpr auto rl = std::memory_order_relaxed;
    const float outI = v.integrated.load (rl), inI = v.inIntegrated.load (rl);
    const float outS = v.shortTerm.load (rl), inS = v.inShortTerm.load (rl);
    const bool longEnough = v.measuredSeconds.load (rl) >= 3.0f;

    float gain = 0.0f;
    if (const int pv = previewPlatform.load(); pv >= 0)
    {
        // Downstream preview: what the platform would do to this song's level.
        const float loud = longEnough && outI > -100.0f ? outI : outS;
        gain = lv::platformGainDb (pv, loud, v.maxTruePeakDb.load (rl));
    }
    else if (match.load())
    {
        // Match: turn the output down by what Levee added, measured (not the Push knob).
        if (longEnough && outI > -100.0f && inI > -100.0f) gain = inI - outI;
        else if (outS > -100.0f && inS > -100.0f)           gain = inS - outS;
        else                                                gain = -apvts.getRawParameterValue (lv::pid::push)->load();
    }
    monitorGainDb.store (juce::jlimit (-30.0f, 12.0f, gain));
}

// --- Reference track ------------------------------------------------------------------------------
juce::String LeveeProcessor::loadReference (const juce::File& file)
{
    const bool wasOn = reference.isActive();
    reference.setActive (false);
    const auto error = reference.load (file);
    if (error.isEmpty())
    {
        apvts.state.setProperty (lv::state::kReference, file.getFullPathName(), nullptr);
        updateReferenceGain();
        reference.setActive (wasOn);
    }
    return error;
}

void LeveeProcessor::clearReference()
{
    reference.clear();
    apvts.state.removeProperty (lv::state::kReference, nullptr);
}

void LeveeProcessor::setReferenceMatch (bool on)
{
    reference.setMatching (on);
    apvts.state.setProperty (lv::state::kRefMatch, on, nullptr);
    updateReferenceGain();
}

void LeveeProcessor::loadPendingReference()
{
    juce::File file;
    {
        const juce::ScopedLock sl (sessionLock);
        std::swap (file, pendingReference);
    }
    if (file == juce::File()) return;
    if (file.existsAsFile()) { if (file != reference.getFile()) loadReference (file); }
    else apvts.state.setProperty (lv::state::kReference, file.getFullPathName(), nullptr);   // remembered; offered again when found
}

void LeveeProcessor::updateReferenceGain()
{
    // The reference plays at the loudness the master is heard at: its integrated output (or
    // short-term until 3 s are measured) plus any Match / Downstream gain.
    auto& v = engine.getVisualState();
    constexpr auto rl = std::memory_order_relaxed;
    const float outI = v.integrated.load (rl), outS = v.shortTerm.load (rl);
    const bool longEnough = v.measuredSeconds.load (rl) >= 3.0f;
    const float master = longEnough && outI > -100.0f ? outI : outS;
    const float ref = reference.getLufs();
    const bool canMatch = reference.isMatching() && master > -100.0f && ref > -100.0f;
    referenceMatched.store (canMatch);
    reference.setGainDb (canMatch ? juce::jlimit (-30.0f, 12.0f, master + monitorGainDb.load() - ref) : 0.0f);
}

// --- Target -------------------------------------------------------------------------------------
float LeveeProcessor::targetLufs() const
{
    const int t = juce::jlimit (0, lv::kNumTargets - 1, (int) std::lround (apvts.getRawParameterValue (lv::pid::target)->load()));
    if (t == (int) lv::Target::Custom) return apvts.getRawParameterValue (lv::pid::targetCustom)->load();
    return lv::targetDef ((lv::Target) t).lufs;
}

void LeveeProcessor::setParam (const char* id, float plainValue)
{
    if (auto* p = apvts.getParameter (id))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (plainValue));
        p->endChangeGesture();
    }
}

void LeveeProcessor::chooseTarget (int targetIndex)
{
    targetIndex = juce::jlimit (0, lv::kNumTargets - 1, targetIndex);
    setParam (lv::pid::target, (float) targetIndex);
    if (targetIndex != (int) lv::Target::Custom)
        setParam (lv::pid::ceiling, lv::targetDef ((lv::Target) targetIndex).ceilingDb);
}

// --- Fill -----------------------------------------------------------------------------------------
void LeveeProcessor::joinWorker()
{
    if (worker.joinable()) worker.join();
}

void LeveeProcessor::toggleFill()
{
    switch (fillPhase.load())
    {
        case FillPhase::Listening: finishListening(); break;
        case FillPhase::Analysing: cancelFill(); break;
        case FillPhase::Idle:
        case FillPhase::Done:
        case FillPhase::Failed: startFill(); break;
    }
}

void LeveeProcessor::startFill()
{
    if (fillPhase.load() == FillPhase::Analysing) return;
    joinWorker();
    const int cap = juce::jmax (1, (int) (kFillSeconds * currentSampleRate));
    {
        const juce::SpinLock::ScopedLockType sl (captureLock);
        if ((int) captureL.size() != cap)
        {
            captureL.assign ((size_t) cap, 0.0f);   // message thread; the audio thread is locked out
            captureR.assign ((size_t) cap, 0.0f);
        }
        captured.store (0);
        captureRate = currentSampleRate;
        captureActive = true;
    }
    fillTarget = targetLufs();
    fillPhase.store (FillPhase::Listening);
}

void LeveeProcessor::finishListening()
{
    if (fillPhase.load() != FillPhase::Listening) return;
    int count = 0;
    {
        const juce::SpinLock::ScopedLockType sl (captureLock);
        captureActive = false;
        count = captured.load (std::memory_order_acquire);
    }
    if (count < (int) (lv::FillLimits::kMinSeconds * captureRate))
    {
        lastFillResult = {};
        lastFillResult.status = lv::FillResult::Status::TooShort;
        fillPhase.store (FillPhase::Failed);
        return;
    }

    // The current sound, with no monitoring: Fill renders exactly what the output will be.
    lv::EngineParams p;
    for (const auto& b : bindings) b.apply (p, b.value->load());
    p.overflow = false;
    p.monitorGainDb = 0.0f;
    const int channels = getMainBusNumOutputChannels() == 1 ? 1 : 2;

    fillRenders.store (0);
    fillCancel.store (false);
    workerDone.store (false);
    fillPhase.store (FillPhase::Analysing);
    joinWorker();
    worker = std::thread ([this, count, p, channels, rate = captureRate, target = fillTarget]
    {
        fillResult = lv::computeFill (captureL.data(), captureR.data(), count, rate, channels, p, target, &fillRenders, &fillCancel);
        workerDone.store (true, std::memory_order_release);
    });
}

void LeveeProcessor::cancelFill()
{
    fillCancel.store (true);
    {
        const juce::SpinLock::ScopedLockType sl (captureLock);
        captureActive = false;
    }
    joinWorker();
    fillPhase.store (FillPhase::Idle);
}

void LeveeProcessor::waitForFillWorker()
{
    joinWorker();
}

void LeveeProcessor::pollFill()
{
    const auto phase = fillPhase.load();
    if (phase == FillPhase::Listening)
    {
        bool full = false;
        {
            const juce::SpinLock::ScopedLockType sl (captureLock);
            full = ! captureActive;
        }
        if (full) finishListening();
        return;
    }
    if (phase != FillPhase::Analysing || ! workerDone.load (std::memory_order_acquire)) return;

    joinWorker();
    lastFillResult = fillResult;
    using S = lv::FillResult::Status;
    if (lastFillResult.status == S::Cancelled) { fillPhase.store (FillPhase::Idle); return; }
    if (lastFillResult.status == S::Ok || lastFillResult.status == S::Unreachable)
    {
        pushBeforeFill = apvts.getRawParameterValue (lv::pid::push)->load();
        setParam (lv::pid::push, lastFillResult.pushDb);   // one gesture: undoable, automatable
        resetMeters();                                      // fresh readings at the new level
    }
    fillPhase.store (lastFillResult.status == S::Ok ? FillPhase::Done : FillPhase::Failed);
}

void LeveeProcessor::undoFill()
{
    setParam (lv::pid::push, pushBeforeFill);
}

LeveeProcessor::FillState LeveeProcessor::getFillState() const
{
    FillState s;
    s.phase = fillPhase.load();
    s.seconds = captured.load() / juce::jmax (1.0, captureRate);
    s.renders = fillRenders.load();
    s.result = lastFillResult;
    s.targetLufs = fillTarget;
    s.previousPushDb = pushBeforeFill;
    return s;
}

// --- Lock Output ------------------------------------------------------------------------------
void LeveeProcessor::setOutputLocked (bool locked)
{
    lockOutput.store (locked);
    apvts.state.setProperty (lv::state::kLockOutput, locked, nullptr);
}

// --- A/B compare --------------------------------------------------------------------------------
bool LeveeProcessor::isSoundParameter (int index) const
{
    const auto& params = getParameters();
    return juce::isPositiveAndBelow (index, params.size()) && params[index] != bypassParam;
}

std::vector<float> LeveeProcessor::captureValues() const
{
    std::vector<float> v;
    for (auto* p : getParameters()) v.push_back (p->getValue());
    return v;
}

void LeveeProcessor::applyValues (const std::vector<float>& values)
{
    const auto& params = getParameters();
    for (int i = 0; i < params.size() && i < (int) values.size(); ++i)
    {
        if (! isSoundParameter (i)) continue;   // compare never toggles bypass
        if (std::abs (params[i]->getValue() - values[(size_t) i]) > 1.0e-7f)
            params[i]->setValueNotifyingHost (values[(size_t) i]);
    }
}

void LeveeProcessor::selectSlot (int slot)
{
    slot = juce::jlimit (0, 1, slot);
    const int current = activeSlot.load();
    if (slot == current) return;
    std::vector<float> recall;
    {
        const juce::ScopedLock sl (sessionLock);
        slots[(size_t) current] = captureValues();
        if (! slotUsed[(size_t) slot])
        {
            // First visit: start from the current settings rather than Init, so nothing is lost.
            slots[(size_t) slot] = slots[(size_t) current];
            slotUsed[(size_t) slot] = true;
        }
        recall = slots[(size_t) slot];
    }
    activeSlot.store (slot);
    lowkei::SoundChangeGate::Scope change (soundGate);
    applyValues (recall);   // outside the lock: the host hears about each change
}

void LeveeProcessor::copyActiveToOtherSlot()
{
    const juce::ScopedLock sl (sessionLock);
    const int current = activeSlot.load();
    slots[(size_t) current] = captureValues();
    slots[(size_t) (1 - current)] = slots[(size_t) current];
    slotUsed = { true, true };
}

// --- Session state (MIDI map, A/B slots, Lock Output) ------------------------------------------
void LeveeProcessor::writeSessionState (juce::ValueTree& root) const
{
    root.setProperty (lv::state::kLockOutput, isOutputLocked(), nullptr);
    root.setProperty (lv::state::kRefMatch, reference.isMatching(), nullptr);
    // The reference's path is already in the tree (set on the message thread when loaded).

    auto compare = root.getOrCreateChildWithName (lv::state::kCompare, nullptr);
    compare.removeAllChildren (nullptr);
    const int active = activeSlot.load();
    compare.setProperty (lv::state::kActive, active, nullptr);

    // The active slot is the live sound (saved as parameters); store the other one if it was used.
    const int other = 1 - active;
    const juce::ScopedLock sl (sessionLock);
    if (slotUsed[(size_t) other])
    {
        juce::ValueTree slot (lv::state::kSlot);
        slot.setProperty (lv::state::kIndex, other, nullptr);
        const auto& params = getParameters();
        for (int i = 0; i < params.size() && i < (int) slots[(size_t) other].size(); ++i)
            if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*> (params[i]))
                slot.setProperty (withId->paramID, slots[(size_t) other][(size_t) i], nullptr);
        compare.appendChild (slot, nullptr);
    }
}

void LeveeProcessor::readSessionState (const juce::ValueTree& root)
{
    lockOutput.store ((bool) root.getProperty (lv::state::kLockOutput, false));
    reference.setMatching ((bool) root.getProperty (lv::state::kRefMatch, true));
    if (const auto path = root.getProperty (lv::state::kReference).toString(); juce::File::isAbsolutePath (path))
    {
        const juce::ScopedLock sl (sessionLock);
        pendingReference = juce::File (path);   // loaded on the message thread (timer)
    }

    const auto live = captureValues();
    const auto compare = root.getChildWithName (lv::state::kCompare);
    const bool hasOther = compare.isValid() && compare.getChildWithName (lv::state::kSlot).isValid();
    const int active = hasOther ? juce::jlimit (0, 1, (int) compare.getProperty (lv::state::kActive, 0)) : 0;

    std::vector<float> otherValues = live;   // parameters missing from an older save keep the live value
    if (hasOther)
    {
        const auto slot = compare.getChildWithName (lv::state::kSlot);
        const auto& params = getParameters();
        for (int i = 0; i < params.size(); ++i)
            if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*> (params[i]))
                if (slot.hasProperty (withId->paramID))
                    otherValues[(size_t) i] = juce::jlimit (0.0f, 1.0f, (float) slot.getProperty (withId->paramID));
    }

    const juce::ScopedLock sl (sessionLock);
    slots[(size_t) active] = live;
    slots[(size_t) (1 - active)] = hasOther ? otherValues : live;
    slotUsed = { true, hasOther };
    activeSlot.store (active);
}

// --- Programs ---------------------------------------------------------------------------------
int LeveeProcessor::getNumPrograms()                      { return presets.numFactoryPresets(); }
int LeveeProcessor::getCurrentProgram()                   { return juce::jmax (0, presets.currentFactoryIndex()); }
const juce::String LeveeProcessor::getProgramName (int i) { return presets.factoryName (i); }

void LeveeProcessor::setCurrentProgram (int index)
{
    loadFactoryPreset (index);
}

void LeveeProcessor::loadFactoryPreset (int index)
{
    {
        lowkei::SoundChangeGate::Scope change (soundGate);
        presets.loadFactory (index);
    }
    updateHostDisplay (ChangeDetails().withProgramChanged (true));
}

bool LeveeProcessor::loadUserPreset (const juce::File& file)
{
    {
        lowkei::SoundChangeGate::Scope change (soundGate);
        if (! presets.loadUser (file)) return false;
    }
    updateHostDisplay (ChangeDetails().withProgramChanged (true));
    return true;
}

// --- View mode --------------------------------------------------------------------------------
bool LeveeProcessor::isProMode() const { return apvts.state.getProperty (lv::state::kUiMode).toString() == "pro"; }
void LeveeProcessor::setProMode (bool pro) { apvts.state.setProperty (lv::state::kUiMode, pro ? "pro" : "easy", nullptr); }

// --- State ------------------------------------------------------------------------------------
void LeveeProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    // Every parameter is saved exactly: hosts and validators require state to round-trip
    // bit-for-bit (undo, session compare). Monitoring is never part of a state.
    auto tree = stateGuard.getState();   // safe on any thread (see StateGuard.h)
    midiLearn.writeState (tree);
    writeSessionState (tree);
    if (auto xml = tree.createXml())
        copyXmlToBinary (*xml, destData);
}

void LeveeProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (stateGuard.stateType()))
        {
            auto tree = juce::ValueTree::fromXml (*xml);
            lv::state::migrate (tree);
            // Parameters at once; apvts.state itself on the message thread (onApplied).
            // Some hosts (Serato's own preset browser among them) load sounds this way while
            // playing, so it is a sound change like any preset.
            {
                lowkei::SoundChangeGate::Scope change (soundGate);
                stateGuard.setState (tree);
            }
            // Session data from the incoming tree, never the live one: both are thread-safe.
            midiLearn.readState (tree);
            readSessionState (tree);
            updateHostDisplay (ChangeDetails().withProgramChanged (true));
        }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new LeveeProcessor();
}
