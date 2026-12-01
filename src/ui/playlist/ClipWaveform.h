// SPDX-License-Identifier: AGPL-3.0-or-later
// An audio clip's waveform as the playlist and the audio clip editor draw it, and what makes them: ClipWaveforms, Phazite's
// own cache of the levels of the files audio clips play (JUCE's thumbnails), read in the background and kept while any
// waveform shows, one for each file however many clips play it, which whoever makes the views owns and hands to them (the
// main window). A view handed none shows no waveforms (in most tests).
#pragma once

#include "model/base/Beats.h"
#include "model/base/IDs.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>

namespace phazite
{
class ProjectContext;
}

namespace phazite::ui
{
// It keeps what it drew last, for one area and stretch of the file, as a mask that it fills with the current colour, and
// draws of it only what the Graphics context's clip region asks for: give it the same area while the view stays the same
// (the part of the clip in view, not the part being painted), and a strip that repaints, such as under the playhead,
// reads nothing again. It looks the same wherever a part of a pixel moves it, as the playlist moves the song it glides.
class ClipWaveform
{
public:
    virtual ~ClipWaveform() = default;

    // Draws the clip's waveform over an area of a component as wide as the clip (width), in the current colour.
    virtual void paint (juce::Graphics&, juce::Rectangle<int> area, int width) = 0;

    // Draws what the clip's audio file plays over a stretch of the song, which can reach past the clip's edges to the audio
    // trimmed off it: the stretch's start at the area's left, its end at its right. Nothing where the file has no audio.
    virtual void paintSpan (juce::Graphics&, juce::Rectangle<int> area, BeatRange span) = 0;

    // Lets go of what it keeps of what it drew last, while nothing shows it (the playlist's clip left the view): it draws
    // it again when it next paints.
    virtual void forgetDrawing() {}

    // Reads what it draws of the clip again, as the song holds it now (model/arrangement/AudioClipModel.h:
    // getClipWaveformInfo()), which it paints from: what shows it calls this as it shows the clip and as the song changes
    // what it draws of it (the clip itself, its file, its warp markers, its gain, the song's tempo where the clip plays its
    // seconds); it reads it as it is made too. Returns whether it would draw otherwise than it drew last (the stretches of its
    // file along the song, its gain, its file or the levels read of it), and true while it has drawn nothing: a picture of
    // the clip keeps its waveform exactly while this is false.
    virtual bool readClip() { return true; }
};

// What makes the waveforms of the open project's audio clips for a view, which it outlives. Each calls loaded() on the
// message thread as more of its levels load, for what shows it to paint it again (and to drop a picture of it, such as the
// playlist's clips keep).
class ClipWaveformMaker
{
public:
    virtual ~ClipWaveformMaker() = default;
    virtual std::unique_ptr<ClipWaveform> makeWaveform (ProjectContext&, ClipID, std::function<void()> loaded) = 0;
};

// The waveforms drawn from the levels of the clips' files. The levels of every file a waveform has drawn are kept in memory
// while any of its waveforms is alive (the 200 most recently used), so that a clip that plays a file another has drawn draws
// without its file being opened again; they go with the last of its waveforms, which share them, so that a waveform may
// outlive this. Message thread.
class ClipWaveforms final : public ClipWaveformMaker
{
public:
    ClipWaveforms();
    ~ClipWaveforms() override;

    std::unique_ptr<ClipWaveform> makeWaveform (ProjectContext&, ClipID, std::function<void()> loaded) override;

    // Tests: what the thread that opens a clip's file for its waveform does before it opens it, given the file (held there
    // until let go, as a drive that is slow to wake), or nothing. Any thread.
    void setBeforeFileOpens (std::function<void (const juce::File&)>);

    // Tests: how many times its waveforms opened a file to read it (each a reader made), how many of those were on the
    // message thread, and how many of the readers are alive now. Any thread.
    struct Files
    {
        int opens = 0, opensOnMessageThread = 0, readersAlive = 0;
    };

    Files countFiles() const;

private:
    struct Levels;
    struct Shared;
    class Waveform;

    std::shared_ptr<Shared> shared; // what the files' openings and readers count, and the tests' hold before an open
    std::weak_ptr<Levels> levels;   // while any of its waveforms is alive

    JUCE_DECLARE_NON_COPYABLE (ClipWaveforms)
};
} // namespace phazite::ui
