// SPDX-License-Identifier: AGPL-3.0-or-later
// A clip in the playlist: in its track's color, a preview of what it holds (an audio clip's waveform and fades, a MIDI
// clip's notes), which fills it, and over that its name where it says more than its track's header does, and marks for an
// alias and for a sample that follows the tempo. It only draws: the playlist handles the mouse, with the Smart Tool. The
// playlist makes one only for a clip in view, and one for what is being recorded on each track that records (showRecording()).
#pragma once

#include "ClipWaveform.h"
#include "model/arrangement/PlaylistModel.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/KeptText.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <optional>
#include <vector>

namespace phazite::ui
{
class ClipComponent : public juce::Component
{
public:
    ClipComponent (ProjectContext&, ClipID);
    ~ClipComponent() override;

    ClipID getClip() const noexcept { return id; }
    const ClipInfo& getInfo() const noexcept { return info; } // as it was shown last

    // Shows the clip as it is now (getClip() in model/arrangement/PlaylistModel.h), with what it holds; call it when
    // the song changes. Told that what it holds (its notes, its audio) is as it was, a clip as it was keeps its picture and
    // reads nothing again, unless its waveform would draw otherwise now (ClipWaveform::readClip()).
    void showClip (const ClipInfo&, bool whatItHoldsChanged = true);

    // An audio clip's waveform, which the playlist keeps while the clip is in the song (this only while it is in view),
    // or nullptr.
    void showWaveform (ClipWaveform*);

    // Shows it in its track's colour (drawn in the look's hue; unknownTrackColour's grey for nothing), whether it is selected,
    // frosted if its track is frozen, and faint, as a muted clip is, while its track isn't heard (muted, or kept quiet by other
    // tracks' solos).
    void showLook (std::optional<TrackColourKey>, bool isSelected, bool isFrozen = false, bool trackSilent = false);

    // While its render is being made (model/arrangement/AudioClipModel.h), how far it has come, from 0 to 1: its waveform
    // faint, as it is silent until then, and a bar along its bottom edge; nothing once it plays.
    void showRendering (std::optional<double> progress);
    std::optional<double> getRendering() const noexcept { return rendering; }

    // Whether its render failed (model/arrangement/AudioClipModel.h: getClipsWhoseRenderFailed()), which it shows in place
    // of the render's progress: its waveform faint, as it is silent, and a bar along its bottom edge in the warning colour.
    void showRenderFailed (bool);
    bool hasRenderFailed() const noexcept { return renderFailed; }
    juce::Colour getColour() const noexcept { return colour; } // its track colour's hue in its look
    bool isFrozen() const noexcept { return frozen; }
    bool isFaint() const noexcept { return info.muted || trackSilent; } // muted, or on a track that isn't heard
    juce::Colour getInk() const;                                        // what is drawn on it: its notes, its waveform

    // What its tag at its top left says: its name where that isn't its track's, which the track's header shows (a sample's,
    // or one given it), and the take a clip recorded round a loop plays, of how many; nothing for a clip called after its
    // track, which shows no tag. A recording's says that it records, and round a looped range which take.
    juce::String getLabel() const;

    // Shows what is being recorded rather than a clip of the song (player/transport/RecordingModel.h:
    // getRecordingsInProgress()), growing as it records: its edge in the danger colour, as record buttons are, and a tag
    // that says it records, round a looped range the take it is on (from 1); a MIDI recording's notes, as they are played,
    // are given to it (showNotes()), and an input's waveform is one that draws what has come in.
    void showRecording (int take);
    void showNotes (std::vector<NoteShape>);
    bool isRecording() const noexcept { return recordingTake > 0; }

    // While a recording grows with the playhead, where its end is drawn, from its left: between pixels, at the playhead's
    // line, so that it stays there while the song glides under the line by parts of a pixel; in a column of its own, it went
    // from the line to a pixel short of it and back at every frame. Nothing: at its bounds' end, as a clip's is.
    void showRecordingEnd (std::optional<float>);

    void paint (juce::Graphics&) override;
    void lookAndFeelChanged() override; // its track colour in the new look's hue

    // How many times it has painted itself, rather than been drawn from its picture (for the speed gates).
    int countPaints() const noexcept { return paints; }

private:
    ProjectContext& context;
    const ClipID id;
    ClipInfo info;
    std::vector<NoteShape> notes; // a MIDI clip's
    std::optional<TrackColourKey> colourKey;
    juce::Colour colour; // colourKey's hue, worked out as it is shown and again when the look changes
    bool selected = false, frozen = false, trackSilent = false, renderFailed = false;
    int recordingTake = 0;             // while it shows a recording: the take it is on, from 1
    std::optional<float> recordingEnd; // showRecordingEnd()
    std::optional<double> rendering;   // to a hundredth
    ClipWaveform* waveform = nullptr;  // an audio clip's, the playlist's
    int paints = 0;                    // countPaints()

    // The marks at its top right, once drawn, and the color each drawing is in now: an alias's link, and the metronome of a
    // sample that follows the tempo.
    std::unique_ptr<juce::Drawable> aliasMark, tempoMark;
    juce::Colour aliasMarkColour { madeIconColour }, tempoMarkColour { madeIconColour };

    // Its name's tag's text (getLabel()), laid out once rather than at each paint: a clip too long to keep as a picture is
    // painted again at each frame the song scrolls.
    KeptText labelText { juce::Font (juce::FontOptions (TextSize::small)), {} };

    juce::Colour getFill() const;
    void describe();                                              // what screen readers say of it besides its name
    juce::Rectangle<int> getShape() const;                        // what it draws in: all of it but its last pixel's column
    void paintTags (juce::Graphics&, juce::Rectangle<int> shape); // its name and its marks, over what it holds
    void paintFades (juce::Graphics&, juce::Rectangle<int>);
    void paintNotes (juce::Graphics&, juce::Rectangle<int>, juce::Colour);
};

// Shades what a fade takes away from an audio clip, above its curve from silence (at x0) to full volume (at x1) between
// a top and a bottom, as the playlist and the audio clip editor draw fades: all of it, or the part of it across a range of x
// (the audio clip editor's, near its view, where a fade zoomed in on is millions of pixels long).
void paintFade (juce::Graphics&, double x0, double x1, float top, float bottom, FadeCurve,
                std::optional<juce::Range<double>> across = std::nullopt);
} // namespace phazite::ui
