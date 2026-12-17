// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TrackHeader.h"
#include "TrackHeights.h"
#include "model/mixer/FreezeModel.h"
#include "model/mixer/MixerModel.h"
#include "model/transport/RecordingModel.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/TrackHue.h"
#include "ui/timeline/TimelineGesture.h"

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
    constexpr int kindIconRoom = 180;   // a header narrower than this gives its folder's or return's icon's room to its name
    constexpr float inputAlpha = 0.75f; // what an armed track records is in the header's ink, a little muted

    juce::Colour getHeaderTint (const juce::Component& component, TrackColourKey colour, float tint)
    {
        return getPalette (component).surface.interpolatedWith (getTrackHue (colour, component), tint);
    }
} // namespace

int getTrackStripsWidth (const TrackRow& row)
{
    return row.depth * TrackStrip::indent + TrackStrip::width;
}

void paintTrackStrips (juce::Graphics& g, const juce::Component& component, const TrackRow& row)
{
    // Each folder's column, in its header's tint, with its rail down the left, as a bracket round its tracks: the rails meet
    // from row to row, so they run over the rows' bottom borders.
    const auto height = component.getHeight();
    auto x = 0;

    for (const auto colour : row.folderColours)
    {
        g.setColour (getHeaderTint (component, colour, TrackTint::header));
        g.fillRect (x, 0, TrackStrip::indent, height);
        g.setColour (getTrackHue (colour, component));
        g.fillRect (x, 0, TrackStrip::width, height);
        x += TrackStrip::indent;
    }

    g.setColour (getTrackHue (row.colour, component));
    g.fillRect (x, 0, TrackStrip::width, height);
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
      frozenButton (words::unfreeze, Icon::frozen)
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

    // While the track is frozen, a snowflake that plays it live again.
    setButtonIntent (frozenButton, ButtonIntent::act);
    frozenButton.setQuiet (true);
    frozenButton.setMouseClickGrabsKeyboardFocus (false);
    frozenButton.onClick = [this] { unfreezeTrack (context, row.id); };

    // How loud it plays now, beside its switch; the master's row only names its lanes, and a plain folder has no sound of its own.
    if (! isMaster())
        peak.setSource (getLevel (context, row.id));

    for (auto* c : std::initializer_list<juce::Component*> { &nameLabel, &muteSolo, &peak })
        addAndMakeVisible (c);

    addChildComponent (frozenButton);
    addChildComponent (arm);
    addChildComponent (inputLabel);
    updateFrozenButton();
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

    if (row.collapsed != before.collapsed)
    {
        updateKindIcon();
        repaint();
    }

    if (row.frozen != before.frozen || row.name != before.name)
    {
        updateFrozenButton();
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
    else if (row.kind == TrackType::returnTrack)
        kindIcon = createIcon (Icon::returnTrack);

    kindIconColour = juce::Colour (madeIconColour); // as it is drawn
}

void TrackHeader::updateFrozenButton()
{
    frozenButton.setTooltip (words::frozen (row.name));
}

juce::String TrackHeader::getAccessibleName() const
{
    if (isFolder())
        return words::names::folder (row.name);

    return row.kind == TrackType::returnTrack ? juce::String (words::names::returnTrack (row.name)) : row.name;
}

juce::Colour TrackHeader::getBackground() const
{
    // In the track's color, which runs on through its row in the playlist; more of it while selected, and between the two
    // while the lower panel shows its devices without its being selected.
    return getHeaderTint (*this, row.colour,
                          selected     ? TrackTint::selectedHeader
                          : shownBelow ? TrackTint::shownHeader
                                       : TrackTint::header);
}

void TrackHeader::updateColours()
{
    // Black or white, whichever reads better on the track's color; what it records a little muted, or in the danger colour
    // while Record records onto it.
    const auto ink = getInkFor (getBackground());
    nameLabel.setColour (juce::Label::textColourId, ink);
    inputLabel.setColour (juce::Label::textColourId,
                          isRecordingOnto (context, row.id) ? getPalette (*this).danger : ink.withAlpha (inputAlpha));
    // The arm's sign and a muted track's light while off: in the ink too, muted, as they read on every track colour.
    muteSolo.setMarkInk (ink);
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
    return getLocalBounds().withTrimmedLeft (getTrackStripsWidth (row) - TrackStrip::width).withWidth (TrackStrip::width);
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
    const auto& p = getPalette (*this);
    const auto background = getBackground();
    auto area = getLocalBounds().withTrimmedLeft (getTrackStripsWidth (row));

    g.setColour (background);
    g.fillRect (area);
    paintTrackStrips (g, *this, row);

    if (overColour)
    {
        g.setColour (p.textBright.withAlpha (TrackStrip::hoverWash));
        g.fillRect (getColourArea());
    }

    // A folder's or a return's icon, before its name, in the header's ink, muted as its other secondary marks.
    if (kindIcon != nullptr && ! kindIconArea.isEmpty())
    {
        if (const auto ink = getInkFor (background).withAlpha (TrackTint::markInk); ink != kindIconColour)
        {
            kindIcon->replaceColour (kindIconColour, ink);
            kindIconColour = ink;
        }

        drawIconWithin (g, *kindIcon, kindIconArea.toFloat().withSizeKeepingCentre (kindIconSize, kindIconSize));
    }

    // Right of the strips, so that the folders' rails and the track's own color run on into the rows below.
    g.setColour (p.border);
    g.fillRect (area.removeFromBottom (1));
}

void TrackHeader::paintOverChildren (juce::Graphics& g)
{
    // A selected track's header outlined in its ink, and one whose devices the lower panel shows more thinly, so that whose
    // devices show below tells at a glance in every track colour: the tints alone are a shade apart. Inside the strips and the
    // peak bar, over the name.
    const auto outline = selected ? TrackTint::selectedOutline : shownBelow ? TrackTint::shownOutline : 0.0f;

    if (outline <= 0.0f)
        return;

    const auto area = getLocalBounds()
                          .withTrimmedLeft (getTrackStripsWidth (row))
                          .withTrimmedRight (peak.isVisible() ? PeakBarTint::width : 0)
                          .withTrimmedBottom (1)
                          .toFloat();
    g.setColour (getInkFor (getBackground()));
    g.drawRect (area, outline);
}

void TrackHeader::resized()
{
    // Along the right edge, as tall as the row (above its border), how loud it plays now, as FL Studio shows it: on every row
    // but the master's, collapsed ones' too.
    peak.setVisible (! isMaster());
    peak.setBounds (getLocalBounds().withTrimmedBottom (1).removeFromRight (PeakBarTint::width));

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

    if (! nameLabel.isBeingEdited())
        setCollapsed (context, row.id, ! row.collapsed);
}
} // namespace phazite::ui
