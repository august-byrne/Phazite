// SPDX-License-Identifier: AGPL-3.0-or-later
// What Check Mix found (docs/design/mixer.md, "Check Mix"), in the left panel: Check Mix and the loudness the mix is held
// against, the mix's own figures, and a row for each likely problem: what it is, its tracks and bars, one line on why it
// might matter, and Show Me and Dismiss. In the left panel, since it is read beside the song it speaks of: Show Me goes to
// the place in the playlist and the list stays, which a dialog's wouldn't. It says so where a check found nothing, where the
// song has changed since, and how many problems were dismissed, with a button that brings them back.
//
// By the player's functions (player/mixer/MixCheckModel.h). While it can't be seen it reads nothing and its timer rests; in
// sight, the timer asks twice a second whether the song still sounds as it was checked, as a fader turned tells no one.
#pragma once

#include "model/project/ProjectContext.h"
#include "player/mixer/MixCheckModel.h"
#include "services/Settings.h"
#include "ui/components/SightWatcher.h"
#include "ui/components/ViewTitle.h"
#include "ui/input/CommandBridge.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace phazite::ui
{
class MixCheckView : public juce::Component,
                     private ProjectContext::Listener,
                     private juce::AsyncUpdater,
                     private juce::Timer
{
public:
    MixCheckView (CommandBridge&, ProjectContext&, Settings&);
    ~MixCheckView() override;

    // A check began, whoever started it: the window shows this view, where the results will be.
    std::function<void()> onCheckStarted;

    // Show Me went to a problem: the window shows the playlist there.
    std::function<void()> onShown;

    void refreshTooltips(); // with the commands' keys, after the keymap changed
    void refreshNow();      // what the player holds now, read at once

    // For tests: the rows shown, in order, each with its words, and the controls.
    int getNumRows() const noexcept { return (int) rows.size(); }
    juce::String getRowText (int row) const; // the problem, where it is and why, a line each
    juce::Button& getShowButton (int row) const;
    juce::Button& getDismissButton (int row) const;
    juce::Button& getCheckButton() noexcept { return checkButton; }
    juce::Button& getBringBackButton() noexcept { return bringBackButton; }
    juce::ComboBox& getTargetBox() noexcept { return targetBox; }
    juce::String getFigures() const { return figures.isVisible() ? figures.getText() : juce::String(); }
    juce::String getMessage() const { return message.isVisible() ? message.getText() : juce::String(); }
    juce::String getNote() const { return note.isVisible() ? note.getText() : juce::String(); }
    bool isTicking() const noexcept { return isTimerRunning(); }
    void tickNow() { timerCallback(); }

    void paint (juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override;

private:
    class Row;

    CommandBridge& commands;
    ProjectContext& context;
    Settings& settings;

    ViewTitle title;
    juce::ComboBox targetBox;
    juce::TextButton checkButton, bringBackButton;
    juce::Label figures, note, message, dismissedText; // note: that the song has changed since; message: in place of the rows
    juce::Viewport listView;
    juce::Component list; // what the viewport scrolls: the message, the rows, and how many were dismissed
    std::vector<std::unique_ptr<Row>> rows;

    bool wasRunning = false; // when last told
    bool wasCurrent = false; // as last shown
    juce::String whyNot;     // why the mix couldn't be checked, as last shown; empty while it can be

    void update();                                        // everything it shows, read anew
    void showRows (const std::vector<MixFinding>& found); // those not dismissed
    void layOutList();
    void scrollToShow (const juce::Component& row);
    void targetChosen();
    void show (const MixFinding&);

    void projectChanged() override;
    void songChanged (const SongChanges&) override;
    void mixCheckChanged() override;
    void handleAsyncUpdate() override;
    void timerCallback() override;

    // Whether it could be seen when last told; told again as it, or what holds it, shows or hides.
    bool inSight = false;
    void sightChanged();
    SightWatcher sight { *this, [this] { sightChanged(); } };
};
} // namespace phazite::ui
