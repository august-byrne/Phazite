// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PackCard.h"
#include "ui/components/Controls.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-shell.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;

PackCard::PackCard (SoundPack& pack, const juce::String& preset)
    : presetName (preset),
      row (pack, true),
      downloadingAtOpen (pack.getState() == SoundPack::State::downloading)
{
    setTitle (pack.getRelease().name);
    setOpaque (true); // it paints the editor's background, as the modal card's content does (ModalCard.h)
    message.setText (
        words::packs::needs (presetName, pack.getRelease().name, juce::File::descriptionOfSizeInBytes (pack.getRelease().size)),
        juce::dontSendNotification);
    message.setJustificationType (juce::Justification::topLeft);
    setThemeColour (message, juce::Label::textColourId, &Palette::text);
    cancelButton.setButtonText (words::packs::cancel);
    cancelButton.onClick = [this]
    {
        if (onCancel != nullptr)
            onCancel();
    };

    for (auto* c : std::initializer_list<juce::Component*> { &message, &row, &cancelButton })
        addAndMakeVisible (c);

    // As tall as what shows: the row grows by its progress while it downloads, and the card with it (ModalCard::fitsContent).
    row.onChange = [this] { fit(); };
    pack.addChangeListener (this);
    updateCancelTip();
    fit();
}

int PackCard::getHeightNeeded() const
{
    const auto inside = ModalTint::questionWidth - 2 * ModalTint::questionPadding;
    return 2 * ModalTint::questionPadding + ModalTint::questionTextHeight + Space::m + row.getHeightFor (inside) + Space::m + controlHeight;
}

void PackCard::fit()
{
    if (const auto height = getHeightNeeded(); getWidth() != ModalTint::questionWidth || getHeight() != height)
        setSize (ModalTint::questionWidth, height);
    else
        resized();
}

void PackCard::updateCancelTip()
{
    // Closing leaves a download started elsewhere going (the Welcome window's), and stops one it started.
    cancelButton.setTooltip (downloadingAtOpen ? juce::String (words::packs::cancelLeavesTip) : juce::String (words::packs::cancelTip));
}

void PackCard::paint (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).background);
}

PackCard::~PackCard()
{
    getPack().removeChangeListener (this);

    // Closed while a download it started goes on: that stops it, as Cancel does.
    if (! downloadingAtOpen && getPack().getState() == SoundPack::State::downloading)
        getPack().cancel();
}

void PackCard::changeListenerCallback (juce::ChangeBroadcaster*)
{
    const auto& pack = getPack();

    if (pack.getState() != SoundPack::State::downloading && downloadingAtOpen)
    {
        downloadingAtOpen = false;
        updateCancelTip();
    }

    if (told || pack.getState() != SoundPack::State::installed || ! pack.isInstalled())
        return;

    told = true;

    if (onInstalled != nullptr)
        onInstalled(); // last: the window may close this
}

void PackCard::resized()
{
    auto area = getLocalBounds().reduced (ModalTint::questionPadding);
    message.setBounds (area.removeFromTop (ModalTint::questionTextHeight));
    area.removeFromTop (Space::m);
    cancelButton.setBounds (area.removeFromBottom (controlHeight).removeFromRight (ModalTint::questionButtonWidth));
    area.removeFromBottom (Space::m);
    row.setBounds (area);
}
} // namespace phazite::ui
