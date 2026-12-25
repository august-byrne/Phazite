// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Freezing.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Consolidate.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/internal/Automation.h"
#include "model/base/WholeFile.h"
#include "model/base/internal/Schema.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/internal/DrumKit.h"
#include "model/engine/AudioFiles.h"
#include "model/mixer/FreezeModel.h"
#include "model/mixer/internal/Freeze.h"
#include "model/mixer/internal/Mixer.h"
#include "model/mixer/internal/SoundLoops.h"
#include "model/modulation/internal/Modulation.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Playhead.h"
#include "model/transport/internal/Tempo.h"
#include "player/engine/internal/AudioIO.h"
#include "player/playback/internal/OfflineRender.h"
#include "player/playback/internal/PlaybackHost.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/transport/internal/AudioRecorder.h"
#include "player/transport/internal/Playback.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/model-project.h>
#include <PhaziteText/player-mixer.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>

#include <algorithm>
#include <functional>
#include <set>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::player::mixer;
namespace categories = ::phazite::text::model::commands::categories;
namespace writing = ::phazite::text::model::project::writing; // what the song's own files say too

namespace
{
    // What a render of a track on its own makes of it.
    enum class TrackRender
    {
        freeze,
        bounce
    };

    // Why a track can't be rendered on its own, frozen or bounced; empty if it can.
    juce::String getWhyNotRender (const Song* song, TrackID track, TrackRender render)
    {
        const auto kind = song != nullptr ? getTrackKind (*song, track) : std::nullopt;
        const auto isFreeze = render == TrackRender::freeze;

        if (! kind.has_value() || *kind == TrackValue::Kind::master)
            return isFreeze ? words::freezing::selectTrackToFreeze : words::freezing::selectTrackToBounce;

        if (*kind == TrackValue::Kind::folder)
            return isFreeze ? words::freezing::foldersCantBeFrozen : words::freezing::foldersCantBeBounced;

        if (isRecording (*song))
            return words::freezing::stopRecordingFirst;

        // A drum sampler's pads on tracks of their own leave its track, so its render would leave them out.
        if (hasPadsOnOwnTracks (*song, track))
            return words::freezing::padsOnOwnTracks (getTrackName (*song, track));

        // Nor what other channels play into it or send to it, whose sound its render would hold or leave out, as a bus's.
        if (const auto into = getFeeders (*song, track); ! into.empty())
        {
            std::set<TrackID> channels;

            for (const auto& each : into)
                channels.insert (each.from);

            return words::renders::comingIn (channels.size(), getTrackName (*song, track), getTrackName (*song, into.front().from));
        }

        if (! hasClips (*song, track))
            return isFreeze ? words::freezing::nothingToFreeze (getTrackName (*song, track))
                            : words::freezing::nothingToBounce (getTrackName (*song, track));

        return {};
    }

    // Where a track's sound ends in the song, before its tails: the end of its last clip, or of the last clip of a track
    // whose sound reaches it (the source of one of its sidechains), which plays through it in its render.
    BeatPosition getTrackEnd (const Song& song, TrackID track)
    {
        BeatPosition end;

        for (const auto other : getTrackIDs (song))
        {
            if (other != track)
                if (const auto fed = getTracksFedBy (song, other); std::find (fed.begin(), fed.end(), track) == fed.end())
                    continue;

            for (const auto& clip : getClipValues (song, other))
                end = BeatPosition::max (end, getLiveClipRange (song, clip).getEnd());
        }

        return end;
    }

    // The rate a track renders at, and its blocks: the audio device's, as its file plays alongside what it plays
    // (player/engine/internal/AudioIO.h), or 44.1 kHz in blocks of 256 without one.
    struct RenderFormat
    {
        double sampleRate = 44100.0;
        int blockSize = 256;
    };

    RenderFormat getRenderFormat (const PlaybackSession* session)
    {
        RenderFormat format;

        if (auto* device = session != nullptr ? session->getAudioIO().getDevices().getCurrentAudioDevice() : nullptr)
        {
            if (device->getCurrentSampleRate() > 7000.0)
                format.sampleRate = device->getCurrentSampleRate();

            if (device->getCurrentBufferSizeSamples() > 0)
                format.blockSize = device->getCurrentBufferSizeSamples();
        }

        return format;
    }

    // Whether a track can be frozen through all its devices (none listens to another track): what Bounce in Place freezes.
    bool canFreezeWhole (const Song& song, TrackID track)
    {
        if (! canRender (song, track))
            return false;

        const auto outline = getDeviceOutline (song, track);
        const auto onChannel =
            std::count_if (outline.begin(), outline.end(), [] (const DeviceOutline& each) { return ! each.container.isValid(); });
        return getFrozenDevices (song, track).size() == (size_t) onChannel;
    }

    // A file's length in seconds, as JUCE's formats read it; 0 for one they can't.
    double getFileSeconds (const juce::File& file)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        const auto reader = makeAudioReader (formats, file);
        return reader != nullptr && reader->sampleRate > 0.0 ? (double) reader->lengthInSamples / reader->sampleRate : 0.0;
    }
} // namespace

//==============================================================================
namespace
{
    // A track rendered by Phazite's engine in the background (player/playback/internal/OfflineRender.h), before its fader,
    // through its devices or some of them, what feeds it playing only through it, from the song's start to the end of its
    // last clip and on as long as its tails sound, into a WAV file of 32-bit floats; then made something of on the message
    // thread: frozen, or bounced. Nothing of the song changes meanwhile.
    class RenderOfTrack : public ProgressItem
    {
    public:
        RenderOfTrack (ProjectContext& c, Song& s, TrackID t, juce::String title, std::function<void (const juce::Result&)> callback)
            : context (c),
              song (&s),
              track (t),
              renderTitle (std::move (title)),
              onFinished (std::move (callback)),
              alive (std::make_shared<RenderOfTrack*> (this))
        {
        }

        ~RenderOfTrack() override
        {
            alive = nullptr; // no callback from here on
            render = nullptr;

            for (const auto& file : { rendered, copyTo })
                if (file.existsAsFile())
                    file.deleteFile();
        }

        float getProgress() const override { return render != nullptr ? render->getProgress() : 0.0f; }
        juce::String getTitle() const override { return renderTitle; }
        std::optional<RenderWait> getWait() const override { return render != nullptr ? render->findWait() : std::nullopt; }
        bool hasStarted() const noexcept { return render != nullptr; }

    protected:
        ProjectContext& context;
        const Song::Ptr song;
        const TrackID track;
        juce::File rendered; // what the engine plays into, used once it is complete
        juce::File copyTo;   // if any, where a copy of it goes, made on the render's thread once it is complete

        // Starts the render: of the track, with so much of its devices (all of them for none), at the audio device's rate.
        // The clips' renders it plays that aren't there yet are made on the render's thread first (OfflineRender.h).
        void start (std::optional<std::set<std::int64_t>> devices)
        {
            if (isSongPlaying (*song))
                stopAndReturn (*song);

            rendered.getParentDirectory().createDirectory();

            auto* session = findSession (*song);
            const auto format = getRenderFormat (session);
            const OfflineRender::Job job { rendered, toSeconds (*song, getTrackEnd (*song, track)), tailSeconds,
                                           SongPlayer::RenderOf { (std::int64_t) track.getRaw(), true, std::move (devices) } };
            const OfflineRender::Setup setup {
                .session = session,
                .makePlayer = [played = song, session]
                { return std::make_unique<SongPlayer> (*played, session != nullptr ? &session->getPlugins() : nullptr); },
                .clipsOf = song.get(),
                .numThreads = session != nullptr ? session->getHost().getNumThreads() : 1,
                .sampleRate = format.sampleRate,
                .blockSize = format.blockSize
            };

            // The copy made on the render's thread, not the message thread's once it is done (a bounce of five minutes is
            // 115 MB), a piece at a time, so that a cancel ends it between pieces, leaving no part of it (WholeFile.h:
            // copyWholeFile()). One that can't be made (a full disk) fails nothing: there is no copy, and use() goes on
            // without it (a bounce leaves the original unfrozen).
            const auto copyIt = [from = rendered, to = copyTo] (OfflineRender& offline, int, const engine::LoudnessMeter::Readings&)
            {
                jassert (! juce::MessageManager::existsAndIsCurrentThread());

                if (to != juce::File() && to.getParentDirectory().createDirectory().wasOk())
                    copyWholeFile (from, to, [&offline] { return offline.isCancelled(); });

                return juce::Result::ok();
            };

            render = std::make_unique<OfflineRender> (setup, std::vector { job }, copyIt,
                                                      [weakAlive = std::weak_ptr<RenderOfTrack*> (alive)] (const juce::Result& result)
                                                      {
                                                          juce::MessageManager::callAsync (
                                                              [weakAlive, result]
                                                              {
                                                                  if (const auto locked = weakAlive.lock())
                                                                      (*locked)->finish (result);
                                                              });
                                                      });
        }

        // What the rendered file becomes, on the message thread once the render has finished.
        virtual juce::Result use (const juce::File&) = 0;

    private:
        // How long a track's tails may sound after its last clip, at most.
        static constexpr double tailSeconds = 10.0;

        const juce::String renderTitle;
        const std::function<void (const juce::Result&)> onFinished;
        std::shared_ptr<RenderOfTrack*> alive; // what a callback on its way holds on to
        std::unique_ptr<OfflineRender> render;

        void finish (juce::Result result)
        {
            render = nullptr; // the project plays its plug-ins again

            if (result.wasOk())
            {
                if (canRender (*song, track) && rendered.existsAsFile())
                    result = use (rendered);
                else
                    result = juce::Result::fail (words::freezing::trackGoneOrNotRendered);
            }

            // What use() didn't take.
            for (const auto& file : { rendered, copyTo })
                if (file.existsAsFile())
                    file.deleteFile();

            if (const auto callback = onFinished; callback != nullptr)
                callback (result); // last: it may delete this
        }

        JUCE_DECLARE_NON_COPYABLE (RenderOfTrack)
    };

    //==============================================================================
    // Freezing: the track through its frozen devices (getFrozenDevices()), at the audio device's rate, into the file that
    // becomes its frozen file.
    class FreezeRender final : public RenderOfTrack
    {
    public:
        FreezeRender (ProjectContext& c, Song& s, TrackID t, std::function<void (const juce::Result&)> callback)
            : RenderOfTrack (c, s, t, words::freezing::freezingTrack (getTrackName (s, t)), std::move (callback))
        {
            const auto frozenFile = getFrozenFile (s, t);
            rendered =
                frozenFile.getSiblingFile (frozenFile.getFileNameWithoutExtension() + " (rendering).wav").getNonexistentSibling (false);

            std::set<std::int64_t> frozen;

            for (const auto device : getFrozenDevices (s, t))
                frozen.insert ((std::int64_t) device.getRaw());

            start (std::move (frozen));
        }

    private:
        juce::Result use (const juce::File& file) override
        {
            freezeFromFile (*song, track, file);
            return isTrackFrozen (*song, track) ? juce::Result::ok() : juce::Result::fail (words::freezing::couldntKeepFrozenFile);
        }
    };

    //==============================================================================
    // Bouncing: the track before its fader, through all its devices, into a WAV file of floating-point samples in the
    // song's recordings folder (its project's Audio folder).
    class BounceRender final : public RenderOfTrack
    {
    public:
        BounceRender (ProjectContext& c, Song& s, TrackID t, std::function<void (const juce::Result&)> callback)
            : RenderOfTrack (c, s, t, words::freezing::bouncingTrack (getTrackName (s, t)), std::move (callback)),
              name (words::freezing::bounced (getTrackName (s, t)))
        {
            target = getRecordingsFolder (s).getNonexistentChildFile (makeUsableFileName (name), ".wav", false);
            rendered = target.getSiblingFile (target.getFileNameWithoutExtension() + " (rendering).wav").getNonexistentSibling (false);

            // The original is frozen too, the bounce its frozen file, where all its devices can be (use()): copied into the
            // Cache folder on the render's thread.
            if (canFreezeWhole (s, t))
                copyTo = getFrozenFile (s, t).getSiblingFile ("Bounced.wav").getNonexistentSibling (false);

            start (std::nullopt);
        }

    private:
        const juce::String name;
        juce::File target;

        juce::Result use (const juce::File& file) override
        {
            if (! file.moveFileTo (target))
                return juce::Result::fail (writing::couldntWrite (target.getFullPathName()));

            const auto length = getFileSeconds (target);

            if (length <= 0.0)
                return juce::Result::fail (words::freezing::couldntReadBounce);

            // One undo step: the new track under the original, with the original's color and mixer settings, and the
            // original muted.
            auto& bouncedSong = *song;
            const UndoStep step (bouncedSong, words::steps::bounceInPlace);
            const auto bounced = insertPlainTrack (bouncedSong, track);

            if (! bounced.isValid())
                return juce::Result::fail (words::freezing::couldntAddBounceTrack);

            const auto tracks = getTrackIDs (bouncedSong);
            const auto row = (int) std::distance (tracks.begin(), std::find (tracks.begin(), tracks.end(), track));
            setTrackName (bouncedSong, bounced, name);
            setTrackColour (bouncedSong, bounced, getTrackColour (bouncedSong, track, row));

            setChannelVolume (bouncedSong, bounced, getChannelVolume (bouncedSong, track));
            setChannelPan (bouncedSong, bounced, getChannelPan (bouncedSong, track));

            // Where the original's sound goes: its folder it is in already, under it; its saved output, a channel it plays
            // into or none, given (Mixer.h: setSavedOutput()), so that the bounce plays through that one as the original
            // did.
            if (hasNoOutput (bouncedSong, track))
                setSavedOutputNone (bouncedSong, bounced);
            else if (const auto original = findTrack (bouncedSong, track); original && original->output.isValid())
                setSavedOutput (bouncedSong, bounced, original->output);

            CopiedIDs copied { { getFader (bouncedSong, track).getRaw(), getFader (bouncedSong, bounced).getRaw() } };

            for (const auto send : getSends (bouncedSong, track))
            {
                if (const auto copy = addSend (bouncedSong, bounced, getSendTarget (bouncedSong, send), isPreFader (bouncedSong, send));
                    copy.isValid())
                {
                    setSendLevel (bouncedSong, copy, getSendLevel (bouncedSong, send));
                    copied[send.getRaw()] = copy.getRaw();
                }
            }

            // The render is the track before its fader: what moves its fader and its sends along the song, their automation
            // and the track's modulators and macros that modulate them, goes on moving the new track's, which plays in its
            // place. The modulators first, with their copies' IDs among the copied: a copied macro's automated value is named
            // by the copy's ID, which the curves' copies then follow.
            copyModulators (bouncedSong, track, bounced, copied);
            copyCurves (bouncedSong, copied);

            // The sends move to the new track, with their lanes and modulation: the original is muted, but a muted track's
            // sends before its fader go on, and with a copy of each on the new track what it sends to played the sound
            // twice (known bug 194). So each send is the new track's alone; the original keeps its clips, devices and
            // fader, and Undo gives its sends back with the rest of the step. What modulated a send there goes with it
            // (forgetWhatNamesTheGone()).
            for (const auto send : getSends (bouncedSong, track))
                if (copied.contains (send.getRaw()))
                    removeSend (bouncedSong, send);

            auto bouncedClip = makeAudioClip (bouncedSong, name, target, BeatPosition(), { 0.0, length });
            bouncedClip.track = bounced;

            if (! addClip (bouncedSong, bouncedClip).isValid())
                return juce::Result::fail (words::freezing::couldntPutBounce);

            // Muted in the step, and shown as it was: collapsing it, view state, would be outside the step, and Undo would
            // leave it collapsed (as Live, Logic Pro and REAPER mute the original and leave its look alone). A muted track
            // plays on underneath (its instrument and effects, for when it is heard again), so it is frozen too, in the same
            // step, where every device of its can be (none listens to another track): the bounce is what its freeze would
            // render, and it then costs a file's read at most. Undo unmutes it and plays it live again.
            setTrackMuted (bouncedSong, track, true, true);

            if (canFreezeWhole (bouncedSong, track) && copyTo.existsAsFile())
                freezeFromFile (bouncedSong, track, copyTo, true);

            getSelection (context).selectOnly (bounced);
            return juce::Result::ok();
        }
    };

    //==============================================================================
    // Joins every part Consolidate has (model/arrangement/internal/Consolidate.h), each with the file rendered for its track's
    // audio, if any, as one undo step, "Consolidate". What it made is selected, unless a time range was: that stays over it.
    void joinParts (ProjectContext& context, Song& song, const std::vector<ConsolidatePart>& parts,
                    const std::function<juce::File (TrackID)>& renderedFor)
    {
        const auto keepsRange = ! getRangeSelection (context).isEmpty();
        std::vector<ClipID> made;

        {
            const UndoStep step (song, words::steps::consolidate);

            for (const auto& part : parts)
                for (const auto clip : consolidatePart (song, part, renderedFor (part.track)))
                    made.push_back (clip);
        }

        if (auto& selection = getSelection (context); ! made.empty() && ! keepsRange)
        {
            selection.selectOnly (made.front());

            for (size_t i = 1; i < made.size(); ++i)
                selection.addToSelection (made[i]);
        }
    }

    // Consolidating with audio: each part's audio clips before its track's devices, from the part's start to its end, into a
    // WAV file of floating-point samples in the song's recordings folder (its project's Audio folder), all on a thread of
    // their own; then every part joined, MIDI ones too. Nothing of the song changes meanwhile.
    class ConsolidateRender final : public ProgressItem
    {
    public:
        ConsolidateRender (ProjectContext& c, Song& s, std::vector<ConsolidatePart> toJoin,
                           std::function<void (const juce::Result&)> callback)
            : context (c),
              song (&s),
              parts (std::move (toJoin)),
              onFinished (std::move (callback)),
              alive (std::make_shared<ConsolidateRender*> (this))
        {
            if (isSongPlaying (*song))
                stopAndReturn (*song);

            // A frozen track plays its frozen file rather than its clips: live again first, as changing its clips would make it.
            for (const auto& part : parts)
                if (part.audio && isTrackFrozen (*song, part.track))
                    unfreeze (*song, part.track);

            std::vector<OfflineRender::Job> jobs;
            std::set<juce::String> taken;
            const auto folder = getRecordingsFolder (*song);

            for (const auto& part : parts)
            {
                if (! part.audio)
                    continue;

                // "Bass (Consolidated).wav", or the first "Bass (Consolidated) 2.wav"... that no file, nor another part, has.
                const auto name = makeUsableFileName (words::freezing::consolidated (getTrackName (*song, part.track)));
                auto target = folder.getChildFile (name + ".wav");

                for (int number = 2; target.exists() || taken.contains (target.getFullPathName()); ++number)
                    target = folder.getChildFile (name + " " + juce::String (number) + ".wav");

                taken.insert (target.getFullPathName());
                const auto rendered =
                    target.getSiblingFile (target.getFileNameWithoutExtension() + " (rendering).wav").getNonexistentSibling (false);
                files.push_back ({ part.track, target, rendered });

                OfflineRender::Job job;
                job.file = rendered;
                job.startSeconds = toSeconds (*song, part.range.getStart());
                job.endSeconds = toSeconds (*song, part.range.getEnd());
                job.of = SongPlayer::RenderOf { (std::int64_t) part.track.getRaw(), true, std::set<std::int64_t>() }; // no devices
                jobs.push_back (std::move (job));
            }

            // The clips' renders it plays that aren't there yet made on the render's thread first (OfflineRender.h).
            auto* session = findSession (*song);
            const auto format = getRenderFormat (session);
            const OfflineRender::Setup setup {
                .session = session,
                .makePlayer = [played = song, session]
                { return std::make_unique<SongPlayer> (*played, session != nullptr ? &session->getPlugins() : nullptr); },
                .clipsOf = song.get(),
                .numThreads = session != nullptr ? session->getHost().getNumThreads() : 1,
                .sampleRate = format.sampleRate,
                .blockSize = format.blockSize
            };

            render = std::make_unique<OfflineRender> (setup, jobs, OfflineRender::Rendered(),
                                                      [weakAlive = std::weak_ptr<ConsolidateRender*> (alive)] (const juce::Result& result)
                                                      {
                                                          juce::MessageManager::callAsync (
                                                              [weakAlive, result]
                                                              {
                                                                  if (const auto locked = weakAlive.lock())
                                                                      (*locked)->finish (result);
                                                              });
                                                      });
        }

        ~ConsolidateRender() override
        {
            alive = nullptr; // no callback from here on
            render = nullptr;
            deleteRenderedFiles();
        }

        float getProgress() const override { return render != nullptr ? render->getProgress() : 0.0f; }
        juce::String getTitle() const override { return words::freezing::consolidating; }
        std::optional<RenderWait> getWait() const override { return render != nullptr ? render->findWait() : std::nullopt; }
        bool hasStarted() const noexcept { return render != nullptr; }

    private:
        struct RenderedFile
        {
            TrackID track;
            juce::File target, rendered; // where it goes, and what the engine plays into
        };

        ProjectContext& context;
        const Song::Ptr song;
        const std::vector<ConsolidatePart> parts;
        const std::function<void (const juce::Result&)> onFinished;
        std::vector<RenderedFile> files;
        std::shared_ptr<ConsolidateRender*> alive; // what a callback on its way holds on to
        std::unique_ptr<OfflineRender> render;

        void deleteRenderedFiles()
        {
            for (const auto& file : files)
                if (file.rendered.existsAsFile())
                    file.rendered.deleteFile();
        }

        void finish (juce::Result result)
        {
            render = nullptr; // the project plays its plug-ins again

            if (result.wasOk())
                result = use();

            deleteRenderedFiles();

            if (const auto callback = onFinished; callback != nullptr)
                callback (result); // last: it may delete this
        }

        juce::Result use()
        {
            for (const auto& file : files)
                if (! file.rendered.moveFileTo (file.target))
                    return juce::Result::fail (writing::couldntWrite (file.target.getFullPathName()));

            joinParts (context, *song, parts,
                       [this] (TrackID track)
                       {
                           const auto found = std::find_if (files.begin(), files.end(),
                                                            [track] (const RenderedFile& file) { return file.track == track; });
                           return found != files.end() ? found->target : juce::File();
                       });

            return juce::Result::ok();
        }

        JUCE_DECLARE_NON_COPYABLE (ConsolidateRender)
    };

    std::vector<ConsolidatePart> getPartsToConsolidate (const ProjectContext& context)
    {
        auto* song = findSong (context);
        return song != nullptr ? getConsolidateParts (*song, getSelection (context), getRangeSelection (context))
                               : std::vector<ConsolidatePart>();
    }

    TrackID getSelectedTrackID (const ProjectContext& context)
    {
        const auto selected = getSelectedTracks (getSelection (context));
        return selected.empty() ? TrackID() : selected.front();
    }

    // What a render of a track is called before it starts: "Freezing Bass", or "Freezing the track" without one.
    juce::String getRenderTitle (const ProjectContext& context, TrackID track, TrackRender render)
    {
        auto* song = findSong (context);
        const auto kind = song != nullptr ? getTrackKind (*song, track) : std::nullopt;

        if (! kind.has_value() || *kind == TrackValue::Kind::master)
            return render == TrackRender::freeze ? words::freezing::freezingTheTrack : words::freezing::bouncingTheTrack;

        const auto name = getTrackName (*song, track);
        return render == TrackRender::freeze ? words::freezing::freezingTrack (name) : words::freezing::bouncingTrack (name);
    }

    // Starts a render in the host, or tells the host why it can't.
    void runOrExplain (ProgressHost& host, const juce::String& title, const juce::String& whyNot,
                       const std::function<std::unique_ptr<ProgressItem> (std::function<void (const juce::Result&)>)>& start)
    {
        if (whyNot.isNotEmpty())
        {
            host.progressFinished (nullptr, title, juce::Result::fail (whyNot));
            return;
        }

        // The render names itself as it ends: known once it is made, before it calls back (a message after its thread ends).
        const auto made = std::make_shared<const ProgressItem*> (nullptr);
        auto render = start ([&host, title, made] (const juce::Result& result) { host.progressFinished (*made, title, result); });
        *made = render.get();

        if (render != nullptr)
            host.runProgress (std::move (render));
        else
            host.progressFinished (nullptr, title, juce::Result::fail (writing::couldntStartRendering));
    }
} // namespace

juce::String getWhyNotFreeze (const ProjectContext& context, TrackID id)
{
    auto* song = findSong (context);

    if (isFrozen (context, id))
        return words::freezing::frozenAlready (getTrackName (*song, id));

    return getWhyNotRender (song, id, TrackRender::freeze);
}

juce::String getWhyNotBounce (const ProjectContext& context, TrackID id)
{
    return getWhyNotRender (findSong (context), id, TrackRender::bounce);
}

std::unique_ptr<ProgressItem> startFreeze (ProjectContext& context, TrackID id, std::function<void (const juce::Result&)> onFinished)
{
    auto* song = findSong (context);

    if (song == nullptr || getWhyNotFreeze (context, id).isNotEmpty())
        return {};

    auto render = std::make_unique<FreezeRender> (context, *song, id, std::move (onFinished));
    return render->hasStarted() ? std::move (render) : nullptr;
}

std::unique_ptr<ProgressItem> startBounceInPlace (ProjectContext& context, TrackID id, std::function<void (const juce::Result&)> onFinished)
{
    auto* song = findSong (context);

    if (song == nullptr || getWhyNotBounce (context, id).isNotEmpty())
        return {};

    auto render = std::make_unique<BounceRender> (context, *song, id, std::move (onFinished));
    return render->hasStarted() ? std::move (render) : nullptr;
}

juce::String getWhyNotConsolidate (const ProjectContext& context)
{
    auto* song = findSong (context);

    if (song == nullptr)
        return words::freezing::openAProjectFirst;

    if (isRecording (*song))
        return words::freezing::stopRecordingFirst;

    if (getPartsToConsolidate (context).empty())
        return words::freezing::selectClipsToJoin;

    return {};
}

bool doesConsolidateRender (const ProjectContext& context)
{
    const auto parts = getPartsToConsolidate (context);
    return std::any_of (parts.begin(), parts.end(), [] (const ConsolidatePart& part) { return part.audio; });
}

std::unique_ptr<ProgressItem> startConsolidate (ProjectContext& context, std::function<void (const juce::Result&)> onFinished)
{
    auto* song = findSong (context);

    if (song == nullptr || getWhyNotConsolidate (context).isNotEmpty() || ! doesConsolidateRender (context))
        return {};

    auto render = std::make_unique<ConsolidateRender> (context, *song, getPartsToConsolidate (context), std::move (onFinished));
    return render->hasStarted() ? std::move (render) : nullptr;
}

//==============================================================================
void toggleFreeze (ProjectContext& context, ProgressHost& host)
{
    const auto id = getSelectedTrackID (context);

    if (isFrozen (context, id))
    {
        unfreezeTrack (context, id);
        return;
    }

    runOrExplain (host, getRenderTitle (context, id, TrackRender::freeze), getWhyNotFreeze (context, id),
                  [&context, id] (std::function<void (const juce::Result&)> done) { return startFreeze (context, id, std::move (done)); });
}

bool canToggleFreeze (const ProjectContext& context)
{
    // Not while an old version is open in the song's place (Song::isShowingOther()): a freeze is no undo step, and would be
    // of the version's track.
    const auto id = getSelectedTrackID (context);
    const auto* song = findSong (context);
    return (song == nullptr || ! song->isShowingOther()) && (isFrozen (context, id) || getWhyNotFreeze (context, id).isEmpty());
}

bool isSelectedTrackFrozen (const ProjectContext& context)
{
    return isFrozen (context, getSelectedTrackID (context));
}

juce::String getFreezeCommandName (const ProjectContext& context)
{
    return isSelectedTrackFrozen (context) ? words::commands::track::freeze::unfreeze : words::commands::track::freeze::name;
}

void bounceSelectedTrack (ProjectContext& context, ProgressHost& host)
{
    const auto id = getSelectedTrackID (context);
    runOrExplain (host, getRenderTitle (context, id, TrackRender::bounce), getWhyNotBounce (context, id),
                  [&context, id] (std::function<void (const juce::Result&)> done)
                  { return startBounceInPlace (context, id, std::move (done)); });
}

bool canBounceSelectedTrack (const ProjectContext& context)
{
    return getWhyNotBounce (context, getSelectedTrackID (context)).isEmpty();
}

void consolidateSelection (ProjectContext& context, ProgressHost& host)
{
    const auto title = juce::String (words::freezing::consolidating);

    if (const auto whyNot = getWhyNotConsolidate (context); whyNot.isNotEmpty())
    {
        host.progressFinished (nullptr, title, juce::Result::fail (whyNot));
        return;
    }

    // MIDI alone needs no render: joined at once.
    if (! doesConsolidateRender (context))
    {
        joinParts (context, *findSong (context), getPartsToConsolidate (context), [] (TrackID) { return juce::File(); });
        return;
    }

    runOrExplain (host, title, {},
                  [&context] (std::function<void (const juce::Result&)> done) { return startConsolidate (context, std::move (done)); });
}

bool canConsolidateSelection (const ProjectContext& context)
{
    return getWhyNotConsolidate (context).isEmpty();
}

void addFreezeCommands (CommandRegistry& registry, ProjectContext& context, ProgressHost& host)
{
    registry.add ({ .id = "track.freeze",
                    .name = words::commands::track::freeze::name,
                    .category = categories::track,
                    .description = words::commands::track::freeze::description,
                    .synonyms = phazite::splitSynonyms (words::commands::track::freeze::synonyms),
                    .perform = [&context, &host] { toggleFreeze (context, host); },
                    .isEnabled = [&context] { return canToggleFreeze (context); },
                    .isTicked = [&context] { return isSelectedTrackFrozen (context); },
                    .currentName = [&context] { return getFreezeCommandName (context); } });

    registry.add ({ .id = "track.bounceInPlace",
                    .name = words::commands::track::bounceInPlace::name,
                    .category = categories::track,
                    .description = words::commands::track::bounceInPlace::description,
                    .synonyms = phazite::splitSynonyms (words::commands::track::bounceInPlace::synonyms),
                    .perform = [&context, &host] { bounceSelectedTrack (context, host); },
                    .isEnabled = [&context] { return canBounceSelectedTrack (context); } });

    registry.add ({ .id = "clip.consolidate",
                    .name = words::commands::clip::consolidate::name,
                    .category = categories::clip,
                    .description = words::commands::clip::consolidate::description,
                    .synonyms = phazite::splitSynonyms (words::commands::clip::consolidate::synonyms),
                    .perform = [&context, &host] { consolidateSelection (context, host); },
                    .isEnabled = [&context] { return canConsolidateSelection (context); } });
}
} // namespace phazite
