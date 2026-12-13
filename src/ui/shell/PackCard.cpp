// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PackCard.h"
#include "ui/components/Controls.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-shell.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;
namespace buttons = ::phazite::text::ui::components::buttons;

namespace
{
    bool isBusy (const SoundPack& pack)
    {
        const auto state = pack.getState();
        return state == SoundPack::State::downloading || state == SoundPack::State::installing;
    }
} // namespace

PackCard::PackCard (SoundPack& pack, const juce::String& preset, int own)
    : presetName (preset),
      row (pack, true),
      ownWork (own),
      shownAt (pack.getWorkNumber())
{
    setTitle (pack.getRelease().name);
    setOpaque (true); // it paints the editor's background, as the modal card's content does (ModalCard.h)
    message.setText (
        words::packs::needs (presetName, pack.getRelease().name, juce::File::descriptionOfSizeInBytes (pack.getRelease().size)),
        juce::dontSendNotification);
    message.setJustificationType (juce::Justification::topLeft);
    setThemeColour (message, juce::Label::textColourId, &Palette::text);
    setButtonIntent (cancelButton, ButtonIntent::act);
    cancelButton.setButtonText (buttons::cancel);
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
    // Cancel leaves a download started elsewhere going (the Welcome window's), and stops one it started.
    const auto leaves = isBusy (getPack()) && ! ownsWork();
    cancelButton.setTooltip (leaves ? juce::String (words::packs::cancelLeavesTip) : juce::String (words::packs::cancelTip));
}

void PackCard::paint (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).background);
}

PackCard::~PackCard()
{
    getPack().removeChangeListener (this);
}

bool PackCard::ownsWork() const
{
    const auto& pack = getPack();
    const auto number = pack.getWorkNumber();
    return isBusy (pack) && (number == ownWork || number > shownAt);
}

int PackCard::getOwnWork() const
{
    const auto number = getPack().getWorkNumber();
    return number > shownAt ? number : ownWork;
}

void PackCard::stopOwnWork()
{
    if (ownsWork())
        getPack().cancel();
}

void PackCard::changeListenerCallback (juce::ChangeBroadcaster*)
{
    const auto& pack = getPack();

    updateCancelTip(); // the work going on may have ended, or another begun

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
