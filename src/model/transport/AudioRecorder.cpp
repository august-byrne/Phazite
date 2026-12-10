// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/AudioRecorder.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/Numbers.h"
#include "model/base/RealPath.h"
#include "model/base/WholeFile.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/TracksArea.h"
#include "model/engine/AppInfo.h"
#include "model/engine/internal/AudioIO.h"
#include "model/mixer/internal/Mixer.h"
#include "model/playback/internal/PlaybackSession.h"
#include "model/transport/internal/Tempo.h"

#include <PhaziteText/model-transport.h>
#include <algorithm>
#include <cmath>
#include <juce_events/juce_events.h>

namespace phazite
{
namespace words = ::phazite::text::model::transport;

namespace
{
    // How long a punch's edges cross-fade with what was there, in seconds.
    constexpr double crossfadeSeconds = 0.01;

    // A recording shorter than this keeps no clip, in seconds.
    constexpr double shortestRecording = 0.01;

    // A track that can have an input: a track or a return, not a folder (nor the master), by its kind.
    bool hasInputs (const Song& song, TrackID track)
    {
        const auto kind = getTrackKind (song, track);
        return kind == TrackValue::Kind::track || kind == TrackValue::Kind::returnTrack;
    }
} // namespace

juce::File getRecordingsFolder (const Song& song)
{
    if (const auto& file = song.getFile(); file != juce::File())
        return file.getSiblingFile ("Audio");

    // Spelled as the file system does (model/base/RealPath.h), once, as the app's other folders are.
    static const auto recordings = getRealPath (
        juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (appName).getChildFile ("Recordings"));
    return recordings;
}

bool canRecordAudio (const Song& song, TrackID track)
{
    return getTrackKind (song, track) == TrackValue::Kind::track && canTrackHold (song, track, false);
}

int AudioRecorder::getNumInputs() const
{
    if (session.isPlayingProject())
        return session.getNumInputs();

    auto* device = audio.getDevices().getCurrentAudioDevice();
    return device != nullptr ? device->getInputChannelNames().size() : 0;
}

std::vector<int> getInputChannels (const juce::String& inputID)
{
    std::vector<int> channels;

    for (const auto& part : juce::StringArray::fromTokens (inputID, "+", {}))
    {
        if (part.isEmpty() || ! part.containsOnly ("0123456789") || part.getIntValue() < 1)
            return {};

        channels.push_back (part.getIntValue() - 1);
    }

    // A channel alone, or a pair from an odd-numbered one (1+2, 3+4...).
    if (channels.size() > 2 || (channels.size() == 2 && (channels[0] % 2 != 0 || channels[1] != channels[0] + 1)))
        return {};

    return channels;
}

//==============================================================================
AudioRecorder::AudioRecorder (PlaybackSession& s)
    : session (s),
      song (s.getSong()),
      audio (s.getAudioIO())
{
    song.getValues()->addListener (this);
    audio.addChangeListener (this);
    update();
}

AudioRecorder::~AudioRecorder()
{
    audio.removeChangeListener (this);
    song.getValues()->removeListener (this);
    armed.clear();
    closing = true;
    update(); // what was opened for its tracks closes
}

bool AudioRecorder::isArmed (TrackID track) const
{
    return armed.count (track) > 0;
}

void AudioRecorder::setArmed (TrackID track, bool shouldArm)
{
    if (shouldArm && (! hasInputs (song, track) || getInputChannels (getTrackInput (song, track)).empty()))
        return;

    if (shouldArm ? armed.insert (track).second : armed.erase (track) > 0)
    {
        update();
        session.update(); // the track hears its input while armed
    }
}

std::vector<TrackID> AudioRecorder::getArmedTracks() const
{
    std::vector<TrackID> tracks;

    for (const auto id : getTrackIDs (song))
        if (isArmed (id) && hasInputs (song, id))
            tracks.push_back (id);

    return tracks;
}

bool AudioRecorder::canRecord() const
{
    const auto numInputs = getNumInputs();

    for (const auto track : getArmedTracks())
        if (const auto channels = getInputChannels (getTrackInput (song, track)); ! channels.empty() && channels.back() < numInputs)
            return true;

    return false;
}

//==============================================================================
void AudioRecorder::update()
{
    // From the song's tracks as its values hold them (the tracks' area: SongValues.h).
    updateFrom (getTracksValue (song));
}

void AudioRecorder::updateFrom (const SongTracks& tracks)
{
    // While a take records, the inputs stay as they are: changing them opens the device again. The take updates them as it
    // ends at Stop (Take.h); one that ends at a jump leaves them to the take that goes on from it, which records the same
    // tracks' inputs (PlaybackSession::locateWhileRecording()).
    if (updating || session.isRecording())
        return;

    const juce::ScopedValueSetter<bool> svs (updating, true);
    auto& devices = audio.getDevices();
    auto* device = devices.getCurrentAudioDevice();
    const auto numInputs = device != nullptr ? device->getInputChannelNames().size() : 0;

    // The channels the tracks need now: those of a track that is armed or always hears its input (none as the recorder
    // goes), a track or a return (not a folder).
    juce::BigInteger wanted;

    for (const auto& entry : tracks.tracks)
    {
        const auto& track = entry.second;
        const auto hasInput = track.kind == TrackValue::Kind::track || track.kind == TrackValue::Kind::returnTrack;
        const auto channels = hasInput && ! closing ? getInputChannels (track.input) : std::vector<int>();

        if (channels.empty() || channels.back() >= numInputs)
            continue;

        if (isArmed (track.id) || track.monitoring == TrackValue::Monitoring::always)
            for (auto channel : channels)
                wanted.setBit (channel);
    }

    // The audio device's inputs: those the tracks need opened, and those opened for them before and no longer needed
    // closed again; the ones the user opened in the audio settings stay. Only a change opens the device again: then its
    // channels are named, or JUCE would put back its default ones (none: Phazite opens no microphone by itself) whenever
    // it opened again.
    if (device != nullptr && numInputs > 0)
    {
        auto setup = devices.getAudioDeviceSetup();
        auto channels = setup.inputChannels;

        for (int channel = 0; channel < numInputs; ++channel)
        {
            if (wanted[channel])
                channels.setBit (channel);
            else if (openedForTracks[channel])
                channels.clearBit (channel);
        }

        if (channels != setup.inputChannels)
        {
            for (int channel = 0; channel < numInputs; ++channel)
                openedForTracks.setBit (channel, wanted[channel] && (openedForTracks[channel] || ! setup.inputChannels[channel]));

            setup.inputChannels = channels;
            setup.useDefaultInputChannels = false;
            devices.setAudioDeviceSetup (setup, true);
        }
    }
}

juce::File AudioRecorder::getTakeFile (TrackID track) const
{
    const auto folder = getRecordingsFolder (song);
    const auto trackName = getTrackName (song, track);
    const auto name = makeUsableFileName (trackName.isNotEmpty() ? trackName : juce::String (words::takeFiles::unnamed));

    for (int take = 1;; ++take)
        if (const auto file = folder.getChildFile (juce::String (words::takeFiles::numbered (name, take)) + ".wav"); ! file.exists())
            return file;
}

std::vector<juce::Range<std::int64_t>> placeTake (Song& song, TrackID track, const juce::File& file, const TakePlace& take,
                                                  TrackID* madeBefore)
{
    const auto rate = take.sampleRate;

    if (! hasInputs (song, track))
    {
        file.deleteFile();
        return {};
    }

    // What the file holds of the recording, in the song's samples as if nothing looped: from where recording started (what
    // came in first was played earlier, which the input brought in late, after the file's lead of silence) to where it
    // stopped, or the file's end; and a sample of the song, or a stretch of them, in seconds.
    const auto cameIn = take.firstFrame + take.lead; // where what came in first was played
    const auto first = std::max (take.start, cameIn);
    const auto last = std::min (take.stop, take.firstFrame + take.frames);
    const auto seconds = [rate] (std::int64_t samples) { return (double) samples / rate; };

    if (take.frames <= take.lead || seconds (last - first) < shortestRecording)
    {
        file.deleteFile();
        return {};
    }

    const auto name = getTrackName (song, track);

    // The track the take goes on: the one it was recorded on, or, where that can no longer hold audio (it was given notes or
    // an instrument while it recorded: audio and notes don't share a track, canTrackHold()), the one an earlier take of this
    // recording went on so (madeBefore), or else a new track right below it, named after it, in the colour it shows, playing
    // where it plays, made in the caller's step as the take's first clip goes in, so that nothing recorded is lost. Every
    // clip of the take (a loop's, a punch's) goes on that one.
    TrackID onTrack;
    const auto getTakeTrack = [&]
    {
        if (onTrack.isValid())
            return onTrack;

        if (canTrackHold (song, track, false) || getTrackKind (song, track) != TrackValue::Kind::track)
            return onTrack = track;

        if (madeBefore != nullptr && madeBefore->isValid() && getTrackKind (song, *madeBefore) == TrackValue::Kind::track
            && canTrackHold (song, *madeBefore, false))
            return onTrack = *madeBefore;

        TrackID output; // where it plays, saved

        if (const auto recordedOn = findTrack (song, track))
            output = recordedOn->output;

        const auto colour = getTrackColour (song, track, getTrackPlace (song, track).index); // its own, or its row's
        const auto made = insertTrack (song, track, nullptr);

        if (! made.isValid())
            return onTrack = track;

        setTrackName (song, made, words::takeTrack (name.isNotEmpty() ? name : juce::String (words::takeFiles::unnamed)));
        setTrackColour (song, made, colour);

        if (output.isValid())
            setSavedOutput (song, made, output);

        if (madeBefore != nullptr)
            *madeBefore = made;

        return onTrack = made;
    };

    // In beats by the take's own tempo map, as its notes are; and whether a stretch of it held one tempo.
    const auto beatsOf = [&song, &take] (double time)
    { return take.tempo.has_value() ? BeatPosition::fromBeats (take.tempo->toBeats (time * take.sampleRate)) : toBeats (song, time); };
    const auto isSteady = [&song, &take] (BeatPosition from, BeatPosition to)
    { return (take.tempo.has_value() ? *take.tempo : getTempoMap (song)).isSteadyBetween (from.inBeats(), to.inBeats()); };

    // A clip of the song's playing the file from a time in it, as it was recorded: following the song's tempo from the tempo it
    // was played at, as Ableton Live warps a recording, while the tempo holds steady over it, so that it keeps to its beats
    // when the tempo changes later (one played along tempo changes keeps its own speed).
    const auto place = [&] (double clipStart, double clipEnd, double fileStart)
    {
        const auto partStart = std::max (0.0, fileStart);
        auto made = makeAudioClip (song, name, file, beatsOf (clipStart), { partStart, partStart + (clipEnd - clipStart) });
        made.track = getTakeTrack();
        const auto clip = addClip (song, made);

        if (clip.isValid() && isSteady (beatsOf (clipStart), beatsOf (clipEnd)))
            setClipFollowsTempo (song, clip, true);

        return clip;
    };

    // The clip between two samples of the song, playing the file from what was played at a moment, as if nothing looped.
    const auto placeBetween = [&] (std::int64_t clipStart, std::int64_t clipEnd, std::int64_t playedAt)
    { return place (seconds (clipStart), seconds (clipEnd), seconds (playedAt - take.firstFrame)); };

    // Punched in: only what falls in the range, in place of what was there, cross-fading at the edges: the new clip
    // reaches half a fade past each, fading in and out over what was there, which fades out and in where it is cut.
    if (take.punch.has_value())
    {
        const auto from = seconds (first), to = seconds (last);
        const auto in = std::max (from, seconds (take.punch->getStart()));
        const auto out = std::min (to, seconds (take.punch->getEnd()));

        if (out - in < shortestRecording)
        {
            file.deleteFile();
            return {};
        }

        const auto half = crossfadeSeconds / 2.0;
        const auto clipStart = std::max (from, in - half), clipEnd = std::min (to, out + half);
        const auto takeTrack = getTakeTrack();
        clearClipsIn (song, takeTrack, BeatRange (beatsOf (clipStart + crossfadeSeconds), beatsOf (clipEnd - crossfadeSeconds)));

        for (const auto& clip : getClipValues (song, takeTrack))
        {
            if (! clip.isAudio())
                continue;

            // Cut where the new clip's fades meet it, in beats, as both were placed: where it plays its audio to, which an
            // audio clip's value alone doesn't say (it has no length of its own).
            const auto range = getClipRange (song, clip.id);

            if (std::abs ((range.getEnd() - beatsOf (clipStart + crossfadeSeconds)).inBeats()) < 1.0e-6)
                setClipFade (song, clip.id, false, crossfadeSeconds);

            if (std::abs ((range.getStart() - beatsOf (clipEnd - crossfadeSeconds)).inBeats()) < 1.0e-6)
                setClipFade (song, clip.id, true, crossfadeSeconds);
        }

        if (const auto clip = place (clipStart, clipEnd, clipStart - seconds (take.firstFrame)); clip.isValid())
        {
            setClipFade (song, clip, true, crossfadeSeconds);
            setClipFade (song, clip, false, crossfadeSeconds);
            return { juce::Range<std::int64_t> (roundToWhole<std::int64_t> (clipStart * rate),
                                                roundToWhole<std::int64_t> (clipEnd * rate)) };
        }

        return {};
    }

    std::vector<juce::Range<std::int64_t>> kept;

    // Round a looped range, once recording has gone round it (TakeLoop says when): what was played before the range, in a
    // clip of its own where it was played (unless it is too short to keep); and a take for each time round, from the first,
    // in one clip over the range, the last whole one playing (or the last one, if none was whole). The takes lie one after
    // another in the file, each as long as the range, the first from the range's start (Take.h: a file starts with silence
    // there, for a recording started within the range). A time round is whole if the file holds what was played over all
    // of it, so the first one of a recording started within the range isn't.
    if (const auto& loop = take.loop; loop.has_value() && loop->getLength() > 0)
    {
        if (const auto lastRound = loop->getRound (last - 1); lastRound > 0)
        {
            if (seconds (loop->start - first) >= shortestRecording && placeBetween (first, loop->start, first).isValid())
                kept.emplace_back (first, loop->start);

            auto playing = lastRound;

            for (auto pass = lastRound; pass >= 0; --pass)
            {
                if (const auto roundStart = loop->getRoundStart (pass); roundStart >= cameIn && roundStart + loop->getLength() <= last)
                {
                    playing = pass;
                    break;
                }
            }

            if (const auto clip = placeBetween (loop->start, loop->end, loop->getRoundStart (playing)); clip.isValid())
            {
                if (auto taken = getClipValue (song, clip))
                {
                    taken->takes = lastRound + 1;
                    taken->take = playing + 1;
                    taken->takeLength = seconds (loop->getLength());
                    setClip (song, *taken);
                }

                kept.emplace_back (std::max (first, loop->start), last);
            }

            return kept;
        }
    }

    // Once round or less, or straight on: what was played, where it was played (the first time round a looped range is
    // where it was played), past the file's lead of silence.
    if (placeBetween (first, last, first).isValid())
        kept.emplace_back (first, last);

    return kept;
}

//==============================================================================
void AudioRecorder::changeListenerCallback (juce::ChangeBroadcaster*)
{
    update(); // the audio device changed
}

void AudioRecorder::tracksChanged (const std::vector<TrackChange>& tracks, const std::vector<TrackID>&, const SongTracks& now)
{
    auto changed = false;

    for (const auto& track : tracks)
    {
        if (track.onMaster)
            continue;

        if (track.wasThere && ! track.isThere)
        {
            // The track, and those in it if it was a folder (each told).
            armed.erase (track.id);
            changed = true;
        }
        else if (track.has (TrackChange::recording) && track.now != nullptr)
        {
            // A track left without an input can't stay armed.
            if (getInputChannels (track.now->input).empty())
                armed.erase (track.id);

            changed = true;
        }
    }

    if (changed)
        updateFrom (now);
}
} // namespace phazite
