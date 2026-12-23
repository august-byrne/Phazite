// SPDX-License-Identifier: AGPL-3.0-or-later
// What a time line editor shows, the whole of it, in miniature along its time bar's top (TimelineEditor::getOverview()), as
// FL Studio's playlist and piano roll show it under their scroll bar there, and code editors' minimaps a file (the owner,
// 2026-11-06): each mark a clip or a note, from beat to beat, across a share of its height, in its colour; the part in view a
// see-through thumb over them, which drags to scroll the editor, either of its ends to zoom it; a press elsewhere brings that
// part into view, centred, and drags on from there; the wheel scrolls, and with Ctrl zooms, as over the lanes. It takes the
// place of a scroll bar under the editor.
#pragma once

#include "model/arrangement/TrackColours.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <optional>
#include <vector>

namespace phazite::ui
{
class TimelineEditor;
class TimelineGesture;

// A mark of the overview (TimelineEditor::getOverviewMarks()).
struct OverviewMark
{
    double start = 0.0, end = 0.0;        // in beats, from the song's start
    float top = 0.0f, bottom = 1.0f;      // its share of the overview's height, from the top
    std::optional<TrackColourKey> colour; // its track's, drawn in the look's hue (ui::getTrackHue()); nothing for one unknown
    bool faint = false;                   // muted
    bool apart = false;                   // ends a pixel short, so that the next of its colour reads as another (the sections)
};

class TimelineOverview : public juce::Component
{
public:
    explicit TimelineOverview (TimelineEditor&);
    ~TimelineOverview() override;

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
    // What a press does (TimelineGesture.h), from the press: the part in view moved, to scroll, or one of its ends, to zoom.
    struct ViewDrag; // what they share
    struct MoveView;
    struct ZoomView;

    // Where the pointer is, for what a press there does.
    enum class Place
    {
        away,  // a press brings that part into view, and moves it from there
        thumb, // the part in view
        start, // its left end
        end    // its right end
    };

    TimelineEditor& editor;
    std::vector<OverviewMark> marks;
    juce::Image picture;            // the marks, drawn over the range they were drawn for, at the display's scale
    juce::Range<double> drawnRange; // that range
    float drawnScale = 0.0f;
    std::unique_ptr<TimelineGesture> gesture; // from the press until the mouse goes up
    Place hovered = Place::away;

    juce::Range<double> getRange() const;     // the time line's, as its scroll bar has it
    juce::Range<double> getViewRange() const; // the part in view, or the part the view is on its way to: where its thumb shows
    float xFor (double beat) const;
    double beatAt (float x, juce::Range<double> over) const; // over a range: the time line's now, or the one a drag began over
    juce::Rectangle<float> getThumbArea() const;
    Place getPlaceAt (juce::Point<float>) const;
    void drawPicture (float scale);
};
} // namespace phazite::ui
