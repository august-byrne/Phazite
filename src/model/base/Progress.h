// SPDX-License-Identifier: AGPL-3.0-or-later
// What is in progress, for the window that shows it (ProgressItem: a render, such as a freeze, a bounce, a consolidation
// or an export, or a wait, for the plug-ins' states, the versions' writes or the project's own work), and what shows it
// (ProgressHost: the app's progress window, with Cancel, or a test's). The mixer's freezes and bounces, the arrangement's
// audio work, the project's copies and exports, the versions' bounces and the app's waits all go through them.
#pragma once

#include <juce_core/juce_core.h>

#include <memory>
#include <optional>

namespace phazite
{
// What a render (a freeze, a bounce, a consolidation, an export) waits for, for the window that shows it: a plug-in that has
// kept a block (or its channel for the render's rate) longer than a hang takes live, by name, and for how long. A render
// waits for a plug-in for as long as it takes, as it may only be slow (known bug 42): the user decides, by the window's
// Cancel.
struct RenderWait
{
    juce::String plugin;
    double seconds = 0.0;
};

// Something in progress that the progress window can show (ProgressHost: the app's window, with Cancel), one at a
// time, the others waiting their turn: a render (a freeze, a bounce, a consolidation, an export as DAWproject) or a wait
// (for the plug-ins' states, the versions' writes, the project's own work: a first save's copy shows through its wait).
// What renders unseen is one too (an old version's bounce, which its history holds). It goes on while whoever holds it
// keeps it; deleting it before it has ended cancels it, without a callback. Delete it on the message thread.
class ProgressItem
{
public:
    ProgressItem() = default;
    virtual ~ProgressItem() = default;

    virtual juce::String getTitle() const = 0; // what it does: "Freezing Bass", "Finishing the versions of Song"
    virtual float getProgress() const = 0;     // from 0 to 1; below 0 while no end is known (JUCE's bar shows it busy)

    // A plug-in a render has waited for longer than a hang takes live, for its window to name (RenderWait); none for none.
    virtual std::optional<RenderWait> getWait() const { return {}; }

    // A second way out of its window but Cancel, which stops it: its button's name (none for none), and what it does then
    // (a command's wait for the plug-ins' states: Go On Without Them).
    virtual juce::String getGoOnName() const { return {}; }
    virtual void goOn() {}

    // Its progress window's Cancel, before the window deletes it: what goes on as its window goes (work that holds the
    // window, model/arrangement/internal/AudioWork.h) is cancelled only so; the others cancel as they are deleted.
    virtual void cancel() {}

    // Whether it is a wait the window holds its input for (the plug-ins' states, a song read from the versions:
    // ProjectContext::holdForWork()) rather than a render: Escape is its Cancel, and the keys that run while a mouse button is
    // down (play and stop, the tools, the zoom) run meanwhile.
    virtual bool isHold() const { return false; }

private:
    JUCE_DECLARE_NON_COPYABLE (ProgressItem)
};

// What shows what is in progress (ProgressItem) while it goes on: the app's progress window, with Cancel, or a test's.
class ProgressHost
{
public:
    virtual ~ProgressHost() = default;

    // Takes something in progress (a render that has started, or a wait): it goes on while the host keeps it, shown or
    // waiting its turn, and deleting it cancels it.
    virtual void runProgress (std::unique_ptr<ProgressItem>) = 0;

    // What the host took has ended (item: which, told apart by itself from others with the same title; the host may delete
    // it here), or a render couldn't start (item: none, as the host took nothing): its title ("Freezing Bass"), and what came
    // of it, with why it failed.
    virtual void progressFinished (const ProgressItem* item, const juce::String& title, const juce::Result&) = 0;

    // A render that wrote a file for the user (an export as DAWproject) has, after progressFinished(): where it is, to show.
    virtual void progressWrote (const juce::String& /*title*/, const juce::File&) {}

    // Whether it shows something in progress now, or has one waiting its turn: one at a time (the app's window is modal), so
    // the work that shows its progress after a second waits until it doesn't (model/arrangement/internal/AudioWork.h).
    virtual bool isShowingProgress() const { return false; }
};
} // namespace phazite
