// SPDX-License-Identifier: AGPL-3.0-or-later
// What a time line editor shows, the whole of it, in miniature along its time bar's top (TimelineEditor::getOverview()), as
// FL Studio's playlist and piano roll show it under their scroll bar there, and code editors' minimaps a file (the owner,
// 2026-11-06): each mark a clip or a note, from beat to beat, across a share of its height, in its colour; the part in view a
// see-through thumb over them, which drags to scroll the editor, either of its ends to zoom it; a press elsewhere brings that
// part into view, centred, and drags on from there; the wheel scrolls. It takes the place of a scroll bar under the editor.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <vector>

namespace phazite::ui
{
class TimelineEditor;

// A mark of the overview (TimelineEditor::getOverviewMarks()).
struct OverviewMark
{
    double start = 0.0, end = 0.0;   // in beats, from the song's start
    float top = 0.0f, bottom = 1.0f; // its share of the overview's height, from the top
    juce::Colour colour;
    bool faint = false; // muted
};

class TimelineOverview : public juce::Component
{
public:
    explicit TimelineOverview (TimelineEditor&);

    // What the editor gives it changed: its marks read again (TimelineEditor::overviewContentChanged()).
    void contentChanged();

    void paint (juce::Graphics&) override;
    void resized() override { picture = {}; }
    void lookAndFeelChanged() override { contentChanged(); } // its marks in the new theme's colours
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    enum class Drag
    {
        none,
        move,  // the thumb, to scroll
        start, // its left end, to zoom
        end    // its right end
    };

    TimelineEditor& editor;
    std::vector<OverviewMark> marks;
    juce::Image picture;            // the marks, drawn over the range they were drawn for, at the display's scale
    juce::Range<double> drawnRange; // that range
    float drawnScale = 0.0f;
    Drag drag = Drag::none, hovered = Drag::none;
    juce::Range<double> rangeAtDragStart, viewAtDragStart; // the time line's and the part in view, as the drag began
    double beatAtDragStart = 0.0;

    juce::Range<double> getRange() const;     // the time line's, as its scroll bar has it
    juce::Range<double> getViewRange() const; // the part in view, or the part the view is on its way to: where its thumb shows
    float xFor (double beat) const;
    double beatAt (float x, juce::Range<double> over) const; // over a range: the time line's now, or the one a drag began over
    juce::Rectangle<float> getThumbArea() const;
    Drag getDragAt (juce::Point<float>) const;
    void drawPicture (float scale);
};
} // namespace phazite::ui
