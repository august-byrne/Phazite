// SPDX-License-Identifier: AGPL-3.0-or-later
// The welcome window (docs/design.md, section 13): what Phazite asks when it first opens, a page at a time, all of it
// optional. Which app's shortcuts to use ("Coming from...?"), the audio output, with a test sound, Phazite Sounds, the free
// sounds that aren't part of Phazite's own download, whether Phazite may send its usage numbers (UsagePanels.h), and where to
// start: an example song or a lesson. Help > Welcome opens it again, and Help > Phazite Sounds at its third page.
#pragma once

#include "PackRow.h"
#include "UsagePanels.h"
#include "ui/components/WrappedLabel.h"

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_gui_basics/juce_gui_basics.h>

namespace phazite::ui
{
//==============================================================================
// "Coming from...?": FL Studio's keymap for FL Studio's users, Ableton Live's for Live's, Phazite's own for everyone else. A
// choice takes effect at once; Keymap, in the menu of the gear at the activity bar's foot, changes it later.
class ComingFromPage : public juce::Component
{
public:
    ComingFromPage (const juce::String& keymapName, std::function<void (const juce::String& keymapName)> chooseKeymap);

    void resized() override;
    void lookAndFeelChanged() override;

    // The choices, in order: FL Studio, Ableton Live, another app, and none. Nothing is chosen until one is clicked, unless
    // FL Studio's or Live's keymap is in use already.
    static constexpr int numChoices = 4;
    juce::ToggleButton& getChoice (int index) noexcept { return *choices[index]; }
    int getChosen() const; // -1 for none

private:
    const std::function<void (const juce::String&)> chooseKeymap;
    juce::Label title, about;
    juce::OwnedArray<juce::ToggleButton> choices;
    juce::OwnedArray<juce::Label> descriptions;
};

//==============================================================================
// The audio output: JUCE's device chooser (made when the page first shows: it scans the devices), a button that plays a
// test sound through the output chosen, and what to do when nothing is heard; and a warning while the output is
// Bluetooth (docs/design.md, section 20), as isOutputBluetooth says.
class SoundPage : public juce::Component,
                  private juce::ChangeListener
{
public:
    SoundPage (juce::AudioDeviceManager&, std::function<bool()> isOutputBluetooth);
    ~SoundPage() override;

    void resized() override;
    void visibilityChanged() override;
    void lookAndFeelChanged() override;
    void mouseUp (const juce::MouseEvent&) override; // in the device chooser too

    // For tests.
    juce::TextButton& getTestButton() noexcept { return testButton; }
    juce::Component* getDeviceChooser() noexcept { return deviceChooser.get(); }
    bool warnsOfBluetooth() const noexcept { return warning.isVisible(); }

private:
    juce::AudioDeviceManager& deviceManager;
    const std::function<bool()> isOutputBluetooth;
    juce::Label title, about, help, warning;
    juce::TextButton testButton;
    std::unique_ptr<juce::Component> deviceChooser;

    void changeListenerCallback (juce::ChangeBroadcaster*) override; // the output changed
};

//==============================================================================
// The page of sound packs (Help > Phazite Sounds opens the window at it): a row for each of the two packs Phazite pins
// itself (PackRow.h), Phazite Sounds first, each with what it is, its own download (or, where Phazite can't download, its
// page in a browser), how far that is, what became of it and its own Install from a File...; nothing downloads unless its
// button is pressed. Under them, More sound packs... opens the page of all the packs, the catalogue's too
// (onMoreSoundPacks).
class SoundPackPage : public juce::Component
{
public:
    explicit SoundPackPage (SoundPacks&);

    void resized() override;
    void lookAndFeelChanged() override;

    // For tests: each pack's row, and the first's (Phazite Sounds') buttons and what it says.
    int getNumRows() const noexcept { return rows.size(); }
    PackRow& getRow (int index) const noexcept { return *rows[index]; }
    juce::TextButton& getMainButton() noexcept { return rows[0]->getMainButton(); }
    juce::TextButton& getShowButton() noexcept { return rows[0]->getShowButton(); }
    juce::String getStatus() const { return rows[0]->getStatus(); }
    juce::TextButton& getMoreButton() noexcept { return more; }

    std::function<void()> onMoreSoundPacks;

private:
    juce::Label title, about;
    juce::OwnedArray<PackRow> rows;
    juce::TextButton more;
};

//==============================================================================
// Where to start, now that a new project is empty (the owner, 2026-11-01): the example songs, each opening as a new
// project (Help > Example Songs), and the lessons, each starting in the lesson card (Help > Lessons). A choice runs its
// command, and then the window closes.
class StartPage : public juce::Component
{
public:
    explicit StartPage (std::function<void (const juce::String& commandID)> run);

    void resized() override;
    void lookAndFeelChanged() override;

    // For tests: a choice's button, by what it says ("House Groove", "Make a Beat").
    juce::Button* findChoice (const juce::String& name) const;

private:
    const std::function<void (const juce::String&)> run;
    juce::Label title, about, examplesHeading, lessonsHeading;
    juce::OwnedArray<juce::TextButton> examples, lessons;
    juce::OwnedArray<WrappedLabel> exampleDescriptions;
};

//==============================================================================
class WelcomePanel : public juce::Component,
                     private juce::ChangeListener
{
public:
    // Its pages, in order. That about the usage numbers is there only where they are given.
    enum Page
    {
        comingFrom,
        sound,
        sounds,
        usage,
        start
    };

    // keymapName: the keymap in use. chooseKeymap: switches to another (the main window's). runCommand: runs the command of
    // an example song or a lesson, chosen on the last page (the app's registry), and then the window closes. nameCommand: a
    // command's name, as the registry has it, for the sentence that says where this window is in the menus; without it, or
    // where it names nothing, that sentence says no place.
    // isOutputBluetooth: whether the output is Bluetooth (EngineContext::getAudioOutput()); none, for an output never
    // Bluetooth. usageNumbers: none where there is no server to send them to.
    WelcomePanel (SoundPacks&, juce::AudioDeviceManager&, const juce::String& keymapName,
                  std::function<void (const juce::String& keymapName)> chooseKeymap,
                  std::function<void (const juce::String& commandID)> runCommand,
                  std::function<juce::String (const juce::String& commandID)> nameCommand, std::function<bool()> isOutputBluetooth = {},
                  UsageNumbers* usageNumbers = nullptr);
    ~WelcomePanel() override;

    void showPage (Page);
    Page getPage() const noexcept { return page; }

    // Not Now, or Done, which also closes the dialog window it is in.
    std::function<void()> onClose;

    void paint (juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override;

    // For tests.
    juce::String getIntroText() const { return intro.getText(); }
    juce::String getStepText() const { return stepLabel.getText(); }
    juce::TextButton& getCloseButton() noexcept { return closeButton; }
    juce::TextButton& getNextButton() noexcept { return nextButton; }
    juce::TextButton& getBackButton() noexcept { return backButton; }
    ComingFromPage& getComingFromPage() noexcept { return comingFromPage; }
    SoundPage& getSoundPage() noexcept { return soundPage; }
    SoundPackPage& getSoundPackPage() noexcept { return soundPackPage; }
    UsagePage* getUsagePage() noexcept { return usagePage.get(); }
    StartPage& getStartPage() noexcept { return startPage; }

private:
    SoundPack& soundPack;
    Page page = comingFrom;
    juce::Label heading, intro, stepLabel;
    ComingFromPage comingFromPage;
    SoundPage soundPage;
    SoundPackPage soundPackPage;
    std::unique_ptr<UsagePage> usagePage;
    StartPage startPage;
    std::vector<std::pair<Page, juce::Component*>> pages; // those there are
    juce::TextButton backButton, closeButton, nextButton;

    int getPageIndex() const; // among those there are
    void updateButtons();
    void close(); // calls onClose, and closes the dialog window
    void changeListenerCallback (juce::ChangeBroadcaster*) override { updateButtons(); }
};
} // namespace phazite::ui
