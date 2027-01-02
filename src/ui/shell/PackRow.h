// SPDX-License-Identifier: AGPL-3.0-or-later
// One sound pack as the window offers it (services/SoundPack.h): its name and what it is, a button that downloads it
// (Update, where another version is installed; or, where Phazite can't download, opens its release's page in a browser;
// Cancel while it downloads or installs; Try Again once it failed), how far the download is, what became of it (where it
// went, or why it failed, with the release's page and Install from a File... beside it), and a button that installs it from
// a zip downloaded by hand. The welcome window's page of packs shows one for each pack; the card that offers the pack a
// preset needs (PackCard.h) shows one without its name and what it is, which the card's sentence says.
#pragma once

#include "services/SoundPack.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace phazite::ui
{
class PackRow : public juce::Component,
                private juce::ChangeListener
{
public:
    // Compact: no name or what it is, "Download" without the size, and no Cancel of its own while it downloads or installs
    // (the card that holds it has one).
    explicit PackRow (SoundPack&, bool compact = false);
    ~PackRow() override;

    SoundPack& getPack() const noexcept { return pack; }

    // Its height at a width, as it is now (its name and what it is wrap).
    int getHeightFor (int width) const;

    void resized() override;
    void lookAndFeelChanged() override { update(); }

    // For tests.
    juce::TextButton& getMainButton() noexcept { return mainButton; }
    juce::TextButton& getFileButton() noexcept { return fileButton; }
    juce::TextButton& getPageButton() noexcept { return pageButton; }
    juce::TextButton& getShowButton() noexcept { return showButton; }
    juce::String getStatus() const { return status.getText(); }
    juce::String getAbout() const { return about.getText(); }
    bool showsProgress() const { return progressBar.isVisible(); }
    void installFromFile (const juce::File&); // as Install from a File... does with the file chosen

    std::function<void()> onChange; // after it shows another state (its height may change)

private:
    SoundPack& pack;
    const bool compact;
    juce::Label title, about, status;
    juce::TextButton mainButton, fileButton, pageButton, showButton;
    double progress = 0.0; // what the progress bar shows; -1 while installing, which it can't measure
    juce::ProgressBar progressBar { progress };
    std::unique_ptr<juce::FileChooser> chooser;
    bool installingFromFile = false; // the last attempt was a file's, not a download

    int getAboutHeight (int width) const;
    void update();
    void mainButtonClicked(); // download, try again, cancel, or open the page
    void chooseFile();
    void changeListenerCallback (juce::ChangeBroadcaster*) override { update(); }
};
} // namespace phazite::ui
