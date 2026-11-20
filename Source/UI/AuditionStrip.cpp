#include "AuditionStrip.h"

namespace lv::ui
{
AuditionStrip::AuditionStrip (AuditionPlayer& p) : player (p)
{
    for (auto* b : { &loadButton, &playButton, &loopButton }) addAndMakeVisible (b);
    loadButton.setTooltip ("Open a loop to audition (WAV, AIFF, FLAC, OGG, MP3). You can also drop a file on the window.");
    playButton.setTooltip ("Play or stop the audition loop");
    loopButton.setTooltip ("Loop the audition file");
    playButton.setColour (juce::TextButton::buttonOnColourId, pal().teal);
    loopButton.setColour (juce::TextButton::buttonOnColourId, pal().cyan);

    loadButton.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Open an audio file to audition", juce::File(), AuditionPlayer::wildcard());
        juce::Component::SafePointer<AuditionStrip> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [safe] (const juce::FileChooser& fc)
        {
            if (safe != nullptr && fc.getResult() != juce::File()) safe->loadFile (fc.getResult());
        });
    };
    playButton.onClick = [this] { player.setPlaying (! player.isPlaying()); if (! player.hasClip()) loadButton.triggerClick(); refresh(); };
    loopButton.onClick = [this] { player.setLooping (! player.isLooping()); refresh(); };
    setTitle ("Audition player");
    refresh();
}

void AuditionStrip::loadFile (const juce::File& file)
{
    message = player.load (file);
    if (message.isEmpty() && player.wasTruncated()) message = "Long file: the first 4 minutes are loaded.";
    refresh();
}

void AuditionStrip::refresh()
{
    playButton.setButtonText (player.isPlaying() ? "STOP" : "PLAY");
    playButton.setToggleState (player.isPlaying(), juce::dontSendNotification);
    loopButton.setToggleState (player.isLooping(), juce::dontSendNotification);
    repaint (info.toNearestInt().expanded (2));
}

void AuditionStrip::resized()
{
    auto r = getLocalBounds();
    loadButton.setBounds (r.removeFromLeft (52));
    r.removeFromLeft (4);
    playButton.setBounds (r.removeFromLeft (52));
    r.removeFromLeft (4);
    loopButton.setBounds (r.removeFromLeft (50));
    r.removeFromLeft (8);
    info = r.toFloat();
}

void AuditionStrip::paint (juce::Graphics& g)
{
    const auto& p = pal();
    Theme::get().drawScreen (g, info);
    const auto inner = info.reduced (3.0f);
    if (player.hasClip())
    {
        g.setColour (p.teal.withAlpha (0.35f));
        g.fillRoundedRectangle (inner.withWidth (inner.getWidth() * juce::jlimit (0.0f, 1.0f, player.getProgress())), 3.0f);
    }
    g.setColour (juce::Colour (0xfff0edff));   // inside the dark display
    g.setFont (Theme::labelFont (10.5f));
    const auto text = message.isNotEmpty() ? message
                    : player.hasClip() ? player.getClipName()
                    : juce::String ("Drop a loop here to audition");
    g.drawFittedText (text, inner.reduced (6.0f, 0.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
}
} // namespace lv::ui
