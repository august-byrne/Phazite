// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Export.h"
#include "engine/nodes/LoudnessMeter.h"
#include "internal/Export.h"
#include "internal/LeftOutPlugins.h"
#include "internal/Mp3Writer.h"
#include "internal/OpusWriter.h"
#include "internal/SharedSong.h"
#include "internal/SharedStems.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/BackgroundJobs.h"
#include "model/base/WholeFile.h"
#include "model/commands/internal/Undo.h"
#include "model/engine/AudioFiles.h"
#include "model/project/internal/MidiFileWriter.h"
#include "model/transport/internal/Playhead.h"
#include "model/transport/internal/Tempo.h"
#include "player/devices/internal/SamplerInstruments.h"
#include "player/playback/internal/OfflineRender.h"
#include "player/playback/internal/PlaybackHost.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/plugins/internal/PluginInstances.h"
#include "player/transport/internal/Playback.h"

#include <PhaziteText/model-project.h>
#include <PhaziteText/player-project.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <utility>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::player::project;
namespace writing = ::phazite::text::model::project::writing; // what the song's own files say too

namespace
{
    constexpr int flacQuality = 5;            // JUCE's "5 (Default)", the FLAC tools' own default
    constexpr double loudnessTolerance = 0.5; // LU: what still counts as meeting a loudness target
    constexpr int renderBlockSize = 512;      // samples; the tails end after one this long falls silent
    constexpr int renderPart = 8192;          // samples written at a time
    constexpr double renderedShare = 0.9;     // of an export's progress: playing it, before its file is written
    constexpr float stemsFileShare = 0.2f;    // of a song's with its stems: writing their one file, after all were played

    // Whether a format leaves out what the ear doesn't hear: it has a bit rate, and no bit depth.
    bool isLossy (ExportSettings::Format format)
    {
        return format == ExportSettings::Format::mp3 || format == ExportSettings::Format::opus;
    }

    // A writer of stereo audio into a file, in an export's format, or of 32-bit floats into a WAV file; or nothing if the
    // file can't be written.
    std::unique_ptr<juce::AudioFormatWriter> makeWriter (const juce::File& file, double sampleRate, const ExportSettings* settings)
    {
        file.deleteFile();

        if (settings != nullptr && settings->format == ExportSettings::Format::mp3)
            return Mp3Writer::create (file, sampleRate, settings->bitRate);

        if (settings != nullptr && settings->format == ExportSettings::Format::opus)
            return OpusWriter::create (file);

        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);

        if (! static_cast<juce::FileOutputStream&> (*stream).openedOk())
            return nullptr;

        auto options = juce::AudioFormatWriterOptions {}.withSampleRate (sampleRate).withNumChannels (2);

        if (settings == nullptr || settings->bitDepth == 32)
            options = options.withBitsPerSample (32).withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
        else
            options = options.withBitsPerSample (settings->bitDepth);

        if (settings != nullptr && settings->format == ExportSettings::Format::flac)
            return juce::FlacAudioFormat().createWriterFor (stream, options.withQualityOptionIndex (flacQuality));

        return juce::WavAudioFormat().createWriterFor (stream, options);
    }

    // A file's integrated loudness and true peak, as Phazite's engine measures them (EBU R128), and its length; for a render
    // that wrote it, and stops the measuring as it is cancelled.
    ExportReport measure (const juce::File& written, const OfflineRender& render)
    {
        ExportReport report;
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        const auto reader = makeAudioReader (formats, written);

        if (reader == nullptr || reader->sampleRate <= 0.0)
        {
            report.result = juce::Result::fail (words::exports::couldntReadBack);
            return report;
        }

        constexpr int blockSize = 16384;
        const auto channels = std::min (2, (int) reader->numChannels);
        engine::LoudnessMeter meter;
        meter.prepare (reader->sampleRate, blockSize);
        juce::AudioBuffer<float> buffer (channels, blockSize);

        for (juce::int64 position = 0; position < reader->lengthInSamples; position += blockSize)
        {
            if (render.isCancelled())
            {
                report.result = juce::Result::fail (writing::cancelled);
                return report;
            }

            const auto samples = (int) std::min<juce::int64> (blockSize, reader->lengthInSamples - position);
            reader->read (&buffer, 0, samples, position, true, channels > 1);
            meter.process (buffer.getArrayOfReadPointers(), channels, samples);
        }

        const auto readings = meter.getReadings();
        report.seconds = (double) reader->lengthInSamples / reader->sampleRate;
        report.integratedLufs = readings.integrated.value_or (-100.0f);
        report.truePeakDb = readings.truePeak.value_or (-100.0f);
        return report;
    }

    // The same of the floats played, as they were measured while they played.
    ExportReport describePlayed (const juce::AudioFormatReader& floats, const engine::LoudnessMeter::Readings& readings)
    {
        ExportReport report;
        report.seconds = (double) floats.lengthInSamples / floats.sampleRate;
        report.integratedLufs = readings.integrated.value_or (-100.0f);
        report.truePeakDb = readings.truePeak.value_or (-100.0f);
        return report;
    }

    // Why an export can't start, if it can't.
    juce::Result checkExport (const Song& song, const ExportSettings& settings)
    {
        if (! isValid (settings))
            return juce::Result::fail (words::exports::badSettings);

        if (! canExport (song))
            return juce::Result::fail (isRecording (song) ? juce::String (words::exports::stopRecording)
                                                          : juce::String (words::exports::noClips));

        if (settings.part.has_value()
            && (settings.part->range.isEmpty() || settings.part->range.getStart() < BeatPosition()
                || settings.part->range.getStart() >= getSongEnd (song)))
            return juce::Result::fail (words::exports::badSettings);

        if (settings.stems && getStemChannels (song, settings.part).empty())
            return juce::Result::fail (words::exports::noStems);

        if (settings.format == ExportSettings::Format::midi && getMidiFileTracks (song, getExportRange (song, settings.part)).empty())
            return juce::Result::fail (words::exports::noNotes);

        return juce::Result::ok();
    }

    // How long what an export covers is, before its tails.
    double getExportSeconds (const Song& song, const ExportSettings& settings)
    {
        const auto range = getExportRange (song, settings.part);
        return toSeconds (song, range.getEnd()) - toSeconds (song, range.getStart());
    }

    // What an export renders into a file of floats: what it covers of the song through the master, or of a channel alone.
    OfflineRender::Job makeJob (const Song& song, const ExportSettings& settings, const juce::File& floats,
                                const std::optional<TrackID>& channel = std::nullopt)
    {
        const auto range = getExportRange (song, settings.part);
        OfflineRender::Job job { .file = floats, .endSeconds = toSeconds (song, range.getEnd()), .tailSeconds = tailSeconds };

        if (channel.has_value())
            job.of = SongPlayer::RenderOf { (std::int64_t) channel->getRaw() };

        if (settings.part.has_value())
            job.part = OfflineRender::Part { .start = range.getStart().inBeats(),
                                             .end = range.getEnd().inBeats(),
                                             .endsSong = range.getEnd() >= getSongEnd (song),
                                             .loops = settings.part->loops };

        return job;
    }

    // The plug-ins it plays without, as they are once its render has begun (the song's session's, or the render's own; none
    // are told of where it has neither).
    juce::StringArray describeLeftOut (const Song& song, const ExportSettings& settings, PluginInstances* own = nullptr)
    {
        auto* session = findSession (song);
        auto* plugins = session != nullptr ? &session->getPlugins() : own;
        const auto throughMaster = ! settings.stems || settings.format == ExportSettings::Format::opus;
        return plugins != nullptr ? describeLeftOutPlugins (song, *plugins, getHeardRange (song, settings.part), throughMaster)
                                  : juce::StringArray();
    }

    // Reports on the message thread, unless the export that asked has gone by then: its owner, alive while this is
    // (each export's destructor waits for its render thread, the only other owner, before it lets go).
    template <typename Owner>
    void deliverTo (const std::weak_ptr<Owner*>& owner, const ExportReport& report)
    {
        juce::MessageManager::callAsync (
            [owner, report]
            {
                if (const auto locked = owner.lock())
                    (*locked)->finish (report);
            });
    }

    // How an export renders: on Phazite's engine, on as many threads as it plays on, with the plug-ins of the song's
    // session, which it lends (none play without one); or, for a song no session plays, with plug-in instances of its own,
    // in the background, on one thread. Each job's player made once every clip's render it plays is there (the engine plays
    // a clip whose render isn't there silent), as that job's turn comes: a source written again since the job before (or
    // since the export began, while its plug-ins loaded) names a render of its own, made then, on the render's thread.
    OfflineRender::Setup getRenderSetup (Song& song, double sampleRate, PluginInstances* own = nullptr, juce::StringArray notices = {})
    {
        auto* session = findSession (song);
        auto* plugins = session != nullptr ? &session->getPlugins() : own;
        return { .session = session,
                 .makePlayer = [&song, plugins] { return std::make_unique<SongPlayer> (song, plugins); },
                 .clipsOf = &song,
                 .numThreads = session != nullptr ? session->getHost().getNumThreads() : 1,
                 .sampleRate = sampleRate,
                 .blockSize = renderBlockSize,
                 .playedShare = renderedShare,
                 .background = session == nullptr && own != nullptr,
                 .notices = std::move (notices) };
    }

    //==============================================================================
    // One writing of an export's file: the floats played, at a gain, in the export's format, dithered when 16 bits
    // (triangular, the same every time). Its progress goes from one share of the export's to another.
    juce::Result writeAtGain (OfflineRender& render, int job, juce::AudioFormatReader& floats, const juce::File& file,
                              const ExportSettings& settings, float gain, double firstShare, double lastShare)
    {
        const auto failed = juce::Result::fail (writing::couldntWrite (file.getFileName()));
        const auto writer = makeWriter (file, settings.sampleRate, &settings);

        if (writer == nullptr)
            return failed;

        const auto dither = ! isLossy (settings.format) && settings.bitDepth == 16;
        const auto lsb = 1.0f / 32768.0f;
        juce::Random random (0x5048415a); // "PHAZ"
        juce::AudioBuffer<float> part (2, renderPart);

        for (juce::int64 position = 0; position < floats.lengthInSamples; position += renderPart)
        {
            if (render.isCancelled())
                return juce::Result::fail (writing::cancelled);

            const auto length = (int) std::min<juce::int64> (renderPart, floats.lengthInSamples - position);
            floats.read (&part, 0, length, position, true, true);
            part.applyGain (0, length, gain);

            if (dither)
                for (int channel = 0; channel < 2; ++channel)
                    for (auto *sample = part.getWritePointer (channel), *end = sample + length; sample != end; ++sample)
                        *sample += (random.nextFloat() - random.nextFloat()) * lsb;

            if (! writer->writeFromAudioSampleBuffer (part, 0, length))
                return failed;

            render.setProgress (job,
                                firstShare + (lastShare - firstShare) * (double) (position + length) / (double) floats.lengthInSamples);
        }

        // An MP3's end is written once all of it is in, and all of an Opus file; a WAV or FLAC file's end as its writer goes.
        if (auto* mp3 = dynamic_cast<Mp3Writer*> (writer.get()); mp3 != nullptr && ! mp3->finish())
            return failed;

        if (auto* opus = dynamic_cast<OpusWriter*> (writer.get()); opus != nullptr && ! opus->finish())
            return failed;

        return juce::Result::ok();
    }

    // What an export writes of a render (player/playback/internal/OfflineRender.h), on its thread: the floats played into
    // its file, at one gain, the loudness target's (unless that would push the true peak over the ceiling, which never
    // limits; none for silence, which nothing passes the gates of), and measured again for the report, if one is asked for
    // (the song's).
    juce::Result writeExport (OfflineRender& render, int job, const juce::File& floats, const juce::File& file,
                              const ExportSettings& settings, const engine::LoudnessMeter::Readings& readings, ExportReport* report)
    {
        auto gain = 1.0f;

        if (settings.loudnessTarget.has_value() && readings.integrated.has_value())
        {
            auto gainDb = *settings.loudnessTarget - (double) *readings.integrated;

            if (readings.truePeak.has_value())
                gainDb = std::min (gainDb, settings.truePeakCeiling - (double) *readings.truePeak);

            gain = juce::jlimit (0.0f, 100.0f, juce::Decibels::decibelsToGain ((float) gainDb));
        }

        juce::WavAudioFormat wav;
        const auto reader = makeAudioReader (wav, std::make_unique<juce::FileInputStream> (floats));

        if (reader == nullptr)
            return juce::Result::fail (writing::couldntWrite (file.getFileName()));

        std::vector<unsigned char> waveform;

        if (! settings.waveformBars.empty())
            waveform = measureWaveform (*reader, settings.waveformBars, [&render] { return render.isCancelled(); });

        // An MP3's peaks aren't quite the song's, as it leaves out what the ear doesn't hear: those of loud music come out over
        // the ceiling by up to a decibel, the most at the lowest bit rate (docs/design/projects-saving-export.md). So a
        // normalized one is written again, lower by what it was over and a little more, until the ceiling holds: at the first
        // or the second writing nearly always, and in a few at most, as the little more doubles each time.
        const auto mayBeOver = settings.format == ExportSettings::Format::mp3 && settings.loudnessTarget.has_value();
        auto share = renderedShare;

        for (auto more = 0.05;; more *= 2.0)
        {
            const auto firstShare = std::exchange (share, mayBeOver ? (share + 1.0) / 2.0 : 1.0); // half of what is left, for one more

            if (const auto written = writeAtGain (render, job, *reader, file, settings, gain, firstShare, share); written.failed())
                return written;

            if (report == nullptr)
                break;

            // Nothing here reads an MP4 file: Opus at so high a bit rate is what was played, near enough.
            *report = settings.format == ExportSettings::Format::opus ? describePlayed (*reader, readings) : measure (file, render);

            if (report->result.failed())
                return report->result;

            report->waveform = waveform;

            const auto over = report->truePeakDb - settings.truePeakCeiling;

            if (! mayBeOver || over <= 0.0 || more > 10.0)
                break;

            gain *= juce::Decibels::decibelsToGain ((float) -(over + more));
        }

        return juce::Result::ok();
    }
} // namespace

bool isValid (const ExportSettings& settings)
{
    const auto& target = settings.loudnessTarget;

    if (settings.format == ExportSettings::Format::opus)
        return juce::approximatelyEqual (settings.sampleRate, opusSampleRate) && ! target.has_value() && ! settings.part.has_value();

    if (settings.format == ExportSettings::Format::midi)
        return ! settings.stems && ! target.has_value() && ! (settings.part.has_value() && settings.part->loops);

    const auto isMp3 = settings.format == ExportSettings::Format::mp3;
    const auto rateIsOffered = std::any_of (std::begin (exportSampleRates), std::end (exportSampleRates),
                                            [&settings] (double rate) { return juce::approximatelyEqual (rate, settings.sampleRate); })
                               && (! isMp3 || settings.sampleRate <= maxMp3SampleRate);
    const auto isOffered = [] (const auto& offered, int value)
    { return std::find (std::begin (offered), std::end (offered), value) != std::end (offered); };
    const auto bitsAreOffered = isMp3 ? isOffered (exportBitRates, settings.bitRate)
                                      : isOffered (exportBitDepths, settings.bitDepth)
                                            && (settings.bitDepth != 32 || settings.format == ExportSettings::Format::wav);
    const auto targetIsValid = ! target.has_value() || (! settings.stems && *target >= minLoudnessTarget && *target <= maxLoudnessTarget);
    const auto ceilingIsValid = settings.truePeakCeiling >= minTruePeakCeiling && settings.truePeakCeiling <= maxTruePeakCeiling;

    return rateIsOffered && bitsAreOffered && targetIsValid && ceilingIsValid;
}

juce::String getFileSuffix (ExportSettings::Format format)
{
    switch (format)
    {
        case ExportSettings::Format::flac:
            return ".flac";
        case ExportSettings::Format::mp3:
            return ".mp3";
        case ExportSettings::Format::opus:
            return ".mp4";
        case ExportSettings::Format::midi:
            return ".mid";
        case ExportSettings::Format::wav:
            break;
    }

    return ".wav";
}

juce::File getStemsFolder (const juce::File& songFile)
{
    return songFile.getSiblingFile (songFile.getFileNameWithoutExtension() + " Stems");
}

juce::File getStemsFile (const juce::File& songFile)
{
    const auto folder = getStemsFolder (songFile);
    return folder.getSiblingFile (folder.getFileName() + getFileSuffix (ExportSettings::Format::opus));
}

juce::File getPartFile (const juce::File& songFile, const juce::String& partName)
{
    return songFile.getSiblingFile (songFile.getFileNameWithoutExtension() + " (" + partName + ")" + songFile.getFileExtension());
}

double getLoudnessShortfall (const ExportSettings& settings, const ExportReport& report)
{
    if (! settings.loudnessTarget.has_value() || report.result.failed() || report.integratedLufs <= -100.0)
        return 0.0;

    const auto shortfall = *settings.loudnessTarget - report.integratedLufs;
    return shortfall > loudnessTolerance ? shortfall : 0.0;
}

bool canExport (const Song& song)
{
    return getSongEnd (song) > BeatPosition() && ! isRecording (song);
}

juce::String getStemFileName (int index, const juce::String& channelName, const juce::String& suffix)
{
    const auto name = makeUsableFileName (channelName.trim());
    return juce::String (index + 1).paddedLeft ('0', 2) + " " + (name.isNotEmpty() ? name : juce::String (words::exports::unnamedStem))
           + suffix;
}

//==============================================================================
// An export in progress: the song's, its stems' or its notes'.
struct SongExport::Impl
{
    virtual ~Impl() = default;
    virtual float getProgress() const = 0;
    virtual std::optional<RenderWait> getWait() const = 0;
};

namespace
{
    // The song, through the master's devices, into one file, written next to it and taking its place once complete; then
    // measured again. As Opus with its stems beside it, each of them is played after it, its channel alone as it reaches the
    // master, and all go into one file with what the master makes of the song.
    struct SongRender final : SongExport::Impl
    {
        SongRender (Song& song, const juce::File& file, const ExportSettings& settings, std::function<void (const ExportReport&)> callback,
                    PluginHost* pluginHost = nullptr)
            : temporary (file),
              onFinished (std::move (callback)),
              alive (std::make_shared<SongRender*> (this))
        {
            JUCE_ASSERT_MESSAGE_THREAD

            if (const auto check = checkExport (song, settings); check.failed())
            {
                deliverTo (std::weak_ptr<SongRender*> (alive), { check, file });
                return;
            }

            if (isSongPlaying (song))
                stopAndReturn (song);

            file.getParentDirectory().createDirectory();

            // A song no session plays: its samplers' instruments loaded first, in the background, by loads of its own (the
            // message thread reads no recording: SamplerInstruments.h, OwnInstrumentLoads), then its plug-ins.
            if (findSession (song) == nullptr)
            {
                ownInstruments = std::make_unique<OwnInstrumentLoads> (song);
                ownInstruments->whenLoaded ([this, &song, settings, pluginHost] { openPlugins (song, settings, pluginHost); });
                return;
            }

            start (song, settings);
        }

        void openPlugins (Song& song, const ExportSettings& settings, PluginHost* pluginHost)
        {
            // Its plug-ins in instances of its own, opened in the background (the review of known bug 166: the render's start
            // opened each while the message thread waited), and the render begun once they are in, each played whole from its
            // first block (not faded in as live playback does one that comes in late).
            if (pluginHost != nullptr)
            {
                ownPlugins = std::make_unique<PluginInstances> (song, *pluginHost, settings.sampleRate);
                ownPlugins->sync();
                ownPlugins->whenLoaded (
                    [this, &song, settings]
                    {
                        ownPlugins->forgetJoinsLate();
                        start (song, settings);
                    });
                return;
            }

            start (song, settings);
        }

        void start (Song& song, const ExportSettings& settings)
        {
            // Played into floats, written into the file, and measured on the render thread before the message thread hears.
            std::vector<OfflineRender::Job> jobs { makeJob (song, settings, floats.getFile()) };
            std::vector<juce::File> played;

            if (settings.stems)
            {
                stemsFile.emplace (getStemsFile (temporary.getTargetFile()));

                for (const auto channel : getStemChannels (song))
                {
                    stemFloats.push_back (std::make_unique<juce::TemporaryFile> (floats.getFile()));
                    played.push_back (stemFloats.back()->getFile());
                    jobs.push_back (makeJob (song, settings, played.back(), channel));
                }
            }

            const auto setup = getRenderSetup (song, settings.sampleRate, ownPlugins.get(), describeOwnFailed());
            const auto report = std::make_shared<ExportReport>(); // the render thread's, until it is told
            renderer = std::make_unique<OfflineRender> (
                setup, jobs,
                [this, settings, songPlayed = floats.getFile(), played, written = temporary.getFile(),
                 stemsWrittenTo = stemsFile.has_value() ? stemsFile->getFile() : juce::File(), report,
                 numThreads = setup.numThreads] (OfflineRender& render, int index, const auto& readings)
                {
                    auto result = juce::Result::ok();

                    if (index == 0)
                        result = writeExport (render, index, songPlayed, written, settings, readings, report.get());

                    if (result.failed() || index < (int) played.size())
                        return result;

                    if (! played.empty())
                        result = writeSharedStems (
                            songPlayed, played, stemsWrittenTo, numThreads, [&render] { return render.isCancelled(); },
                            [this] (double done) { stemsWritten = (float) done; });

                    // What was played is needed no more, and a minute of each is 23 MB.
                    songPlayed.deleteFile();

                    for (const auto& file : played)
                        file.deleteFile();

                    return result;
                },
                [weakAlive = std::weak_ptr<SongRender*> (alive), target = temporary.getTargetFile(), report] (const juce::Result& result)
                {
                    report->result = result;
                    report->file = target;
                    deliverTo (weakAlive, *report);
                });
            leftOut = describeLeftOut (song, settings, ownPlugins.get());
        }

        ~SongRender() override
        {
            alive = nullptr;    // no report from here on
            renderer = nullptr; // cancels the render, if it is still going
        }

        float getProgress() const override
        {
            const auto rendered = renderer != nullptr ? renderer->getProgress() : 0.0f;
            return stemFloats.empty() ? rendered : rendered + stemsFileShare * (stemsWritten - rendered);
        }
        std::optional<RenderWait> getWait() const override { return renderer != nullptr ? renderer->findWait() : std::nullopt; }

        void finish (const ExportReport& rendered)
        {
            auto report = rendered;

            if (renderer != nullptr)
                report.notices = renderer->getNotices();

            report.notices.addArray (leftOut);
            renderer = nullptr; // the project plays its plug-ins again

            // The song with its stems, or neither.
            if (report.result.wasOk() && stemsFile.has_value())
            {
                if (stemsFile->overwriteTargetFileWithTemporary())
                    report.stems.add (stemsFile->getTargetFile());
                else
                    report.result = juce::Result::fail (writing::couldntReplace (stemsFile->getTargetFile().getFileName()));
            }

            if (report.result.wasOk() && ! temporary.overwriteTargetFileWithTemporary())
            {
                report.result = juce::Result::fail (writing::couldntReplace (report.file.getFileName()));

                for (const auto& file : std::exchange (report.stems, {}))
                    file.deleteFile();
            }

            if (const auto callback = onFinished; callback != nullptr)
                callback (report); // last: it may delete this
        }

        juce::TemporaryFile temporary; // the render, until it replaces the chosen file; deleted if it never does
        juce::TemporaryFile floats { temporary.getFile().withFileExtension ("wav") }; // what is played, before it is written
        std::optional<juce::TemporaryFile> stemsFile;                                 // the same two of its stems, where it has them
        std::vector<std::unique_ptr<juce::TemporaryFile>> stemFloats;
        std::atomic<float> stemsWritten { 0.0f }; // how much of their file, from 0 to 1
        juce::StringArray leftOut;                // the plug-ins it plays without
        const std::function<void (const ExportReport&)> onFinished;
        std::shared_ptr<SongRender*> alive;                 // what the render thread's report holds on to
        std::unique_ptr<OwnInstrumentLoads> ownInstruments; // a song no session plays: what it loads, which goes after the render
        std::unique_ptr<PluginInstances> ownPlugins;        // which the render plays, and goes after it
        std::unique_ptr<OfflineRender> renderer;

        juce::StringArray describeOwnFailed() const
        {
            return ownInstruments != nullptr ? ownInstruments->describeFailed() : juce::StringArray();
        }

        JUCE_DECLARE_NON_COPYABLE (SongRender)
    };

    //==============================================================================
    // The stems, each into a file of its own in a folder, one after another: each its channel alone as it reaches the
    // master, what feeds it playing only through it (SongPlayer::compile()). The folder is written next to the chosen one
    // and takes its place only when every stem is complete.
    struct StemsRender final : SongExport::Impl
    {
        StemsRender (Song& song, const juce::File& f, const ExportSettings& settings, std::function<void (const ExportReport&)> callback)
            : folder (f),
              seconds (getExportSeconds (song, settings)),
              onFinished (std::move (callback)),
              alive (std::make_shared<StemsRender*> (this))
        {
            JUCE_ASSERT_MESSAGE_THREAD

            if (const auto check = checkExport (song, settings); check.failed())
            {
                deliverTo (std::weak_ptr<StemsRender*> (alive), { check, folder });
                return;
            }

            if (isSongPlaying (song))
                stopAndReturn (song);

            temporaryFolder = folder.getSiblingFile (folder.getFileName() + " (exporting)").getNonexistentSibling (false);

            if (! temporaryFolder.createDirectory())
            {
                deliverTo (
                    std::weak_ptr<StemsRender*> (alive),
                    { juce::Result::fail (words::exports::couldntMakeFolder (folder.getParentDirectory().getFullPathName())), folder });
                return;
            }

            // A song no session plays: its samplers' instruments loaded first, in the background (OwnInstrumentLoads).
            if (findSession (song) == nullptr)
            {
                ownInstruments = std::make_unique<OwnInstrumentLoads> (song);
                ownInstruments->whenLoaded ([this, &song, settings] { start (song, settings); });
                return;
            }

            start (song, settings);
        }

        void start (Song& song, const ExportSettings& settings)
        {
            const auto channels = getStemChannels (song, settings.part);
            std::vector<OfflineRender::Job> jobs;
            std::vector<juce::File> files;

            for (int i = 0; i < (int) channels.size(); ++i)
            {
                const auto fileName = getStemFileName (i, getTrackName (song, channels[(size_t) i]), getFileSuffix (settings.format));
                jobs.push_back (makeJob (song, settings, temporaryFolder.getChildFile (fileName + ".floats.wav"), channels[(size_t) i]));
                files.push_back (temporaryFolder.getChildFile (fileName));
                stems.add (folder.getChildFile (fileName));
            }

            renderer = std::make_unique<OfflineRender> (
                getRenderSetup (song, settings.sampleRate, nullptr,
                                ownInstruments != nullptr ? ownInstruments->describeFailed() : juce::StringArray()),
                jobs,
                [settings, jobs, files] (OfflineRender& render, int index, const auto& readings)
                {
                    const auto& played = jobs[(size_t) index].file;
                    const auto written = writeExport (render, index, played, files[(size_t) index], settings, readings, nullptr);
                    played.deleteFile();
                    return written;
                },
                [weakAlive = std::weak_ptr<StemsRender*> (alive),
                 report = ExportReport { juce::Result::ok(), folder, seconds }] (const juce::Result& result) mutable
                {
                    report.result = result;
                    deliverTo (weakAlive, report);
                });
            leftOut = describeLeftOut (song, settings);
        }

        ~StemsRender() override
        {
            alive = nullptr;    // no report from here on
            renderer = nullptr; // cancels the stems still to render

            if (temporaryFolder.isDirectory())
                temporaryFolder.deleteRecursively();
        }

        float getProgress() const override { return renderer != nullptr ? renderer->getProgress() : 0.0f; }
        std::optional<RenderWait> getWait() const override { return renderer != nullptr ? renderer->findWait() : std::nullopt; }

        void finish (const ExportReport& rendered)
        {
            auto report = rendered;

            if (renderer != nullptr)
                report.notices = renderer->getNotices();

            report.notices.addArray (leftOut);
            renderer = nullptr; // the project plays its plug-ins again

            if (report.result.wasOk())
            {
                // The folder replaced goes to the recycle bin, or, on a system without one, away.
                if (folder.exists() && ! folder.moveToTrash() && ! folder.deleteRecursively())
                    report.result = juce::Result::fail (words::exports::couldntTrashOld (folder.getFileName()));
                else if (! temporaryFolder.moveFileTo (folder))
                    report.result = juce::Result::fail (words::exports::couldntNameStems (folder.getFileName()));
                else
                    report.stems = stems;
            }

            if (temporaryFolder.isDirectory())
                temporaryFolder.deleteRecursively(); // only if something failed

            if (const auto callback = onFinished; callback != nullptr)
                callback (report); // last: it may delete this
        }

        const juce::File folder;
        const double seconds;
        juce::File temporaryFolder; // the stems, until it takes the chosen folder's place; deleted if it never does
        const std::function<void (const ExportReport&)> onFinished;
        std::shared_ptr<StemsRender*> alive; // what a report on its way holds on to
        juce::Array<juce::File> stems;
        juce::StringArray leftOut;                          // the plug-ins they play without
        std::unique_ptr<OwnInstrumentLoads> ownInstruments; // a song no session plays: what it loads, which goes after the render
        std::unique_ptr<OfflineRender> renderer;

        JUCE_DECLARE_NON_COPYABLE (StemsRender)
    };

    //==============================================================================
    // The song's notes, in a MIDI file: made of them at once, and written next to the chosen file on a thread of its own, as a
    // drive may take its time; it takes that file's place once it is complete.
    struct NotesExport final : SongExport::Impl
    {
        NotesExport (const Song& song, const juce::File& file, const ExportSettings& settings,
                     std::function<void (const ExportReport&)> callback)
            : temporary (file),
              onFinished (std::move (callback)),
              alive (std::make_shared<NotesExport*> (this))
        {
            JUCE_ASSERT_MESSAGE_THREAD

            if (const auto check = checkExport (song, settings); check.failed())
            {
                deliverTo (std::weak_ptr<NotesExport*> (alive), { check, file });
                return;
            }

            const auto range = getExportRange (song, settings.part);
            const auto tracks = getMidiFileTracks (song, range);
            const auto made = makeMidiFile (song, file.getFileNameWithoutExtension(), tracks, range);
            ExportReport report { .file = file, .seconds = getExportSeconds (song, settings) };
            report.notices = describeDifferences (made);
            report.noteTracks = (int) tracks.size();

            writer.add (
                [weakAlive = std::weak_ptr<NotesExport*> (alive), report, bytes = made.bytes,
                 written = temporary.getFile()] (const BackgroundJobs::ShouldStop&)
                {
                    auto done = report;
                    written.getParentDirectory().createDirectory();

                    if (writeWholeFile (written, bytes.getData(), bytes.getSize()).failed())
                        done.result = juce::Result::fail (writing::couldntWrite (report.file.getFileName()));

                    deliverTo (weakAlive, done);
                });
        }

        ~NotesExport() override { alive = nullptr; } // no report from here on

        float getProgress() const override { return 0.0f; } // over before there is any to show
        std::optional<RenderWait> getWait() const override { return std::nullopt; }

        void finish (const ExportReport& written)
        {
            auto report = written;

            if (report.result.wasOk() && ! temporary.overwriteTargetFileWithTemporary())
                report.result = juce::Result::fail (writing::couldntReplace (report.file.getFileName()));

            if (const auto callback = onFinished; callback != nullptr)
                callback (report); // last: it may delete this
        }

        juce::TemporaryFile temporary; // what is written, until it replaces the chosen file; deleted if it never does
        const std::function<void (const ExportReport&)> onFinished;
        std::shared_ptr<NotesExport*> alive; // what the writer's report holds on to
        // not user text: a thread's name
        BackgroundJobs writer { "Phazite MIDI export", 1, juce::Thread::Priority::normal }; // goes first, once its job is done

        JUCE_DECLARE_NON_COPYABLE (NotesExport)
    };
} // namespace

std::unique_ptr<SongExport> startExport (Song& song, const juce::File& file, const ExportSettings& settings,
                                         std::function<void (const ExportReport&)> onFinished)
{
    // The song's own: another shown for a while (a version open) goes first, as a save sends it. It goes but while a render
    // has the song, during which no export starts.
    [[maybe_unused]] const auto own = Trial::putBackShowing (song);
    jassert (own);

    if (settings.format == ExportSettings::Format::midi)
        return std::make_unique<SongExport> (std::make_unique<NotesExport> (song, file, settings, std::move (onFinished)));

    if (settings.stems && settings.format != ExportSettings::Format::opus)
        return std::make_unique<SongExport> (std::make_unique<StemsRender> (song, file, settings, std::move (onFinished)));

    return std::make_unique<SongExport> (std::make_unique<SongRender> (song, file, settings, std::move (onFinished)));
}

std::unique_ptr<SongExport> startBackgroundExport (Song& song, PluginHost& plugins, const juce::File& file, const ExportSettings& settings,
                                                   std::function<void (const ExportReport&)> onFinished)
{
    jassert (findSession (song) == nullptr && ! settings.stems && settings.format != ExportSettings::Format::midi);
    return std::make_unique<SongExport> (std::make_unique<SongRender> (song, file, settings, std::move (onFinished), &plugins));
}

SongExport::SongExport (std::unique_ptr<Impl> i)
    : impl (std::move (i))
{
}

SongExport::~SongExport() = default;

std::optional<RenderWait> SongExport::getWait() const
{
    return impl->getWait();
}

float SongExport::getProgress() const
{
    return impl->getProgress();
}
} // namespace phazite
