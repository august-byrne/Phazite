// SPDX-License-Identifier: AGPL-3.0-or-later
// The card that offers the sound pack a preset needs (ui/input/PresetPick.h), as a preset whose pack isn't here is picked:
// "Grand Piano needs the Phazite Grand Piano pack (73.3 MB).", the pack's row without its name (PackRow.h: Download, then
// its progress, or why it failed with the release's page and Install from a File...), and Cancel, which stops a download it
// started (one started elsewhere goes on) and closes the card, as the card's own Close and Escape do; in a card as big as
// that (ModalCard::fitsContent), which grows as the download shows its progress. Once the pack is installed, onInstalled
// is told (the window then closes the card and puts the preset where it was asked).
#pragma once

#include "PackRow.h"

namespace phazite::ui
{
class PackCard : public juce::Component,
                 private juce::ChangeListener
{
public:
    PackCard (SoundPack&, const juce::String& presetName);
    ~PackCard() override;

    std::function<void()> onInstalled; // once, as the pack is installed
    std::function<void()> onCancel;    // Cancel: the window closes the card

    const juce::String& getPresetName() const noexcept { return presetName; }
    SoundPack& getPack() const noexcept { return row.getPack(); }

    void paint (juce::Graphics&) override;
    void resized() override;

    // For tests.
    juce::String getMessage() const { return message.getText(); }
    PackRow& getRow() noexcept { return row; }
    juce::TextButton& getCancelButton() noexcept { return cancelButton; }

private:
    const juce::String presetName;
    juce::Label message;
    PackRow row;
    juce::TextButton cancelButton;
    bool told = false;
    bool downloadingAtOpen = false; // a download started elsewhere, which closing this leaves going

    int getHeightNeeded() const;
    void fit();             // its size to what shows (ModalCard::fitsContent follows it)
    void updateCancelTip(); // what Cancel does to the download, as it is now
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
};
} // namespace phazite::ui
