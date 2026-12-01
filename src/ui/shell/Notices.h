// SPDX-License-Identifier: AGPL-3.0-or-later
// What Phazite tells without asking anything (the owner's UX audit, 2026-11-12): a song exported, recordings recovered after
// a crash, a file imported, a project open with its plug-ins off; and what went wrong, a save or an autosave that failed.
// Each is a notice card (NoticeCard.h) over the bottom right corner of the window's centre, where VS Code shows its
// notifications, in a column over the audio devices' notices (DeviceNotices.h), with its icon, its title, what it says, a
// button for what to do next where there is one ("Show in Folder"), and one that closes it. Everything goes on working while
// they show: news goes by itself once it has shown for NoticeTint::shownSeconds while Phazite is in front and the pointer
// isn't over it, as VS Code's go, and a problem stays until it is closed. At most NoticeTint::mostShown show, the latest at
// the bottom, the oldest news going first, never one that lasts while a state holds. Until 2026-11-13 each was a dialog that stopped everything until it was answered,
// which NN/g keeps for decisions that can't wait, as Phazite still asks "Save changes?" in one.
#pragma once

#include "NoticeCard.h"
#include "model/project/ProjectContext.h"
#include "ui/input/CommandBridge.h"

#include <functional>
#include <memory>
#include <vector>

namespace phazite::ui
{
class Notices : public juce::Component,
                private juce::Timer
{
public:
    struct Notice
    {
        juce::String title {}, text {};
        bool isProblem = false;          // what went wrong: it stays until it is closed
        juce::String actionName {};      // a button for what to do next, if any
        std::function<void()> action {}; // which closes the notice too

        // A state that lasts until the user acts (MIDI learn waiting for a knob): it stays while lasts says so, going as it
        // turns false (looked at with the timer's ticks), and its close button runs closed first.
        std::function<bool()> lasts {};
        std::function<void()> closed {};
    };

    Notices();
    ~Notices() override;

    void show (Notice);

    // Those that last (Notice::lasts) whose state has ended go now, rather than at the timer's next tick.
    void closeThoseEnded() { countShown (0.0); }

    // How tall the column is at a width, the notices one over another (none while none shows); told when one comes or goes,
    // so that the parent places the column again.
    int getHeightFor (int width) const;
    std::function<void()> onChange;

    void resized() override;

    // For tests: the notices that show, the latest last, what each says, its buttons, and the time each has shown, counted on
    // by so many seconds, as the timer counts it while Phazite is in front and the pointer isn't over it.
    int getNumNotices() const;
    juce::String getTitle (int index) const;
    juce::String getText (int index) const;
    bool isProblem (int index) const;
    juce::Button* getActionButton (int index); // nullptr without one
    juce::Button& getCloseButton (int index);
    void countShown (double seconds);

private:
    class Card;

    std::vector<std::unique_ptr<Card>> cards;
    double lastTick = 0.0; // when the timer counted last, in milliseconds (juce::Time::getMillisecondCounterHiRes())

    std::vector<Card*> getShown() const; // closed ones wait to be deleted, hidden
    void close (const Card&);
    void cardsChanged(); // shown or hidden, laid out, the parent told
    void timerCallback() override;
};

//==============================================================================
// What the open project tells without asking, as notices, as it happens: an edit that started a branch while a version was
// open (model/versions/VersionsModel.h: takeVersionsNotice()), with the way back to the branch left (version.switchBranch); a
// parameter learning a MIDI controller (model/midi/MidiLinkModel.h), with Cancel, for as long as it learns (closing it cancels
// too); and then what it linked, as news.
class ProjectNotices : private ProjectContext::Listener
{
public:
    ProjectNotices (Notices&, ProjectContext&, CommandBridge&);
    ~ProjectNotices() override;

private:
    Notices& notices;
    ProjectContext& context;
    CommandBridge& commands;

    void projectChanged() override {}
    void versionsChanged() override;
    void midiLearnChanged() override;

    JUCE_DECLARE_NON_COPYABLE (ProjectNotices)
};
} // namespace phazite::ui
