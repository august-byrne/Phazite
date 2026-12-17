// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DrumRows.h"
#include "PianoRollParts.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/mixer/MixerModel.h"
#include "ui/devices/DeviceMenus.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-pianoroll.h>
#include <PhaziteText/units.h>
#include <algorithm>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::pianoroll;
namespace units = ::phazite::text::units;

namespace
{
    constexpr int keysWidth = 72;
    constexpr int selectHintWidth = 360; // what to select, over the empty rows: no wider than a line reads

    // How much the row's settings are needed where it is too narrow for them all (ToolRow.h): the button that asks for an
    // instrument most, as without one the notes make no sound; the key, the chord stamp and ghost notes after the tools with no
    // other way to them, and before Select and Zoom, which Ctrl+drag and the wheel do too.
    constexpr int instrumentPriority = 95, keyPriority = 48, chordPriority = 46, ghostPriority = 44;
    constexpr int transformBarHeight = 40;
    constexpr int minRowHeight = 6, maxRowHeight = 32;
    constexpr int minimumNotesHeight = 48; // what dragging the velocity lane taller leaves the notes
    constexpr int velocityEdgeHeight = 6;  // the line between them takes a drag this tall
    constexpr int chevronSize = 16;        // the velocity lane's, which folds it

    // A clip opens zoomed to show it with a quarter of its length after it to draw on, and at least two bars of 4/4, but
    // never smaller than the editors' usual zoom, so that a quarter-beat note is wide enough to grab.
    constexpr double minimumBeatsShown = 8.0, roomAfterClips = 0.25;
    constexpr int minimumWidthToFit = 100; // pixels: narrower, the editor isn't laid out yet
} // namespace

//==============================================================================
// The line between the notes and the velocity lane: a drag up or down sizes the lane, as Ableton Live's lanes are sized by
// the divider over them, and a double-click puts it back at its first height.
struct PianoRoll::VelocityEdge : public juce::Component
{
    explicit VelocityEdge (PianoRoll& r)
        : roll (r)
    {
        setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
        setTitle (words::pianoRoll::velocityEdge::title);
        setHelpText (words::pianoRoll::velocityEdge::help);
    }

    void mouseDown (const juce::MouseEvent&) override { heightAtPress = roll.velocityHeight; }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        roll.velocityHeight = roll.clampVelocityHeight (heightAtPress - e.getDistanceFromDragStartY());
        roll.resized();
    }

    void mouseUp (const juce::MouseEvent&) override { roll.velocityLaneChanged(); }

    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        roll.velocityHeight = defaultVelocityHeight;
        roll.resized();
        roll.velocityLaneChanged();
    }

    PianoRoll& roll;
    int heightAtPress = defaultVelocityHeight;
};

//==============================================================================
PianoRoll::PianoRoll (CommandBridge& bridge, ProjectContext& projectContext)
    : TimelineEditor (bridge, projectContext, GridOwner::pianoRoll),
      context (projectContext),
      selection (projectContext.getSongSelection()),
      instrumentButton (words::pianoRoll::instrument::title),
      keyButton (words::pianoRoll::row::keyName),
      chordButton (words::pianoRoll::row::chordStamp),
      ghostButton (words::pianoRoll::row::ghostNotes, Icon::ghost),
      velocityFoldButton (words::pianoRoll::velocityFold::title, Icon::expanded),
      velocityEdge (std::make_unique<VelocityEdge> (*this)),
      keys (std::make_unique<Keys> (*this)),
      grid (std::make_unique<NoteGrid> (*this)),
      velocityLane (std::make_unique<VelocityLane> (*this)),
      controlLane (std::make_unique<ControlLaneView> (*this)),
      laneButton (std::make_unique<LaneButton>()),
      transformBar (std::make_unique<TransformBar> (*this))
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::pianoRoll::title);
    setComponentID ("pianoRoll"); // what lessons point at (Lessons::Step::target)
    toolRow.setTitle (words::pianoRoll::toolsTitle);

    // The notes being edited stay in view while the song plays (the owner's choice, 2026-10-16); View > Follow
    // Playback turns following on, as the playlist has it.
    setFollowingPlayback (false);

    // The More menu at the end of the tab row's tools, after what of them doesn't fit: what a click adds, then the notes' menu.
    toolRow.setMoreItems (
        [this] (juce::PopupMenu& menu)
        {
            menu.addSubMenu (words::pianoRoll::more::nextNoteMenu (describeNextNote()), makeNextNoteMenu(), getTrack().isValid());
            menu.addSeparator();
            grid->addMenuItems (menu);
        },
        words::pianoRoll::more::tooltip);

    // The row's settings, after the tools. First, only while the track shown has no instrument, a button that chooses one, in
    // the warning colour: its notes make no sound. (With one, the Devices tab beside this one shows it.)
    setButtonIntent (instrumentButton, ButtonIntent::open);
    instrumentButton.setTitle (words::pianoRoll::instrument::title);
    instrumentButton.setTooltip (words::pianoRoll::instrument::tooltip);
    instrumentButton.onClick = [this]
    {
        if (const auto track = getTrack(); track.isValid())
            showInstrumentMenu (context, track, instrumentButton);
    };

    keyButton.onClick = [this]
    {
        if (auto menu = makeKeyMenu(); menu.getNumItems() > 0)
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&keyButton));
    };
    chordButton.onClick = [this] { makeChordMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&chordButton)); };

    // Ghost notes' switch runs its command, so the palette, the keys and the button agree. (Drum mode has no button: it comes
    // with drum tracks, and the notes' menu has it.)
    setButtonIntent (ghostButton, ButtonIntent::toggle);
    ghostButton.setClickingTogglesState (true);
    ghostButton.setQuiet (true);
    ghostButton.onClick = [this] { getCommands().invoke ("pianoRoll.ghostNotes"); };

    for (auto* button : std::initializer_list<juce::Button*> { &instrumentButton, &keyButton, &chordButton, &ghostButton })
        button->setMouseClickGrabsKeyboardFocus (false); // Space still plays after a click, as after one on the tools

    toolRow.add (
        { .control = &instrumentButton,
          .getWidth = [this] { return instrumentButton.getBestWidthForHeight (ToolRowTint::button); },
          .addToMenu = [this] (juce::PopupMenu& menu)
          { menu.addSubMenu (words::pianoRoll::instrument::menu, makeInstrumentMenu (context, getTrack(), toolRow.getMoreButton())); },
          .priority = instrumentPriority,
          .gapBefore = ToolRowTint::groupGap,
          .isWanted = [this] { return lacksInstrument(); } });
    toolRow.add (
        { .control = &keyButton,
          .getWidth = [this] { return keyButton.getIdealWidth(); },
          .addToMenu = [this] (juce::PopupMenu& menu) { menu.addSubMenu (keyButton.getButtonText(), makeKeyMenu(), getTrack().isValid()); },
          .priority = keyPriority,
          .gapBefore = ToolRowTint::groupGap });
    toolRow.add ({ .control = &chordButton,
                   .getWidth = [this] { return chordButton.getIdealWidth(); },
                   .addToMenu = [this] (juce::PopupMenu& menu)
                   { menu.addSubMenu (chordButton.getButtonText(), makeChordMenu(), getTrack().isValid()); },
                   .priority = chordPriority,
                   .gapBefore = ToolRowTint::gap });
    toolRow.add ({ .control = &ghostButton,
                   .getWidth = [] { return ToolRowTint::button; },
                   .addToMenu = [this] (juce::PopupMenu& menu) { addCommandItems (menu, getCommands(), { "pianoRoll.ghostNotes" }); },
                   .priority = ghostPriority,
                   .gapBefore = ToolRowTint::gap });

    // Which clips, and where in the song, in the corner over the keys; and what to select, over the rows while none shows.
    clipLabel.setJustificationType (juce::Justification::centredLeft);
    clipLabel.setFont (juce::FontOptions (TextSize::small));
    clipLabel.setMinimumHorizontalScale (1.0f); // a long name ends in "...", whole in its tooltip
    clipLabel.setTitle (words::pianoRoll::clipsTitle);
    setThemeColour (clipLabel, juce::Label::textColourId, &Palette::textMuted);
    selectHint.setText (words::pianoRoll::selectHint, juce::dontSendNotification);
    selectHint.setFont (juce::FontOptions (TextSize::body));
    selectHint.setJustificationType (juce::Justification::centredTop);
    selectHint.setInterceptsMouseClicks (false, false);
    setThemeColour (selectHint, juce::Label::textColourId, &Palette::textMuted);
    addAndMakeVisible (clipLabel);
    addAndMakeVisible (keys.get());

    // The lane under the notes folds by its chevron to a thin row, and sizes by its edge; its chooser, by the chevron (under it
    // while the lane is open, beside it folded: placeLaneControls()), picks what it shows.
    setButtonIntent (velocityFoldButton, ButtonIntent::toggle);
    velocityFoldButton.setBare (true); // a disclosure chevron: no wash in the card's corner
    velocityFoldButton.setMouseClickGrabsKeyboardFocus (false);
    velocityFoldButton.onClick = [this] { setVelocityFolded (! velocityFolded); };
    showFoldState();
    addAndMakeVisible (velocityFoldButton);
    laneButton->onClick = [this] { showLaneMenu(); };
    addAndMakeVisible (*laneButton);
    addAndMakeVisible (*velocityEdge);

    // The notes and the lane under them draw the time line, each through a window of its own
    // (TimelineEditor::addTimelinePart()).
    addTimelinePart (*grid);
    addTimelinePart (*velocityLane);
    addTimelinePart (*controlLane);
    addAndMakeVisible (getOverview());

    // The overview of the clips' notes along the time bar's top scrolls and zooms the time line, as the playlist's does, as FL
    // Studio's piano roll has it: no scroll bar under the notes. The rows' scroll bar lies over the notes' right edge, thin and
    // see-through.
    horizontalScrollBar.setVisible (false);
    makeSeeThrough (verticalScrollBar);

    addChildComponent (*transformBar);
    addChildComponent (selectHint); // over the rows, while no track shows
    selection.addChangeListener (this);
    context.addListener (this);
    projectChanged();
}

PianoRoll::~PianoRoll()
{
    stopAudition();
    context.removeListener (this);
    selection.removeChangeListener (this);
    setClips ({}); // lets go of the note selection
}

void PianoRoll::projectChanged()
{
    // The same project again (after a save, say) keeps the view as it is.
    if (shownProject == context.getProjectNumber())
        return;

    // A drag going on ends, what it did staying in the song it did it in: it holds the notes it moves by IDs, which the new
    // project's notes can have too.
    grid->cancelGesture();
    velocityLane->endDrag();
    controlLane->endDrag();

    stopAudition();
    closeTransform();
    setClips ({});
    clipViews.clear(); // another project's clips can have the same IDs
    emptyTrack = {};
    followedTrack.reset();
    shownProject = context.getProjectNumber();
    songVersionHeard = context.getSongVersion();
    showProject();
    updateSettings();
}

void PianoRoll::songChanged (const SongChanges& changes)
{
    // Notes and clips, where they are in time, a track's key or drum rows, the chords whose notes its rows show, and its
    // instrument (its settings show it, and a drum sampler names the rows). A change of clips alone that names none of those
    // shown changes none of that: the ghost notes, the other tracks', are read again where it was on one of those, and the
    // rest of what was read of the song holds. (The tempo map the grid's step is worked out of is taken already: KeptSong,
    // in ui/timeline/KeptSong.h, is told first.)
    const auto shownChanged =
        changes.tempo || changes.tracks || changes.view || changes.devices || changes.chords || (changes.clips && showsAnyOf (changes));

    if (! shownChanged)
    {
        if (changes.clips && ghostsShowAnyOf (changes))
        {
            grid->drawnGhosts.reset();
            grid->repaint();
        }

        keepWhatWasRead (changes.version);
    }
    else
    {
        // Clips that left the song go, and the rest repaints. Bar 1 follows a clip moved in the song.
        const auto trackBefore = shownSong.track;

        if (const auto inSong = getClips(); inSong.size() != clips.size())
            setClips (inSong, true);

        updateTimeOrigin (false);
        clipsChanged();

        // Its clip gone (deleted, or with its track): what the lower panel's track holds, as for a track selected. Its clip moved
        // to another track: the lower panel shows that one. The lower panel's track another with the selection as it was (an
        // Undo or a Redo of a track selected): that one.
        if (const auto track = getTrack(); ! track.isValid())
            followLowerPanel();
        else if (track != trackBefore)
            tellLowerPanel();
        else if (getShownChannel (context) != followedTrack)
            followLowerPanel();
    }

    songVersionHeard = changes.version;
}

bool PianoRoll::showsAnyOf (const SongChanges& changes) const
{
    // A clip shown, or of a track shown without clips, which a clip coming onto it can leave unable to hold notes. (Clips
    // linked to one shown change with it, and are named with it.)
    if (changes.changedClips.any || changes.clipTracks.any)
        return true;

    const auto& named = changes.changedClips.named;

    for (const auto clip : clips)
        if (std::binary_search (named.begin(), named.end(), clip))
            return true;

    const auto& tracks = changes.clipTracks.named;
    return clips.empty() && emptyTrack.isValid() && std::binary_search (tracks.begin(), tracks.end(), emptyTrack);
}

bool PianoRoll::ghostsShowAnyOf (const SongChanges& changes) const
{
    // The ghost notes are the clips' of every track but those shown.
    if (! showGhostNotes || changes.clipTracks.any)
        return showGhostNotes;

    std::vector<TrackID> shownTracks { shownSong.track };

    for (const auto& clip : shownSong.clips)
        shownTracks.push_back (clip.track);

    const auto& tracks = changes.clipTracks.named;
    return std::any_of (tracks.begin(), tracks.end(), [&shownTracks] (TrackID track)
                        { return std::find (shownTracks.begin(), shownTracks.end(), track) == shownTracks.end(); });
}

void PianoRoll::keepWhatWasRead (int version)
{
    // Told of a change that alters nothing it shows, each of what it keeps of the song by the version is kept by the editors'
    // one rule for it (KeptSong::keepIfReadSince()): what was read since the change told before holds at the version
    // the changes end at, and the rest is read again where it is used next. One it doesn't name here is read again too.
    const auto heardBefore = songVersionHeard;

    if (drawnNotes.has_value())
        KeptSong::keepIfReadSince (drawnSongVersion, heardBefore, version);

    if (grid->drawnGhosts.has_value())
        KeptSong::keepIfReadSince (grid->drawnGhosts->songVersion, heardBefore, version);

    if (lanesHeld.has_value())
        KeptSong::keepIfReadSince (lanesHeld->songVersion, heardBefore, version);

    controlLane->keepDrawn (heardBefore, version);
    getKeptSong().keepContentAsAsked (heardBefore, version);
}

void PianoRoll::readShown()
{
    shownSong.clips = getShownClips();
    shownSong.track = getTrack();
    shownSong.key = getTrackKey (context, shownSong.track);
    shownSong.chords = getLaneChords (context);
    shownSongReadAt = context.getSongVersion();
}

void PianoRoll::readShownAfterOwnEdit()
{
    // Its own edit (a note drawn past its clip's end makes the clip longer) shows in the frame it made it, before the song's
    // changes are told: what it can change of what shows, the shown clips (where they are, as a note drawn past one's end makes
    // it longer), read again where the song changed since. Its edits change no track's key, no chord and no clip's track: the
    // rest is read whole as the change is told (songChanged()).
    if (const auto now = context.getSongVersion(); now != shownSongReadAt)
    {
        shownSong.clips = getShownClips();
        shownSongReadAt = now;
        grid->repaint();
        velocityLane->repaint(); // which shows where the clips are too
    }
}

//==============================================================================
void PianoRoll::showClip (ClipID id)
{
    showClips ({ id });
}

void PianoRoll::showClips (const std::vector<ClipID>& toShow)
{
    std::vector<ClipID> midi;

    for (const auto& clip : getNoteClips (context, toShow))
        midi.push_back (clip.id);

    setClips (midi);
}

std::vector<ClipID> PianoRoll::getClips() const
{
    std::vector<ClipID> shown;

    for (const auto& clip : getShownClips())
        shown.push_back (clip.id);

    return shown;
}

std::vector<NoteClip> PianoRoll::getShownClips() const
{
    return getNoteClips (context, clips);
}

TrackID PianoRoll::getTrack() const
{
    if (const auto shown = getShownClips(); ! shown.empty())
    {
        for (const auto& clip : shown)
            if (clip.id == targetClip)
                return clip.track;

        return shown.front().track;
    }

    return canHoldNotes (context, emptyTrack) ? emptyTrack : TrackID();
}

void PianoRoll::showTrack (TrackID track)
{
    // The track's MIDI clip at the playhead, or the one nearest to it.
    if (const auto nearest = getMidiClipNearest (context, track, getPlayheadBeat()))
    {
        setClips ({ *nearest });
        return;
    }

    // None: the track from the bar the playhead is in, where the first note drawn makes a clip. Audio and notes
    // don't share a track (docs/design.md, section 5).
    const auto holdsAudio = hasAudioClips (context, track);
    setClips ({});
    emptyTrack = holdsAudio ? TrackID() : track;
    drumMode = ! holdsAudio && isDrumTrack (context, track);
    drumTrack = emptyTrack;
    updateTimeOrigin (true);
    clipsChanged();
    scrollToNotes();
}

void PianoRoll::setTargetClip (ClipID clip)
{
    if (clip == targetClip)
        return;

    const auto before = getTrack();
    targetClip = clip;

    // A clip of another track: the track it edits now, whose key shades the rows and whose instrument its button offers. Its
    // drum rows stay the drum track's, as they are under the pointer. The lower panel hears of each clip it edits.
    if (getTrack() != before)
    {
        readShown();
        updateSettings();
        keys->repaint();
        grid->repaint();
    }

    tellLowerPanel();
}

void PianoRoll::followLowerPanel()
{
    // The track the lower panel shows (the one chosen, or as a project opens the one it shows for want of one), where it is
    // another, or shows here without the clips it holds now. A track of audio clips is the audio clip editor's, which shows in
    // its place: what this shows stays behind it.
    const auto shown = getShownChannel (context);
    followedTrack = shown;

    if (! shown.has_value() || ! shown->isValid() || ! canHoldNotes (context, *shown) || hasAudioClips (context, *shown))
        return;

    if (*shown != getTrack() || (getShownClips().empty() && getMidiClipNearest (context, *shown, getPlayheadBeat()).has_value()))
        showTrack (*shown);
}

void PianoRoll::tellLowerPanel()
{
    // The clip it edits, while it is the one the clip editor shows (model/mixer/MixerModel.h: followClipEditor()).
    if (targetClip.isValid() && isVisible() && getNoteClip (context, targetClip).has_value())
        followClipEditor (context, targetClip);

    followedTrack = getShownChannel (context);
}

void PianoRoll::setClips (const std::vector<ClipID>& newClips, bool keepView)
{
    // The same clips change nothing.
    if (newClips == clips && ! newClips.empty())
        return;

    if (! keepView)
        rememberView();

    stopAudition();
    clips = newClips;
    selection.setNoteClips (clips); // the notes of the clips shown before are no longer selected
    targetClip = clips.empty() ? ClipID() : clips.front();
    emptyTrack = {};

    // Drum mode follows the track.
    const auto track = getTrack();
    drumMode = track.isValid() && isDrumTrack (context, track);
    drumTrack = track;

    if (transformOpen)
        closeTransform();

    updateTimeOrigin (! keepView);
    clipsChanged();

    if (! keepView)
        showNewClips();

    tellLowerPanel();
}

void PianoRoll::rememberView()
{
    // A clip shown alone opens again as it was left, and so do the clips linked to it (several shown at once open zoomed to
    // fit).
    if (clips.size() == 1 && hasProject())
    {
        const ClipView left { getView().pixelsPerBeat, (getView().start - getTimeOrigin()).inBeats(), scrollY, laneShown };

        for (const auto clip : getLinkedClips (context, clips.front()))
            clipViews[clip] = left;
    }
}

void PianoRoll::showNewClips()
{
    // As it was left, or as a clip linked to it was, made since (its own view first: getLinkedClips() lists it first).
    if (clips.size() == 1)
    {
        for (const auto clip : getLinkedClips (context, clips.front()))
        {
            if (const auto found = clipViews.find (clip); found != clipViews.end())
            {
                const auto& left = found->second;
                const auto start = getTimeOrigin() + BeatDuration::fromBeats (left.offsetBeats);
                zoomTo ({ start, start + BeatDuration::fromBeats (std::max (1, getTimelineArea().getWidth()) / left.pixelsPerBeat) });
                setScrollY (left.scrollY);
                showLane (left.lane);
                return;
            }
        }
    }

    showLane (std::nullopt);
    zoomToClips();
    scrollToNotes();
}

void PianoRoll::zoomToClips()
{
    const auto width = getTimelineArea().getWidth();
    const auto content = getContentRange();

    if (getShownClips().empty() || width < minimumWidthToFit)
        return;

    const auto beats = std::max (minimumBeatsShown, (content.getEnd() - getTimeOrigin()).inBeats() * (1.0 + roomAfterClips));
    const auto pixelsPerBeat = juce::jlimit (TimelineView::defaultPixelsPerBeat, TimelineView::maxPixelsPerBeat, width / beats);
    zoomTo ({ getTimeOrigin(), getTimeOrigin() + BeatDuration::fromBeats (width / pixelsPerBeat) });
}

void PianoRoll::updateTimeOrigin (bool scrollToStart)
{
    // Bar 1 is where the first clip's notes count from, or for a track without clips, the bar the playhead was in when the
    // track was shown: taken again at each change to the song while it played (a track muted), it moved bar 1 and the view
    // with the playhead.
    auto origin = getTimeOrigin();

    if (const auto shown = getShownClips(); ! shown.empty())
    {
        origin = shown.front().contentStart;

        for (const auto& clip : shown)
            origin = std::min (origin, clip.contentStart);
    }
    else if (hasProject() && getTrack().isValid() && scrollToStart)
    {
        origin = getBarStart (context, std::max (0, getBarAt (context, getPlayheadBeat())));
    }

    // A newly shown clip opens at bar 1. Otherwise the view stays on the same notes when the clip moves in the song: as many
    // whole pixels from bar 1 as it was, as the view starts on whole pixels (TimelineEditor::setViewStart()); counted from the
    // origin itself, each move added the rounding of the origin's place to the view's.
    const auto& timeline = getView();
    const auto pixelsFromOrigin = std::round ((timeline.start - getEditorView().getEarliestStart()).inBeats() * timeline.pixelsPerBeat);
    setTimeOrigin (origin);
    setViewStart (scrollToStart ? origin
                                : getEditorView().getEarliestStart() + BeatDuration::fromBeats (pixelsFromOrigin / timeline.pixelsPerBeat));
}

ClipID PianoRoll::makeClipForNewNotes()
{
    // A bar long from the time origin, on the track shown without clips; notes drawn after it make it longer, into the
    // empty space after it (Notes.h's addNote()).
    const auto track = getTrack();

    if (! track.isValid() || ! getShownClips().empty())
        return {};

    const auto clip = addClipForNotes (context, track, getTimeOrigin());

    if (clip.isValid())
        setClips ({ clip }, true); // shown from now on, where the view is

    return clip;
}

void PianoRoll::clipsChanged()
{
    readShown();
    drawnNotes.reset();
    overviewContentChanged();

    if (drumMode && drumTrack.isValid())
        drumRows = getDrumRows (getSamplerSounds (context, drumTrack), getNoteNumbersPlayed (context, clips),
                                getDrumRowOrder (context, drumTrack), getHiddenDrumRows (context, drumTrack));

    updateVerticalScrollBar();
    updateScrollBar();
    updateSettings();
    updateLaneButton();
    keys->repaint();
    grid->repaint();
    velocityLane->repaint();

    if (controlLane->needsRepaintFor (context.getSongVersion())) // a draw's step repaints the columns it changed alone
        controlLane->repaint();
}

std::vector<NoteData> PianoRoll::getAllNotes() const
{
    // Those that play: a note that a split or a trim left outside its clip isn't shown, selected or edited.
    return getNotesPlayed (context, clips);
}

std::vector<OverviewMark> PianoRoll::getOverviewMarks() const
{
    // The clips' notes, each at its pitch between the lowest and the highest of them, in its clip's colour, faint while muted.
    std::vector<OverviewMark> marks;
    const auto& drawn = getDrawnNotes();

    if (drawn.notes.empty())
        return marks;

    auto lowest = 127, highest = 0;

    for (const auto& note : drawn.notes)
    {
        lowest = std::min (lowest, note.pitch);
        highest = std::max (highest, note.pitch);
    }

    const auto rows = (float) (highest - lowest + 1);

    for (const auto& note : drawn.notes)
    {
        const auto found = drawn.colours.find (note.clip);
        const auto top = (float) (highest - note.pitch) / rows;
        marks.push_back ({ note.start.inBeats(), (note.start + note.length).inBeats(), top, top + 1.0f / rows,
                           found != drawn.colours.end() ? std::optional (found->second) : std::nullopt, note.muted });
    }

    return marks;
}

const PianoRoll::DrawnNotes& PianoRoll::getDrawnNotes() const
{
    if (! drawnNotes.has_value() || drawnSongVersion != context.getSongVersion())
    {
        auto notes = getAllNotes();
        auto colours = getNoteColours (context, notes);
        drawnNotes = DrawnNotes { std::move (notes), std::move (colours), getSelectedNoteRefs() };
        drawnSongVersion = context.getSongVersion();
    }
    else if (drawnSelectionChanged)
    {
        drawnNotes->selected = getSelectedNoteRefs(); // the notes as they were: only which are selected changed
    }

    drawnSelectionChanged = false;
    return *drawnNotes;
}

std::unordered_set<NoteRef> PianoRoll::getSelectedNoteRefs() const
{
    std::unordered_set<NoteRef> selected;

    for (const auto& ref : selection.getNotes())
        if (std::find (clips.begin(), clips.end(), ref.clip) != clips.end())
            selected.insert (ref);

    return selected;
}

std::vector<NoteData> PianoRoll::getSelectedNotesHere() const
{
    // Of the notes as they are drawn, which are the song's as they are now (getDrawnNotes()): the transform's preview asks
    // at each paint.
    const auto selected = getSelectedNoteRefs();
    std::vector<NoteData> notes;

    if (! selected.empty())
        for (const auto& note : getDrawnNotes().notes)
            if (selected.contains (note.getRef()))
                notes.push_back (note);

    return notes;
}

std::vector<NoteData> PianoRoll::getSelectedNotesAsDrawn() const
{
    // Which are selected as the notes are drawn (DrawnNotes::selected), read again as the selection tells of a change.
    const auto& drawn = getDrawnNotes();
    std::vector<NoteData> notes;

    for (const auto& note : drawn.notes)
        if (drawn.selected.contains (note.getRef()))
            notes.push_back (note);

    return notes;
}

std::vector<NoteRef> PianoRoll::getSelectedRefsHere() const
{
    return getRefs (getSelectedNotesHere());
}

void PianoRoll::selectNotes (const std::vector<NoteRef>& notes, bool addToSelection)
{
    selection.selectNotes (notes, addToSelection);
    drawnSelectionChanged = true;
    grid->repaint();
    velocityLane->repaint();
}

void PianoRoll::selectAllNotes()
{
    selectNotes (getRefs (getAllNotes()), false);
}

ClipID PianoRoll::getClipForNewNote (BeatPosition beat) const
{
    const auto shown = getShownClips();
    const auto target = std::find_if (shown.begin(), shown.end(), [this] (const NoteClip& clip) { return clip.id == targetClip; });

    // The target clip if the beat is in it, then any clip it is in, then the target clip if the beat comes after its start.
    if (target != shown.end() && target->range.contains (beat))
        return target->id;

    for (const auto& clip : shown)
        if (clip.range.contains (beat))
            return clip.id;

    if (target != shown.end() && beat >= target->range.getStart())
        return target->id;

    return {};
}

std::optional<Key> PianoRoll::getKey() const
{
    return getTrackKey (context, getTrack());
}

void PianoRoll::setKey (const std::optional<Key>& key)
{
    if (const auto track = getTrack(); track.isValid())
        chooseTrackKey (context, track, key);

    shownSong.key = getKey(); // the rows shade by it at once
    updateSettings();
    grid->repaint();
}

//==============================================================================
void PianoRoll::audition (ClipID clip, int pitch, int velocity, int channel)
{
    audition (clip, std::vector<int> { pitch }, velocity, channel);
}

void PianoRoll::audition (ClipID clip, const std::vector<int>& pitches, int velocity, int channel)
{
    stopAudition();
    auditionTrack = auditionNotes (context, clip, pitches, velocity, channel);
}

void PianoRoll::stopAudition()
{
    if (auditionTrack.isValid())
        stopAuditioning (context, auditionTrack);

    auditionTrack = {};
}

//==============================================================================
bool PianoRoll::canUseTool (Tool toolToUse) const
{
    return toolToUse != Tool::slip; // notes have nothing inside to slip
}

bool PianoRoll::usesSmartToolFor (Tool toolToUse) const
{
    return toolToUse == Tool::draw;
}

bool PianoRoll::canNudgeSelection() const
{
    return ! getSelectedNoteRefs().empty();
}

void PianoRoll::nudgeSelection (int direction)
{
    nudgeNotes (context, getSelectedRefsHere(), BeatDuration::fromBeats (direction * getGridStepInBeats()));
    readShownAfterOwnEdit();
}

bool PianoRoll::canQuantizeSelection() const
{
    return ! getSelectedNoteRefs().empty();
}

std::optional<BeatRange> PianoRoll::getSelectedRange() const
{
    std::optional<BeatRange> shown;

    for (const auto& note : getSelectedNotesHere())
        shown = shown.has_value() ? shown->getUnionWith ({ note.start, note.getEnd() }) : BeatRange (note.start, note.getEnd());

    return shown;
}

void PianoRoll::quantizeSelection()
{
    // With the strength and swing used last, which its name shows (getQuantizeName()), to the grid as it is now, counted from
    // bar 1 as the grid is.
    auto settings = transform.quantize;
    settings.gridBeats = getGridStepInBeats();
    settings.origin = getTimeOrigin();
    const auto notes = getSelectedNotesHere();
    selectNotes (replaceNotes (context, getRefs (notes), quantize (notes, settings)), false);
    readShownAfterOwnEdit();
}

juce::String PianoRoll::getQuantizeName() const
{
    // What Quantize... was given last, which Quantize uses too, unless it is the plain strength and no swing: a text for
    // each mix of them.
    const auto& settings = transform.quantize;
    const auto hasStrength = settings.strength < 0.995f, hasSwing = settings.swing > 0.005f, hasEnds = settings.ends;
    const auto strength = units::percent (juce::roundToInt (settings.strength * 100.0f));
    const auto swing = units::percent (juce::roundToInt (settings.swing * 100.0f));
    namespace names = words::commands::edit::quantize;

    if (hasStrength && hasSwing)
        return juce::String (hasEnds ? names::everything (strength, swing) : names::strengthAndSwing (strength, swing));

    if (hasStrength)
        return juce::String (hasEnds ? names::strengthAndEnds (strength) : names::strengthAlone (strength));

    if (hasSwing)
        return juce::String (hasEnds ? names::swingAndEnds (swing) : names::swingAlone (swing));

    return hasEnds ? juce::String (names::endsAlone) : juce::String (names::name);
}

juce::Rectangle<int> PianoRoll::getTimelineArea() const
{
    return getTimelineParts().getArea (*grid).getUnion (getTimelineParts().getArea (*velocityLane));
}

std::optional<double> PianoRoll::getLinkedPlayheadBeat (double songBeat) const
{
    // The notes shown play wherever a clip linked to theirs plays: the playhead shows where, in the clip shown.
    return getLinkedPlayBeat (context, clips, songBeat);
}

BeatRange PianoRoll::getContentRange() const
{
    const auto shown = getShownClips();

    if (shown.empty())
        return { getTimeOrigin(), getTimeOrigin() + BeatDuration::fromBeats (16.0) };

    auto range = shown.front().range;

    for (const auto& clip : shown)
        range = range.getUnionWith (clip.range);

    return range;
}

void PianoRoll::timelineChanged()
{
    grid->repaint();
    velocityLane->repaint();
    controlLane->repaint();
}

void PianoRoll::toolChanged()
{
    grid->cancelGesture();
}

void PianoRoll::gridChanged()
{
    // The lane under the notes draws the grid's lines too.
    grid->repaint();
    velocityLane->repaint();
    controlLane->repaint();

    if (transformOpen)
        transformBar->show (transform); // its text names the grid
}

void PianoRoll::verticalScrollBarMoved (double newRangeStart)
{
    setScrollY (juce::roundToInt (newRangeStart));
}

bool PianoRoll::scrollVerticallyBy (int pixels)
{
    const auto before = scrollY;
    setScrollY (scrollY + pixels);
    return scrollY != before;
}

//==============================================================================
void PianoRoll::paint (juce::Graphics& g)
{
    paintEditorBackground (g);
    const auto& p = getPalette (*this);

    // The lane's column under the keys, where its chevron and its chooser are, on the lane's own ground, the editor's canvas
    // (getRowGround()), so that the lane reads as one band from the keys' column to the right edge, under the note grid as the
    // keys are, apart from the panel's plate round it; parted from the lane by a line where the keys' edge runs above it (as
    // Keys::paint() draws that). Folded, the lane is that row alone, all of it, on the same ground.
    g.setColour (getRowGround (p, false));
    g.fillRect (velocityFolded ? velocityRow : velocityRow.withWidth (keysWidth));
    g.setColour (p.border);
    g.fillRect (velocityRow.getX(), velocityRow.getY() - 1, velocityRow.getWidth(), 1);

    if (! velocityFolded)
        g.fillRect (velocityRow.getX() + keysWidth - 1, velocityRow.getY(), 1, velocityRow.getHeight());
}

void PianoRoll::resized()
{
    // Its tools and settings are in its area's tab row (TimelineEditor::getToolRow()).
    auto area = getLocalBounds();

    if (transformOpen)
        transformBar->setBounds (area.removeFromBottom (transformBarHeight));

    // The overview of the notes over the bar numbers, over the notes; the velocities under them, or a thin row while folded.
    // What this paints of the lane (its corner with its name, the line over it) moves with it: where it was and where it is
    // now are painted again, as no child that moves covers them all (its name was left behind under the keys).
    const auto oldVelocityRow = velocityRow;
    velocityRow = area.removeFromBottom (getVelocityLaneHeight());

    if (velocityRow != oldVelocityRow)
        repaint (velocityRow.getUnion (oldVelocityRow).withTrimmedTop (-1));
    clipLabel.setBounds (area.withSize (keysWidth, overviewHeight + rulerHeight).reduced (Space::xs / 2, 0)); // the corner over the keys
    getOverview().setBounds (area.removeFromTop (overviewHeight).withTrimmedLeft (keysWidth));
    auto rulerArea = area.removeFromTop (rulerHeight);
    keys->setBounds (area.removeFromLeft (keysWidth));
    placeTimelinePart (*grid, area);
    selectHint.setBounds (area.withSizeKeepingCentre (std::min (area.getWidth(), selectHintWidth), area.getHeight())
                              .withTrimmedTop (Space::l)
                              .withHeight (2 * (juce::roundToInt (TextSize::body) + Space::xs)));
    selectHint.toFront (false);
    placeTimelinePart (ruler, rulerArea.withTrimmedLeft (keysWidth));
    velocityLane->setVisible (! velocityFolded && ! laneShown.has_value());
    controlLane->setVisible (! velocityFolded && laneShown.has_value());
    placeTimelinePart (*velocityLane, velocityRow.withTrimmedLeft (keysWidth));
    placeTimelinePart (*controlLane, velocityRow.withTrimmedLeft (keysWidth));

    // The lane's chevron and its chooser; its edge over the line above it, which a folded lane hasn't.
    placeLaneControls();
    velocityEdge->setVisible (! velocityFolded);
    velocityEdge->setBounds (velocityRow.getX(), velocityRow.getY() - velocityEdgeHeight / 2, velocityRow.getWidth(), velocityEdgeHeight);
    velocityEdge->toFront (false);

    // The rows' scroll bar over the notes' right edge, thin and see-through: it takes no room of their own.
    verticalScrollBar.setBounds (area.removeFromRight (ScrollTint::overlayWidth));
    verticalScrollBar.toFront (false);

    setScrollY (getScrolls().getRowsTarget().value_or (scrollY)); // where they are, or were going, and the view likewise
    setViewStart (getScrollTarget());
}

void PianoRoll::placeLaneControls()
{
    // The chevron at the lane's top left. Open, the chooser on the row under it, across the column under the keys, where its
    // name has the column's room at its size (the lane is two rows tall at least); folded, beside the chevron in the one row
    // the lane is then, as wide as its name, its mark and its arrow need.
    const auto chevron = chevronSize;
    velocityFoldButton.setBounds (velocityRow.getX() + Space::xs / 2, velocityRow.getY() + (foldedVelocityHeight - chevron) / 2, chevron,
                                  chevron);

    if (velocityFolded)
    {
        const auto left = velocityFoldButton.getRight() + Space::xs / 2;
        laneButton->setBounds (left, velocityRow.getY() + 1, std::min (laneButton->getIdealWidth(), velocityRow.getRight() - left),
                               foldedVelocityHeight - 2);
    }
    else
    {
        laneButton->setBounds (velocityRow.getX() + Space::xs / 2, velocityRow.getY() + foldedVelocityHeight + 1, keysWidth - Space::xs,
                               foldedVelocityHeight - 2);
    }
}

void PianoRoll::setVelocityLane (int height, bool folded)
{
    velocityHeight = std::max (minimumVelocityHeight, height);
    velocityFolded = folded;
    showFoldState();
    resized();
    repaint();
}

void PianoRoll::showFoldState()
{
    // The chevron's icon and its tooltip, set as the lane folds or opens, not at each layout (placeLaneControls() runs at every
    // change of the clips' lanes, and a tooltip is a string made afresh).
    velocityFoldButton.setIcon (velocityFolded ? Icon::folded : Icon::expanded);
    velocityFoldButton.setTooltip (velocityFolded ? words::pianoRoll::velocityFold::show : words::pianoRoll::velocityFold::fold);
}

int PianoRoll::getVelocityLaneHeight() const noexcept
{
    return velocityFolded ? foldedVelocityHeight : clampVelocityHeight (velocityHeight);
}

int PianoRoll::clampVelocityHeight (int height) const
{
    const auto room = getHeight() - (transformOpen ? transformBarHeight : 0) - overviewHeight - rulerHeight - minimumNotesHeight;
    return juce::jlimit (minimumVelocityHeight, std::max (minimumVelocityHeight, room), height);
}

void PianoRoll::setVelocityFolded (bool shouldFold)
{
    velocityFolded = shouldFold;
    showFoldState();
    resized();
    repaint();
    velocityLaneChanged();
}

void PianoRoll::velocityLaneChanged()
{
    // The height as dragged, not as squeezed into a short piano roll: a taller one shows it all again.
    velocityHeight = std::max (minimumVelocityHeight, velocityHeight);

    if (onVelocityLaneChanged != nullptr)
        onVelocityLaneChanged (velocityHeight, velocityFolded);
}

void PianoRoll::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    // As in the playlist: Ctrl+wheel zooms around the pointer, as in FL Studio, and Alt+wheel makes the rows taller or
    // shorter, as it makes the playlist's tracks. (Over the velocity lane, the wheel changes velocities.)
    if (e.mods.isCommandDown())
    {
        zoomByWheel (e.getEventRelativeTo (grid.get()).position.x, wheel.deltaY);
        return;
    }

    // A pixel of the rows' height a notch, and the parts of a notch a trackpad sends added up.
    if (e.mods.isAltDown())
    {
        if (const auto steps = takeWheelSteps (wheel.deltaY, 1.0, rowsWheelRest); steps != 0)
        {
            const auto y = e.getEventRelativeTo (grid.get()).y;
            const auto row = getRowAt (y);
            rowHeight = juce::jlimit (minRowHeight, maxRowHeight, rowHeight + steps);
            setScrollY (row >= 0 ? row * getRowHeight() - y : scrollY);
        }

        return;
    }

    const auto sideways = e.mods.isShiftDown() ? wheel.deltaY : wheel.deltaX;
    const auto upDown = e.mods.isShiftDown() ? 0.0f : wheel.deltaY;

    if (! juce::exactlyEqual (sideways, 0.0f))
        scrollByWheel (sideways);

    // From where the rows are going, should the turn before's scroll be on its way still (TimelineEditor::scrollRowsTo()).
    if (const auto pixels = takeWheelSteps (upDown, scrollPerNotch, scrollWheelRest); pixels != 0)
        scrollRowsTo (getScrolls().getRowsTarget().value_or (scrollY) - pixels);
}

bool PianoRoll::cancelDrag()
{
    // Escape during a drag takes back what it did, as a part of the drag, as Alt and Shift are.
    if (! grid->isDragging() && ! velocityLane->isDragging() && ! controlLane->isDragging())
        return false;

    grid->cancelDrag();
    velocityLane->cancelDrag();
    controlLane->cancelDrag();
    return true;
}

//==============================================================================
void PianoRoll::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // The MIDI clips selected in the playlist; else the lower panel's track, where it is another (a track selected, or a device
    // of one, anywhere). With notes selected, or anything else, what is shown stays, as the lower panel's track does.
    std::vector<ClipID> selectedClips;

    for (const auto& clip : getNoteClips (context, selection.getClips()))
        selectedClips.push_back (clip.id);

    // A message with the selection as it was tells only that the lower panel's track moved (model/mixer/MixerModel.h:
    // followClipEditor()): what the selection asks of this was done already, and doing it again would undo a clip opened.
    const auto changes = selection.getChangeCount();
    const auto selectionChanged = std::exchange (selectionFollowed, changes) != changes;

    if (! selectionChanged)
    {
        followLowerPanel();
    }
    else if (! selectedClips.empty())
    {
        setClips (selectedClips);
    }
    else if (! selection.getNotes().empty())
    {
        // Notes of other clips selected again (Escape put back what a press in the playlist changed) show. Notes are this
        // editor's, which the clip editor shows for them, though the audio clip editor showed till now: the lower panel
        // shows the track of the clip they go into.
        if (const auto noteClips = selection.getNoteClips(); noteClips != clips)
            setClips (noteClips);

        if (targetClip.isValid() && getNoteClip (context, targetClip).has_value())
            followClipEditor (context, targetClip);
    }
    else
    {
        followLowerPanel();
    }

    drawnSelectionChanged = true; // the notes shown read again only if the clips shown changed (clipsChanged())
    grid->repaint();
    velocityLane->repaint();
}
} // namespace phazite::ui
