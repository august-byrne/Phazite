// SPDX-License-Identifier: AGPL-3.0-or-later
// The audio clip editor (docs/design.md, section 7; roadmap step 2.6): one audio clip, large, in the editor dock's first
// tab while the selection is an audio clip or a track that holds audio, as the piano roll is for MIDI clips. It shows the
// clip's whole audio file, as wide as the editor, and never scrolls or zooms (the owner, 2026-10-30): the clip's part of it
// in its track's color, with what its edges trim off shaded; its ruler counts the song's bars where the audio plays, so
// that what is trimmed lines up with the song. In its area's tab row, after Snap and the grid (it has no tools), how the
// clip plays it: its gain, with Normalize beside it, which sets the gain from the clip's loudest peak, its pitch and fine
// tuning, Reverse, and Follow Tempo with the tempo the audio was played at; what doesn't fit there is in the row's More
// menu, a field as an item that opens one to type in (until 2026-12-04 they were a column down the left, a quarter of the
// audio's width in the default window). The clip's name and its file's name, rate and length are written at the audio's foot. On the audio, the
// clip's edges, brackets with a grip,
// trim it, the round handles at its top corners fade it, and a drag on the clip's part moves it along the audio, the clip
// staying where it is in the song (as the Slip tool does in the playlist); a double-click on a fade's handle takes the fade
// away. Each fade's curve bends by the handle in its middle, dragged up or down, as an automation lane's line bends: a
// double-click straightens it, and a right-click switches it between a curve and an S-curve (PlaylistValues.h: FadeCurve).
// Along the audio's top, its warp markers, as Ableton Live's (AudioClipModel.h: Warping): the hits found in the audio as
// small ticks; a double-click there pins the audio to its beat with a marker, a marker drags (the audio either side
// stretching to fit), and a hit drags too, as the marker it becomes; a double-click on a marker takes it away, and a
// right-click offers Quantize Audio and Remove Warp Markers. Quantize (edit.quantize) moves the clip's hits to the grid. It
// has no tools to choose: those handles are its one way. It works by IDs, through the model's AudioClipModel.h and
// PlaylistModel.h.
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

#include <memory>
#include <optional>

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

    // TimelineEditor. The view shows the clip's whole audio, always (but while a warp marker is dragged: the audio may grow
    // past it then); nothing here is selected to nudge. Quantize moves the hits in the clip's audio to the grid, as Ableton
    // Live's Ctrl+U in its sample editor (AudioClipModel.h: quantizeAudio()).
    bool isViewFixed() const override { return true; }
    bool canUseTool (Tool) const override { return false; }
    bool canNudgeSelection() const override { return false; }
    void nudgeSelection (int) override {}
    bool canQuantizeSelection() const override;
    void quantizeSelection() override;
    juce::String getQuantizeName() const override { return "Quantize Audio"; }

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    struct Waveform; // the clip's audio, with its handles

    ProjectContext& context;
    ClipWaveformMaker* const waveformMaker; // the clip's waveform's, if any
    int shownProject = -1;                  // the project shown (ProjectContext::getProjectNumber()), to tell another one from the same one
    ClipID clip;
    std::optional<AudioClipInfo> info;       // the clip as it was shown last
    std::optional<juce::Colour> trackColour; // and its track's colour then

    // The row's settings (TimelineEditor::getToolRow()), each field's unit its name ("-3.0 dB", "+2 st", "+10 ct", "120 BPM").
    NumberField gainField, pitchField, fineField, tempoField;
    IconButton normalizeButton { "Normalize", Icon::normalize }; // at the gain's right
    IconButton reverseButton { "Reverse", Icon::reverse }, followButton { "Follow tempo", Icon::metronome };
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
    bool viewHeld = false; // while a warp marker is dragged, the view stays as it was (fitView())

    //==============================================================================
    void projectChanged() override; // another project, or none
    void songChanged (const SongChanges&) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override; // the selection changed

    void setClip (ClipID);
    void refresh();   // shows the clip as it is now
    int readAt = -1;  // the song's version refresh() read it at: a change told at it was shown already, by the editor's own edit
    int reads = 0;    // countReads()
    void lookAgain(); // preparingCheck's: shows the clip again only once its audio's state changed or its hits were found
    void updateControls();
    void fitView(); // the clip's whole audio, as wide as the editor
    void setUpField (NumberField&, const juce::String& undoName, std::function<void()> change);
    void changePitch(); // to what the pitch and fine fields show
    bool isTypingInField() const;

    // TimelineEditor
    juce::Rectangle<int> getTimelineArea() const override;
    BeatRange getContentRange() const override;
    void timelineChanged() override;
    bool cancelDrag() override; // Escape: a handle's or the audio's drag
};
} // namespace phazite::ui
