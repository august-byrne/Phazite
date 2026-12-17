// SPDX-License-Identifier: AGPL-3.0-or-later
// The audio clip editor (docs/design.md, section 7; roadmap steps 2.6 and S5.12): one audio clip, large, in the editor dock's
// first tab while the selection is an audio clip or a track that holds audio, as the piano roll is for MIDI clips. It opens a
// clip on its whole audio file, as wide as the editor, and zooms and scrolls as the piano roll does: Ctrl and the wheel zoom
// about the pointer, the wheel either way scrolls along time (it has no rows), the zoom commands act on it while it was used
// last, and the overview along its top shows all of the audio in miniature, the part in view dragged to scroll. It zooms out
// no further than all of the audio, and in until a sample is a few pixels wide where the clip plays it fastest, so that a
// hit can be placed to the sample. The view stays where it was put across edits, Undo and the clip's renders; another clip
// shown, or Zoom to Fit, fits the whole audio again. The clip's part of the audio is in its track's color, with what its
// edges trim off shaded; its ruler counts the song's bars where the audio plays, so that what is trimmed lines up with the
// song. In its area's tab row, after Snap, the grid and Follow (it has no tools), how the clip plays it: its gain, with
// Normalize beside it, which sets the gain from the clip's loudest peak, its pitch and fine tuning, Reverse, and Follow
// Tempo with the tempo the audio was played at; what doesn't fit there is in the row's More menu, a field as an item that
// opens one to type in. The clip's name and its file's name, rate and length are written at the audio's foot. On the
// audio, the clip's edges, brackets with a grip, trim it, the round handles at its top corners fade it, and a drag on the
// clip's part slips its audio under it, the clip staying where it is in the song (as the Slip tool does in the playlist); a
// double-click on a fade's handle takes the fade away. Each fade's curve bends by the handle in its middle, dragged up or
// down, as an automation lane's line bends: a double-click straightens it, and a right-click switches it between a curve
// and an S-curve (PlaylistValues.h: FadeCurve). Along the audio's top, its warp markers, as Ableton Live's
// (AudioClipModel.h: Warping): the hits found in the audio as small ticks; a double-click there pins the audio to its beat
// with a marker, a marker drags (the audio either side stretching to fit), and a hit drags too, as the marker it becomes; a
// double-click on a marker takes it away, and a right-click offers Quantize Audio and Delete Warp Markers. With Snap on,
// what a drag places goes onto the clip's start or end, a warp marker or a hit near the pointer before the grid, a line in
// the accent colour showing where. Quantize (edit.quantize) moves the clip's hits to the grid. It has no tools to choose:
// those handles are its one way. It works by IDs, through the model's AudioClipModel.h and PlaylistModel.h.
#pragma once

#include "model/arrangement/AudioClipModel.h"
#include "model/commands/SongGesture.h"
#include "model/project/ProjectContext.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/TypedField.h"
#include "ui/playlist/ClipWaveform.h"
#include "ui/theme/Icons.h"
#include "ui/timeline/TimelineEditor.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace phazite::ui
{
class AudioClipEditor : public TimelineEditor,
                        private ProjectContext::Listener,
                        private juce::ChangeListener
{
public:
    // Shows the open project's audio clips, and none while no project is open: the clip's audio with the waveform a maker
    // makes (ui/playlist/ClipWaveform.h), which outlives this, and none without one.
    AudioClipEditor (CommandBridge&, ProjectContext&, ClipWaveformMaker* = nullptr);
    ~AudioClipEditor() override;

    // Shows an audio clip, with its audio in view; anything else shows nothing. The editor follows the song's selection by
    // itself (AudioClipModel.h: getAudioClipToEdit()); this is for opening a clip, as double-clicking it does.
    void showClip (ClipID);
    ClipID getClip() const; // the clip shown, while it is still an audio clip in the song

    // Tells the lower panel the clip it edits, while it shows (model/mixer/MixerModel.h: followClipEditor()): as the clip editor
    // shows it in the piano roll's place too (ui/shell/Panels.h: ClipEditorView), which it heard of the selection before, hidden.
    void tellLowerPanel();

    // The lower panel shows one track (model/mixer/MixerModel.h: getShownChannel()), which is this one's clip's: it shows the
    // panel's track's clip where that is another track, or its clip went, and tells the panel the clip it moved to on its own
    // (a clip opened, its clip moved to another track), while it is the clip editor's editor that shows (visible: the clip
    // editor shows it or the piano roll, one at a time). Also as the clip editor shows it in the piano roll's place for
    // anything but audio clips selected (ui/shell/Panels.h: ClipEditorView::show()), where what it held while hidden may be
    // another track's.
    void followLowerPanel();

    // The state of the clip's audio as it shows now (ready, preparing, failed, missing), which it says over the waveform when
    // not ready; nothing while no clip shows (for tests).
    std::optional<AudioState> getShownState() const { return info.has_value() ? std::optional (info->state) : std::nullopt; }

    // The handles on the clip's audio, and where each is, in the waveform's coordinates (for tests); empty while no clip
    // shows.
    enum class Handle
    {
        trimStart,
        trimEnd,
        fadeIn,
        fadeOut,
        bendIn, // in the middle of the fade's curve, while it is wide enough to bend
        bendOut
    };

    juce::Rectangle<int> getHandleBounds (Handle) const; // empty for one that doesn't show
    juce::Component& getWaveformComponent() noexcept;    // where the clip's audio is drawn, for tests
    int countReads() const noexcept { return reads; }    // how many times it read the clip as it is now, for tests

    // TimelineEditor. The view stays within the clip's whole audio, with a little room either side for its edges' grips, and
    // zooms in until a sample is AudioClipTint::deepestSample pixels wide where the clip plays its audio fastest; both as
    // they were while a drag on the audio goes on, the audio growing past the view or shrinking in it. Nothing here is
    // selected to nudge. Quantize moves the hits in the clip's audio to the grid, as Ableton Live's Ctrl+U in its sample
    // editor (AudioClipModel.h: quantizeAudio()).
    juce::Range<double> getZoomLimits() const override;
    std::optional<BeatRange> getViewBounds() const override;
    bool canUseTool (Tool) const override { return false; }
    bool canNudgeSelection() const override { return false; }
    void nudgeSelection (int) override {}
    bool canQuantizeSelection() const override;
    void quantizeSelection() override;
    juce::String getQuantizeName() const override;

    void paint (juce::Graphics&) override;
    void resized() override;

    // Ctrl and the wheel zoom about the pointer, as in the piano roll; the wheel either way scrolls along time.
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    // The beat a drag in the editor is snapped to now, if one is snapped to the clip's start or end, a warp marker or a hit
    // (for tests): the accent line it shows there.
    std::optional<BeatPosition> getSnappedBeat() const;

private:
    struct Waveform; // the clip's audio, with its handles

    ProjectContext& context;
    ClipWaveformMaker* const waveformMaker; // the clip's waveform's, if any
    int shownProject = -1;                  // the project shown (ProjectContext::getProjectNumber()), to tell another one from the same one
    ClipID clip;
    std::optional<AudioClipInfo> info;         // the clip as it was shown last
    std::optional<TrackColourKey> trackColour; // and its track's colour then

    // The row's settings (TimelineEditor::getToolRow()), each field's unit its name ("-3.0 dB", "+2 st", "+10 ct", "120 BPM").
    NumberField gainField, pitchField, fineField, tempoField;
    IconButton normalizeButton; // at the gain's right
    IconButton reverseButton, followButton;
    std::unique_ptr<SongGesture> fieldDrag; // while a field is dragged: the drag's one undo step
    std::unique_ptr<TypedField> typedField; // a field that isn't in the row, typed in over the row's More button (typeValueOf())
    void addFieldToRow (NumberField&, int width, int priority, int gapBefore);
    void typeValueOf (NumberField&);
    void setReversed (bool);
    void setFollowsTempo (bool);
    juce::Label fileLabel; // the clip's name and its file's: name, rate, channels and length, at the audio's foot
    void placeFileLabel();
    std::unique_ptr<Waveform> waveform;
    // While Phazite renders the clip's audio, or finds its hits, a look about four times a second (every eighth tick of the
    // displays' ticker) while the editor shows, to show them once ready.
    bool waitsForAudio = false;
    TickedLook preparingCheck;

    // The view: fitted to the clip's audio once it shows at a width (fitDue), and otherwise kept where it is, within what it
    // stays within and as far in as it goes, as the clip is now, or as it was as a drag on the audio began (held).
    bool fitDue = false;
    double mostPixelsPerBeat = TimelineView::maxPixelsPerBeat;
    std::optional<BeatRange> heldBounds;
    void holdView (bool); // from a drag's press to its release
    void keepView();      // after the clip changed: within its audio as it is now, or fitted to it where it is wholly outside

    //==============================================================================
    void projectChanged() override; // another project, or none
    void songChanged (const SongChanges&) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override; // the selection changed

    void setClip (ClipID);

    // What it follows of the lower panel (followLowerPanel(), above): its clip's track as it was shown last, the selection's
    // change count as it followed it last, and the panel's track as it followed it last or told it of its own.
    TrackID getShownTrack() const; // its clip's track, as it was shown last; none without one
    std::uint64_t selectionFollowed = 0;
    std::optional<TrackID> followedTrack;
    void refresh();   // shows the clip as it is now
    int readAt = -1;  // the song's version refresh() read it at: a change told at it was shown already, by the editor's own edit
    int reads = 0;    // countReads()
    void lookAgain(); // preparingCheck's: shows the clip again only once its audio's state changed or its hits were found
    void updateControls();
    void fitView(); // the clip's whole audio, as wide as the editor, with a little room either side
    void setUpField (NumberField&, const juce::String& undoName, std::function<void()> change);
    void changePitch(); // to what the pitch and fine fields show
    bool isTypingInField() const;

    // TimelineEditor
    juce::Rectangle<int> getTimelineArea() const override;
    BeatRange getContentRange() const override;
    void timelineChanged() override;
    bool cancelDrag() override;                                  // Escape: a handle's or the audio's drag
    std::vector<OverviewMark> getOverviewMarks() const override; // all of the audio, faint, the clip's part, and its markers
    std::vector<OverviewMark> shownMarks;                        // as the overview was given them last
};
} // namespace phazite::ui
