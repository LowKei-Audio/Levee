#include "StateSchema.h"

namespace lv::state
{
void migrate (juce::ValueTree& root)
{
    // Version 0 = no stamp (never shipped). Version 1 is the first schema (1.0).
    // Upgrades go here, one step at a time.
    int v = (int) root.getProperty (kStateVersion, 0);
    if (v < 2)
    {
        // 1.1 split Stereo Link into Transient Link (the old parameter, same ID) and Release Link.
        // 1.0 had no linked release, so a 1.0 session or preset opens with Release Link at 0%:
        // exactly the sound it was saved with (new instances default to 100%).
        if (! root.getChildWithProperty ("id", "release_link").isValid())
        {
            juce::ValueTree param ("PARAM");
            param.setProperty ("id", "release_link", nullptr);
            param.setProperty ("value", 0.0f, nullptr);
            root.appendChild (param, nullptr);
        }
        v = 2;
    }
    root.setProperty (kStateVersion, kCurrentVersion, nullptr);
}

void stripSessionOnly (juce::ValueTree& root)
{
    root.removeProperty (kUiMode, nullptr);
    root.removeProperty (kLockOutput, nullptr);
    if (auto c = root.getChildWithName (kCompare); c.isValid()) root.removeChild (c, nullptr);
    if (auto m = root.getChildWithName (kMidiMap); m.isValid()) root.removeChild (m, nullptr);
}
} // namespace lv::state
