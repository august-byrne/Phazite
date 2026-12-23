// SPDX-License-Identifier: AGPL-3.0-or-later
// The song's sections in the playlist's time bar (docs/design.md, section 6): a thin band above the bar
// numbers, each section a block in its colour with its name, over its time, without lines. The playlist draws
// the sections as ghosts behind the tracks too. Dragging a section moves it with everything in it, across
// every track; Ctrl copies it and Ctrl+Shift copies it as aliases. Dragging its right edge makes it longer or
// shorter, and the rest of the song moves along. Double-clicking adds or renames one, and right-clicking here
// or on the bar numbers offers the song outlines. The hint bar shows each section's tip.
#pragma once

#include "model/arrangement/PlaylistModel.h"
#include "ui/timeline/TimelineEditor.h"
#include "ui/timeline/TimelineGesture.h"

#include <memory>
#include <optional>
#include <vector>

namespace phazite::ui
{
class SectionsStrip : public juce::Component,
                      private juce::ChangeListener
{
public:
    static constexpr int preferredHeight = 18;

    // In an editor's time bar, with the sections of the project it shows (TimelineEditor::getContext()).
    explicit SectionsStrip (TimelineEditor&);
    ~SectionsStrip() override;

    // Another project is open, or none: a drag or a rename in progress stops. The editor calls this, and sectionsChanged()
    // when the sections or the tempo change, which reads them again and repaints the strip.
    void showProject();
    void sectionsChanged();

    // The song's sections as the strip read them last, which it paints, and the editor's lanes too.
    const std::vector<SongSection>& getSections() const noexcept { return sections; }

    // Whether a section is selected, as the strip read the selection last (as it told of a change), which it paints and the
    // editor's lanes too.
    bool isSelectedAsShown (SectionID) const;

    // Shows the section's name in a text field, to rename it. The editor calls viewChanged() when its view moves or zooms,
    // which keeps the field over its section, as the song scrolls while it plays too.
    void startRenaming (SectionID);
    void viewChanged();

    // The menu of the section at a place in the song, which it selects, or of none there: renaming and coloring it, adding a
    // section or a chord there, and the song outlines. A right-click shows it, on the time bar's bar numbers too
    // (showMenuAt()); tests run its items.
    juce::PopupMenu getMenuAt (BeatPosition);
    void showMenuAt (BeatPosition);

    // While a section is dragged: where it would go (moving), or where its end would be (resizing). The
    // playlist draws it across the tracks too; onDragChanged says when to repaint (as a drag moves, and after the strip's own
    // edits, readOwnEdit()), and to read again the time range selected across the tracks, which a click on a section and a
    // section added clear (clearRange()).
    std::optional<BeatPosition> getDragTarget() const;
    std::function<void()> onDragChanged;

    // Escape while the mouse is down here (TimelineEditor::keyPressed()): the drag, which changes the song only as the mouse
    // goes up, comes to nothing, and what was selected as the mouse went down is selected again. Returns whether there was
    // one.
    bool cancelDrag();

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    // What the mouse does from the moment it goes down on a section until it goes up (TimelineGesture.h): a click, or a drag of
    // the section or of its right edge, which shows where it would go and changes the song as the mouse goes up.
    struct SectionDrag; // what they share
    struct MoveSection; // to a boundary; with Ctrl, a copy
    struct ResizeSection;

    TimelineEditor& editor;
    ProjectContext& context;
    SongSelection& selection;
    SongRange& range;
    std::unique_ptr<TimelineGesture> gesture; // the press, which Escape takes back
    SectionID pressed;                        // the section it went down on
    const SectionDrag* getDrag() const;       // once the mouse has moved far enough
    void moveDrag (const juce::MouseEvent&);  // and says in the hint bar where it would go
    std::vector<SongSection> sections;        // getSections()
    std::vector<SectionID> selectedShown;     // isSelectedAsShown()
    int sectionsReadAt = -1;                  // the song's version the sections were read at
    juce::Label nameLabel;                    // shown over a section while it is renamed
    SectionID renaming;

    juce::Rectangle<int> getBlockArea (const SongSection&) const; // where the section's block is drawn
    std::optional<SongSection> getSectionAt (juce::Point<int>) const;
    bool isOnRightEdge (const SongSection&, juce::Point<int>) const;
    BeatPosition findNearestBoundary (const SongSection&, double x) const;
    juce::PopupMenu getMenu (const std::optional<SongSection>&, BeatPosition where);
    void addSectionAt (BeatPosition);
    void placeNameField (const SongSection&); // over the section, at least wide enough to type in
    void renamed();                           // the name field closed
    void dragChanged();
    void readOwnEdit(); // after its own edit or selection: the sections and those selected as they are now, shown at once
    void clearRange();  // the time range selected across the tracks, whose clearing onDragChanged tells the playlist of at once

    void changeListenerCallback (juce::ChangeBroadcaster*) override; // the selection changed

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SectionsStrip)
};
} // namespace phazite::ui
