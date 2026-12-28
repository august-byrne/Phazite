// SPDX-License-Identifier: AGPL-3.0-or-later
// What is held to be dropped scrolls the view it is held at an edge of, so that what takes it further on comes under it (the
// owner, 2026-12-28): an effect moved by its name, a modulator for a knob, an item from the browser, files from Explorer. One
// object for the app follows it and scrolls at the display's frames, any juce::Viewport of any window: no view does anything
// for it. Each way on its own, the innermost view around the pointer scrolls that has something further that way that takes
// what is held: an effect, which only its own strip takes, scrolls that strip's devices, and the mixer no further than that
// strip. The playlist scrolls by itself (playlist/PlaylistDrops.cpp), as the time line's editors do for their own drags
// (TimelineEditor.h).
#pragma once

#include "ui/components/EdgeHold.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <optional>

namespace phazite::ui
{
// The component at a point of the screen that something dragged there lies over, as JUCE's drag looks for it: the image of what
// is dragged can be a window of its own under the pointer, and on Linux juce::Desktop::findComponentAt() finds nothing below it.
// JUCE workaround W101 (docs/juce-workarounds.md).
juce::Component* findUnderDrag (juce::Point<int> onScreen);

// The container (a juce::DragAndDropContainer) that carries something now, of a component and those it is in; none once what
// was dragged from there is dropped, or its drag has ended any other way.
juce::Component* findCarrier (juce::Component* from);

// Shared: whoever needs it holds a juce::SharedResourcePointer to it (the window, and FilesPassOver below).
class DropScroll : private juce::MouseListener,
                   private juce::ComponentPeer::VBlankListener
{
public:
    DropScroll();
    ~DropScroll() override;

    // Files from another program are over a component (FilesPassOver): they are where the pointer is, until its button is up.
    void filesAreOver (juce::Component&, const juce::StringArray& files);

    // The pointer as the system has it, which tells a window nothing of it while another program drags files over it; a test
    // gives its own.
    struct Pointer
    {
        juce::Point<int> position; // on the screen
        bool isDown = false;       // whether one of its buttons is
    };

    std::function<Pointer()> readPointer;

private:
    // The view that scrolls one way now, and since when.
    struct Way
    {
        bool isDown = false; // up and down, or else sideways
        juce::Component::SafePointer<juce::Viewport> view {};
        EdgeHold hold {};
    };

    Way sideways { .isDown = false }, upAndDown { .isDown = true };
    juce::Component::SafePointer<juce::Component> container; // the juce::DragAndDropContainer that carries the item,
    juce::var item;                                          // its description,
    std::optional<juce::MouseInputSource> mouse;             // and the mouse that holds it;
    juce::StringArray files;                                 // or the files
    juce::Point<int> position;                               // the pointer's, on the screen
    juce::ComponentPeer* window = nullptr;                   // whose frames it follows, while something is held

    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void onVBlank (double seconds) override;

    void followFrames (juce::Component&); // of the window a component is in
    void letGo();
    bool isStillHeld();
    bool scroll (Way&, juce::Component* under, double seconds); // true if its view moved
    bool canScroll (const juce::Viewport&, bool down) const;    // toward the edge the pointer is at, to something that takes it
    juce::Rectangle<int> findTakers (juce::Component&) const;   // where in a component something does, itself included
    bool takes (juce::Component&) const;
};

// For a view that scrolls, parts of which take files, to be one of its base classes: files held at its edges scroll it. JUCE
// tells of files dragged in from outside only what takes them, and to find it asks what is under the pointer, then what that
// is in, and so on: this answers that it doesn't take them, and tells DropScroll that they are there.
// JUCE workaround W100 (docs/juce-workarounds.md).
class FilesPassOver : public juce::FileDragAndDropTarget
{
public:
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override {} // never: it takes none

private:
    juce::SharedResourcePointer<DropScroll> dropScroll;
};
} // namespace phazite::ui
