// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TrackHeader.h"
#include "TrackHeights.h"
#include "model/mixer/MixerModel.h"
#include "player/mixer/PlayedLevels.h"
#include "player/transport/RecordingModel.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Popups.h"
#include "ui/theme/TrackHue.h"
#include "ui/timeline/TimelineGesture.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <utility>

#include <PhaziteText/ui-playlist.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::playlist::trackHeader;

namespace
{
    constexpr int resizeEdgeHeight = 5; // the bottom edge, which resizes the track when dragged
    constexpr float kindIconSize = 14.0f;
    constexpr int kindIconRoom = 180;                        // a header narrower than this gives its kind's icon's room to its name
    constexpr int switchHeight = TrackHeight::collapsed - 1; // each switch's at every height of a row: a thin one's, above its line
    constexpr float inputAlpha = 0.75f;                      // what an armed track records is in the header's ink, a little muted
    constexpr int lineHeight = 15;                           // under the name: what an armed track records, and the volume
    constexpr int leastVolumeWidth = 48;                     // none narrower, in a header with folders before it and words
    constexpr int volumeWidthBesideInput = 64;               // what an input's meter leaves it, where there is room
    constexpr double looksPerSecond = 15.0;                  // at what tells a header nothing (lookAtUse)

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
// The track's volume on the row in use, a slim fader as the inspector's. It comes under a pointer that is on the header for
// something else, so only a drag along it is its own, and the fader hears of a press only then: held, it would write the
// volume's automation. A click selects the track, a double-click folds the row and a drag up or down moves the tracks, as
// anywhere else on the header, and the wheel scrolls the rows. The keys a press gives it, for Escape to take its drag back,
// go to the tracks as the mouse goes up, where the arrow keys nudge clips and turn no volume.
struct TrackHeader::Volume : public Fader,
                             private DisplayTicker::Display
{
    explicit Volume (TrackHeader& h)
        : Fader (Direction::horizontal, words::volume::title, decibelsToFaderPosition (0.0f)),
          Display (static_cast<juce::Component&> (*this)),
          header (h)
    {
        setSlim (*this);
        showAsDecibels (*this);
        setPopsUpUnderPointer (false); // on its way elsewhere; resting there, the tip has the level
        setScrollWheelEnabled (false);
        tick();
    }

    ~Volume() override { setLookAndFeel (nullptr); }

    void tick() override
    {
        // A folder's is another parameter once it is mixed as a bus, or no more. A track just deleted has none: its header goes
        // as the playlist hears of it, and a fader disabled before that would drop the keyboard's focus rather than hand it on.
        if (! parameter.isValid())
        {
            parameter = getVolume (header.context, header.row.id);

            if (! parameter.isValid())
                return;

            attachment.setParameter (getVolume (header.context, header.row.id));
            setDoubleClickReturnValue (false, getDoubleClickReturnValue()); // a press with Alt held would put it back too
        }

        attachment.update();
    }

    juce::String getTooltip() override { return words::volume::tip (getTextFromValue (getValue())); }

    // While a value is typed over it, or the keyboard's focus is on it, the row stays in use.
    bool isHeld() const { return opensField || getValueField() != nullptr || hasKeyboardFocus (true); }

    void mouseMove (const juce::MouseEvent& e) override
    {
        Fader::mouseMove (e);
        header.owner.pointerMovedOnHeaders (e);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            showMenu();
            return;
        }

        press = Press::click;
        pressed.emplace (e);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (press == Press::click && TimelineGesture::isPastDragThreshold (e))
        {
            const auto along = e.getDistanceFromDragStartX();

            if (std::abs (along) < std::abs (e.getDistanceFromDragStartY()))
            {
                giveToHeader();
            }
            else
            {
                // Pressed where the drag began, so that the value goes on from where it was.
                const auto way = (float) (along > 0 ? TimelineGesture::dragThreshold : -TimelineGesture::dragThreshold);
                press = Press::volume;
                Fader::mouseDown (pressed->withNewPosition (pressed->position.translated (way, 0.0f)));
            }
        }

        if (press == Press::volume)
            Fader::mouseDrag (e);
        else if (press == Press::header)
            header.mouseDrag (e.getEventRelativeTo (&header));
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (press == Press::click)
            giveToHeader();

        const auto ended = std::exchange (press, Press::none);

        if (ended == Press::volume)
        {
            Fader::mouseUp (e);
            header.owner.headerLetKeysGo();
        }
        else if (ended == Press::header)
        {
            auto& playlist = header.owner;
            header.mouseUp (e.getEventRelativeTo (&header));
            playlist.headerLetKeysGo();
        }
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        press = Press::none; // the second press's: it does nothing more
        header.owner.headerLetKeysGo();
        header.mouseDoubleClick (e.getEventRelativeTo (&header));
    }

    void focusGained (FocusChangeType cause) override
    {
        Fader::focusGained (cause);

        // Back from a value typed through its menu, a message later, out of what gave them back.
        if (std::exchange (keysGoBack, false) && cause == focusChangedDirectly)
            juce::MessageManager::callAsync (
                [safe = juce::Component::SafePointer<Volume> (this)]
                {
                    if (safe != nullptr)
                        safe->header.owner.headerLetKeysGo();
                });
    }

    juce::PopupMenu makeMenu()
    {
        return makeParameterMenu (parameter, *this,
                                  [safe = juce::Component::SafePointer<Volume> (this)]
                                  {
                                      if (safe != nullptr)
                                          safe->typeValue();
                                  });
    }

private:
    TrackHeader& header;
    ParameterHandle parameter; // its menu's
    ParameterAttachment attachment { *this };

    // What the press is: a click until the mouse moves far enough, then the volume's drag or the header's.
    enum class Press
    {
        none,
        click,
        volume,
        header
    };

    Press press = Press::none;
    std::optional<juce::MouseEvent> pressed; // as it was, for what takes it
    bool opensField = false, keysGoBack = false;

    void giveToHeader()
    {
        press = Press::header;
        header.mouseDown (pressed->getEventRelativeTo (&header));
    }

    void showMenu()
    {
        // The keys go first, as the menu gives them back to what had them as it opened.
        header.owner.headerLetKeysGo();
        makeMenu().showMenuAsync (getContextMenuOptions (*this));
    }

    void typeValue()
    {
        // The menu closed with the pointer elsewhere may have hidden it: it shows again, as the field opens over it only then.
        const juce::ScopedValueSetter<bool> holding (opensField, true);
        header.updateInUse();
        keysGoBack = true;
        showValueField();
    }
};

//==============================================================================
TrackHeader::TrackHeader (Owner& o, ProjectContext& projectContext, const TrackRow& shown)
    : owner (o),
      context (projectContext),
      row (shown),
      muteSolo (projectContext),
      arm (projectContext),
      frozenButton (projectContext),
      lookAtUse (static_cast<juce::Component&> (*this), looksPerSecond,
                 [this]
                 {
                     arm.look();
                     updateInUse();
                 })
{
    // It fills itself (paint()), so that what is behind it needn't repaint with it, as its level bar does many times a second
    // while the song plays.
    setOpaque (true);

    setDescription (isMaster() ? words::masterDescription : isFolder() ? words::folderDescription : words::description);

    // The header handles clicks on the name; the text field gets them while renaming.
    nameLabel.setTitle (words::nameTitle);
    nameLabel.setFont (juce::FontOptions (TextSize::body));
    nameLabel.setInterceptsMouseClicks (false, true);
    nameLabel.setText (row.name, juce::dontSendNotification);
    nameLabel.onTextChange = [this] { renameTrack (context, row.id, nameLabel.getText()); }; // empty: as it is called without one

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

    // The Tab key's way through its controls, from the switch every header has: the arm and the volume, which show as the keys
    // reach it, are then still ahead of them.
    muteSolo.setExplicitFocusOrder (1);
    arm.setExplicitFocusOrder (2);
    frozenButton.setExplicitFocusOrder (3);

    setTitle (getAccessibleName()); // what screen readers call the header
    updateColours();
}

TrackHeader::~TrackHeader()
{
    removeAllChildren(); // while it is whole (InUse.h)
}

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
        updateInUse();
        resized();
        repaint();
    }
}

void TrackHeader::updateInUse()
{
    const auto used = use.isInUse();
    const auto held = volume != nullptr && volume->isHeld();

    if (const auto now = ! isMaster() && (selected || used || held); inUse != now)
    {
        inUse = now;
        resized();
    }
}

ValueSlider* TrackHeader::getVolumeFader() const noexcept
{
    return volume.get();
}

juce::PopupMenu TrackHeader::makeVolumeMenu()
{
    return volume != nullptr ? volume->makeMenu() : juce::PopupMenu();
}

void TrackHeader::placeVolume (juce::Rectangle<int> area)
{
    if (volume == nullptr && ! area.isEmpty())
    {
        volume = std::make_unique<Volume> (*this);
        volume->setExplicitFocusOrder (4);
        addChildComponent (*volume);
        updateVolumeLook();
    }

    if (volume == nullptr)
        return;

    // As it is now before it shows: hidden, it followed nothing.
    if (! area.isEmpty() && ! volume->isVisible())
        volume->tick();

    volume->setBounds (area);
    volume->setVisible (! area.isEmpty());
}

void TrackHeader::updateVolumeLook()
{
    if (volume != nullptr)
        volume->setLookAndFeel (findLiftedLook (*volume, selected     ? std::optional (Lift::selected)
                                                         : shownBelow ? std::optional (Lift::shown)
                                                                      : std::nullopt));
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

    if (! row.takesInOnly)
        return row.name;

    const auto padOf = getPadSourceName (context, row.id);
    return padOf.isNotEmpty() ? juce::String (words::names::pad (row.name, padOf)) : juce::String (words::names::takesInOthers (row.name));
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
    updateVolumeLook();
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
    return canSetTrackHeight (row) && ! owner.isShrunk (row.id) && position.y >= getHeight() - resizeEdgeHeight;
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

    // Mute and solo at the right end, the arm of a track that records beside it, then a frozen one's snowflake: each one size
    // at every height of a row, a thin row's (the owner, 2026-12-22: "the on/off button should not be changing sizes"), its key
    // or its light small in the middle (PowerSwitch.h: getSwitchKey()), and as wide to click as every switch (WCAG 2.2's target
    // size). None on the master's row, which has its name only, for its lanes.
    // The arm, at rest, only while it is on.
    muteSolo.setVisible (! isMaster());
    arm.setVisible (! isMaster() && arm.isShown() && (inUse || arm.getToggleState()));
    frozenButton.setVisible (row.frozen);

    for (auto* each : std::initializer_list<juce::Component*> { &muteSolo, &arm, &frozenButton })
        if (each->isVisible())
            each->setBounds (top.removeFromRight (SwitchTint::trackHitSize)
                                 .withSizeKeepingCentre (SwitchTint::trackHitSize, juce::jmin (switchHeight, top.getHeight())));

    top.removeFromRight (Space::xs);

    kindIconArea =
        kindIcon != nullptr && getWidth() >= kindIconRoom ? top.removeFromLeft ((int) kindIconSize + Space::xs) : juce::Rectangle<int>();
    nameLabel.setBounds (top);

    // Under the name, where the row has room for a line: what the track records, while it is armed, and how loud an input comes
    // in; and after them, on the row in use, its volume, up to under the switches' right end.
    const auto hasLine = area.getHeight() >= lineHeight;
    auto line = hasLine ? area.removeFromTop (lineHeight) : juce::Rectangle<int>();
    inputLabel.setVisible (hasLine && inputLabel.getText().isNotEmpty());

    if (inputLabel.isVisible())
        inputLabel.setBounds (line.removeFromLeft (juce::GlyphArrangement::getStringWidthInt (inputLabel.getFont(), inputLabel.getText())
                                                   + inputLabel.getBorderSize().getLeftAndRight()));

    line.removeFromRight (Space::xs);
    placeInputMeter (line);
    placeVolume (inUse && line.getWidth() >= leastVolumeWidth ? line : juce::Rectangle<int>());
}

void TrackHeader::placeInputMeter (juce::Rectangle<int>& line)
{
    if (inputMeter == nullptr)
        return;

    // What it leaves the volume it leaves whether that shows or not, so that it stays as it is as the row comes into use. Where
    // there isn't room for both, it has all of it: what comes in too loud is recorded so, and the volume is in the mixer too.
    const auto room = line.getWidth();
    const auto beside = room - Space::s - volumeWidthBesideInput;
    const auto both = InputMeterTint::leastWidth + Space::s + leastVolumeWidth;
    const auto width = juce::jlimit (InputMeterTint::leastWidth, InputMeterTint::mostWidth, room >= both ? beside : room);
    inputMeter->setVisible (isArmed (context, row.id) && room >= InputMeterTint::leastWidth);

    if (inputMeter->isVisible())
    {
        inputMeter->setBounds (line.removeFromLeft (width));
        line.removeFromLeft (Space::s);
    }
}

void TrackHeader::showArmedInput()
{
    inputLabel.setText (describeArmedInput (context, row.id), juce::dontSendNotification);

    if (inputMeter == nullptr && isArmed (context, row.id))
    {
        inputMeter = std::make_unique<InputMeter>();
        inputMeter->setSource (getInputLevel (context, row.id));
        inputMeter->onPutOut = [this] { lightPutOut = true; };
        inputMeter->onContextMenu = [this] { openTrackMenu(); };
        addChildComponent (*inputMeter);
    }

    updateColours(); // in the danger colour while Record records onto it
    resized();
}

void TrackHeader::mouseMove (const juce::MouseEvent& e)
{
    owner.pointerMovedOnHeaders (e);

    // The bottom edge sizes the track; the colour strip opens its colour menu, lit under the pointer, a hand over it.
    const auto onEdge = isOnResizeEdge (e.getPosition());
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

void TrackHeader::openTrackMenu()
{
    if (! selected)
        owner.trackClicked (row.id, {});

    owner.showTrackMenu (row.id);
}

void TrackHeader::mouseDown (const juce::MouseEvent& e)
{
    gesture = nullptr;

    // The second press of a double-click whose first put the input's light out was meant for the light too.
    if (e.getNumberOfClicks() < 2)
        lightPutOut = false;
    else if (lightPutOut)
        return;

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
            setShownTrackHeight (context, row.id, getInitialTrackHeight (row));
            owner.trackHeightChanged();
            return;
        }

        gesture = std::make_unique<TimelineGesture>();
        gesture->begin (std::make_unique<ResizeTrack> (*this));
        return;
    }

    if (e.mods.isPopupMenu())
    {
        openTrackMenu();
        return;
    }

    if (getColourHitArea().contains (e.getPosition()) && ! owner.isWhereLastFolded (e))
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
    use.focusChanged (cause);
    updateInUse();

    if (cause == focusChangedByTabKey && hasKeyboardFocus (true))
        owner.headerFocusedByKeys (row.id);
}

void TrackHeader::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (lightPutOut)
        return; // the light's (mouseDown())

    // Where the last one was, it is for the row that one was for. Else the bottom edge resets the height, and anywhere else the
    // track collapses or expands (the master's lanes do).
    if (! nameLabel.isBeingEdited() && owner.putBackLastFolded (e))
        return;

    if (isOnResizeEdge (e.getPosition()))
    {
        setShownTrackHeight (context, row.id, getInitialTrackHeight (row));
        owner.trackHeightChanged();
        return;
    }

    if (! nameLabel.isBeingEdited())
        owner.headerDoubleClicked (row.id, e);
}
} // namespace phazite::ui
