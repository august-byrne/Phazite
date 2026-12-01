// SPDX-License-Identifier: AGPL-3.0-or-later
// The parts of a time line editor that draw the time line by its view (TimelineEditor::addTimelinePart()): the ruler, and
// those the editor adds, each shown through a window of its own on whole pixels, which clips it there, while scrolling
// continuously moves the parts left inside their windows by less than the view's step.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <vector>

namespace phazite::ui
{
//==============================================================================
// The window a part shows through: on whole pixels, untransformed, where the part shows, and clipping it there. The part
// fills it from its left and is wider by as much as scrolling continuously moves it left (TimelineParts::getShift(), less
// than the view's step, a pixel at 100 %), so that it still covers all of it. JUCE workaround W11 (docs/juce-workarounds.md).
class TimelinePartWindow : public juce::Component,
                           private juce::ComponentListener
{
public:
    explicit TimelinePartWindow (juce::Component& part);
    ~TimelinePartWindow() override;

    juce::Component* getPart() const noexcept { return part.getComponent(); }
    void setOverhang (int pixels); // how much wider than the window the part is (EditorView::getStep())
    void resized() override;

    // Opaque while its part shows and is (the part covers it whole, at any part of a pixel), so that what is behind needn't
    // paint at each frame the part moves by one; the part paints it all.
    void paint (juce::Graphics&) override {}

private:
    juce::Component::SafePointer<juce::Component> part; // which goes before its window, as the editor's derived class's
    int overhang = 1;

    void componentVisibilityChanged (juce::Component&) override;
    void componentBeingDeleted (juce::Component&) override;
};

// What of the time line shows around a component inside one of an editor's time line parts (a clip in the playlist's lanes),
// in that component's own coordinates: its part's window, which scrolling continuously moves the part a part of a pixel
// under. What stays in view as the song scrolls past the view's edges (a clip's name) goes in it, so that it stays put on the
// screen's pixels; in the part's own bounds it would move with the part, back and forth at every frame by up to a pixel. Its
// own bounds, if it is in none.
juce::Rectangle<float> getShownTimeline (const juce::Component&);

//==============================================================================
class TimelineParts
{
public:
    // A part, once, from the editor's constructor, in the order the editor's children are to be drawn in: the window it
    // shows through, which the editor adds as its child.
    TimelinePartWindow& add (juce::Component& part);

    void place (const juce::Component& part, juce::Rectangle<int> area); // where it shows, in the editor
    juce::Rectangle<int> getArea (const juce::Component& part) const;    // where it shows
    bool holds (const juce::Component*) const;                           // a part's window, or what is inside one

    // How much wider than its window each part is: the view's step (EditorView::getStep()).
    void setOverhang (int pixels);

    // How far the parts are moved left inside their windows, scrolling continuously, from 0 up to the view's step: a
    // translation JUCE draws, the parts' mouse positions and hit-testing included, and their children's pictures moved with
    // them without being drawn again.
    float getShift() const noexcept { return shift; }
    void setShift (float);

private:
    std::vector<std::unique_ptr<TimelinePartWindow>> windows;
    float shift = 0.0f;

    TimelinePartWindow* find (const juce::Component& part) const;
};
} // namespace phazite::ui
