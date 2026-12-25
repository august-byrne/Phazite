// SPDX-License-Identifier: AGPL-3.0-or-later
// Whether the user is at a component now: a mixer's strip, or a track's header in the playlist, which shows what can be done with
// it only then, and while it is selected (which its owner knows), so that at rest it shows what the song has (the owner,
// 2026-12-22). The pointer is over it or a control in it, or drags from one; or the Tab key brought the keyboard's focus into it,
// not a click, whose focus stays on a control long after the pointer has gone; or a menu opened from it shows, the pointer over
// the menu.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace phazite::ui
{
class InUseWatcher final : private juce::MouseListener
{
public:
    // onPointer: called as the pointer comes into the component or leaves it, over its controls as over itself, for its owner to
    // ask isInUse() again.
    InUseWatcher (juce::Component&, std::function<void()> onPointer);
    ~InUseWatcher() override;

    // Asked where it may have changed: from onPointer, after focusChanged(), and at the owner's ticks, which find a menu closed
    // with the pointer elsewhere.
    bool isInUse();

    // How the focus came into the component or left it, from its focusOfChildComponentChanged(). Neither by the Tab key nor by a
    // click, as it goes to a field a value is typed in and comes back from it, it came as it had before.
    // A child that goes with the focus hands it to the next, which the component hears of too, so it lets its children go first
    // of all as it is destroyed (removeAllChildren()), before its members have gone.
    void focusChanged (juce::Component::FocusChangeType);

private:
    juce::Component& component;
    std::function<void()> pointerCameOrWent;
    bool inUse = false, reachedByKeys = false;

    void mouseEnter (const juce::MouseEvent&) override { pointerCameOrWent(); }
    void mouseExit (const juce::MouseEvent&) override { pointerCameOrWent(); }

    JUCE_DECLARE_NON_COPYABLE (InUseWatcher)
};
} // namespace phazite::ui
