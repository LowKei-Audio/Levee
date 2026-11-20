#include "PresetManager.h"
#include "Params/ParameterIDs.h"

#include <optional>

namespace lv
{
int PresetManager::numFactoryPresets() const { return (int) factoryPresets().size(); }

juce::String PresetManager::factoryName (int index) const
{
    const auto& all = factoryPresets();
    if (! juce::isPositiveAndBelow (index, (int) all.size())) return {};
    const auto& p = all[(size_t) index];
    return p.category.isEmpty() ? p.name : p.category + " / " + p.name;
}

int PresetManager::currentFactoryIndex() const
{
    return (int) apvts.state.getProperty (state::kFactoryIndex, 0);
}

juce::String PresetManager::currentPresetName() const
{
    return apvts.state.getProperty (state::kPresetName, "Init").toString();
}

void PresetManager::setPresetInfo (const juce::String& name, int factoryIndex)
{
    apvts.state.setProperty (state::kPresetName, name, nullptr);
    apvts.state.setProperty (state::kFactoryIndex, factoryIndex, nullptr);
}

bool PresetManager::isKept (const juce::String& id) const
{
    return id == pid::bypass || pid::isMaterialDependent (id) || (keepParameter && keepParameter (id));
}

void PresetManager::loadFactory (int index)
{
    const auto& all = factoryPresets();
    if (! juce::isPositiveAndBelow (index, (int) all.size())) return;
    const auto& preset = all[(size_t) index];

    // Defaults first, then the preset: the audio thread keeps the old settings until both
    // are written, then takes the whole new sound at once.
    std::optional<lowkei::SoundChangeGate::Scope> change;
    if (soundGate != nullptr) change.emplace (*soundGate);

    for (auto* p : apvts.processor.getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
            if (! isKept (rp->getParameterID()))
                rp->setValueNotifyingHost (rp->getDefaultValue());

    for (const auto& [id, value] : preset.values)
    {
        auto* rp = apvts.getParameter (id);
        jassert (rp != nullptr); // a factory preset references an unknown parameter ID
        if (rp != nullptr && ! isKept (id)) rp->setValueNotifyingHost (rp->convertTo0to1 (value));
    }

    setPresetInfo (factoryName (index), index);
}

juce::File PresetManager::userPresetDirectory() const
{
    if (userDirOverride != juce::File()) return userDirOverride;
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Levee Presets");
}

juce::Array<juce::File> PresetManager::userPresets() const
{
    auto files = userPresetDirectory().findChildFiles (juce::File::findFiles, false, juce::String ("*") + kExtension);
    files.sort();
    return files;
}

bool PresetManager::saveUser (const juce::String& rawName)
{
    const auto name = juce::File::createLegalFileName (rawName.trim());
    if (name.isEmpty()) return false;

    const auto dir = userPresetDirectory();
    if (! dir.createDirectory()) return false;

    setPresetInfo (name, -1);
    auto tree = apvts.copyState();
    state::stripSessionOnly (tree);   // view, Lock Output, MIDI map and A/B are not part of a preset
    const auto xml = tree.createXml();
    return xml != nullptr && xml->writeTo (dir.getChildFile (name + kExtension));
}

void PresetManager::syncParametersToState (juce::AudioProcessorValueTreeState& s)
{
    for (auto* p : s.processor.getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
        {
            const auto child = s.state.getChildWithProperty ("id", rp->getParameterID());
            if (! child.isValid() || ! child.hasProperty ("value")) continue;
            const float target = rp->convertTo0to1 ((float) child.getProperty ("value"));
            if (std::abs (rp->getValue() - target) > 1.0e-6f)
                rp->setValue (target); // APVTS already holds this value; only the parameter object lags
        }
}

bool PresetManager::loadUser (const juce::File& file)
{
    const auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType())) return false;

    auto tree = juce::ValueTree::fromXml (*xml);
    state::migrate (tree);
    state::stripSessionOnly (tree);

    // Keep session-only parts (view, Lock Output, MIDI map, A/B) from the current state.
    const auto current = apvts.copyState();
    tree.setProperty (state::kUiMode, current.getProperty (state::kUiMode), nullptr);
    tree.setProperty (state::kLockOutput, current.getProperty (state::kLockOutput, false), nullptr);
    for (const auto& id : { state::kMidiMap, state::kCompare })
        if (auto child = current.getChildWithName (id); child.isValid())
            tree.appendChild (child.createCopy(), nullptr);

    // Push, Bypass (and, with Lock Output, the destination) stay as they are now.
    for (auto* p : apvts.processor.getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
            if (isKept (rp->getParameterID()))
            {
                auto child = tree.getChildWithProperty ("id", rp->getParameterID());
                if (! child.isValid())
                {
                    child = juce::ValueTree ("PARAM");
                    child.setProperty ("id", rp->getParameterID(), nullptr);
                    tree.appendChild (child, nullptr);
                }
                child.setProperty ("value", rp->convertFrom0to1 (rp->getValue()), nullptr);
            }

    {
        std::optional<lowkei::SoundChangeGate::Scope> change;
        if (soundGate != nullptr) change.emplace (*soundGate);
        apvts.replaceState (tree);
        syncParametersToState (apvts);
    }
    setPresetInfo (file.getFileNameWithoutExtension(), -1);
    return true;
}
} // namespace lv
