// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PlaylistParts.h"
#include "TrackHeights.h"
#include "model/arrangement/AudioClipModel.h"
#include "model/arrangement/TimelineModel.h"
#include "model/mixer/MixerModel.h"
#include "services/Settings.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/theme/TrackHue.h"

#include <algorithm>
#include <utility>

#include <PhaziteText/ui-input.h>
#include <PhaziteText/ui-playlist.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::playlist::playlist;
namespace menuWords = ::phazite::text::ui::input;
namespace trackWords = ::phazite::text::ui::playlist::playlistTracks;

// The headers' widths are the setting's, which keeps the width dragged.
static_assert (juce::exactlyEqual ((double) Playlist::defaultHeaderWidth, Settings::playlistHeaderWidth.defaultValue)
                   && juce::exactlyEqual ((double) Playlist::minHeaderWidth, Settings::playlistHeaderWidth.range.least)
                   && juce::exactlyEqual ((double) Playlist::maxHeaderWidth, Settings::playlistHeaderWidth.range.greatest),
               "the playlist's header widths are Settings::playlistHeaderWidth's default and range");

//==============================================================================
Playlist::Lanes::Lanes (Playlist& p)
    : playlist (p)
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::tracksTitle);
    setWantsKeyboardFocus (true); // a click here takes the keyboard back from text fields and sliders
}

void Playlist::Lanes::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    const auto clip = g.getClipBounds();
    g.fillAll (p.background);

    if (! playlist.context.hasProject())
        return;

    // The song's sections, as ghosts behind the tracks: a faint wash of each one's color. As the time bar's strip read them
    // last (SectionsStrip::getSections()).
    const auto& sections = playlist.sectionsStrip.getSections();
    const auto& timeline = playlist.getView();
    const auto xOf = [&timeline] (BeatPosition beat) { return timeline.beatToColumn (beat); };

    for (const auto& section : sections)
    {
        const auto left = xOf (section.range.getStart());
        const auto wash =
            juce::Rectangle<int> (left, clip.getY(), xOf (section.range.getEnd()) - left, clip.getHeight()).getIntersection (clip);

        if (! wash.isEmpty())
        {
            g.setColour (
                getTrackHue (section.colour, *this)
                    .withAlpha (playlist.sectionsStrip.isSelectedAsShown (section.id) ? SectionTint::selectedWash : SectionTint::wash));
            g.fillRect (wash);
        }
    }

    // The selected tracks' rows a shade lighter. The rows aren't in their tracks' colors: the headers and the clips
    // carry them.
    for (const auto& row : playlist.rows)
    {
        const auto area = getRowArea (row).getIntersection (clip);

        if (area.isEmpty() || ! playlist.isSelectedAsShown (row.track.id))
            continue;

        g.setColour (p.text.withAlpha (TrackTint::selectedRow));
        g.fillRect (area);
    }

    paintGridLines (g, playlist, clip);

    // A folder's row, which holds no clips of its own: its tracks' clips, a thin lane for each track, so that the row shows
    // what the folder plays while it is collapsed, as Ableton Live's and Bitwig's group tracks show theirs. A thin one, whose
    // tracks show under it, is its name alone (TrackHeights.h).
    for (const auto& row : playlist.rows)
    {
        if (isShownThin (row.track))
            continue;

        const auto found = playlist.folderSummaries.find (row.track.id);
        const auto area = getRowArea (row).reduced (0, FolderTint::inset).withTrimmedBottom (1);

        if (found == playlist.folderSummaries.end() || found->second.lanes == 0 || ! area.intersects (clip))
            continue;

        const auto& summary = found->second;
        const auto laneHeight = std::min (FolderTint::tallestLane, (float) area.getHeight() / (float) summary.lanes);
        const auto top = (float) area.getCentreY() - laneHeight * (float) summary.lanes / 2.0f;

        for (const auto& folded : summary.clips)
        {
            // On whole pixels (columns, which move with the song), so that the bars' edges are crisp, with a pixel's gap after
            // each clip and under each lane.
            const auto left = (float) timeline.beatToColumn (folded.range.getStart());
            const auto right = (float) timeline.beatToColumn (folded.range.getEnd());

            if (right < (float) clip.getX() || left > (float) clip.getRight())
                continue;

            const auto laneTop = std::round (top + laneHeight * (float) folded.lane);
            const auto laneBottom = std::max (laneTop + 1.0f, std::round (top + laneHeight * (float) (folded.lane + 1)) - 1.0f);
            g.setColour (getTrackHue (folded.colour, *this).withAlpha (folded.muted ? FolderTint::mutedClip : FolderTint::clip));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (left, laneTop, std::max (left + 1.0f, right - 1.0f), laneBottom));
        }
    }

    // A line under each track, and a stronger one under the pinned band.
    g.setColour (p.border);

    for (const auto& row : playlist.rows)
        g.fillRect (getRowArea (row).removeFromBottom (1).getIntersection (clip));

    if (playlist.pinnedHeight > 0)
    {
        g.setColour (p.textMuted);
        g.fillRect (clip.getX(), playlist.pinnedHeight - 2, clip.getWidth(), 2);
    }

    // Where each section starts, and where the last one ends: lines in their colors, over the grid.
    for (const auto& section : sections)
    {
        g.setColour (getTrackHue (section.colour, *this).withAlpha (SectionTint::edge));
        g.fillRect (xOf (section.range.getStart()), clip.getY(), 1, clip.getHeight());
    }

    if (! sections.empty())
    {
        g.setColour (getTrackHue (sections.back().colour, *this).withAlpha (SectionTint::edge));
        g.fillRect (xOf (sections.back().range.getEnd()), clip.getY(), 1, clip.getHeight());
    }
}

juce::Rectangle<int> Playlist::Lanes::getRowArea (const Row& row) const
{
    const juce::Rectangle<int> rowArea (0, playlist.getRowTop (row), getWidth(), row.height);
    const auto band = getLocalBounds().withHeight (playlist.pinnedHeight);
    return rowArea.getIntersection (row.track.pinned ? band : getLocalBounds().withTrimmedTop (playlist.pinnedHeight));
}

void Playlist::Lanes::paintOverChildren (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    const auto& timeline = playlist.getView();

    // The range, on each of its tracks' rows, as the playlist read it last.
    if (const auto& shown = playlist.shownRange; shown.has_value())
    {
        const auto left = timeline.beatToColumn (shown->getStart());
        const auto right = timeline.beatToColumn (shown->getEnd());

        for (const auto track : playlist.shownRangeTracks)
        {
            if (const auto row = playlist.getRowOf (track); row >= 0)
            {
                const auto area = getRowArea (playlist.rows[(size_t) row]).withX (left).withWidth (std::max (1, right - left));
                g.setColour (p.accent.withAlpha (0.25f));
                g.fillRect (area);
                g.setColour (p.accent);
                g.fillRect (area.withWidth (1));
                g.fillRect (area.withTrimmedLeft (area.getWidth() - 1));
            }
        }
    }

    // Where dragged files would go: a line at that time, on that track or below the tracks.
    if (playlist.fileDropBeat.has_value())
    {
        const auto x = timeline.beatToColumn (*playlist.fileDropBeat);
        const auto area = juce::isPositiveAndBelow (playlist.fileDropRow, (int) playlist.rows.size())
                              ? getRowArea (playlist.rows[(size_t) playlist.fileDropRow])
                              : getLocalBounds();
        g.setColour (p.accent);

        // On a track that doesn't suit it, it goes on a new track below: a line along the row's foot, where that track comes,
        // and the time from there down.
        if (playlist.fileDropOnNewTrack)
        {
            const auto shown = getShownTimeline (*this).toNearestInt();
            g.fillRect (shown.getX(), area.getBottom() - 2, shown.getWidth(), 3);
            g.fillRect (x - 1, area.getBottom() - 2, 3, area.getHeight() / 2);
        }
        else
        {
            g.fillRect (x - 1, area.getY(), 3, area.getHeight());
        }
    }

    // Where a device dragged from the browser would go: onto a track, or onto a new track under the last. Across what shows of the
    // lanes, so that its sides stay on the edges of their window while the song scrolls under it.
    if (playlist.deviceDropping)
    {
        auto lastRowBottom = 0;

        for (const auto& row : playlist.rows)
            lastRowBottom = std::max (lastRowBottom, getRowArea (row).getBottom());

        const auto area = juce::isPositiveAndBelow (playlist.fileDropRow, (int) playlist.rows.size())
                              ? getRowArea (playlist.rows[(size_t) playlist.fileDropRow])
                              : getLocalBounds().withTop (lastRowBottom);
        const auto shown = getShownTimeline (*this);
        g.setColour (p.accent);
        g.drawRect (area.toFloat().withLeft (shown.getX()).withRight (shown.getRight()), 2.0f);
    }

    if (! playlist.rubberBand.isEmpty())
    {
        g.setColour (p.accent.withAlpha (0.15f));
        g.fillRect (playlist.rubberBand);
        g.setColour (p.accent);
        g.drawRect (playlist.rubberBand, 1);
    }

    // Where a section dragged in the time bar would go, or where its end would be.
    if (const auto target = playlist.sectionsStrip.getDragTarget())
    {
        g.setColour (p.accent);
        g.fillRect (timeline.beatToColumn (*target) - 1, 0, 3, getHeight());
    }

    // The other clip's start or end that a dragged clip holds on to, as the audio clip editor shows what its drags do.
    if (playlist.caughtEdge.has_value())
    {
        g.setColour (p.accent);
        g.fillRect (timeline.beatToColumn (*playlist.caughtEdge), 0, 1, getHeight());
    }
}

//==============================================================================
Playlist::UnderHeaders::UnderHeaders (Playlist& p)
    : playlist (p)
{
    setDescription (words::underHeaders); // for the hint bar
    setAccessible (false);                // Add Track and Add Folder are commands
}

void Playlist::UnderHeaders::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() && playlist.context.hasProject())
        playlist.showAddTrackMenu();
}

void Playlist::UnderHeaders::mouseDoubleClick (const juce::MouseEvent& e)
{
    // Where a double-click made the last track's row shorter, which left the pointer here, another puts that row back.
    if (! e.mods.isPopupMenu() && ! playlist.putBackLastFolded (e))
        playlist.addTrackAtEnd (false);
}

//==============================================================================
// The track headers' column's right edge, inside it: dragged, the column's width; double-clicked, its width again. Lit in the
// focus colour under the pointer and while dragged, as the panels' dividers are.
struct Playlist::HeaderEdge : public juce::Component
{
    explicit HeaderEdge (Playlist& p)
        : playlist (p)
    {
        setTitle (words::headerEdge::title);
        setHelpText (words::headerEdge::help);
        setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
        setRepaintsOnMouseActivity (true);
    }

    void paint (juce::Graphics& g) override
    {
        if (isMouseOverOrDragging())
            g.fillAll (getPalette (*this).focus.withAlpha (Shell::dividerLit));
    }

    void mouseDown (const juce::MouseEvent&) override { widthAtStart = playlist.getHeaderWidth(); }
    void mouseDrag (const juce::MouseEvent& e) override { playlist.setHeaderWidth (widthAtStart + e.getDistanceFromDragStartX()); }
    void mouseUp (const juce::MouseEvent&) override { playlist.keepHeaderWidth(); }

    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        playlist.setHeaderWidth (defaultHeaderWidth);
        playlist.keepHeaderWidth();
    }

    static constexpr int width = Space::xs;

    Playlist& playlist;
    int widthAtStart = 0;
};

//==============================================================================
Playlist::Playlist (CommandBridge& bridge, ProjectContext& projectContext, ClipWaveformMaker* maker)
    : TimelineEditor (bridge, projectContext, GridOwner::playlist),
      DisplayTicker::Display (static_cast<juce::Component&> (*this)),
      context (projectContext),
      waveformMaker (maker),
      selection (projectContext.getSongSelection()),
      range (projectContext.getSongRange()),
      sectionsStrip (*this),
      listenerNotesLane (*this),
      listenerNotesHeader (listenerNotesLane, bridge),
      listenerNoteBand (listenerNotesLane, bridge),
      tempoLane (*this),
      tempoLaneHeader (*this),
      chordLane (*this),
      chordLaneHeader (*this),
      addTrackButton (words::addTrack::title, Icon::plus),
      collapseAllButton (trackWords::collapseAll::collapse, Icon::collapseAll),
      shrinkOthersButton (trackWords::shrinkOthers::title, Icon::shrinkOthers),
      underHeaders (std::make_unique<UnderHeaders> (*this)),
      lanes (std::make_unique<Lanes> (*this)),
      headerEdge (std::make_unique<HeaderEdge> (*this))
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::title);
    toolRow.setTitle (words::toolsTitle);

    // What lessons point at (Lessons::Step::target): controls by the commands they run, others by names of their own.
    setComponentID ("playlist");
    setButtonIntent (addTrackButton, ButtonIntent::add);
    addTrackButton.setComponentID ("track.add");
    sectionsStrip.setComponentID ("sections");
    listenerNotesLane.setComponentID ("listenerNotesLane");
    listenerNoteBand.setComponentID ("listenerNoteBand");
    tempoLane.setComponentID ("tempoLane");
    chordLane.setComponentID ("chordLane");

    addTrackButton.setButtonText (words::addTrack::label);
    addTrackButton.onClick = [this] { getCommands().invoke ("track.add"); };
    addTrackButton.setEnabled (false); // until a project is open
    setButtonIntent (collapseAllButton, ButtonIntent::toggle);
    collapseAllButton.setComponentID ("track.collapseAll");
    collapseAllButton.setQuiet (true);
    collapseAllButton.setMouseClickGrabsKeyboardFocus (false);
    collapseAllButton.onClick = [this] { getCommands().invoke ("track.collapseAll"); };
    collapseAllButton.setEnabled (false);
    setButtonIntent (shrinkOthersButton, ButtonIntent::toggle);
    shrinkOthersButton.setComponentID ("track.shrinkOthers");
    shrinkOthersButton.setQuiet (true);
    shrinkOthersButton.setToggleable (true); // so that a screen reader says whether it is on
    shrinkOthersButton.setMouseClickGrabsKeyboardFocus (false);
    shrinkOthersButton.onClick = [this] { getCommands().invoke ("track.shrinkOthers"); };
    shrinkOthersButton.setEnabled (false);

    // While a section is dragged, where it would go shows across the tracks too, and the range a click on a section clears goes
    // from them at once.
    sectionsStrip.onDragChanged = [this]
    {
        readRange();
        lanes->repaint();
    };

    headerColumn.setTitle (words::headersTitle);
    headerColumn.addAndMakeVisible (scrollingHeaders);
    headerColumn.addAndMakeVisible (pinnedHeaders);
    scrollingHeaders.addAndMakeVisible (headerContent);
    headerContent.addAndMakeVisible (*underHeaders);
    pinnedHeaders.setTitle (words::pinnedTitle);

    // The clips' layers let the mouse through to the lanes, which handle it, and so do the clips; the automation lanes in
    // them take it.
    for (auto* layer : { &scrollingClips, &pinnedClips })
    {
        layer->setInterceptsMouseClicks (false, true);
        lanes->addAndMakeVisible (layer);
    }

    // The parts that draw the time line, each through a window of its own (TimelineEditor::addTimelinePart()), among the others.
    addAndMakeVisible (addTrackButton);
    addAndMakeVisible (shrinkOthersButton);
    addAndMakeVisible (collapseAllButton);
    addTimelinePart (sectionsStrip);
    addChildComponent (listenerNotesHeader);
    addTimelinePart (listenerNotesLane);
    listenerNotesLane.setVisible (false);
    addChildComponent (listenerNoteBand);
    addAndMakeVisible (tempoLaneHeader);
    addTimelinePart (tempoLane);
    addAndMakeVisible (chordLaneHeader);
    addTimelinePart (chordLane);
    addAndMakeVisible (headerColumn);
    addTimelinePart (*lanes);
    addAndMakeVisible (*headerEdge);
    addAndMakeVisible (getOverview());

    // The overview along the time bar's top scrolls and zooms the time line, as FL Studio's scroll bar there does: no scroll bar
    // under the lanes. The rows' scroll bar lies over the lanes' right edge, thin and see-through.
    horizontalScrollBar.setVisible (false);
    updateScrollBarColours();

    // An empty song's hint over the lanes.
    emptyTitle.setText (words::empty::title, juce::dontSendNotification);
    emptyTitle.setFont (getVoiceTitleFont (*this)); // and again at each change of the look (lookAndFeelChanged())
    emptyText.setText (words::empty::text (menuWords::menuPath (menuWords::menus::help, menuWords::submenus::exampleSongs)),
                       juce::dontSendNotification);
    emptyText.setFont (juce::FontOptions (TextSize::body));
    setThemeColour (emptyText, juce::Label::textColourId, &Palette::textMuted);

    for (auto* label : { &emptyTitle, &emptyText })
    {
        label->setJustificationType (juce::Justification::centredTop);
        label->setInterceptsMouseClicks (false, false);
        addChildComponent (label);
    }

    selectionHeardAt = selection.getChangeCount();
    selection.addChangeListener (this);
    range.addChangeListener (this);
    context.addListener (this);
    bridge.getRegistry().addListener (this);
    showProject();
    toolChanged(); // the Smart Tool's pointer and hint
}

Playlist::~Playlist()
{
    getCommands().getRegistry().removeListener (this);
    context.removeListener (this);
    range.removeChangeListener (this);
    selection.removeChangeListener (this);
    headers.clear(); // before headerContent, which holds them
    shownLanes.clear();
    clipComponents.clear(); // and the lanes
    waveforms.clear();      // after the components that draw them, and before the lanes they repaint
}

void Playlist::showProject()
{
    // The same project again (after a save, say) keeps the view as it is.
    if (shownProject == context.getProjectNumber())
        return;

    shownProject = context.getProjectNumber();
    const auto open = context.hasProject();

    // Another project's tracks and clips can have the same IDs: nothing of what was shown stays.
    scrollY = 0;
    trackDrop.reset();
    headersFaded = false;
    lastFolded.reset();
    selectionAnchor = {};
    lastClip = {};
    clipsSelectedBefore.clear();
    tracksSelectedBefore.clear();
    loopedSelection.reset();
    gesture = nullptr;
    setDragReadout ({});
    rubberBand = {};
    caughtEdge.reset();
    letGoOfDrop();
    headers.clear();
    shownLanes.clear();
    knownLanes.reset(); // the new project's lanes show where they are
    clipComponents.clear();
    shownRecordings.clear();
    shownParts.clear();
    waveforms.clear();
    shownClips.clear();
    shownSubRows.clear();
    clipIndex.clear();
    overviewTracks.clear();
    overviewMarks.clear();
    rows.clear();
    rowOf.clear();
    cancelPendingUpdate();
    selectedTracks = selection.getTracks();
    readSelectedPoints(); // another song's, whatever the counts
    readRange();

    TimelineEditor::showProject();
    sectionsStrip.showProject();
    listenerNotesLane.barsChanged();
    listenerNotesLane.versionsChanged();
    showListenerNotes();
    tempoLane.showProject();
    tempoLaneHeader.update();
    showTempoLaneWithChanges();
    chordLane.showProject();
    chordLaneHeader.update();
    showChordLaneWithChords();
    addTrackButton.setEnabled (open);
    collapseAllButton.setEnabled (open);
    shrinkOthersButton.setEnabled (open);
    keptTall.clear(); // another song's
    tracksNamed.clear();
    rebuild();
    readOverview();
    overviewContentChanged();
}

void Playlist::tick()
{
    showRecordings(); // what is being recorded, as it comes in

    if (listenerNotesWait)
        showListenerNotes();

    if (listenerNoteBandShown)
        listenerNoteBand.updateVersion(); // recording and renders, say, keep a version from opening
}

void Playlist::versionsChanged()
{
    listenerNotesLane.versionsChanged();

    if (listenerNoteBandShown)
        listenerNoteBand.updateVersion();
}

void Playlist::lookAtRenders()
{
    const auto rendering = getClipsBeingRendered (context);
    const auto failed = getClipsWhoseRenderFailed (context);

    if (rendering.empty() && failed.empty() && ! showsRendering)
        return;

    showsRendering = ! rendering.empty() || ! failed.empty();

    for (auto [id, component] : clipComponents)
    {
        const auto found = rendering.find (id);
        component.showRendering (found != rendering.end() ? std::optional (found->second) : std::nullopt);
        component.showRenderFailed (std::find (failed.begin(), failed.end(), id) != failed.end());
    }
}

void Playlist::commandInvoked (const Command& command)
{
    if (command.movesPlayhead)
        turnPageToPlayhead();
}

void Playlist::songChanged (const SongChanges& changes)
{
    // The time bar's sections and the chord lane's chords, which the tempo places in time too.
    if (changes.sections || changes.tempo)
        sectionsStrip.sectionsChanged();

    // The tempo lane, while the song's tempo changes.
    if (changes.tempo)
    {
        showTempoLaneWithChanges();
        tempoLane.tempoChanged();
        listenerNotesLane.barsChanged();
    }

    // The chord lane, while the song has chords. A track's key sets the new project's, which the lane is in until a key is
    // chosen for it.
    if (changes.chords)
        showChordLaneWithChords();

    if (changes.chords || changes.tempo || changes.tracks)
    {
        chordLane.chordsChanged();
        chordLaneHeader.update();
    }

    // A change of a few clips (a note added, a clip dragged a step) shows those clips again, and their tracks' rows; any other
    // change of clips, or one that moves them all, shows every one again.
    const auto fewClips =
        changes.clips && ! changes.changedClips.any && ! changes.clipTracks.any && ! changes.tracks && ! changes.tempo && ! changes.devices;

    // The overview of the whole song: its sections, and its tracks and their clips, after the rows show them (it takes theirs
    // from them), read again for the tracks a few clips were on, and painted again if what it shows of them moved.
    const auto showOverview = [this, &changes, fewClips]
    {
        if (changes.tracks || changes.tempo || (changes.clips && ! fewClips))
        {
            readOverview();
            overviewContentChanged();
        }
        else if (const auto clipsMoved = fewClips && refreshOverviewMarks (changes.clipTracks.named); clipsMoved || changes.sections)
        {
            overviewContentChanged();
        }
    };

    if (changes.tracks)
    {
        rebuild(); // a name, color, mute or solo, or tracks added, deleted or moved
        showOverview();
        return;
    }

    // Heights, collapsed and pinned tracks, and lanes: shown, collapsed, of devices gone or renamed, or of parameters that
    // gained or lost automation, which always shows a lane (the master's row with it). A change of automation alone shows
    // again the lanes of the curves it names.
    // A track that only takes in others is a thin row until its first clip, and again once it has none, but not while the mouse
    // is down in the lanes (getShownRows()); a closed folder's row, until a track in it holds one.
    const auto rowsChanged = [this, &changes]
    {
        return changes.clips
               && std::any_of (rows.begin(), rows.end(),
                               [this, &changes] (const Row& row)
                               {
                                   if (row.track.kind == TrackType::folder)
                                       return row.track.collapsed && hasClipsInside (context, row.track.id) != row.track.hasClipsInside;

                                   return changes.clipTracks.mayInclude (row.track.id) && (gesture == nullptr || row.track.takesInOnly)
                                          && takesInOnly (context, row.track.id) != row.track.takesInOnly;
                               });
    };

    if (changes.view || changes.devices || rowsChanged())
        trackHeightChanged();
    else if (changes.automation)
        curvesChanged (changes.changedCurves);

    // Clips are placed in time, and the time line is in beats: a tempo change moves them on it. What a clip holds changed only
    // where the clips did: a tempo or a device change shows again those whose pictures it changed.
    if (fewClips)
    {
        showChangedClips (changes);
    }
    else if (changes.clips || changes.tempo || changes.devices)
    {
        rebuildClips (changes.clips);
        layOutClips();
        updateClips();
    }

    if (changes.tempo)
        ruler.repaint();

    if ((changes.clips && ! fewClips) || changes.tempo || changes.sections)
        lanes->repaint();

    // The track the lower panel shows may be another with the selection as it was (a selected clip or device moved to another
    // track, the clip editor's clip moved): its header is the one lit as shown.
    if ((changes.clips || changes.devices) && getShownChannel (context) != shownChannel)
        updateHeaders();

    if (changes.clips || changes.devices)
        updateShrunk(); // a selected clip or device may be on another track

    showOverview();
}

//==============================================================================
juce::Rectangle<int> Playlist::getTimelineArea() const
{
    return getTimelineParts().getArea (*lanes);
}

std::vector<OverviewMark> Playlist::getOverviewMarks() const
{
    // The sections a band along the top, each in its colour, as their strip read them last; and under it each track that holds
    // clips a row, in the playlist's order, its clips in its colour: as read last (readOverview()).
    std::vector<OverviewMark> marks;

    for (const auto& section : sectionsStrip.getSections())
        marks.push_back ({ .start = section.range.getStart().inBeats(),
                           .end = section.range.getEnd().inBeats(),
                           .bottom = OverviewTint::sections,
                           .colour = section.colour,
                           .apart = true });

    const auto tracksTop = marks.empty() ? 0.0f : OverviewTint::sections + OverviewTint::sectionsGap;
    const auto getRowTop = [this, tracksTop] (size_t row)
    { return tracksTop + (1.0f - tracksTop) * (float) row / (float) overviewTracks.size(); };

    for (size_t row = 0; row < overviewTracks.size(); ++row)
    {
        const auto found = overviewMarks.find (overviewTracks[row]);

        if (found == overviewMarks.end())
            continue;

        const auto top = getRowTop (row), bottom = getRowTop (row + 1);

        for (auto mark : found->second)
        {
            mark.top = top;
            mark.bottom = bottom;
            marks.push_back (mark);
        }
    }

    return marks;
}

void Playlist::readOverview()
{
    overviewTracks.clear();
    overviewMarks.clear();

    if (! context.hasProject())
        return;

    // Folders' tracks too, however collapsed.
    for (const auto track : getAllPlaylistTracks (context))
        if (canHoldClips (context, track))
            overviewTracks.push_back (track);

    // What the rows hold, as they were read last, in their tracks' colours; the tracks in collapsed folders, which have no
    // rows, from the song.
    for (const auto& row : rows)
        overviewMarks[row.track.id] = {};

    for (const auto& clip : shownClips)
        if (const auto row = getRowOf (clip.track); row >= 0)
            overviewMarks[clip.track].push_back ({ clip.range.getStart().inBeats(), clip.range.getEnd().inBeats(), 0.0f, 1.0f,
                                                   rows[(size_t) row].track.colour, clip.muted });

    for (const auto track : overviewTracks)
        if (! overviewMarks.contains (track))
            overviewMarks.emplace (track, readOverviewMarks (track));
}

std::vector<OverviewMark> Playlist::readOverviewMarks (TrackID track) const
{
    // In its colour, its row's place in the overview set as the marks are given (getOverviewMarks()).
    std::vector<OverviewMark> marks;
    const auto shown = getTrackRow (context, track);
    const auto colour = shown.has_value() ? std::optional (shown->colour) : std::nullopt;

    for (const auto& clip : getClips (context, track))
        marks.push_back ({ clip.range.getStart().inBeats(), clip.range.getEnd().inBeats(), 0.0f, 1.0f, colour, clip.muted });

    return marks;
}

bool Playlist::refreshOverviewMarks (const std::vector<TrackID>& tracks)
{
    const auto same = [] (const OverviewMark& a, const OverviewMark& b)
    { return juce::exactlyEqual (a.start, b.start) && juce::exactlyEqual (a.end, b.end) && a.colour == b.colour && a.faint == b.faint; };

    auto changed = false;

    for (const auto track : tracks)
    {
        const auto found = overviewMarks.find (track);

        // A track the overview doesn't show (one that holds no clips) has no marks.
        if (found == overviewMarks.end())
            continue;

        auto fresh = readOverviewMarks (track);
        changed = changed || ! std::equal (fresh.begin(), fresh.end(), found->second.begin(), found->second.end(), same);
        found->second = std::move (fresh);
    }

    return changed;
}

BeatRange Playlist::getContentRange() const
{
    // An empty song still shows some bars. Everything on the time line, sections included, so that an outline longer
    // than the song so far can be scrolled to and fits Zoom to Fit.
    return { BeatPosition(), BeatPosition::max (BeatPosition::fromBeats (16.0), getTimelineEnd (context)) };
}

void Playlist::timelineChanged()
{
    const MakingPass pass (*this); // a jump along the song makes its clips' components a part of a frame at a time
    // Where files dragged over the lanes would go: the beat under the pointer, which the view moving (following the playhead)
    // changes without a move of the mouse, which alone told it before, so that the line slid away from where a drop went.
    if (fileDropBeat.has_value())
        fileDropBeat = getFileDropBeat (fileDropX);

    layOutClips();
    lanes->repaint();
    sectionsStrip.viewChanged(); // a section's name being typed stays over it
    sectionsStrip.repaint();
    listenerNotesLane.viewChanged();
    tempoLane.repaint();
    chordLane.repaint();
}

void Playlist::gridChanged()
{
    lanes->repaint();
}

void Playlist::verticalScrollBarMoved (double newRangeStart)
{
    setScrollY (juce::roundToInt (newRangeStart));
}

bool Playlist::scrollVerticallyBy (int pixels)
{
    const auto before = scrollY;
    setScrollY (scrollY + pixels);
    return scrollY != before;
}

//==============================================================================
void Playlist::paint (juce::Graphics& g)
{
    paintEditorBackground (g);
}

void Playlist::paintOverChildren (juce::Graphics& g)
{
    paintTrackDrop (g);
}

void Playlist::resized()
{
    auto area = getLocalBounds();

    // The time bar (its tools are in its area's tab row: TimelineEditor::getToolRow()): the whole song in miniature with the part
    // in view over it, as FL Studio's scroll bar shows it along the top, then the song's sections over the bar numbers. Left of
    // them, over the track headers, the button that adds a track, and Shrink Other Tracks and Collapse All, as large as tools.
    auto timeBar = area.removeFromTop (overviewHeight + SectionsStrip::preferredHeight + rulerHeight);
    auto corner = timeBar.removeFromLeft (headerWidth).withTrimmedTop (overviewHeight).reduced (Space::s, Space::s);

    for (auto* button : { &collapseAllButton, &shrinkOthersButton })
    {
        button->setBounds (corner.removeFromRight (ToolRowTint::button).withSizeKeepingCentre (ToolRowTint::button, ToolRowTint::button));
        corner.removeFromRight (ToolRowTint::gap);
    }

    addTrackButton.setBounds (corner.withWidth (std::min (corner.getWidth(), Space::xl * 4)));
    getOverview().setBounds (timeBar.removeFromTop (overviewHeight));
    placeTimelinePart (sectionsStrip, timeBar.removeFromTop (SectionsStrip::preferredHeight));
    placeTimelinePart (ruler, timeBar);

    // Under it, what listeners wrote about the song, while there is any that isn't dealt with, and the note that is open, whole;
    // then, while the song's tempo changes, the tempo lane, and while it has chords, the chord lane, each with its header over
    // the track headers.
    auto notesRow = area.removeFromTop (listenerNotesLaneShown ? ListenerNotesLane::preferredHeight : 0);
    listenerNotesHeader.setBounds (notesRow.removeFromLeft (headerWidth));
    placeTimelinePart (listenerNotesLane, notesRow);
    listenerNoteBand.setHeaderWidth (headerWidth);
    listenerNoteBand.setBounds (area.removeFromTop (getListenerNoteBandHeight()));

    auto tempoRow = area.removeFromTop (tempoLaneShown ? TempoLane::preferredHeight : 0);
    tempoLaneHeader.setBounds (tempoRow.removeFromLeft (headerWidth));
    placeTimelinePart (tempoLane, tempoRow);

    auto chordRow = area.removeFromTop (chordLaneShown ? ChordLane::preferredHeight : 0);
    chordLaneHeader.setBounds (chordRow.removeFromLeft (headerWidth));
    placeTimelinePart (chordLane, chordRow);

    headerColumn.setBounds (area.removeFromLeft (headerWidth));
    headerEdge->setBounds (headerColumn.getBounds().removeFromRight (HeaderEdge::width)); // over the headers, right of their controls
    placeTimelinePart (*lanes, area);

    // An empty song's hint, near the lanes' top, in their middle, no wider than a paragraph reads.
    const auto hintWidth = std::min (area.getWidth() - 2 * Space::l, emptyHintWidth);
    auto hint = area.withSizeKeepingCentre (std::max (0, hintWidth), area.getHeight()).withTrimmedTop (2 * Space::l);
    emptyTitle.setBounds (hint.removeFromTop (Serif::titleHeight + Space::s));
    emptyText.setBounds (hint.removeFromTop (4 * (juce::roundToInt (TextSize::body) + Space::xs)));

    // The rows' scroll bar over the lanes' right edge, thin and see-through, as FL Studio's is: it takes no room of their own.
    verticalScrollBar.setBounds (area.removeFromRight (ScrollTint::overlayWidth));
    verticalScrollBar.toFront (false);

    layOutRows();
    setViewStart (getScrollTarget()); // where it is, or was going
}

int Playlist::getListenerNoteBandHeight()
{
    // As tall as what it says, but at least half of the playlist stays the song's.
    return listenerNoteBandShown
               ? std::min (listenerNoteBand.getHeightFor (getWidth()), std::max (ListenerNoteBand::preferredHeight, getHeight() / 2))
               : 0;
}

void Playlist::setListenerNotes (ListenerNotes* notes)
{
    listenerNotesLane.onChange = [this] { showListenerNotes(); };
    listenerNoteBand.onHeightChange = [this] { showListenerNotes(); };
    listenerNotesLane.onReply = [this]
    {
        if (! isShowing() && onNeedsSight != nullptr)
            onNeedsSight();

        showListenerNotes(); // the note was perhaps chosen just now, by the menu that this was picked from
        getListenerConversation().write();
    };
    listenerNotesLane.onLooked = [this] (const juce::String& problem, int numNew)
    {
        if (onListenerNotesLooked != nullptr)
            onListenerNotesLooked (problem, numNew);
    };
    listenerNotesLane.onHeardVersionNotOpened = [this] (const juce::String& why)
    {
        if (onHeardVersionNotOpened != nullptr)
            onHeardVersionNotOpened (why);
    };
    listenerNotesLane.onStemTrackPicked = [this] (TrackID track)
    {
        if (onStemTrackPicked != nullptr)
            onStemTrackPicked (track);
    };
    listenerNotesLane.setNotes (notes);
}

void Playlist::setListenerNotesShown (bool should)
{
    listenerNotesLane.setShowsNotes (should);
}

void Playlist::goToListenerNote (const ListenerNotes::Name& name)
{
    listenerNotesLane.goTo (name);
    turnPageToPlayhead();
}

void Playlist::showListenerNotes()
{
    // Not while the mouse holds something, a fader in a track's header or a clip, which would move away from under it.
    listenerNotesWait = juce::Component::isMouseButtonDownAnywhere();

    if (listenerNotesWait)
        return;

    listenerNotesHeader.update();
    listenerNoteBand.update();
    const auto hasMarks = listenerNotesLane.hasMarks(), hasNote = listenerNoteBand.hasNote();
    listenerNotesLane.setVisible (hasMarks);
    listenerNotesHeader.setVisible (hasMarks);
    listenerNoteBand.setVisible (hasNote);

    const auto before = std::pair (std::exchange (listenerNotesLaneShown, hasMarks), std::exchange (listenerNoteBandShown, hasNote));

    if (before != std::pair (hasMarks, hasNote) || getListenerNoteBandHeight() != listenerNoteBand.getHeight())
        resized();
}

void Playlist::showTempoLaneWithChanges()
{
    // A song of one tempo has it in the top bar alone, as other DAWs show their tempo tracks only once the tempo changes.
    const auto shown = hasTempoChanges (context);
    tempoLane.setVisible (shown);
    tempoLaneHeader.setVisible (shown);

    if (std::exchange (tempoLaneShown, shown) != shown)
        resized();
}

void Playlist::showChordLaneWithChords()
{
    // A guide to the song's chords, with nothing to show without them, as other DAWs' chord tracks show only once added.
    const auto shown = hasLaneChords (context);
    chordLane.setVisible (shown);
    chordLaneHeader.setVisible (shown);

    if (std::exchange (chordLaneShown, shown) != shown)
        resized();
}

void Playlist::setHeaderWidth (int width)
{
    width = juce::jlimit (minHeaderWidth, maxHeaderWidth, width);

    if (width != headerWidth)
    {
        headerWidth = width;
        resized();
        repaint();
    }
}

void Playlist::lookAndFeelChanged()
{
    updateScrollBarColours();
    emptyTitle.setFont (getVoiceTitleFont (*this));
}

void Playlist::updateScrollBarColours()
{
    makeSeeThrough (verticalScrollBar);
}

void Playlist::keepHeaderWidth()
{
    if (onHeaderWidthChanged != nullptr)
        onHeaderWidthChanged (headerWidth);
}

void Playlist::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    // Ctrl+wheel zooms around the pointer, as in FL Studio.
    if (e.mods.isCommandDown())
    {
        zoomByWheel (e.getEventRelativeTo (lanes.get()).position.x, wheel.deltaY);
        return;
    }

    // Alt+wheel makes every track taller or shorter, by whole pixels, the parts of a notch a trackpad sends added up.
    if (e.mods.isAltDown())
    {
        if (const auto pixels = takeWheelSteps (wheel.deltaY, TrackHeight::step / 2.0, heightWheelRest);
            context.hasProject() && pixels != 0)
        {
            resizeTracks (context, getAllPlaylistTracks (context), pixels);
            trackHeightChanged();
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

//==============================================================================
void Playlist::changeListenerCallback (juce::ChangeBroadcaster* source)
{
    if (range.isSource (source))
    {
        readRange();
        lanes->repaint();

        // Not the range looped last: a drag loops what it selects at once, and what loops may be another by now.
        if (range.isEmpty() || loopedSelection != range.getRange())
            loopSelectedRange();

        return;
    }

    // Who made the changes since the selection told of them last: the pointer, or a key or a command if any of them was theirs.
    const auto origin = selection.getOriginSince (std::exchange (selectionHeardAt, selection.getChangeCount()));
    readSelection();
    updateHeaders();
    updateClips();
    lanes->repaint(); // and the lanes' selected points

    updateShrunk();

    // The clip selected last is the one the Draw and Paint tools place (not a section, which is a clip too): of those this
    // change selected, the last in the playlist's order. (The selection lists clips in that order, not as they were
    // selected: the first of them was taken, known bug 56 until 2026-11-14.)
    const auto clips = selection.getClips();

    for (const auto clip : clips)
        if (std::find (clipsSelectedBefore.begin(), clipsSelectedBefore.end(), clip) == clipsSelectedBefore.end())
            lastClip = clip;

    clipsSelectedBefore = clips;

    // A track a key or a command selects, not all of it in view, is brought whole into view; nothing is scrolled for a selection
    // the pointer made in the playlist, on what the user sees (a click, a Shift+click on a track far from the first selected;
    // its mouse code says so: SongSelection::ByPointer), or one that selected no track anew (a clip clicked, a track taken
    // out). Changes heard together are the pointer's only if each of them was: a key's selection after a click in the same turn
    // comes into view. A button that runs a command (Add track) is the command's: the track it adds comes into view, as the key's
    // does. Every change scrolled back to the first selected track, hiding what was clicked (known bug 54 until
    // 2026-11-14).
    const auto tracks = selection.getTracks();
    std::vector<int> newRows;

    for (const auto track : tracks)
        if (std::find (tracksSelectedBefore.begin(), tracksSelectedBefore.end(), track) == tracksSelectedBefore.end())
            if (const auto row = getRowOf (track); row >= 0)
                newRows.push_back (row);

    tracksSelectedBefore = tracks;

    if (origin == SelectionOrigin::pointer || newRows.empty())
        return;

    if (std::none_of (newRows.begin(), newRows.end(), [this] (int row) { return isRowFullyInView (row); }))
        scrollToShow (*std::min_element (newRows.begin(), newRows.end()));
}

void Playlist::readSelection()
{
    selectedTracks = selection.getTracks();
    readSelectedPointsIfMoved(); // read already where a lane's own event changed them
}

void Playlist::readSelectedPoints()
{
    selectedPoints = selection.getSelectedAutomationPoints();
    pointsReadAtChange = selection.getChangeCount();
    pointsReadAtVersion = context.getSongVersion();
    ++pointsReads;
}

void Playlist::readSelectedPointsIfMoved()
{
    if (selection.getChangeCount() != pointsReadAtChange || context.getSongVersion() != pointsReadAtVersion)
        readSelectedPoints();
}

void Playlist::loopSelectedRange()
{
    // With FL Studio's keymap, the selected time range loops while it is selected, and then the song again, unless what loops is
    // something else by then (looping switched off, a loop drawn since, or put back by Escape).
    if (! context.hasProject() || ! getCommands().getKeymap().selectionLoops)
        return;

    if (! range.isEmpty())
    {
        loopedSelection = range.getRange();
        loopRange (context, *loopedSelection);
    }
    else if (const auto looped = std::exchange (loopedSelection, std::nullopt); looped.has_value() && getLoop (context) == looped)
    {
        loopSong (context);
    }

    getKeptSong().readLoop();
}

void Playlist::readRange()
{
    shownRange = range.isEmpty() ? std::nullopt : std::optional (range.getRange());
    shownRangeTracks = range.getTracks();
}

bool Playlist::isSelectedAsShown (TrackID track) const
{
    return std::find (selectedTracks.begin(), selectedTracks.end(), track) != selectedTracks.end();
}
} // namespace phazite::ui
