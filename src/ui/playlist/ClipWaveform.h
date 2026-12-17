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
// Zoomed in closer than its levels (fewer than 256 of the file's samples a pixel), it draws from the samples themselves: of
// the stretch it draws and as much again either side, read on a thread of their own, the file opened for the read alone,
// and kept while it draws them; until they are read, its levels, in steps. Each pixel is the lowest and highest sample
// under it; where a sample is wider than a pixel, a line goes through them, with a dot on each where they are far apart.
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

    // Whether it waits for the samples of a stretch it draws closer than its levels (for tests).
    virtual bool isReadingSamples() const { return false; }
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

    // Tests: likewise what the thread that reads the samples of a stretch drawn close in does before it opens the file.
    void setBeforeSamplesRead (std::function<void (const juce::File&)>);

    // Tests: how many times its waveforms opened a file to read its levels (each a reader made), how many of those and of
    // the reads of samples were on the message thread, and how many of the readers are alive now; and how many times they
    // opened a file to read the samples of a stretch drawn close in, and how many of those readers are alive; and how many
    // times they drew their pictures anew. Any thread.
    struct Files
    {
        int opens = 0, opensOnMessageThread = 0, readersAlive = 0, sampleReads = 0, sampleReadersAlive = 0, drawings = 0;
    };

    Files countFiles() const;

private:
    struct Levels;
    struct Shared;
    struct Samples;
    class Waveform;

    std::shared_ptr<Shared> shared; // what the files' openings and readers count, and the tests' hold before an open
    std::weak_ptr<Levels> levels;   // while any of its waveforms is alive

    JUCE_DECLARE_NON_COPYABLE (ClipWaveforms)
};
} // namespace phazite::ui
