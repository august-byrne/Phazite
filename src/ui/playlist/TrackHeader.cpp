// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TrackHeader.h"
#include "TrackHeights.h"
#include "model/mixer/MixerModel.h"
#include "model/transport/RecordingModel.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/TrackHue.h"
#include "ui/timeline/TimelineGesture.h"

#include <algorithm>
#include <memory>
#include <utility>

#include <PhaziteText/ui-playlist.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::playlist::trackHeader;

namespace
{
    constexpr int resizeEdgeHeight = 5;                  // the bottom edge, which resizes the track when dragged
    constexpr int buttonSize = SwitchTint::trackHitSize; // the arm's, as large to click as mute and solo's
    constexpr int minButtonSize = 16;                    // the switches shrink to fit a short row, down to this
    constexpr float kindIconSize = 14.0f;
    constexpr int kindIconRoom = 180;   // a header narrower than this gives its kind's icon's room to its name
    constexpr float inputAlpha = 0.75f; // what an armed track records is in the header's ink, a little muted

    // A column's part of its mark in a row: from the row's top, or a little below it where the mark begins here; to the row's
    // foot, or a little above its line there where it ends here.
    TrackMarkSpec getColumnMark (const juce::Component& component, int column, juce::Colour colour, StripRuns runs)
    {
        const auto fromAbove = column < runs.fromAbove, intoBelow = column < runs.intoBelow;
        const auto height = (float) component.getHeight();
        const auto top = fromAbove ? 0.0f : (float) TrackStrip::inset;
        const auto foot = intoBelow ? height : std::max (top, height - 1.0f - (float) TrackStrip::inset);
        return { .area = { (float) (column * TrackStrip::indent + TrackStrip::margin), top, (float) TrackStrip::width, foot - top },
                 .colour = colour,
                 .ground = getPalette (component).surface, // a header's and a lane's, under every mark
                 .runsOnBefore = fromAbove,
                 .runsOnAfter = intoBelow };
    }
} // namespace

int getTrackStripsWidth (const TrackRow& row)
{
    return row.depth * TrackStrip::indent + TrackStrip::margin + TrackStrip::width;
}

TrackMarkSpec getOwnTrackMark (const juce::Component& component, const TrackRow& row, StripRuns runs)
{
    return getColumnMark (component, row.depth, getTrackHue (row.colour, component), runs);
}

void paintTrackStrips (juce::Graphics& g, const juce::Component& component, const TrackRow& row, StripRuns runs)
{
    // Each folder's rail, then the row's own mark, each its column's part of one mark that runs on from row to row.
    const auto look = getLook (component);
    const auto& p = getPalette (component);
    auto column = 0;

    for (const auto colour : row.folderColours)
        drawTrackMark (g, look, p, getColumnMark (component, column++, getTrackHue (colour, component), runs));

    drawTrackMark (g, look, p, getOwnTrackMark (component, row, runs));
}

//==============================================================================
// A header's drags (ui/timeline/TimelineGesture.h). The selected tracks, moved to another place among the playlist's tracks,
// where the playlist shows they would go (Owner::trackDragged()) and puts them as the mouse goes up, in one step; or carried
// out past the playlist's left edge, toward the browser (Owner::trackDraggedOut()), which drags and drops them from then on.
struct TrackHeader::MoveTracks : public TimelineDrag
{
    explicit MoveTracks (TrackHeader& h)
        : header (h)
    {
    }

    bool start (const juce::MouseEvent&) override
    {
        header.setMouseCursor (juce::MouseCursor::DraggingHandCursor);
        return true;
    }

    bool move (const juce::MouseEvent& e) override
    {
        if (header.owner.trackDraggedOut (header, e))
            return false; // the drag-and-drop container has it now

        header.owner.trackDragged (header, e);
        return true;
    }

    void finish (const juce::MouseEvent& e) override { header.owner.trackDragEnded (header, e); }

    TrackHeader& header;
};

// The track's height, as view state (no undo step), from where it was by as far as the mouse has gone up or down.
struct TrackHeader::ResizeTrack : public TimelineDrag
{
    explicit ResizeTrack (TrackHeader& h)
        : header (h),
          heightAtPress (getShownTrackHeight (h.row))
    {
    }

    bool move (const juce::MouseEvent& e) override
    {
        setShownTrackHeight (header.context, header.row.id, heightAtPress + e.getDistanceFromDragStartY());
        header.owner.trackHeightChanged();
        return true;
    }

    TrackHeader& header;
    const int heightAtPress;
};

//==============================================================================
TrackHeader::TrackHeader (Owner& o, ProjectContext& projectContext, const TrackRow& shown)
    : owner (o),
      context (projectContext),
      row (shown),
      muteSolo (projectContext),
      arm (projectContext),
      frozenButton (projectContext)
{
    // It fills itself (paint()), so that what is behind it needn't repaint with it, as its level bar does many times a second
    // while the song plays.
    setOpaque (true);

    setDescription (words::description);

    // The header handles clicks on the name; the text field gets them while renaming.
    nameLabel.setTitle (words::nameTitle);
    nameLabel.setFont (juce::FontOptions (TextSize::body));
    nameLabel.setInterceptsMouseClicks (false, true);
    nameLabel.setText (row.name, juce::dontSendNotification);
    nameLabel.onTextChange = [this] { renameTrack (context, row.id, nameLabel.getText()); }; // an empty name gives its number back

    muteSolo.setTrack (row.id);

    // A track records an input, or with an instrument MIDI: its arm switch, and while it is armed, what it records under its
    // name.
    arm.setTrack (row.id);
    arm.onChange = [this] { showArmedInput(); };
    inputLabel.setFont (juce::FontOptions (TextSize::small));
    inputLabel.setInterceptsMouseClicks (false, false);
    showArmedInput();

    frozenButton.setTrack (row.id);

    // How loud it plays now, beside its switch; the master's row only names its lanes, and a plain folder has no sound of its own.
    if (! isMaster())
        peak.setSource (getLevel (context, row.id));

    for (auto* c : std::initializer_list<juce::Component*> { &nameLabel, &muteSolo, &peak })
        addAndMakeVisible (c);

    addChildComponent (frozenButton);
    addChildComponent (arm);
    addChildComponent (inputLabel);
    updateKindIcon();

    setTitle (getAccessibleName()); // what screen readers call the header

    if (isMaster())
        setDescription (words::masterDescription);

    updateColours();
}

TrackHeader::~TrackHeader() = default;

void TrackHeader::update (const TrackRow& shown, bool isSelected, bool showsInLowerPanel)
{
    const auto before = row;
    row = shown;
    setTitle (getAccessibleName());

    if (! nameLabel.isBeingEdited())
        nameLabel.setText (row.name, juce::dontSendNotification);

    muteSolo.update(); // and whether other tracks' solos silence it
    arm.update();      // and whether it can record audio, an instrument added or removed

    if (row.collapsed != before.collapsed || row.takesInOnly != before.takesInOnly)
    {
        updateKindIcon();
        resized(); // the icon's room before the name
        repaint();
    }

    if (row.frozen != before.frozen || row.name != before.name)
    {
        frozenButton.update();
        resized();
    }

    if (row.colour != before.colour || selected != isSelected || shownBelow != showsInLowerPanel || row.depth != before.depth
        || row.folderColours != before.folderColours)
    {
        selected = isSelected;
        shownBelow = showsInLowerPanel;
        updateColours();
        resized();
        repaint();
    }
}

void TrackHeader::updateKindIcon()
{
    // A folder's is open while its tracks show.
    if (isFolder())
        kindIcon = createIcon (row.collapsed ? Icon::folder : Icon::openFolder);
    else if (row.takesInOnly)
        kindIcon = createIcon (Icon::returnTrack);
    else
        kindIcon = nullptr;

    kindIconColour = juce::Colour (madeIconColour); // as it is drawn
}

juce::String TrackHeader::getAccessibleName() const
{
    if (isFolder())
        return words::names::folder (row.name);

    return row.takesInOnly ? juce::String (words::names::takesInOthers (row.name)) : row.name;
}

juce::Colour TrackHeader::getBackground() const
{
    // The panel's surface; lighter while it is selected, as its mixer strip is then, and less so while the lower panel shows its
    // devices without its being selected.
    const auto surface = getPalette (*this).surface;
    return selected || shownBelow ? getLiftedSurface (surface, *this, selected ? Lift::selected : Lift::shown) : surface;
}

juce::Rectangle<float> TrackHeader::getWashArea() const
{
    // Inside the column, as far from its marks, its level strip and its line as its marks are from its top.
    return getLocalBounds()
        .withTrimmedLeft (getTrackStripsWidth (row) + TrackStrip::inset)
        .withTrimmedRight ((peak.isVisible() ? PeakBarTint::width : 0) + TrackStrip::inset)
        .withTrimmedBottom (1)
        .reduced (0, TrackStrip::inset)
        .toFloat();
}

void TrackHeader::setStripRuns (StripRuns newRuns)
{
    if (std::exchange (runs, newRuns) != newRuns)
        repaint();
}

void TrackHeader::updateColours()
{
    // The text colour where it reads on what is under it (the surface, or a selected header's wash), else black or white,
    // whichever reads better; what it records a little muted, or in the danger colour while Record records onto it.
    const auto& p = getPalette (*this);
    const auto background = getBackground();
    const auto ink = getInkFor (background, p.text);
    nameLabel.setColour (juce::Label::textColourId, ink);
    inputLabel.setColour (juce::Label::textColourId,
                          isRecordingOnto (context, row.id) ? getPalette (*this).danger : ink.withAlpha (inputAlpha));
    // The arm's sign in the ink too, muted, as it reads on every track colour; the switch takes what is under it, for its
    // symbol's ink and its lit key's fill.
    muteSolo.setGround (background);
    arm.setMarkInk (ink);
    peak.setFillColour (getTrackHue (row.colour, *this));
    repaint();
}

void TrackHeader::startRenaming()
{
    nameLabel.showEditor();
}

juce::Rectangle<int> TrackHeader::getColourArea() const
{
    return getLocalBounds().withTrimmedLeft (row.depth * TrackStrip::indent).withWidth (TrackStrip::margin + TrackStrip::width);
}

juce::Rectangle<int> TrackHeader::getColourHitArea() const
{
    return getColourArea().withWidth (TrackStrip::hitWidth);
}

juce::String TrackHeader::getTooltip()
{
    static const juce::String colourTip (words::colourTip); // made once: tooltips are asked for many times a second
    return overColour ? colourTip : juce::String();
}

bool TrackHeader::isOnResizeEdge (juce::Point<int> position) const
{
    return position.y >= getHeight() - resizeEdgeHeight;
}

//==============================================================================
void TrackHeader::paint (juce::Graphics& g)
{
    // On the panel's surface, a selected header washed in its colour; its marks down its left, the folders' and its own, its own
    // lit under the pointer, where a click opens its colour menu.
    const auto& p = getPalette (*this);
    const auto look = getLook (*this);
    const auto background = getBackground();
    g.fillAll (p.surface);

    if (background != p.surface)
        drawRowWash (g, look, getWashArea(), background, getLiftEdge (*this, selected ? Lift::selected : Lift::shown));

    // Its line after the columns whose marks run on into the row below (a folder's rail, its own mark down its lanes), so
    // that it crosses none of them, and closes a folder's rail under its last track.
    g.setColour (p.border);
    g.fillRect (getLocalBounds().withTrimmedLeft (runs.intoBelow * TrackStrip::indent).removeFromBottom (1));
    paintTrackStrips (g, *this, row, runs);

    if (overColour)
        fillTrackMark (g, look, getOwnTrackMark (*this, row, runs), p.textBright.withAlpha (TrackStrip::hoverWash));

    // A folder's icon, or that of a track that only takes in others, before its name, in the header's ink, muted as its
    // other secondary marks.
    if (kindIcon != nullptr && ! kindIconArea.isEmpty())
    {
        if (const auto ink = nameLabel.findColour (juce::Label::textColourId).withAlpha (TrackTint::markInk); ink != kindIconColour)
        {
            kindIcon->replaceColour (kindIconColour, ink);
            kindIconColour = ink;
        }

        drawIconWithin (g, *kindIcon, kindIconArea.toFloat().withSizeKeepingCentre (kindIconSize, kindIconSize));
    }
}

void TrackHeader::resized()
{
    // Along the right edge, as tall as the row (above its border), how loud it plays now, as FL Studio shows it: on every row
    // but the master's, collapsed ones' too.
    peak.setVisible (! isMaster());
    peak.setBounds (getLocalBounds().withTrimmedBottom (1).removeFromRight (PeakBarTint::width).reduced (0, TrackStrip::inset));

    auto area = getLocalBounds()
                    .withTrimmedLeft (getTrackStripsWidth (row) + Space::s)
                    .withTrimmedRight (PeakBarTint::width + Space::xs)
                    .withTrimmedBottom (1);
    // The name and the switches in a row as tall as a control, which leaves what an armed track records room under it in a
    // track of TrackHeight::standard.
    auto top = area.removeFromTop (juce::jmin (area.getHeight(), controlHeight));

    // The switches shrink to fit a collapsed row. A row shorter than that has room only for the name. The master's row
    // has its name only, for its lanes.
    const auto size = juce::jmin (buttonSize, top.getHeight() - 2);
    const auto roomForButtons = size >= minButtonSize;
    muteSolo.setVisible (roomForButtons && ! isMaster());
    arm.setVisible (roomForButtons && ! isMaster() && arm.isShown());
    frozenButton.setVisible (roomForButtons && row.frozen);

    if (roomForButtons)
    {
        if (! isMaster())
        {
            // Mute and solo at the right end, its light small, as FL Studio's mute switch is, but large to click (24 pixels,
            // WCAG 2.2's target size, where the row has room).
            const auto switchSize = juce::jmin (SwitchTint::trackHitSize, top.getHeight());
            muteSolo.setBounds (top.removeFromRight (switchSize).withSizeKeepingCentre (switchSize, switchSize));
            top.removeFromRight (Space::xs);

            // The arm as large as mute and solo beside it, so that their lights are one size (getLampLight()).
            if (arm.isVisible())
            {
                arm.setBounds (top.removeFromRight (switchSize).withSizeKeepingCentre (switchSize, switchSize));
                top.removeFromRight (Space::xs);
            }
        }

        if (row.frozen)
        {
            frozenButton.setBounds (top.removeFromRight (size).withSizeKeepingCentre (size, size));
            top.removeFromRight (Space::xs);
        }
    }

    kindIconArea =
        kindIcon != nullptr && getWidth() >= kindIconRoom ? top.removeFromLeft ((int) kindIconSize + Space::xs) : juce::Rectangle<int>();
    nameLabel.setBounds (top);

    // Under the name, while the track is armed and has room for it: what it records.
    const auto inputHeight = juce::roundToInt (TextSize::small) + Space::xs;
    inputLabel.setVisible (inputLabel.getText().isNotEmpty() && area.getHeight() >= inputHeight);
    inputLabel.setBounds (area.removeFromTop (inputHeight));
}

void TrackHeader::showArmedInput()
{
    inputLabel.setText (describeArmedInput (context, row.id), juce::dontSendNotification);
    updateColours(); // in the danger colour while Record records onto it
    resized();
}

void TrackHeader::mouseMove (const juce::MouseEvent& e)
{
    // The bottom edge sizes the track; the colour strip opens its colour menu, lit under the pointer, a hand over it.
    const auto onEdge = ! isMaster() && isOnResizeEdge (e.getPosition());
    const auto onColour = ! isMaster() && ! onEdge && getColourHitArea().contains (e.getPosition());
    setMouseCursor (onEdge     ? juce::MouseCursor::UpDownResizeCursor
                    : onColour ? juce::MouseCursor::PointingHandCursor
                               : juce::MouseCursor::NormalCursor);

    if (std::exchange (overColour, onColour) != onColour)
        repaint (getColourArea());
}

void TrackHeader::mouseExit (const juce::MouseEvent&)
{
    if (std::exchange (overColour, false))
        repaint (getColourArea());
}

void TrackHeader::mouseDown (const juce::MouseEvent& e)
{
    gesture = nullptr;

    // The master's row only names the lanes under it: no selecting, moving, resizing or renaming it.
    if (isMaster())
    {
        if (e.mods.isPopupMenu())
            owner.showTrackMenu (row.id);

        return;
    }

    if (isOnResizeEdge (e.getPosition()) && ! e.mods.isPopupMenu())
    {
        // Alt-click resets the height, as in FL Studio.
        if (e.mods.isAltDown())
        {
            setShownTrackHeight (context, row.id, TrackHeight::standard);
            owner.trackHeightChanged();
            return;
        }

        gesture = std::make_unique<TimelineGesture>();
        gesture->begin (std::make_unique<ResizeTrack> (*this));
        return;
    }

    if (e.mods.isPopupMenu())
    {
        if (! selected)
            owner.trackClicked (row.id, {});

        owner.showTrackMenu (row.id);
        return;
    }

    if (getColourHitArea().contains (e.getPosition()))
    {
        if (! selected)
            owner.trackClicked (row.id, {});

        owner.showColourMenu (row.id, *this);
        return;
    }

    // Clicking a selected track keeps the selection, so that all of it can be dragged; without a drag, the click selects
    // this track alone when the mouse goes up.
    gesture = std::make_unique<TimelineGesture>();
    gesture->propose (std::make_unique<MoveTracks> (*this));
    plainPress = ! (e.mods.isCommandDown() || e.mods.isShiftDown());

    if (selected && ! (e.mods.isCommandDown() || e.mods.isShiftDown()))
        gesture->clickOnMouseUp = true;
    else
        owner.trackClicked (row.id, e.mods);
}

void TrackHeader::mouseDrag (const juce::MouseEvent& e)
{
    if (gesture != nullptr && gesture->startIfFarEnough (e))
        gesture->move (e);
}

void TrackHeader::mouseUp (const juce::MouseEvent& e)
{
    if (gesture == nullptr)
        return;

    // A click, or the tracks put where the drag took them; the cursor back from the moving hand, unless the drag sized the track.
    const auto ended = std::move (gesture);

    if (ended->isPending())
    {
        if (ended->clickOnMouseUp)
            owner.trackClicked (row.id, {});

        // A click, not a drag: what shows the track in detail may show it.
        if (std::exchange (plainPress, false))
            owner.headerPicked (row.id);

        return;
    }

    plainPress = false;

    const auto resized = dynamic_cast<const ResizeTrack*> (ended->getDrag()) != nullptr;
    ended->finish (e);

    if (! resized)
        setMouseCursor (juce::MouseCursor::NormalCursor);
}

void TrackHeader::focusOfChildComponentChanged (FocusChangeType cause)
{
    if (cause == focusChangedByTabKey && hasKeyboardFocus (true))
        owner.headerFocusedByKeys (row.id);
}

void TrackHeader::mouseDoubleClick (const juce::MouseEvent& e)
{
    // The bottom edge resets the height; anywhere else, the track collapses or expands (the master's lanes do).
    if (! isMaster() && isOnResizeEdge (e.getPosition()))
    {
        setShownTrackHeight (context, row.id, TrackHeight::standard);
        owner.trackHeightChanged();
        return;
    }

    if (nameLabel.isBeingEdited())
        return;

    // One that only takes in others is as thin at first without being collapsed: it gets a row's height.
    if (row.takesInOnly && ! row.savedHeight.has_value())
    {
        setShownTrackHeight (context, row.id, TrackHeight::standard);
        owner.trackHeightChanged();
        return;
    }

    setCollapsed (context, row.id, ! row.collapsed);
}
} // namespace phazite::ui
