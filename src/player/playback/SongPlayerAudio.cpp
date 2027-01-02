// SPDX-License-Identifier: AGPL-3.0-or-later
// What the song player's tracks play from files (SongPlayer.h): the audio clips, each at its place in its file; a frozen
// track's file; a version's bounce compared with the song; and the files themselves, each opened once and asked about on the
// disk at most once for a plan. And the inputs that a track hears.
#include "engine/nodes/NoteSequence.h"
#include "internal/SongPlayerParts.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/Numbers.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/TracksValue.h"
#include "model/devices/internal/DeviceFiles.h"
#include "model/devices/internal/InstrumentPaths.h"
#include "model/engine/AudioFiles.h"
#include "model/mixer/internal/Freeze.h"
#include "model/mixer/internal/Mixer.h"
#include "model/transport/internal/Tempo.h"
#include "player/devices/internal/SamplerInstruments.h"
#include "player/plugins/internal/PluginInstances.h"
#include "player/transport/internal/AudioRecorder.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace phazite
{
using namespace songPlayerInternal;

namespace
{
    // A file's samples as JUCE's formats read them, for the engine's reading thread (or a render's).
    class FormatReader final : public engine::SampleReader
    {
    public:
        explicit FormatReader (std::unique_ptr<juce::AudioFormatReader> formatReader)
            : reader (std::move (formatReader))
        {
        }

        int getNumChannels() const override { return (int) reader->numChannels; }
        double getSampleRate() const override { return reader->sampleRate; }
        std::int64_t getLength() const override { return reader->lengthInSamples; }

        bool read (juce::AudioBuffer<float>& buffer, std::int64_t start, int numSamples) override
        {
            return reader->read (&buffer, 0, numSamples, start, true, true);
        }

        // JUCE's WAV, AIFF and FLAC readers give a place read again exactly as before (without loss, sought to the sample),
        // and so do its Ogg Vorbis reader, whose decoder seeks to the sample and gives the same to the bit however the
        // place is reached (tests/ExportTests.cpp), and Phazite's of M4A files (model/engine/M4aFile.h); JUCE's MP3 reader starts
        // decoding again from a frame before the place, and Windows Media's seeks by time: not those. (Phazite's own reader of an
        // MP3, model/engine/Mp3File.h, gives the same again, but goes by the same name, and a file whose frames it can't make out
        // keeps JUCE's.)
        bool readsAgainTheSame() const override
        {
            const auto& name = reader->getFormatName();
            return name == "WAV file" || name == "AIFF file" || name == "FLAC file" || name == "Ogg-Vorbis file" || name == "M4A file";
        }

    private:
        std::unique_ptr<juce::AudioFormatReader> reader;
    };

    std::atomic<std::uint64_t> filesAsked { 0 };
} // namespace

std::uint64_t SongPlayer::countFilesAsked() noexcept
{
    return filesAsked;
}

//==============================================================================
void SongPlayer::readLive (engine::FileReader& fileReader, const std::atomic<std::uint64_t>& blocksPlayed)
{
    reader = &fileReader;
    blocks = &blocksPlayed;
    files.clear();
    fileKeys.clear();
    audio.clear(); // which plays them
}

juce::String SongPlayer::getFileKey (Compiling& compiling, const juce::File& file, bool askAgain)
{
    // Its identity on the disk (model/engine/AudioFiles.h), the disk asked once for a plan at most, however many clips play
    // the file; for a file this player knows already, only if asked again, or once what was known of it is too old to trust
    // (known bug 124: every plan asked about each clip's file; known bug 198: one written again in its place played as it
    // was first read). A key that changed is a file this plan found written again (compile()).
    const auto path = file.getFullPathName();
    auto& known = fileKeys[path];

    if (! compiling.askedForPlan.contains (path))
    {
        auto asked = askAgain || known.isEmpty();
        const auto key = asked ? askFileIdentity (file) : getFileIdentity (file, &asked);

        if (asked)
        {
            compiling.askedForPlan.insert (path);
            ++filesAsked;
        }

        compiling.filesChangedForPlan = compiling.filesChangedForPlan || (known.isNotEmpty() && key != known);
        known = key;
    }

    return known;
}

bool SongPlayer::isOnDiskAsKept (Compiling& compiling, const TrackAudio& kept)
{
    for (size_t i = 0; i < kept.played.size(); ++i)
        if (getFileKey (compiling, kept.played[i], false) != kept.files[i])
            return false;

    for (const auto& [source, key] : kept.sources)
        if (getFileKey (compiling, source, false) != key)
            return false;

    return true;
}

std::shared_ptr<engine::AudioFile> SongPlayer::getAudioFile (Compiling& compiling, const juce::File& file, bool askAgain,
                                                             juce::String* keyOut)
{
    const auto path = getFileKey (compiling, file, askAgain);

    if (keyOut != nullptr)
        *keyOut = path;

    auto& kept = files[path];

    if (kept == nullptr)
    {
        // A file that can't be read (gone, or a render not made yet) plays nothing until a plan finds it; nor one that says
        // it has no rate, or one beyond any sound's, or no length, as one from another program might (makeAudioReader():
        // where it plays would be no number, or its resampler's ratio thousands). Nor one the ask its key came from found not
        // there (AudioFiles.h: findWhenFoundGone()), though it came a moment later (a render a job made meanwhile): the plan
        // plays what its asks found, which the next plan's ask finds there.
        auto formatReader = findWhenFoundGone (file).has_value() ? nullptr : makeAudioReader (file);

        if (formatReader == nullptr)
        {
            files.erase (path);
            return nullptr;
        }

        kept = std::make_shared<engine::AudioFile> (makeSampleReader (std::move (formatReader)), blocks);
        kept->setOrigin (path); // its path and what was known of it then (tests/PlanCheck.h)

        if (reader != nullptr)
            reader->add (kept);
    }

    compiling.usedFiles.insert (path);
    return kept;
}

void SongPlayer::setComparison (std::optional<Comparison> next)
{
    const auto sameFile = comparison.has_value() && next.has_value() && comparison->file == next->file;
    comparison = std::move (next);

    if (! comparison.has_value())
    {
        comparisonState = nullptr; // freed with the last plan that plays it
        comparisonRegion = nullptr;
        return;
    }

    if (! sameFile)
        comparisonState = nullptr;

    prepareComparison (preparedRate > 0.0 ? preparedRate : 48000.0, preparedBlockSize > 0 ? preparedBlockSize : 512);
}

void SongPlayer::prepareComparison (double sampleRate, int maximumBlockSize)
{
    if (comparisonState != nullptr && juce::exactlyEqual (comparisonState->getSampleRate(), sampleRate)
        && comparisonState->getMaximumBlockSize() == maximumBlockSize)
        return;

    const auto hearing = comparisonState != nullptr && comparisonState->isHearingVersion();
    comparisonState = std::make_shared<engine::ComparisonState>();
    comparisonState->prepare (sampleRate, maximumBlockSize);
    comparisonRegion = nullptr; // made for the bounce's file (addComparison())

    if (hearing)
        comparisonState->hear (true);
}

void SongPlayer::addComparison (Compiling& compiling, engine::Plan& plan, double sampleRate)
{
    auto file = getAudioFile (compiling, comparison->file, true);

    if (file == nullptr)
        return;

    prepareComparison (sampleRate, preparedBlockSize);

    if (comparisonRegion == nullptr || ! comparisonRegion->playsAt (*file, sampleRate))
        comparisonRegion = std::make_shared<engine::RegionState> (*file, sampleRate);

    // The whole bounce from the version's start, which the comparison plays at the song's beats.
    engine::AudioRegion bounce;
    bounce.file = file;
    bounce.state = comparisonRegion;
    bounce.length = toWhole<std::int64_t> (std::ceil ((double) file->getLength() * sampleRate / file->getSampleRate()));
    plan.comparison = engine::Plan::Comparison { std::move (bounce), getTempoMap (comparison->tempo, sampleRate), comparisonState };
}

engine::AudioRegion SongPlayer::makeRegion (Compiling& compiling, std::int64_t id, std::shared_ptr<engine::AudioFile> file)
{
    engine::AudioRegion region;
    region.file = std::move (file);
    auto& state = regions[id];

    // Made anew for a file at another rate, or an engine at another (resampling the one where they differ).
    if (state == nullptr || ! state->playsAt (*region.file, preparedRate))
        state = std::make_shared<engine::RegionState> (*region.file, preparedRate);

    region.state = state;
    compiling.usedRegions.insert (id);
    return region;
}

void SongPlayer::placeRegion (engine::AudioRegion& region, const ClipValue& clip, const PlayedClip& played) const
{
    // Where it plays in samples, from where in its file, at its gain, with its fades (fitted: scaled down together where
    // they would overlap).
    region.start = roundToWhole<std::int64_t> (played.position.start * preparedRate);
    region.length = roundToWhole<std::int64_t> (played.position.end * preparedRate) - region.start;
    region.fileStart = played.position.offset * region.file->getSampleRate();
    region.gain = juce::Decibels::decibelsToGain (clip.gain);
    region.fadeIn = roundToWhole<int> (played.fadeIn * preparedRate);
    region.fadeOut = roundToWhole<int> (played.fadeOut * preparedRate);
    region.fadeInCurve = toEngineFade (getFadeCurve (clip.fadeIn));
    region.fadeOutCurve = toEngineFade (getFadeCurve (clip.fadeOut));
}

SongPlayer::TrackAudio SongPlayer::makeAudio (Compiling& compiling, const TrackValue& trackState, bool askAgain)
{
    TrackAudio made;

    // The track's clips in the order it holds them (Clips.h: getClipValues()).
    for (const auto& clip : getClipValues (song, trackState.id))
    {
        if (! clip.isAudio() || clip.muted)
            continue;

        // What plays for it: its file, or Phazite's render of it, where it plays in seconds, the song's tempo read once for
        // the plan (known bug 124). Its file asked about first, as a render is named for it as it is known (getRenderFile():
        // one written again asks for a render of its own).
        if (! compiling.clipTempo.has_value())
            compiling.clipTempo.emplace (song);

        const auto source = getClipFile (song, clip);
        const auto sourceKey = getFileKey (compiling, source, askAgain);
        const auto played = getPlayedClip (song, clip, *compiling.clipTempo);
        juce::String key;
        auto file = getAudioFile (compiling, played.file, askAgain, &key);

        if (file == nullptr)
        {
            made.whole = false;
            continue;
        }

        const auto id = (std::int64_t) clip.id.getRaw();
        auto region = makeRegion (compiling, id, file);
        placeRegion (region, clip, played);
        file->keep (toWhole<std::int64_t> (region.fileStart));
        made.regions.push_back (std::move (region));
        made.clips.push_back (id);
        made.files.push_back (key);
        made.played.push_back (played.file);

        if (played.file != source)
        {
            made.sources.emplace_back (source, sourceKey);
            compiling.usedSources.insert (source.getFullPathName());
        }
    }

    return made;
}

template <typename Each>
void SongPlayer::forEachAudioClip (TrackID track, Each&& each) const
{
    // What makeAudio() reads of the track's clips, from the clips' area as this compile read it: each audio clip in the
    // track's order.
    if (const auto* list = clipsRead.tracks.find (track.getRaw()))
        for (const auto id : *list)
            if (const auto* clip = clipsRead.find (id); clip != nullptr && clip->isAudio())
                each (*clip);
}

std::vector<ClipValue> SongPlayer::readAudioFrom (TrackID track) const
{
    std::vector<ClipValue> from;
    forEachAudioClip (track, [&from] (const ClipValue& clip) { from.push_back (clip); });
    return from;
}

bool SongPlayer::holdsAudioFrom (TrackID track, const std::vector<ClipValue>& from) const
{
    // Clip by clip, in place, until one differs: nothing made.
    size_t index = 0;

    if (const auto* list = clipsRead.tracks.find (track.getRaw()))
    {
        for (const auto id : *list)
        {
            const auto* clip = clipsRead.find (id);

            if (clip == nullptr || ! clip->isAudio())
                continue;

            clipsLooked.fetch_add (1, std::memory_order_relaxed);

            if (index >= from.size() || ! (*clip == from[index++]))
                return false;
        }
    }

    return index == from.size();
}

void SongPlayer::addAudio (Compiling& compiling, engine::Plan::Strip& strip, const TrackValue& trackState)
{
    // As the plan before played it, while its clips and the tempo map are the values it was placed from, and neither the
    // rate, the song's folders, its files on the disk nor the sources its renders are named for changed (each asked about
    // only once what was known of it is too old: getFileKey()); placed again otherwise, its files asked about again if its
    // clips changed, or it had none kept (a track new to the plans: its files may be known from another's, and are asked about
    // again as a changed track's are).
    const auto kept = audio.find (strip.id);
    const auto changedClips =
        kept == audio.end() || (compiling.clipsChangedOn.contains (strip.id) && ! holdsAudioFrom (trackState.id, kept->second.from));
    const auto sameTempo = kept != audio.end() && (kept->second.from.empty() || kept->second.tempo == getTempoMapValue (song));

    if (kept != audio.end() && kept->second.whole && ! changedClips && sameTempo && isOnDiskAsKept (compiling, kept->second))
    {
        for (size_t i = 0; i < kept->second.regions.size(); ++i)
        {
            compiling.usedRegions.insert (kept->second.clips[i]);
            compiling.usedFiles.insert (kept->second.files[i]);
        }

        for (const auto& source : kept->second.sources)
            compiling.usedSources.insert (source.first.getFullPathName());

        compiling.trustedForPlan.emplace_back (strip.id, trackState);
        strip.audio = kept->second.regions;
        return;
    }

    auto made = makeAudio (compiling, trackState, changedClips);
    strip.audio = made.regions;

    if (! changedClips)
        compiling.trustedForPlan.emplace_back (strip.id, trackState); // made from what was known of its files, not asked again

    // Kept with what it was placed from, also where it isn't whole (which the next plan makes again in any case), so that
    // the next plan knows whether its clips changed.
    made.from = readAudioFrom (trackState.id);
    made.tempo = getTempoMapValue (song);
    audio[strip.id] = std::move (made);
}

std::vector<int> SongPlayer::getHeardInput (const TrackValue& trackState, bool isArmed)
{
    const auto monitoring = trackState.monitoring;

    if (monitoring == TrackValue::Monitoring::always || (isArmed && monitoring == TrackValue::Monitoring::whileArmed))
        return getInputChannels (trackState.input);

    return {};
}

bool SongPlayer::canPlayLive (Compiling& compiling, const TrackValue& trackState)
{
    // Of what the freeze holds, each plug-in plays and every sound is there: a sampler's instrument, the other devices' files,
    // the clips' (a device after those plays as it does on any track). And none of its notes is a program change where a
    // plug-in is among them: one that the song plays no further than the part's end may be left on another program than the
    // song leaves it on, which the song holds of it as it was frozen.
    std::vector<DeviceID> lent;

    for (const auto& device : getDeviceOutline (song, trackState.id))
    {
        if (! isFrozenDevice (song, device.id))
            continue;

        if (device.form == DeviceValue::Form::plugin)
        {
            if (plugins == nullptr || plugins->getStatus (device.id) != PluginInstances::Status::playing)
                return false;

            lent.push_back (device.id);
        }
        else if (const auto* value = phazite::findDevice (song, device.id);
                 value != nullptr && findSamplerInstrument (song, *value) != juce::File()
                 && findLoadedInstrument (song, getDeviceSound (*value, schema::samplerInstrument), false) == nullptr)
        {
            return false;
        }
    }

    const auto sounds = getDeviceSoundFiles (song, trackState.id);

    if (! std::all_of (sounds.begin(), sounds.end(), [this] (const DeviceSoundFile& sound)
                       { return ! isFrozenDevice (song, sound.device) || findProjectFile (song, sound.path).existsAsFile(); })
        || ! makeAudio (compiling, trackState, true).whole)
        return false;

    if (const auto played = getNotes (compiling, trackState); played != nullptr && ! lent.empty())
    {
        const auto& events = played->getEvents();

        if (std::any_of (events.begin(), events.end(),
                         [] (const auto& event) { return event.type == devices::NoteEvent::Type::programChange; }))
            return false;
    }

    for (const auto id : lent)
        plugins->lendFrozen (id);

    return true;
}

bool SongPlayer::addFrozenFile (Compiling& compiling, engine::Plan::Strip& strip, const TrackValue& trackState)
{
    // Its frozen file (model/mixer/internal/Freeze.h) from the song's start, if it is there (its frozen switch by a look in the
    // switches: Tracks.h).
    if (! isTrackFrozen (song, trackState.id) || (playsFrozenLive && canPlayLive (compiling, trackState)))
        return false;

    auto file = getAudioFile (compiling, getFrozenFile (song, trackState.id), true);

    if (file == nullptr)
        return false;

    auto region = makeRegion (compiling, strip.id, file);
    region.length = roundToWhole<std::int64_t> ((double) file->getLength() / file->getSampleRate() * preparedRate);
    file->keep (0);
    strip.audio.push_back (std::move (region));
    return true;
}

std::unique_ptr<engine::SampleReader> makeSampleReader (std::unique_ptr<juce::AudioFormatReader> reader)
{
    return std::make_unique<FormatReader> (std::move (reader));
}
} // namespace phazite
