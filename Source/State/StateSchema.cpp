#include "StateSchema.h"

namespace lv::state
{
void migrate (juce::ValueTree& root)
{
    // Version 0 = no stamp (never shipped). Version 1 is the first schema.
    // Future upgrades go here, one step at a time:  if (v < 2) { ...; v = 2; }
    const int v = (int) root.getProperty (kStateVersion, 0);
    juce::ignoreUnused (v);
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
