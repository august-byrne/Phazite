// SPDX-License-Identifier: AGPL-3.0-or-later
// The renders that audio clips play stretched, pitched or reversed (AudioClips.h; roadmap step 2.18): made with Phazite's
// stretcher (devices/stretch/Stretch.h) into the song's cache folder (Song::getCacheFolder()), the project's Cache folder, as 32-bit WAV files
// at the source's rate. A render is never changed once made: other settings make another file, so undo plays the old
// one again at once.
#pragma once

#include "devices/stretch/Stretch.h"
#include "model/base/BackgroundJobs.h"
#include "model/base/IDs.h"
#include "model/base/Song.h"
#include "model/base/internal/SongValues.h"
#include "model/engine/AudioFiles.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace phazite
{
// Renders a file with some settings into another, on the calling thread: into a file beside it first, which becomes the
// render once it is whole. Returns false if the source can't be read or the render written, or shouldStop stopped it;
// true if the render is there, even if someone else made it meanwhile. framesWritten, if given, counts the frames written
// so far, for another thread to show how far it has come.
bool renderClipAudio (const juce::File& source, const stretch::Settings&, const juce::File& render,
                      const std::function<bool()>& shouldStop = {}, std::atomic<juce::int64>* framesWritten = nullptr);

// A render a project's background threads are making (ClipRenders, below), as its job, its keeper and whoever waits for it
// share it: the switch that stops it; its frames, written and all (0 until its job has read its source's length); whether
// its job has begun and ended; and what tells of its end.
struct ClipRenderUnderWay
{
    std::atomic<bool> stopped { false }, begun { false }, ended { false };
    std::atomic<juce::int64> written { 0 }, length { 0 };
    juce::WaitableEvent endedEvent { true };

    static_assert (std::atomic<juce::int64>::is_always_lock_free);
};

// A clip's render that isn't there yet, with what it is made from, how many frames its source has (as the song's record of
// files says: getAudioFileInfo()), and the background threads' making of it, where a project's are making it as it is
// found (none where they aren't, or once they let it go).
struct ClipRenderToMake
{
    juce::File render, source;
    stretch::Settings settings;
    juce::int64 sourceLength = 0;
    std::weak_ptr<const ClipRenderUnderWay> underWay {};
};

// The clips' renders that aren't there yet, each once, read from the song on the message thread: their sources asked about
// now, as the player made next asks about each file it doesn't know yet (getRenderFile()), so that each is named as that
// player will name it (a source written again within the second, under another); each with the song's ClipRenders' making
// of it, where they are making it.
std::vector<ClipRenderToMake> findMissingClipRenders (const Song&);

// Makes them, on the calling thread (any but the audio thread: nothing of the song is read), one after another, until
// shouldStop (asked between the stretcher's blocks) says stop, telling how far it has come, from 0 to 1 by their frames, as
// it asks. One the song's background threads had begun as it was found, and still make, is theirs: waited for, as far as it
// comes told and shouldStop asked as it goes, rather than made a second time beside it (known bug 223). Returns those it
// made, or that someone else made meanwhile.
juce::Array<juce::File> makeClipRenders (const std::vector<ClipRenderToMake>&, const std::function<bool()>& shouldStop = {},
                                         const std::function<void (double)>& progress = {});

// For the tests: what is called on the thread that makes them (makeClipRenders(), and a project's ClipRenders' jobs, below)
// each time the stretcher asks whether to stop, with what says whether to; none if not set. Set while none are made.
void setClipRenderStopSeam (std::function<void (const std::function<bool()>& shouldStop)>);

// For the tests: what is called on the thread that makes a render as what it made is about to take the render's place, with
// the render; none if not set. Set while none are made.
void setClipRenderPlaceSeam (std::function<void (const juce::File& render)>);

// How many renders makeClipRenders() has begun to wait for a project's background threads to make (ClipRenders, below)
// since the program started, rather than make them again: for the tests.
int countClipRenderWaits();

// Has renders newly made played: what plays the song is told that its files changed (Song::tellPlayedFilesChanged()), and
// plays them from there, before this returns. Nothing where none were made. Message thread.
void announceClipRenders (const Song&, const juce::Array<juce::File>& made);

// All three on the calling thread, the message thread: every clip's render that isn't there yet made, and each new one
// played. What the project's ClipRenders does in the background; the tests call it before they render a song whose renders
// they need (a render, OfflineRender.h, makes them on its own thread, as each job's turn comes). Returns false if shouldStop
// stopped it or a render failed.
bool renderMissingClipAudio (const Song&, const std::function<bool()>& shouldStop = {});

// How many renders renderClipAudio() has made since the program started, on the message thread and on other threads: for
// the tests that a render makes them off the message thread.
struct ClipRendersMade
{
    int onMessageThread = 0, elsewhere = 0;
};

ClipRendersMade countClipRendersMade();

// Deletes the renders in the song's cache folder that no clip plays, and any left half-made. When a project closes
// (model/mixer/internal/Freeze.h: purgeCache()).
void purgeClipRenders (const Song&);

//==============================================================================
// Makes the renders a song's clips need, in the background, while the project context holds it: each one that
// isn't there yet, a short while after the clips last changed (a drag of a clip's tempo makes no render for each value
// it passes), or a source was found written again in its place (its render is named for what is on the disk:
// getRenderFile()), two at a time. When one is ready, the engine plays it, so that the clip sounds.
// Which renders are there it knows without asking the disk on the message thread: those its jobs made or found made, and
// those one look at the song's cache folder found, on a thread of its own, as it starts and whenever the folder is another
// (a project saved elsewhere), each with its identity as the look read it, kept as the one known (model/engine/
// AudioFiles.h: keepFileIdentity()); and one an ask found gone since it was known there is taken for gone
// (findWhenFoundGone()), the ask telling of it (FileIdentityListener; what plays asks about the renders it plays at a plan).
// Nothing starts while the folder is looked at. So a render deleted behind Phazite's back while the project is open is
// made again once the next plan that plays it finds it gone, and is silent until then.
// One that no clip needs any more stops. One that fails (its source can't be read, or the cache folder written) is
// remembered and not tried again until its source changes (its date or its size, which names another render), or, for one
// whose folder couldn't be written, until the folder can be (both looked at every two seconds while any failed:
// checkFailedAgain()), or the clip needs another render (other settings, or another cache folder) or needs it again after
// no clip did: its clips stay silent and say so (hasFailed(), getFailedClips()).
class ClipRenders : private SongValues::Listener,
                    private FileIdentityListener,
                    private juce::Timer,
                    private juce::AsyncUpdater
{
public:
    explicit ClipRenders (const Song&);
    ~ClipRenders() override;

    // Whether any clip still waits for its render (one not known to be there, as the folder is looked at too): those that
    // failed wait for nothing. Asks the disk nothing.
    bool isRendering() const;

    // Whether a render failed and won't be tried again until what it is made from changes; and whether any did.
    bool hasFailed (const juce::File& render) const;
    bool hasFailures() const noexcept { return ! failed.empty(); }

    // The clips whose renders failed: found again whole as failures are added or cleared, and, for each clip added or
    // changed since (a paste, a duplicate, a clip whose settings now need another render), by a look at that clip alone the
    // next time this is asked, not each time (the playlist asks while it shows any). That look asks the disk nothing: a clip
    // whose source's identity isn't known yet waits for the renders to be found again (update()), which may ask.
    const std::vector<ClipID>& getFailedClips() const;

    // What its timer does every two seconds while any failed: tries again each whose source changed; and has the folders of
    // those whose folders couldn't be written looked at in the background, trying again, as that check ends, each whose
    // folder can be written now. Called by a test, at once.
    void checkFailedAgain();
    bool isCheckingFolders() const noexcept { return checkingFolders; }

    // How many renders it has started, all told: for the tests that one isn't tried again.
    int getRendersStarted() const noexcept { return rendersStarted; }

    // Whether the song's cache folder is being looked at, which ends with a look at every clip (handleAsyncUpdate()): for the
    // tests, which wait for it as their song is made, so that none that counts looks at the clips counts that one too.
    bool isLookingAtFolder() const noexcept { return looking; }

    // How far the renders being made have come, since none was (for the status bar's bar): how many are being made or wait
    // their turn (clips that play the same render count once), and how much of all their frames is done, from 0 to 1, of
    // those whose length their jobs have read; never less than it said last while any are being made.
    struct Progress
    {
        int renders = 0;
        double done = 0.0;
    };

    Progress getProgress() const;

    // How far one render has come, from 0 to 1, while it is being made or waits its turn; nothing otherwise.
    std::optional<double> getProgressOf (const juce::File& render) const;

    // The making of a render, while it is being made or waits its turn and no clip has stopped needing it; none otherwise.
    // Message thread (findMissingClipRenders()).
    std::weak_ptr<const ClipRenderUnderWay> findUnderWay (const juce::File& render) const;

    const Song& getSong() const noexcept { return song; }

private:
    using Render = ClipRenderUnderWay;

    const Song& song;
    BackgroundJobs jobs;
    BackgroundJobs looks; // the looks at the cache folder, one at a time, never behind a render

    // The renders being made: never the jobs themselves, which go as they end, between any two calls here.
    std::map<juce::File, std::shared_ptr<Render>> running;

    // The frames of the renders made since none was being made, and how many they are, those stopped left out, for
    // getProgress(); and what it showed last while any were being made, which it never shows less than until none is.
    juce::int64 framesMade = 0;
    juce::int64 rendersMade = 0;
    mutable double doneShown = 0.0;

    // The renders known to be on the disk, each with the count of the disk's asks about files as it was known so
    // (AudioFiles.h: countFileIdentityAsks()): those the last look at the folder found, and those the jobs made or found since.
    // One that a later ask found gone isn't taken for there (isThere()).
    std::map<juce::File, std::uint64_t> present;
    juce::File lookedAt;                                  // the folder looked at last, or being looked at
    bool looking = false, lookAgain = false;              // a look is under way; another is asked for after it
    std::uint64_t asksAtLook = 0;                         // the count of asks as the look began
    std::map<juce::File, std::uint64_t> madeWhileLooking; // what the jobs made while it was, which it may have missed

    bool isThere (const juce::File& render) const; // asks the disk nothing

    // The renders that failed, each with whether its folder couldn't be written as it failed. One whose source changed is
    // another render (getRenderFile()).
    struct Failure
    {
        bool folderShut = false;
    };

    std::map<juce::File, Failure> failed;
    mutable std::vector<ClipID> failedClips;
    mutable std::set<ClipID> clipsToCheck; // added or changed since the list was found: looked at as it is next asked for
    int rendersStarted = 0;

    // A job that ended, by the jobs, for the message thread to have played: whether its render is there as it ended (made,
    // or someone else's), whether it failed (not stopped, and no render), and whether the folder of its render couldn't be
    // written as it failed.
    struct Finished
    {
        juce::File render;
        bool there = false;
        bool failed = false;
        bool folderShut = false;
    };

    juce::CriticalSection finishedLock;
    std::vector<Finished> finished;
    std::vector<juce::File> foldersChecked;                     // by the check of folders, those that can be written (under finishedLock)
    bool folderCheckEnded = false;                              // likewise
    bool checkingFolders = false;                               // a check of folders is under way
    std::vector<std::pair<juce::File, juce::String>> lookFound; // by the look at the cache folder, the renders it found with
                                                                // their identities (under finishedLock)
    bool lookEnded = false;                                     // likewise

    void update();
    void lookAtFolder(); // in the background: which renders are there (present), told in handleAsyncUpdate()
    void findFailedClips();
    void rendersMayChange();     // the clips, or what they play, changed: update() in a while
    void jobFinished (Finished); // on its thread

    void timerCallback() override;
    void handleAsyncUpdate() override;
    void fileIdentityChanged (const juce::File&) override; // a source written again, or a render gone: another to make

    void clipsChanged (const std::vector<SongValues::ClipChange>&, const std::vector<TrackID>&) override; // SongValues.h
    void tempoMapChanged() override;                                                                      // SongValues.h

    // The tracks (SongValues.h): a track added or taken out, the renders found again in a while; nothing else of a track (no
    // render is made of a track's fields), nor its switches, nor its view.
    void tracksChanged (const std::vector<TrackChange>&, const std::vector<TrackID>&, const SongTracks&) override;

    // Nothing else of the song's values: no render is made of the song's own (songOwnChanged(), songStandingChanged(),
    // songOutsideChanged()), nor of chords or keys (chordLaneChanged(), a lane placed or taken away among them), nor of the
    // sections (sectionsChanged()); none holds automation (curvesChanged()) nor is made of the MIDI links
    // (midiLinksChanged()); and a render is a clip's file, stretched by its own settings along the tempo map, which no
    // modulator or macro moves (modulationChanged()), no send plays (sendsChanged(): a send plays a track's sound after its
    // clips) and no device, container or chain plays (devicesChanged(), deviceStoreChanged()).

    JUCE_DECLARE_NON_COPYABLE (ClipRenders)
};
} // namespace phazite
