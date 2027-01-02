// SPDX-License-Identifier: AGPL-3.0-or-later
// Exporting a part of the song (roadmap step S5.8; src/player/project/ExportPart.h): a section as the song has it, sample for
// sample but for the last moments of an audio clip that goes on past it, with what rings on into it from before and nothing of
// what comes after it; or as a loop, exactly as long as it is and with its own end ringing into its start; the same of its
// stems; and the parts there are to choose from. How a plan is ended in the middle of a song is in PlanEndTests.cpp; the
// Export window's choice of a part in ExportPartWindowTests.cpp.
#include "SandboxedPlugins.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestDevices.h"
#include "TestEngine.h"
#include "TestSong.h"
#include "TestTracks.h"
#include "UiTestHelpers.h"
#include "devices/delay/Delay.h"
#include "devices/dynamics/Compressor.h"
#include "devices/dynamics/Limiter.h"
#include "devices/reverb/Reverb.h"
#include "devices/sampler/Sampler.h"
#include "devices/synth/Synth.h"
#include "player/devices/internal/SamplerInstruments.h"
#include "player/mixer/Freezing.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/plugins/internal/HostedPlugin.h"
#include "player/plugins/internal/PluginInstances.h"
#include "player/project/Export.h"
#include "player/project/internal/Export.h"
#include "player/project/internal/ExportScope.h"
#include "song/arrangement/internal/AudioClips.h"
#include "song/arrangement/internal/Clips.h"
#include "song/arrangement/internal/Sections.h"
#include "song/arrangement/internal/Tracks.h"
#include "song/commands/internal/Undo.h"
#include "song/devices/internal/DeviceFiles.h"
#include "song/devices/internal/InstrumentPaths.h"
#include "song/devices/internal/ReverbSound.h"
#include "song/devices/internal/SamplerSound.h"
#include "song/engine/AudioFiles.h"
#include "song/mixer/internal/Freeze.h"
#include "song/mixer/internal/Mixer.h"
#include "song/mixer/internal/Sidechain.h"
#include "song/notes/internal/Notes.h"
#include "song/plugins/internal/DeviceStore.h"
#include "song/project/ProjectContext.h"
#include "song/project/internal/Project.h"
#include "song/project/internal/ProjectContext.h"
#include "song/transport/internal/Loop.h"
#include "song/transport/internal/Playhead.h"
#include "song/transport/internal/Tempo.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <vector>

using phazite::ExportPart;
using phazite::ExportReport;
using phazite::ExportSettings;
using phazite::test::at;
using phazite::test::TestSong;

namespace
{
constexpr double exportRate = 48000.0;

// Exports, and waits for the report.
ExportReport exportAndWait (phazite::Song& song, const juce::File& file, const ExportSettings& settings)
{
    std::optional<ExportReport> report;
    const auto running = phazite::startExport (song, file, settings, [&report] (const ExportReport& r) { report = r; });
    REQUIRE (phazite::test::dispatchMessagesUntil ([&report] { return report.has_value(); }));
    return *report;
}

juce::AudioBuffer<float> readAll (const juce::File& file)
{
    const auto reader = phazite::makeAudioReader (file);
    REQUIRE (reader != nullptr);
    juce::AudioBuffer<float> audio ((int) reader->numChannels, (int) reader->lengthInSamples);
    REQUIRE (reader->read (&audio, 0, audio.getNumSamples(), 0, true, true));
    return audio;
}

// As it plays, in floating point, so that two exports of the same sound are the same to the last bit.
ExportSettings asFloats (std::optional<ExportPart> part = std::nullopt)
{
    ExportSettings settings;
    settings.sampleRate = exportRate;
    settings.bitDepth = 32;
    settings.part = part;
    return settings;
}

// A song at 120 BPM in 4/4 (a beat is half a second): a synth's lead and a beat of hits, each through a delay, whose echoes
// ring on for seconds, from its start to its last bar, in clips that end with each section.
struct Arrangement
{
    explicit Arrangement (double lengthInBeats = 48.0)
    {
        song.rename (song.firstTrack, "Lead");
        song.setInstrument (song.firstTrack, phazite::devices::Synth::typeID);
        echoes = song.addEffect (song.firstTrack, phazite::devices::Delay::typeID);
        beat = song.addTrack ("Beat");
        song.addEffect (beat, phazite::devices::Delay::typeID);

        for (auto start = 0.0; start < lengthInBeats; start += 8.0)
            addBars (start);
    }

    // Two bars of both: notes and hits, other ones from one to the next.
    void addBars (double start)
    {
        const auto step = (int) (start / 8.0) % 5;
        const auto clip = song.addMidiClip (song.firstTrack, start, 8.0);
        song.addNote (clip, 48 + step, start, 1.5);
        song.addNote (clip, 55 + step, start + 2.0, 0.5, 80);
        song.addNote (clip, 60 + step, start + 5.0, 2.75);
        song.addAudioClip (beat, hits, start + 0.5);
    }

    phazite::Song& get() const { return *phazite::findSong (song.context); }
    juce::File getFile (const juce::String& name) const { return folder.folder.getChildFile (name); }

    phazite::test::TemporaryFolder folder;
    TestSong song;
    phazite::DeviceID echoes; // the lead's delay
    phazite::TrackID beat;
    const juce::File hits = phazite::test::writeHits (song.getSoundsFolder().getChildFile ("Hits.wav"), 3.0, { 0.1, 0.7, 1.9, 2.6 });
};

// How many samples of one sound from a place on, as many as given, aren't those of another from a place of its own.
int countDifferent (const juce::AudioBuffer<float>& a, int from, const juce::AudioBuffer<float>& b, int fromOther, int length)
{
    REQUIRE (a.getNumSamples() >= from + length);
    REQUIRE (b.getNumSamples() >= fromOther + length);
    auto different = 0;

    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < length; ++i)
            different += juce::exactlyEqual (a.getSample (channel, from + i), b.getSample (channel, fromOther + i)) ? 0 : 1;

    return different;
}

// How far one sound is from another over so many samples of each, in dB of the first one's level.
double getDifference (const juce::AudioBuffer<float>& a, int from, const juce::AudioBuffer<float>& b, int fromOther, int length)
{
    REQUIRE (a.getNumSamples() >= from + length);
    REQUIRE (b.getNumSamples() >= fromOther + length);
    double difference = 0.0, level = 0.0;

    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < length; ++i)
        {
            const double one = a.getSample (channel, from + i), other = b.getSample (channel, fromOther + i);
            difference += (one - other) * (one - other);
            level += one * one;
        }

    REQUIRE (level > 0.0);
    return 10.0 * std::log10 (std::max (difference, 1.0e-30) / level);
}

// Where a beat of a song is, in samples of an export.
int toSample (const phazite::Song& song, double beat, double sampleRate = exportRate)
{
    return (int) std::llround (phazite::getTempoMap (song, sampleRate).toSamples (beat));
}

// The furthest a sample of a sound is from the one before it, from one place to another.
float getLargestStep (const juce::AudioBuffer<float>& sound, int from, int to)
{
    REQUIRE (sound.getNumSamples() >= to);
    auto largest = 0.0f;

    for (int i = from + 1; i < to; ++i)
        largest = std::max (largest, std::abs (sound.getSample (0, i) - sound.getSample (0, i - 1)));

    return largest;
}

// Exports a song, or a part of it, into a file of its own, and reads it.
juce::AudioBuffer<float> play (phazite::Song& song, const juce::File& file, const std::optional<ExportPart>& part = std::nullopt)
{
    const auto report = exportAndWait (song, file, asFloats (part));
    REQUIRE_MESSAGE (report.result.wasOk(), report.result.getErrorMessage().toStdString());
    return readAll (file);
}

void freeze (TestSong& song, phazite::TrackID track)
{
    song.renders.finished.clear();
    song.context.getSongSelection().selectOnly (track);
    phazite::toggleFreeze (song.context, song.renders);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&song] { return ! song.renders.finished.isEmpty(); }));
    REQUIRE (song.renders.finished[0].endsWith (": ok"));
    REQUIRE (phazite::isTrackFrozen (*phazite::findSong (song.context), track));
}

// A plug-in that isn't installed here.
juce::PluginDescription describeMissing (bool isInstrument)
{
    juce::PluginDescription missing;
    missing.name = "Shimmer";
    missing.manufacturerName = "Elsewhere";
    missing.pluginFormatName = "VST3";
    missing.fileOrIdentifier = "C:/Plugins/Shimmer.vst3";
    missing.uniqueId = 4321;
    missing.isInstrument = isInstrument;
    return missing;
}

phazite::HostedPlugin& getInstance (const phazite::Song& song, phazite::DeviceID plugin)
{
    auto* instance = phazite::findPluginInstance (song, plugin);
    REQUIRE (instance != nullptr);
    return *instance;
}

// A control of one of the stand-in plug-ins, by its place in what they keep of their own, which is their controls' values: as
// the plug-in has it now, or as the song has it stored.
float readControlIn (const juce::MemoryBlock& state, int place)
{
    REQUIRE ((int) state.getSize() >= 4 * (place + 1));
    juce::MemoryInputStream in (state, false);
    in.setPosition (4 * place);
    return in.readFloat();
}

float readControl (const phazite::Song& song, phazite::DeviceID plugin, int place)
{
    const auto state = getInstance (song, plugin).getRemote().getState (phazite::test::hangTimeout);
    REQUIRE (state.has_value());
    return readControlIn (*state, place);
}

float readStoredControl (const phazite::Song& song, phazite::DeviceID plugin, int place)
{
    return readControlIn (phazite::getPluginStateBytes (song, plugin).get(), place);
}

// Waits until the song has its plug-ins back from an export, each has told all that it did there, and given its state if that may
// have changed. Busily: with the message thread held for a while between one look for messages and the next, so that what comes
// meanwhile waits behind the timers that are due.
void waitUntilGivenBack (const TestSong& song, bool isBusy = false)
{
    auto* const session = phazite::getSession (song.context);
    REQUIRE (session != nullptr);
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [session, isBusy]
        {
            if (isBusy)
                juce::Thread::sleep (30);

            return ! session->getPlugins().isLooking();
        }));
}

// Exports a part of a song that has the tests' hook on its master, and does something in the middle of it: once what it waits
// for has come, a block played between one look for it and the next.
void exportMeanwhile (phazite::Song& song, const juce::File& file, const ExportPart& part, const std::function<bool()>& isThere,
                      const std::function<void()>& meanwhile)
{
    std::atomic<int> reached { 0 }, allowed { 0 };
    phazite::test::TestHook::onBlock = [&reached, &allowed]
    {
        for (const auto block = ++reached; allowed.load() < block;)
            juce::Thread::sleep (1);
    };
    const juce::ScopeGuard unhooked { [] { phazite::test::TestHook::onBlock = nullptr; } };
    std::optional<ExportReport> report;
    const auto running = phazite::startExport (song, file, asFloats (part), [&report] (const ExportReport& r) { report = r; });
    const juce::ScopeGuard playsOn { [&allowed] { allowed = std::numeric_limits<int>::max(); } };
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&]
        {
            allowed = reached.load();
            return isThere();
        }));
    meanwhile();
    REQUIRE_FALSE (report.has_value()); // it was the middle
    allowed = std::numeric_limits<int>::max();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&report] { return report.has_value(); }));
    REQUIRE_MESSAGE (report->result.wasOk(), report->result.getErrorMessage().toStdString());
}

// Begins an export of a song, and cancels it once what it waits for has come.
void exportAndCancel (phazite::Song& song, const juce::File& file, const ExportSettings& settings, const std::function<bool()>& isThere)
{
    auto hasEnded = false;
    auto running = phazite::startExport (song, file, settings, [&hasEnded] (const ExportReport&) { hasEnded = true; });
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return hasEnded || isThere(); }));
    REQUIRE_FALSE (hasEnded);
    running.reset();
}

// The samples a clip fades out over before a part's end: 3 ms.
constexpr int clipFade = 144;

// How loud the stand-in synth's note is at a Level, on a track panned to the middle, which takes 3 dB off.
doctest::Approx heardAt (double level)
{
    return doctest::Approx (level * std::sqrt (0.5)).epsilon (0.01);
}
} // namespace

TEST_CASE ("A part exported as the song has it is the song there, sample for sample, and rings out as if nothing came after it")
{
    Arrangement s;
    const auto whole = s.getFile ("Song.wav");
    REQUIRE (exportAndWait (s.get(), whole, asFloats()).result.wasOk());
    const auto song = readAll (whole);

    // The same song up to beat 32, with nothing after it: what rings on past there is what the part's tails are.
    Arrangement shorter (32.0);
    const auto wholeShorter = shorter.getFile ("Song.wav");
    REQUIRE (exportAndWait (shorter.get(), wholeShorter, asFloats()).result.wasOk());
    const auto songUpTo32 = readAll (wholeShorter);

    for (const auto start : { 16.0, 0.0, 21.37 }) // on a bar, from the song's start, and off the beat
    {
        CAPTURE (start);
        const auto file = s.getFile ("Part.wav");
        const auto report = exportAndWait (s.get(), file, asFloats (ExportPart { { at (start), at (32.0) } }));
        REQUIRE (report.result.wasOk());
        CHECK (report.file == file);
        const auto part = readAll (file);
        const auto first = toSample (s.get(), start), length = toSample (s.get(), 32.0) - first;
        CHECK (countDifferent (part, 0, song, first, length) == 0);

        // Its echoes ring on past its end, as long as the shorter song's, and the same.
        REQUIRE (part.getNumSamples() > length + (int) exportRate);
        CHECK (part.getNumSamples() == songUpTo32.getNumSamples() - first);
        CHECK (countDifferent (part, 0, songUpTo32, first, part.getNumSamples()) == 0);
        CHECK (report.seconds == doctest::Approx (part.getNumSamples() / exportRate));

        // What the song has there isn't: its next notes start.
        CHECK (getDifference (song, first + length, part, length, (int) exportRate) > -20.0);
    }
}

TEST_CASE ("A part at the song's end is the song from there on, its tails and all, and one that reaches past it ends with it")
{
    Arrangement s;
    s.song.addAutomation (s.song.getVolumeParameter (s.beat), { { at (44.0), 0.9f }, { at (56.0), 0.3f } }); // through the tails
    const auto whole = s.getFile ("Song.wav");
    REQUIRE (exportAndWait (s.get(), whole, asFloats()).result.wasOk());
    const auto song = readAll (whole);
    REQUIRE (phazite::getSongEnd (s.get()) == at (48.0));

    for (const auto end : { 48.0, 64.0 })
    {
        CAPTURE (end);
        const auto file = s.getFile ("Part.wav");
        REQUIRE (exportAndWait (s.get(), file, asFloats (ExportPart { { at (40.0), at (end) } })).result.wasOk());
        const auto part = readAll (file);
        const auto first = toSample (s.get(), 40.0);
        REQUIRE (part.getNumSamples() == song.getNumSamples() - first);
        CHECK (countDifferent (part, 0, song, first, part.getNumSamples()) == 0);
    }
}

TEST_CASE ("A part is in its place whatever the song's tempo does, at every sample rate")
{
    // Ramps and a jump before it, in it, and right at its end, where the tempo it rings out at is the one it had.
    Arrangement s;
    phazite::addTempoChange (s.get(), at (4.0), 97.3);
    phazite::addTempoChange (s.get(), at (18.0), 141.7);
    phazite::setTempoCurve (s.get(), 1, 0.0f); // a ramp from beat 4 to beat 18
    phazite::addTempoChange (s.get(), at (32.0), 80.0);

    for (const auto sampleRate : { 44100.0, 96000.0 })
    {
        CAPTURE (sampleRate);
        auto settings = asFloats();
        settings.sampleRate = sampleRate;
        const auto whole = s.getFile ("Song.wav"), file = s.getFile ("Part.wav");
        REQUIRE (exportAndWait (s.get(), whole, settings).result.wasOk());
        settings.part = ExportPart { { at (16.0), at (32.0) } };
        REQUIRE (exportAndWait (s.get(), file, settings).result.wasOk());
        const auto song = readAll (whole), part = readAll (file);
        const auto first = toSample (s.get(), 16.0, sampleRate), end = toSample (s.get(), 32.0, sampleRate);
        CHECK (countDifferent (part, 0, song, first, end - first) == 0);
        CHECK (part.getNumSamples() > end - first);
    }
}

TEST_CASE ("A note, a pedal and a clip that go on past a part's end end there")
{
    for (const auto* what : { "note", "pedal", "clip" })
    {
        const std::string held (what);
        CAPTURE (held);

        // One of them far over the part's end, beside what ends before it: a chord, a short one that the pedal holds, a tone.
        Arrangement s (16.0);
        const auto track = s.song.addTrack ("Held");

        if (held == "clip")
        {
            s.song.addAudioClip (track, phazite::test::writeSound (s.song.getSoundsFolder().getChildFile ("Tone.wav"), 20.0), 8.0);
        }
        else
        {
            s.song.setInstrument (track, phazite::devices::Synth::typeID);
            const auto clip = s.song.addMidiClip (track, 8.0, 40.0);
            s.song.addChord (clip, { 50, 57, 62 }, 9.0, held == "note" ? 35.0 : 1.0);

            if (held == "pedal")
            {
                const phazite::UndoStep step (s.get(), "Pedal");
                phazite::addControl (s.get(), clip, at (9.5), phazite::ControlKind::controller, 64, 127);
                phazite::addControl (s.get(), clip, at (44.0), phazite::ControlKind::controller, 64, 0);
            }
        }

        const auto whole = s.getFile ("Song.wav"), file = s.getFile ("Part.wav");
        REQUIRE (exportAndWait (s.get(), whole, asFloats()).result.wasOk());
        REQUIRE (exportAndWait (s.get(), file, asFloats (ExportPart { { at (8.0), at (16.0) } })).result.wasOk());
        const auto song = readAll (whole), part = readAll (file);
        const auto first = toSample (s.get(), 8.0), length = toSample (s.get(), 16.0) - first;
        CHECK (countDifferent (part, 0, song, first, held == "clip" ? length - clipFade : length) == 0);

        // The song plays it on; the part is over once its echoes are, well before the longest a tail may be.
        CHECK (song.getMagnitude (first + length + 5 * (int) exportRate, (int) exportRate) > 0.02f);
        CHECK (part.getNumSamples() < length + 9 * (int) exportRate);
        CHECK (part.getMagnitude (part.getNumSamples() - 100, 100) < 0.001f);

        // And no step where it ends: no sample is further from the one before than where it plays.
        CHECK (getLargestStep (part, length - 200, length + 2000) <= 1.2f * getLargestStep (part, length - 20000, length - 200));
    }
}

TEST_CASE ("A recording split where a part ends stops there without a step, and where a loop does plays as it does in one piece")
{
    // A tone over both ends of a part, in one piece; and split at both, as a section moved or duplicated splits it.
    const ExportPart inSong { { at (8.0), at (16.0) } }, asLoop { { at (8.0), at (16.0) }, true };
    juce::AudioBuffer<float> parts[2], loops[2];
    auto length = 0, numDifferent = 0;

    for (const auto isSplit : { false, true })
    {
        TestSong song;
        const phazite::test::TemporaryFolder folder;
        auto& model = *phazite::findSong (song.context);
        song.setTempo (120.0);
        const auto sound = phazite::test::writeSound (song.getSoundsFolder().getChildFile ("Tone.wav"), 12.0, 123.4);
        auto clip = song.addAudioClip (song.firstTrack, sound, 4.0);

        if (isSplit)
        {
            for (const auto beat : { 8.0, 16.0 })
            {
                const auto halves = phazite::splitClips (song.context, { clip }, at (beat));
                REQUIRE (halves.size() == 1);
                clip = halves[0];
            }

            REQUIRE (phazite::getClips (model, song.firstTrack).size() == 3);
        }

        const auto whole = play (model, folder.folder.getChildFile ("Song.wav"), {});
        const auto& part = parts[isSplit ? 1 : 0] = play (model, folder.folder.getChildFile ("Part.wav"), inSong);
        loops[isSplit ? 1 : 0] = play (model, folder.folder.getChildFile ("Loop.wav"), asLoop);
        length = toSample (model, 16.0) - toSample (model, 8.0);
        numDifferent += countDifferent (part, 0, whole, toSample (model, 8.0), length - clipFade); // as the song has it
    }

    CHECK (numDifferent == 0);

    for (const auto& part : parts)
    {
        REQUIRE (part.getNumSamples() >= length);
        juce::AudioBuffer<float> after (1, length + 1000); // the silence after it too, if its file ends sooner
        after.clear();
        after.copyFrom (0, 0, part, 0, 0, std::min (part.getNumSamples(), after.getNumSamples()));
        CHECK (after.getMagnitude (length - 1000, 500) > 0.1f);
        CHECK (getLargestStep (after, length - 200, length + 1000) <= 1.2f * getLargestStep (after, length - 20000, length - 200));
    }

    CHECK (countDifferent (parts[0], length - 1000, parts[1], length - 1000, 1000) == 0);

    for (const auto& loop : loops)
    {
        REQUIRE (loop.getNumSamples() == length);
        juce::AudioBuffer<float> twice (1, 2 * length); // as it repeats

        for (const auto start : { 0, length })
            twice.copyFrom (0, start, loop, 0, 0, length);

        // The engine's own loop fades in over 40 samples what it comes into the middle of: steeper than the tone, and no jump.
        CHECK (getLargestStep (twice, length - 200, length + 200) <= 3.0f * getLargestStep (twice, length - 20000, length - 200));
    }

    CHECK (countDifferent (loops[0], 0, loops[1], 0, length) == 0);
}

TEST_CASE ("A note that starts a rounding before a part's end is the next bar's, in the part as in its loop")
{
    // As far before it as a place that is a sum of others may be: on the very sample where the next bar starts.
    Arrangement s (16.0);
    const auto track = s.song.addTrack ("Next");
    s.song.setInstrument (track, phazite::devices::Synth::typeID);
    const auto clip = s.song.addMidiClip (track, 8.0, 16.0);
    const ExportPart inSong { { at (8.0), at (16.0) } }, asLoop { { at (8.0), at (16.0) }, true };
    s.song.addNote (clip, 40, 9.0, 0.5);
    const auto part = play (s.get(), s.getFile ("Part.wav"), inSong), loop = play (s.get(), s.getFile ("Loop.wav"), asLoop);

    s.song.addNote (clip, 72, std::nextafter (16.0, 0.0), 4.0);
    const auto samePart = play (s.get(), s.getFile ("Same Part.wav"), inSong),
               sameLoop = play (s.get(), s.getFile ("Same Loop.wav"), asLoop);
    REQUIRE (samePart.getNumSamples() == part.getNumSamples());
    CHECK (countDifferent (samePart, 0, part, 0, part.getNumSamples()) == 0);
    REQUIRE (sameLoop.getNumSamples() == loop.getNumSamples());
    CHECK (countDifferent (sameLoop, 0, loop, 0, loop.getNumSamples()) == 0);
}

TEST_CASE ("A part plays a frozen track as it does unfrozen: its echoes ring out past the part's end, and into a loop's start")
{
    Arrangement s;
    const ExportPart inSong { { at (8.0), at (16.0) } }, asLoop { { at (8.0), at (16.0) }, true }, atEnd { { at (40.0), at (48.0) } };
    auto stems = asFloats (inSong);
    stems.stems = true;

    // A program change among the lead's notes, which none of Phazite's own devices takes.
    {
        const phazite::UndoStep step (s.get(), "Program");
        phazite::addControl (s.get(), phazite::getClips (s.get(), s.song.firstTrack)[1], at (9.0), phazite::ControlKind::programChange, 0,
                             1);
    }

    const auto part = play (s.get(), s.getFile ("Part.wav"), inSong), loop = play (s.get(), s.getFile ("Loop.wav"), asLoop);
    REQUIRE (exportAndWait (s.get(), s.getFile ("Stems"), stems).result.wasOk());
    REQUIRE (part.getNumSamples() > toSample (s.get(), 16.0) - toSample (s.get(), 8.0) + (int) exportRate);

    for (const auto track : { s.song.firstTrack, s.beat })
        freeze (s.song, track);

    const auto frozenPart = play (s.get(), s.getFile ("Frozen Part.wav"), inSong),
               frozenLoop = play (s.get(), s.getFile ("Frozen Loop.wav"), asLoop);
    REQUIRE (frozenPart.getNumSamples() == part.getNumSamples());
    CHECK (countDifferent (frozenPart, 0, part, 0, part.getNumSamples()) == 0);
    REQUIRE (frozenLoop.getNumSamples() == loop.getNumSamples());
    CHECK (countDifferent (frozenLoop, 0, loop, 0, loop.getNumSamples()) == 0);

    REQUIRE (exportAndWait (s.get(), s.getFile ("Frozen Stems"), stems).result.wasOk());

    for (const auto* name : { "01 Lead.wav", "02 Beat.wav" })
    {
        const auto stem = readAll (s.getFile ("Stems").getChildFile (name)),
                   frozen = readAll (s.getFile ("Frozen Stems").getChildFile (name));
        REQUIRE (frozen.getNumSamples() == stem.getNumSamples());
        CHECK (countDifferent (frozen, 0, stem, 0, stem.getNumSamples()) == 0);
    }

    // The song plays their files, and so does a part at its end, whose tails are the song's own.
    const auto song = play (s.get(), s.getFile ("Frozen Song.wav")), last = play (s.get(), s.getFile ("Frozen End.wav"), atEnd);
    const auto first = toSample (s.get(), 40.0);
    REQUIRE (last.getNumSamples() == song.getNumSamples() - first);
    CHECK (countDifferent (last, 0, song, first, last.getNumSamples()) == 0);

    for (const auto track : { s.song.firstTrack, s.beat })
        CHECK (phazite::isTrackFrozen (s.get(), track));
}

TEST_CASE ("A part plays a frozen track through its devices though one after those that are frozen lacks its plug-in or its sound")
{
    // Frozen is what comes before the first device that listens to another track: what comes after it plays as it does with
    // the track unfrozen, live, or not at all.
    const ExportPart inSong { { at (0.0), at (8.0) } };

    for (const auto lacksSound : { false, true })
    {
        CAPTURE (lacksSound);
        Arrangement s (16.0);
        const auto lead = s.song.firstTrack;

        {
            const phazite::UndoStep step (s.get(), "Devices");
            const auto compressor = phazite::test::addOwnDevice (s.get(), lead, phazite::devices::Compressor::typeID);
            phazite::setSidechainSource (s.get(), compressor, s.beat);

            if (! lacksSound)
                REQUIRE (phazite::test::addPluginDevice (s.get(), lead, describeMissing (false)).isValid());
        }

        if (lacksSound)
        {
            const auto reverb = s.song.addEffect (lead, phazite::devices::Reverb::typeID);
            const auto room = phazite::test::writeHits (s.getFile ("Room.wav"), 0.5, { 0.0, 0.1 });
            REQUIRE (phazite::setImpulseFile (s.get(), reverb, room));
            const auto sounds = phazite::getDeviceSoundFiles (s.get(), lead);
            REQUIRE (sounds.size() == 1);
            REQUIRE (phazite::findProjectFile (s.get(), sounds[0].path).deleteFile());
        }

        const auto part = play (s.get(), s.getFile ("Part.wav"), inSong);
        phazite::freezeFromFile (s.get(), lead, phazite::test::writeSound (s.getFile ("Tone.wav"), 8.0, 330.0));
        phazite::test::dispatchPendingMessages();
        REQUIRE (phazite::isTrackFrozen (s.get(), lead));

        const auto frozen = play (s.get(), s.getFile ("Frozen Part.wav"), inSong);
        REQUIRE (frozen.getNumSamples() == part.getNumSamples());
        CHECK (countDifferent (frozen, 0, part, 0, part.getNumSamples()) == 0);
        CHECK (phazite::isTrackFrozen (s.get(), lead));
    }
}

TEST_CASE ("A part plays a frozen track's file where not all that is frozen could play: without a plug-in, or a sound")
{
    enum class Lack
    {
        plugin,
        clipsSound,
        samplersSound,
        samplersInstrument
    };

    for (const auto lack : { Lack::plugin, Lack::clipsSound, Lack::samplersSound, Lack::samplersInstrument })
    {
        CAPTURE ((int) lack);
        Arrangement s (0.0);
        const auto track = s.song.addTrack ("Frozen");
        const auto sound = phazite::test::writeSound (s.song.getSoundsFolder().getChildFile ("Sound.wav"), 2.0);

        if (lack == Lack::clipsSound)
        {
            for (const auto beat : { 8.0, 12.0 }) // on past the part's end, which would be the song's end otherwise
                s.song.addAudioClip (track, sound, beat);
        }
        else
        {
            const phazite::UndoStep step (s.get(), "Instrument");
            const auto clip = phazite::test::addMidiClip (s.get(), track, { at (0.0), at (16.0) });
            phazite::test::addMidiNote (s.get(), clip, 60, at (8.0), phazite::test::lasting (4.0));

            if (lack == Lack::plugin)
            {
                REQUIRE (phazite::test::addPluginDevice (s.get(), track, describeMissing (true)).isValid());
            }
            else
            {
                const auto sampler = phazite::test::setOwnInstrument (s.get(), track, phazite::devices::Sampler::typeID);

                REQUIRE ((lack == Lack::samplersSound
                              ? phazite::setSampleFile (s.get(), sampler, sound)
                              : phazite::setSamplerInstrument (s.get(), sampler, sound.getSiblingFile ("Not There.sfz"))));
            }
        }

        REQUIRE (phazite::test::dispatchMessagesUntil ([&s] { return phazite::getInstrumentsLoading (s.get()).isEmpty(); }));

        // What it froze, by a file of its own: a tone all along, over both of the part's ends.
        phazite::freezeFromFile (s.get(), track, phazite::test::writeSound (s.getFile ("Tone.wav"), 10.0, 330.0));
        phazite::test::dispatchPendingMessages();
        REQUIRE (phazite::isTrackFrozen (s.get(), track));

        // Its sound gone since, the project's own copy of it.
        for (const auto& clip : phazite::getClipValues (s.get(), track))
            if (clip.isAudio())
                REQUIRE (phazite::getClipFile (s.get(), clip).deleteFile());

        for (const auto& each : phazite::getDeviceSoundFiles (s.get(), track))
            REQUIRE (phazite::findProjectFile (s.get(), each.path).deleteFile());

        const auto song = play (s.get(), s.getFile ("Song.wav")),
                   part = play (s.get(), s.getFile ("Part.wav"), ExportPart { { at (4.0), at (12.0) } });
        const auto first = toSample (s.get(), 4.0), length = toSample (s.get(), 12.0) - first;
        REQUIRE (phazite::getSongEnd (s.get()).inBeats() > 12.0);
        CHECK (song.getMagnitude (first, 1000) > 0.1f);
        CHECK (countDifferent (part, 0, song, first, length - clipFade) == 0);
        CHECK (getLargestStep (part, length - 200, std::min (length + 1000, part.getNumSamples()))
               <= 1.2f * getLargestStep (part, length - 20000, length - 200));
        CHECK (phazite::isTrackFrozen (s.get(), track));
    }
}

TEST_CASE ("A part plays a frozen track's file where one of its plug-ins crashes as it plays again")
{
    // Two such tracks, whose plug-ins, each in a helper of its own, crash one after the other: the first at once, as a control set
    // by hand has it, the second where automation does, in the part.
    const phazite::test::SandboxedPlugins sandboxed;
    Arrangement s (16.0);
    std::vector<phazite::DeviceID> crashes;

    for (const auto* crash : { "PhaziteTestCrash", "PhaziteTestCrashToo" })
    {
        const auto track = s.song.addTrack (crash);
        s.song.addAudioClip (track, s.hits, 0.0);
        crashes.push_back (s.song.addEffect (track, crash));
    }

    s.song.addAutomation ({ crashes[1], "20" }, { { at (0.0), 0.0f, 1.0f }, { at (6.0), 1.0f } });
    s.song.waitForPlugins();

    for (const auto crash : crashes)
    {
        const auto track = phazite::getDeviceChannel (s.get(), crash);
        phazite::freezeFromFile (s.get(), track, phazite::test::writeSound (s.getFile ("Tone.wav"), 10.0, 330.0 + (double) crash.getRaw()));
        phazite::test::dispatchPendingMessages();
        REQUIRE (phazite::isTrackFrozen (s.get(), track));
    }

    auto& first = getInstance (s.get(), crashes[0]);
    first.setParameterValue (first.findParameter ("20"), 1.0f);
    const auto song = play (s.get(), s.getFile ("Song.wav")); // their files
    REQUIRE_FALSE (first.hasCrashed());

    const auto part = play (s.get(), s.getFile ("Part.wav"), ExportPart { { at (4.0), at (12.0) } });
    const auto from = toSample (s.get(), 4.0), length = toSample (s.get(), 12.0) - from;
    CHECK (countDifferent (part, 0, song, from, length - clipFade) == 0);

    for (const auto crash : crashes)
    {
        CHECK (getInstance (s.get(), crash).hasCrashed());
        CHECK (phazite::isTrackFrozen (s.get(), phazite::getDeviceChannel (s.get(), crash)));
    }
}

TEST_CASE ("A part fails where a frozen track's plug-in crashes as it plays again and the track's file is gone, and names the plug-in")
{
    const phazite::test::SandboxedPlugins sandboxed;
    Arrangement s (16.0);
    const auto track = s.song.addTrack ("Crashes");
    s.song.addAudioClip (track, s.hits, 0.0);
    const auto crash = s.song.addEffect (track, "PhaziteTestCrash");
    s.song.waitForPlugins();
    phazite::freezeFromFile (s.get(), track, phazite::test::writeSound (s.getFile ("Tone.wav"), 10.0));
    phazite::test::dispatchPendingMessages();
    auto& instance = getInstance (s.get(), crash);
    instance.setParameterValue (instance.findParameter ("20"), 1.0f);

    if (! phazite::getFrozenFile (s.get(), track).deleteFile())
        return; // on Windows, which keeps a file that the song has open

    REQUIRE (phazite::isTrackFrozen (s.get(), track));
    const auto report = exportAndWait (s.get(), s.getFile ("Part.wav"), asFloats (ExportPart { { at (4.0), at (12.0) } }));
    CHECK (report.result.failed());
    CHECK (report.result.getErrorMessage().contains ("Test Crash"));
    CHECK (instance.hasCrashed());
}

TEST_CASE ("What a frozen track's plug-in does on a part's last note stays out of the song, though its helper tells of it later")
{
    // The plug-in's track alone, with nothing that rings on: an export is over a moment after the part ends, while a helper tells
    // what changed in its plug-ins thirty times a second. Several times each, as the one comes before the other now and then.
    struct Does
    {
        const char* what;
        const char* plugin;
        int note;
        double beat;
        const char* control = nullptr; // the one it has, at 0.25 as it was frozen
        bool isMoved = false;          // by automation, all along
        bool isBusy = false;           // Phazite's message thread, as its helper's is then
    };

    const Does all[] {
        { "turns a control of its own", "PhaziteTestSynth", 127, 7.98, "10" },
        { "turns one, and its helper is busy then", "PhaziteTestSynth", 125, 7.98, "10" },
        { "turns one, and its helper and Phazite are busy then", "PhaziteTestSynth", 125, 7.98, "10", false, true },
        { "turned it long before the end", "PhaziteTestSynth", 127, 2.0, "10" },
        { "turns one that automation moves", "PhaziteTestSynth", 127, 7.98, "10", true },
        { "says that its settings changed", "PhaziteTestSynth", 126, 7.98, "10" },
        { "turns one, and as it has it back says that its settings changed", "PhaziteTestTelling", 127, 7.98, "90" },
        { "says so as it has back one that automation moved", "PhaziteTestTelling", 60, 1.0, "90", true },
        { "picks another program, as a sampler's key switch does", "PhaziteTestMidiLog", 127, 7.98 },
    };
    const phazite::test::SandboxedPlugins sandboxed;

    for (const auto& does : all)
    {
        const juce::String what (does.what);
        CAPTURE (what);
        TestSong song;
        const phazite::test::TemporaryFolder folder;
        auto& model = *phazite::findSong (song.context);
        song.setTempo (120.0);
        const auto track = song.firstTrack;
        const auto device = song.setInstrument (track, does.plugin);
        song.addNote (song.addMidiClip (track, 0.0, 16.0), does.note, does.beat, 0.01);

        if (does.isMoved)
            song.addAutomation ({ device, does.control }, { { at (0.0), 0.9f }, { at (12.0), 0.5f } });

        song.waitForPlugins(); // and for its player to hear of the automation: the freeze stores what a moved control is set to by hand
        auto& instance = getInstance (model, device);
        const auto program = instance.getProgram();
        phazite::freezeFromFile (model, track, phazite::test::writeSound (folder.folder.getChildFile ("Rendered.wav"), 8.0));

        const auto isAsFrozen = [&]
        {
            CHECK (phazite::isTrackFrozen (model, track));
            CHECK (instance.getProgram() == program);
            CHECK (phazite::getPluginProgram (model, device).value_or (program) == program);

            if (does.control != nullptr)
            {
                CHECK (readControl (model, device, 0) == doctest::Approx (0.25f));
                CHECK (readStoredControl (model, device, 0) == doctest::Approx (0.25f));

                // Beside the plug-in's settings a save stores what a control that automation moves is set to by hand; of no other.
                const auto setByHand = phazite::findPluginValue (model, device, does.control);
                CHECK (setByHand.has_value() == does.isMoved);
                CHECK (setByHand.value_or (0.25f) == doctest::Approx (0.25f));
            }
        };

        // Exported before the song has ever had the plug-in's settings (it is asked for them as it has loaded, and has given them by
        // now only on a machine that is slow), and saved right after, while the plug-in is on its way back: the save has them, as they
        // were.
        play (model, folder.folder.getChildFile ("Part.wav"), ExportPart { { at (0.0), at (8.0) } });
        song.saveWithPluginStates();
        REQUIRE_FALSE (phazite::getPluginStateBytes (model, device).get().isEmpty());
        waitUntilGivenBack (song);
        REQUIRE_FALSE (song.getProject().hasUnsavedChanges());
        isAsFrozen();

        for (int i = 0; i < 6; ++i)
        {
            const auto changes = instance.countStateChanges();
            play (model, folder.folder.getChildFile ("Part.wav"), ExportPart { { at (0.0), at (8.0) } });
            waitUntilGivenBack (song, does.isBusy);
            CHECK (instance.countStateChanges() > changes); // it did it, and told it
            CHECK_FALSE (song.getProject().hasUnsavedChanges());
            isAsFrozen();
        }

        // Saved right after an export, before it has all been told.
        play (model, folder.folder.getChildFile ("Part.wav"), ExportPart { { at (0.0), at (8.0) } });
        song.saveWithPluginStates();
        waitUntilGivenBack (song);
        CHECK_FALSE (song.getProject().hasUnsavedChanges());
        isAsFrozen();
    }
}

TEST_CASE ("A part's export canceled while a frozen track's plug-in still plays leaves the plug-in as the song has it")
{
    // Its note keeps the export's block until the export has gone, and turns its Level then; automation of the Level, where
    // there is any, goes on in what is left of that block.
    const phazite::test::SandboxedPlugins sandboxed;
    const auto gate = phazite::test::TestPlugins::getBlockGate();
    const juce::ScopeGuard opened { [&gate] { gate.deleteFile(); } };
    const auto keepsBlock = [] { return phazite::test::TestPlugins::getHangKeeping().existsAsFile(); };
    phazite::test::TestPlugins::getHangKeeping().deleteFile();

    for (const auto isMoved : { false, true })
    {
        CAPTURE (isMoved);
        TestSong song;
        const phazite::test::TemporaryFolder folder;
        auto& model = *phazite::findSong (song.context);
        song.setTempo (120.0);
        const auto track = song.firstTrack;
        const auto synth = song.setInstrument (track, "PhaziteTestSynth");
        song.addNote (song.addMidiClip (track, 0.0, 16.0), 124, 1.0, 0.01);

        if (isMoved)
            song.addAutomation ({ synth, "10" }, { { at (0.0), 0.9f }, { at (12.0), 0.5f } });

        song.waitForPlugins();
        phazite::freezeFromFile (model, track, phazite::test::writeSound (folder.folder.getChildFile ("Rendered.wav"), 8.0));
        song.saveWithPluginStates();
        phazite::test::dispatchPendingMessages();
        REQUIRE (phazite::isTrackFrozen (model, track));
        REQUIRE_FALSE (song.getProject().hasUnsavedChanges());
        auto& instance = getInstance (model, synth);

        for (int i = 0; i < 3; ++i)
        {
            const auto changes = instance.countStateChanges();
            REQUIRE (gate.create());
            exportAndCancel (model, folder.folder.getChildFile ("Part.wav"), asFloats (ExportPart { { at (0.0), at (8.0) } }), keepsBlock);
            gate.deleteFile();
            waitUntilGivenBack (song);
            REQUIRE_FALSE (instance.hasCrashed());
            CHECK (instance.countStateChanges() > changes); // it did it, and told it
            CHECK_FALSE (song.getProject().hasUnsavedChanges());
            CHECK (phazite::isTrackFrozen (model, track));
            CHECK (readControl (model, synth, 0) == doctest::Approx (0.25f));
            CHECK (readStoredControl (model, synth, 0) == doctest::Approx (0.25f));
        }
    }
}

TEST_CASE ("An export canceled while its first block waits for a plug-in to be told that it plays offline gets the block back")
{
    // The helper is busy with settings until the export has gone, and can tell the plug-in only then.
    const phazite::test::SandboxedPlugins sandboxed;
    const auto gate = phazite::test::TestPlugins::getStateGate();
    const juce::ScopeGuard opened { [&gate] { gate.deleteFile(); } };
    juce::MemoryOutputStream settings;

    for (const auto value : { 0.25f, 1.0f }) // its Level, and that it waits at the gate as it takes them
        settings.writeFloat (value);

    for (const auto isFrozen : { false, true })
    {
        CAPTURE (isFrozen);
        const ExportPart part { { at (0.0), at (8.0) } };
        TestSong song;
        const phazite::test::TemporaryFolder folder;
        auto& model = *phazite::findSong (song.context);
        song.setTempo (120.0);
        const auto track = song.firstTrack;
        const auto synth = song.setInstrument (track, "PhaziteTestSynth");
        song.addNote (song.addMidiClip (track, 0.0, 16.0), 69, 0.0, 4.0);
        song.waitForPlugins();

        if (isFrozen)
        {
            phazite::freezeFromFile (model, track, phazite::test::writeSound (folder.folder.getChildFile ("Rendered.wav"), 8.0));
            phazite::test::dispatchPendingMessages();
            REQUIRE (phazite::isTrackFrozen (model, track));
        }

        // At the plug-in's own rate: for another its channel would be made anew first, behind the settings, and no block be handed
        // over before that.
        auto& instance = getInstance (model, synth);
        auto atItsRate = asFloats (part);
        atItsRate.sampleRate = instance.getRemote().getSampleRate();

        for (int i = 0; i < 3; ++i)
        {
            const auto blocks = instance.countHandOvers();
            REQUIRE (gate.create());
            const auto taken = instance.getRemote().askToSetState (settings.getMemoryBlock());
            exportAndCancel (model, folder.folder.getChildFile ("Part.wav"), atItsRate, [&] { return instance.countHandOvers() > blocks; });
            CHECK_FALSE (taken->isDone());
            gate.deleteFile();
            REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return ! instance.isComingBack() && ! instance.isPreparing(); }));
            waitUntilGivenBack (song);
            REQUIRE_FALSE (instance.hasCrashed());
            REQUIRE (instance.tryHold());
            const auto isBusy = instance.getRemote().getChannel().isBusy();
            instance.let();
            REQUIRE_FALSE (isBusy);
        }

        CHECK (play (model, folder.folder.getChildFile ("Part.wav"), part).getMagnitude (0, 24000) == heardAt (0.25));
    }
}

TEST_CASE ("An export begun right after another plays once each plug-in is back from that one")
{
    // At the end of the first one the synth turns its Level up and holds its helper's message thread for a while, which then has
    // the synth play live again. So the second one begins after that, and has a frozen track's sound as the first one had it; on
    // any other track what the synth turned is the song's.
    const phazite::test::SandboxedPlugins sandboxed;
    const ExportPart part { { at (0.0), at (8.0) } };

    for (const auto isFrozen : { true, false })
    {
        CAPTURE (isFrozen);
        TestSong song;
        const phazite::test::TemporaryFolder folder;
        auto& model = *phazite::findSong (song.context);
        song.setTempo (120.0);
        const auto track = song.firstTrack;
        song.setInstrument (track, "PhaziteTestSynth");
        const auto clip = song.addMidiClip (track, 0.0, 16.0);
        song.addNote (clip, 69, 0.0, 4.0);
        song.addNote (clip, 125, 7.98, 0.01);
        song.waitForPlugins();

        if (isFrozen)
        {
            phazite::freezeFromFile (model, track, phazite::test::writeSound (folder.folder.getChildFile ("Rendered.wav"), 8.0));
            phazite::test::dispatchPendingMessages();
            REQUIRE (phazite::isTrackFrozen (model, track));
        }

        const auto first = play (model, folder.folder.getChildFile ("First.wav"), part);

        // One canceled before it has begun, then the second one, and one more once the synth has come back from that.
        phazite::startExport (model, folder.folder.getChildFile ("Second.wav"), asFloats (part), [] (const ExportReport&) {}).reset();
        const auto second = play (model, folder.folder.getChildFile ("Second.wav"), part);
        waitUntilGivenBack (song);
        const auto third = play (model, folder.folder.getChildFile ("Third.wav"), part);
        CHECK (first.getMagnitude (0, 24000) == heardAt (0.25));
        CHECK (third.getMagnitude (0, 24000) == heardAt (isFrozen ? 0.25 : 0.75));
        REQUIRE (second.getNumSamples() == third.getNumSamples());
        CHECK (countDifferent (second, 0, third, 0, third.getNumSamples()) == 0);
    }
}

TEST_CASE ("A part plays a frozen track through its plug-ins again, and leaves each as it was frozen")
{
    const phazite::test::SandboxedPlugins sandboxed;
    const ExportPart inSong { { at (0.0), at (8.0) } };
    const auto save = [] (Arrangement& s)
    {
        s.song.saveWithPluginStates();
        phazite::test::dispatchPendingMessages();
    };

    // A synth's echoes through a plug-in whose control automation moves, and one that is in another state after each block.
    {
        Arrangement s (16.0);
        phazite::test::addTestDevice (s.get(), phazite::TrackID(), phazite::test::TestHook::typeID);
        const auto lead = s.song.firstTrack;
        const auto effect = s.song.addEffect (lead, "PhaziteTestEffect");
        s.song.setParameter (effect, "1", 0.5f);
        s.song.addAutomation ({ effect, "1" }, { { at (0.0), 0.9f }, { at (12.0), 0.2f } });
        s.song.addEffect (lead, "PhaziteTestPlayhead");
        const auto part = play (s.get(), s.getFile ("Part.wav"), inSong);
        freeze (s.song, lead);
        save (s);
        REQUIRE (phazite::isTrackFrozen (s.get(), lead));

        const auto frozen = play (s.get(), s.getFile ("Frozen Part.wav"), inSong);
        REQUIRE (frozen.getNumSamples() == part.getNumSamples());
        CHECK (countDifferent (frozen, 0, part, 0, part.getNumSamples()) == 0);

        // The plug-in has the value set by hand again, and not the one that the automation left it at where the part ends.
        waitUntilGivenBack (s.song);
        CHECK (readControl (s.get(), effect, 0) == doctest::Approx (0.5f));
        CHECK_FALSE (s.song.getProject().hasUnsavedChanges());
        save (s);
        CHECK (phazite::isTrackFrozen (s.get(), lead));
        CHECK (phazite::findPluginValue (s.get(), effect, "1").value_or (0.0f) == doctest::Approx (0.5f));

        // One that says in the middle of it that its settings changed, as some do as they play, gives the song nothing to save.
        auto& instance = getInstance (s.get(), effect);
        const auto gain = readControl (s.get(), effect, 0), tone = readControl (s.get(), effect, 1);
        auto blocks = 0;
        exportMeanwhile (
            s.get(), s.getFile ("Told.wav"), inSong, [&blocks] { return ++blocks > 20; },
            [&]
            {
                const auto changes = instance.countStateChanges();
                juce::MemoryOutputStream told;

                // Its controls as they are, set as its own window sets them, and then that its settings changed.
                for (const auto value : { gain, tone, 1.0f, 2.0f })
                    told.writeFloat (value);

                REQUIRE (instance.getRemote().setState (told.getMemoryBlock(), phazite::test::hangTimeout));
                REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return instance.countStateChanges() > changes; }));

                // Nor is it asked for its settings while the export has it, which would hold the export up for nothing.
                waitUntilGivenBack (s.song);
                CHECK (instance.isStateOlder());
            });
        waitUntilGivenBack (s.song);
        CHECK_FALSE (s.song.getProject().hasUnsavedChanges());
        CHECK (phazite::isTrackFrozen (s.get(), lead));

        // Unfrozen, it is the song's as it was before: what it is set to is saved with it, and what its own window turns is a
        // change to save.
        phazite::unfreeze (s.get(), lead);
        s.song.setParameter (effect, "0", 0.75f);
        save (s);
        CHECK (readStoredControl (s.get(), effect, 0) == doctest::Approx (0.5f));
        CHECK (readStoredControl (s.get(), effect, 1) == doctest::Approx (0.75f));
        REQUIRE_FALSE (s.song.getProject().hasUnsavedChanges());

        {
            juce::MemoryOutputStream turned;

            for (const auto value : { 0.25f, 0.75f, 1.0f }) // its Gain, its Tone, and as its own window sets them
                turned.writeFloat (value);

            REQUIRE (instance.getRemote().setState (turned.getMemoryBlock(), phazite::test::hangTimeout));
            CHECK (phazite::test::dispatchMessagesUntil ([&] { return s.song.getProject().hasUnsavedChanges(); }));
        }
    }

    // One that turns a control of its own as a note of its clip has it do: the song keeps the value set by hand, as it was
    // frozen with it, which the plug-in has again after, and has nothing new to save.
    {
        Arrangement s (0.0);
        phazite::test::addTestDevice (s.get(), phazite::TrackID(), phazite::test::TestHook::typeID);
        const auto track = s.song.addTrack ("Turns Itself");
        const auto synth = s.song.setInstrument (track, "PhaziteTestSynth");
        s.song.setParameter (synth, "10", 0.5f);
        s.song.addNote (s.song.addMidiClip (track, 0.0, 16.0), 127, 1.0, 1.0);
        s.song.waitForPlugins();
        phazite::freezeFromFile (s.get(), track, phazite::test::writeSound (s.getFile ("Rendered.wav"), 8.0));
        save (s);
        REQUIRE (phazite::isTrackFrozen (s.get(), track));
        REQUIRE_FALSE (s.song.getProject().hasUnsavedChanges());

        const auto isAsFrozen = [&]
        {
            waitUntilGivenBack (s.song);
            CHECK (phazite::isTrackFrozen (s.get(), track));
            CHECK (phazite::findPluginValue (s.get(), synth, "10").value_or (0.0f) == doctest::Approx (0.5f));
            CHECK (readControl (s.get(), synth, 0) == doctest::Approx (0.5f));
            CHECK (readStoredControl (s.get(), synth, 0) == doctest::Approx (0.5f));
        };

        play (s.get(), s.getFile ("Part.wav"), inSong);
        isAsFrozen();
        CHECK_FALSE (s.song.getProject().hasUnsavedChanges());
        save (s);
        isAsFrozen();

        // So it does where the song is saved in the middle of the export, once the plug-in has turned it.
        auto& instance = getInstance (s.get(), synth);
        const auto level = instance.findParameter ("10");
        REQUIRE (level >= 0);
        exportMeanwhile (
            s.get(), s.getFile ("Saved.wav"), inSong, [&] { return readControl (s.get(), synth, 0) > 0.7f; },
            [&]
            {
                s.get().storeDeviceStates();
                phazite::test::dispatchPendingMessages();
            });
        isAsFrozen();

        // And where it is saved right before it, and the plug-in's answer, which comes in the middle, has what the part turns (here it
        // is turned at once).
        instance.setParameterValue (level, 0.5f); // a change, so that it is asked
        instance.getRemote().setParameter (level, 0.75f);
        s.get().storeDeviceStates();
        REQUIRE (instance.isAskingState());
        exportMeanwhile (
            s.get(), s.getFile ("Asked.wav"), inSong, [&] { return ! instance.isAskingState(); },
            [] { phazite::test::dispatchPendingMessages(); });
        isAsFrozen();
    }

    // One that a note of its clip puts on another program, as a sampler's key switch does: a store in the middle of the export
    // doesn't take that one.
    {
        Arrangement s (0.0);
        phazite::test::addTestDevice (s.get(), phazite::TrackID(), phazite::test::TestHook::typeID);
        const auto track = s.song.addTrack ("Switches");
        const auto instrument = s.song.setInstrument (track, "PhaziteTestMidiLog");
        s.song.addNote (s.song.addMidiClip (track, 0.0, 16.0), 127, 1.0, 1.0);
        s.song.waitForPlugins();
        phazite::freezeFromFile (s.get(), track, phazite::test::writeSound (s.getFile ("Rendered.wav"), 8.0));
        save (s);
        REQUIRE (phazite::isTrackFrozen (s.get(), track));
        REQUIRE (phazite::getPluginProgram (s.get(), instrument) == 0);
        exportMeanwhile (
            s.get(), s.getFile ("Saved.wav"), inSong, [&] { return getInstance (s.get(), instrument).getProgram() == 1; },
            [&]
            {
                s.get().storeDeviceStates();
                phazite::test::dispatchPendingMessages();
                CHECK (phazite::getPluginProgram (s.get(), instrument) == 0);
            });
        waitUntilGivenBack (s.song);
        save (s);
        CHECK (phazite::isTrackFrozen (s.get(), track));
        CHECK (phazite::getPluginProgram (s.get(), instrument) == 0);
    }

    // One whose clips change its program: played again, it would be on the one of the part's end, which the next save would
    // keep with it, and no longer what was frozen.
    Arrangement s (0.0);
    const auto track = s.song.addTrack ("Programs");
    const auto instrument = s.song.setInstrument (track, "PhaziteTestMidiLog");
    const auto clip = s.song.addMidiClip (track, 0.0, 16.0);

    {
        const phazite::UndoStep step (s.get(), "Programs");
        phazite::addControl (s.get(), clip, at (1.0), phazite::ControlKind::programChange, 0, 1);
        phazite::addControl (s.get(), clip, at (12.0), phazite::ControlKind::programChange, 0, 0);
    }

    s.song.addNote (clip, 60, 0.0, 1.0);
    freeze (s.song, track);
    save (s);
    REQUIRE (phazite::isTrackFrozen (s.get(), track));
    const auto program = phazite::getPluginProgram (s.get(), instrument);
    REQUIRE (program.has_value());

    play (s.get(), s.getFile ("Part.wav"), inSong);
    save (s);
    CHECK (phazite::isTrackFrozen (s.get(), track));
    CHECK (phazite::getPluginProgram (s.get(), instrument) == program);
}

TEST_CASE ("Automation that moves over a part's end stays as it is there, and plays as the song's up to the last of its steps")
{
    Arrangement s;
    s.song.addAutomation (s.song.getVolumeParameter (s.song.firstTrack), { { at (16.0), 0.9f }, { at (40.0), 0.2f } });
    s.song.addAutomation (s.song.getPanParameter (s.beat), { { at (20.0), -1.0f }, { at (32.0), 0.0f }, { at (32.0), 1.0f } });
    const auto whole = s.getFile ("Song.wav"), file = s.getFile ("Part.wav");
    REQUIRE (exportAndWait (s.get(), whole, asFloats()).result.wasOk());
    REQUIRE (exportAndWait (s.get(), file, asFloats (ExportPart { { at (16.0), at (32.0) } })).result.wasOk());
    const auto song = readAll (whole), part = readAll (file);
    const auto first = toSample (s.get(), 16.0), length = toSample (s.get(), 32.0) - first;
    constexpr int step = 32; // engine/automation/Curve.h: controlPointSpacing
    CHECK (countDifferent (part, 0, song, first, length - step) == 0);
    CHECK (getDifference (song, first, part, 0, length) < -100.0);
}

TEST_CASE ("A part exported as a loop is exactly as long as it is, and sounds as the same bars do once they have gone round")
{
    // Bars 3 and 4 as a loop, beside a song that plays them six times in a row: its last time round is what the loop is, what
    // rang on past the end before it heard from its start on.
    Arrangement s, again (0.0);
    s.song.addEffect ({}, phazite::devices::Limiter::typeID); // on the master: its sound comes late, and is lined up again
    again.song.addEffect ({}, phazite::devices::Limiter::typeID);
    const auto file = s.getFile ("Loop.wav");
    const auto report = exportAndWait (s.get(), file, asFloats (ExportPart { { at (8.0), at (16.0) }, true }));
    REQUIRE (report.result.wasOk());
    const auto loop = readAll (file);
    const auto length = toSample (s.get(), 16.0) - toSample (s.get(), 8.0);
    CHECK (loop.getNumSamples() == length);
    CHECK (report.seconds == doctest::Approx (4.0));

    constexpr int rounds = 6;

    for (int i = 0; i < rounds; ++i)
    {
        const auto start = i * 8.0;
        const auto clip = again.song.addMidiClip (again.song.firstTrack, start, 8.0);
        again.song.addNote (clip, 49, start, 1.5); // as the second two bars of the other (addBars())
        again.song.addNote (clip, 56, start + 2.0, 0.5, 80);
        again.song.addNote (clip, 61, start + 5.0, 2.75);
        again.song.addAudioClip (again.beat, again.hits, start + 0.5);
    }

    const auto repeated = again.getFile ("Song.wav");
    REQUIRE (exportAndWait (again.get(), repeated, asFloats()).result.wasOk());
    const auto song = readAll (repeated);
    CHECK (getDifference (song, (rounds - 1) * length, loop, 0, length) < -60.0);

    // Its first time round, which nothing rings on into, is something else.
    CHECK (getDifference (song, 0, loop, 0, length) > -40.0);
}

TEST_CASE ("A short loop has in it all that rings on from the many times round before it")
{
    // A beat with a note whose echoes take twenty to die away, and the same beat played thirty times in a row.
    constexpr int rounds = 30;
    Arrangement s (0.0), again (0.0);

    for (auto* each : { &s, &again })
    {
        each->song.setParameter (each->echoes, "feedback", 0.7f);
        each->song.setParameter (each->echoes, "mix", 0.5f);
    }

    s.song.addNote (s.song.addMidiClip (s.song.firstTrack, 0.0, 4.0), 60, 0.0, 0.5);

    for (int i = 0; i < rounds; ++i)
        again.song.addNote (again.song.addMidiClip (again.song.firstTrack, i, 1.0), 60, i, 0.5);

    const auto file = s.getFile ("Loop.wav"), repeated = again.getFile ("Song.wav");
    REQUIRE (exportAndWait (s.get(), file, asFloats (ExportPart { { at (0.0), at (1.0) }, true })).result.wasOk());
    REQUIRE (exportAndWait (again.get(), repeated, asFloats()).result.wasOk());
    const auto loop = readAll (file), song = readAll (repeated);
    const auto length = toSample (s.get(), 1.0);
    REQUIRE (loop.getNumSamples() == length);
    CHECK (getDifference (song, (rounds - 1) * length, loop, 0, length) < -60.0);
    CHECK (getDifference (song, length, loop, 0, length) > -30.0); // its second time round has not nearly all of it yet
}

TEST_CASE ("A loop's length is what its bars are, however short it is or wherever its ends fall, and past the song's end too")
{
    Arrangement s (16.0);
    s.song.setTempo (127.3);

    for (const auto& range : { phazite::BeatRange { at (2.0), at (2.25) }, phazite::BeatRange { at (3.3), at (9.71) },
                               phazite::BeatRange { at (12.0), at (28.0) } })
    {
        const auto start = range.getStart().inBeats(), end = range.getEnd().inBeats();
        CAPTURE (start);
        CAPTURE (end);
        const auto file = s.getFile ("Loop.wav");
        auto settings = asFloats (ExportPart { range, true });
        settings.sampleRate = 44100.0;
        REQUIRE (exportAndWait (s.get(), file, settings).result.wasOk());
        const auto loop = readAll (file);
        CHECK (loop.getNumSamples() == toSample (s.get(), end, 44100.0) - toSample (s.get(), start, 44100.0));
        CHECK (loop.getMagnitude (0, loop.getNumSamples()) > 0.01f);
    }
}

TEST_CASE ("A part's loudness, its true peak and its length are its own, and it is normalized by them")
{
    // A quiet first half and a loud second one.
    Arrangement s (32.0);
    s.song.addAutomation (s.song.getVolumeParameter (s.song.firstTrack), { { at (0.0), 0.3f }, { at (16.0), 0.3f }, { at (16.0), 0.8f } });
    s.song.setVolume (s.beat, -40.0f);
    const auto quiet = ExportPart { { at (0.0), at (16.0) } }, loud = ExportPart { { at (16.0), at (32.0) } };
    const auto quietReport = exportAndWait (s.get(), s.getFile ("Quiet.wav"), asFloats (quiet));
    const auto loudReport = exportAndWait (s.get(), s.getFile ("Loud.wav"), asFloats (loud));
    REQUIRE (quietReport.result.wasOk());
    REQUIRE (loudReport.result.wasOk());
    CHECK (loudReport.integratedLufs > quietReport.integratedLufs + 6.0);
    CHECK (loudReport.truePeakDb > quietReport.truePeakDb + 6.0);

    for (const auto& part : { quiet, loud })
    {
        auto settings = asFloats (part);
        settings.loudnessTarget = -23.0;
        const auto report = exportAndWait (s.get(), s.getFile ("Normalized.wav"), settings);
        REQUIRE (report.result.wasOk());
        CHECK (report.integratedLufs == doctest::Approx (-23.0).epsilon (0.005));
    }
}

TEST_CASE ("A part is measured from its first sample on, however loud the moment before it is")
{
    // A tone turned down by far shortly before the part, whose loud end is in the same stretch of the render as its start.
    Arrangement s (0.0);
    s.song.addAudioClip (s.beat, phazite::test::writeSound (s.song.getSoundsFolder().getChildFile ("Tone.wav"), 12.0, 220.0, 0.5), 0.0);
    s.song.addAutomation (s.song.getVolumeParameter (s.beat), { { at (0.0), 0.8f }, { at (4.9), 0.8f }, { at (4.9), 0.2f } });
    auto settings = asFloats (ExportPart { { at (5.0), at (13.0) } });
    const auto asItIs = exportAndWait (s.get(), s.getFile ("Part.wav"), settings);
    REQUIRE (asItIs.result.wasOk());
    REQUIRE (asItIs.integratedLufs < -30.0);
    settings.loudnessTarget = -16.0;
    const auto normalized = exportAndWait (s.get(), s.getFile ("Normalized.wav"), settings);
    REQUIRE (normalized.result.wasOk());
    CHECK (normalized.integratedLufs == doctest::Approx (-16.0).epsilon (0.005));
}

TEST_CASE ("A part exports to an MP3 that plays it, each sample in its place")
{
    Arrangement s (32.0);

    for (const auto loops : { false, true })
    {
        CAPTURE (loops);
        const ExportPart part { { at (8.0), at (16.0) }, loops };
        auto settings = asFloats (part);
        const auto wav = s.getFile ("Part.wav"), mp3 = s.getFile ("Part.mp3");
        REQUIRE (exportAndWait (s.get(), wav, settings).result.wasOk());
        settings.format = ExportSettings::Format::mp3;
        settings.bitRate = 320;
        REQUIRE (exportAndWait (s.get(), mp3, settings).result.wasOk());
        const auto asItPlays = readAll (wav), coded = readAll (mp3);
        REQUIRE (coded.getNumSamples() == asItPlays.getNumSamples());
        CHECK (getDifference (asItPlays, 0, coded, 0, coded.getNumSamples()) < -30.0);
    }
}

TEST_CASE ("A part's stems are the channels heard in it, each the song's own stem there")
{
    // The lead and the beat play from bar 9 on; a pad only in the song's first bar, whose sound is over by then; a riser right
    // before; a bass after it.
    Arrangement s (0.0);

    for (const auto start : { 32.0, 40.0 })
        s.addBars (start);

    const auto addPlaying = [&s] (const juce::String& name, double start, double length)
    {
        const auto track = s.song.addTrack (name);
        s.song.setInstrument (track, phazite::devices::Synth::typeID);
        s.song.addNote (s.song.addMidiClip (track, start, length), 52, start, length);
    };

    addPlaying ("Pad", 0.0, 4.0);
    addPlaying ("Riser", 28.0, 4.0);
    addPlaying ("Bass", 40.0, 8.0);
    const auto getNames = [&s] (const std::optional<ExportPart>& part)
    {
        juce::StringArray names;

        for (const auto channel : phazite::getStemChannels (s.get(), part))
            names.add (phazite::getTrackName (s.get(), channel));

        return names;
    };

    const ExportPart inSong { { at (32.0), at (40.0) } }, asLoop { { at (32.0), at (40.0) }, true };
    CHECK (getNames (std::nullopt) == juce::StringArray { "Lead", "Beat", "Pad", "Riser", "Bass" });
    CHECK (getNames (inSong) == juce::StringArray { "Lead", "Beat", "Riser" }); // the riser rings on into it
    CHECK (getNames (asLoop) == juce::StringArray { "Lead", "Beat" });

    auto settings = asFloats();
    settings.stems = true;
    const auto all = s.getFile ("Song Stems"), some = s.getFile ("Part Stems");
    REQUIRE (exportAndWait (s.get(), all, settings).result.wasOk());
    settings.part = inSong;
    const auto report = exportAndWait (s.get(), some, settings);
    REQUIRE (report.result.wasOk());
    CHECK (some.getNumberOfChildFiles (juce::File::findFilesAndDirectories) == 3);
    const auto first = toSample (s.get(), 32.0), length = toSample (s.get(), 40.0) - first;

    for (const auto& [name, inPart, inAll] :
         { std::tuple { "Lead", "01 Lead.wav", "01 Lead.wav" }, std::tuple { "Beat", "02 Beat.wav", "02 Beat.wav" },
           std::tuple { "Riser", "03 Riser.wav", "04 Riser.wav" } })
    {
        const std::string stem = name;
        CAPTURE (stem);
        REQUIRE (some.getChildFile (inPart).existsAsFile());
        REQUIRE (all.getChildFile (inAll).existsAsFile());
        const auto part = readAll (some.getChildFile (inPart)), song = readAll (all.getChildFile (inAll));
        CHECK (countDifferent (part, 0, song, first, length) == 0); // from the part's start, so they line up
    }

    // As a loop, each as long as it.
    settings.part = asLoop;
    const auto loops = s.getFile ("Loop Stems");
    REQUIRE (exportAndWait (s.get(), loops, settings).result.wasOk());
    CHECK (loops.getNumberOfChildFiles (juce::File::findFilesAndDirectories) == 2);
    CHECK (readAll (loops.getChildFile ("01 Lead.wav")).getNumSamples() == length);
    CHECK (readAll (loops.getChildFile ("02 Beat.wav")).getNumSamples() == length);
}

TEST_CASE ("A track whose clips are muted in a part has no stem of it, nor one of the song where all of them are")
{
    Arrangement s (0.0);

    for (const auto start : { 32.0, 40.0 })
        s.addBars (start);

    const auto getNames = [&s] (const std::optional<ExportPart>& part)
    {
        juce::StringArray names;

        for (const auto channel : phazite::getStemChannels (s.get(), part))
            names.add (phazite::getTrackName (s.get(), channel));

        return names;
    };

    const ExportPart first { { at (32.0), at (40.0) } }, second { { at (40.0), at (48.0) }, true };
    const auto hits = phazite::getClips (s.get(), s.beat), notes = phazite::getClips (s.get(), s.song.firstTrack);
    REQUIRE (hits.size() == 2);
    phazite::toggleClipsMuted (s.get(), { hits[0] });
    CHECK (getNames (std::nullopt) == juce::StringArray { "Lead", "Beat" });
    CHECK (getNames (first) == juce::StringArray { "Lead" });
    CHECK (getNames (second) == juce::StringArray { "Lead", "Beat" });
    phazite::toggleClipsMuted (s.get(), { hits[1] });
    CHECK (getNames (std::nullopt) == juce::StringArray { "Lead" });

    // And where nothing else plays there are none to export.
    phazite::toggleClipsMuted (s.get(), notes);
    auto stems = asFloats();
    stems.stems = true;
    CHECK (getNames (std::nullopt).isEmpty());
    CHECK (exportAndWait (s.get(), s.getFile ("Stems"), stems).result.failed());
    CHECK_FALSE (s.getFile ("Stems").exists());
}

TEST_CASE ("A part that isn't in the song isn't exported, nor one on a share link")
{
    Arrangement s (16.0);
    const auto file = s.getFile ("Part.wav");

    for (const auto& range : { phazite::BeatRange { at (4.0), at (4.0) }, phazite::BeatRange { at (-4.0), at (4.0) },
                               phazite::BeatRange { at (16.0), at (24.0) } })
        for (const auto loops : { false, true })
        {
            CAPTURE (loops);
            CHECK (exportAndWait (s.get(), file, asFloats (ExportPart { range, loops })).result.failed());
            CHECK_FALSE (file.exists());
        }

    ExportSettings link;
    link.format = ExportSettings::Format::opus;
    link.sampleRate = phazite::opusSampleRate;
    CHECK (phazite::isValid (link));
    link.part = ExportPart { { at (0.0), at (8.0) } };
    CHECK_FALSE (phazite::isValid (link));
}

TEST_CASE ("A part in which nothing plays makes no stems, though the song has some")
{
    Arrangement s (16.0);
    s.addBars (56.0);
    auto settings = asFloats();
    settings.stems = true;
    const auto folder = s.getFile ("Song Stems");

    for (const auto loops : { false, true })
    {
        CAPTURE (loops);
        settings.part = ExportPart { { at (40.0), at (48.0) }, loops }; // what rang on before it is over by then
        CHECK (phazite::getStemChannels (s.get(), settings.part).empty());
        CHECK (exportAndWait (s.get(), folder, settings).result.failed());
        CHECK_FALSE (folder.exists());
    }
}

TEST_CASE ("A part's export canceled while the song before it still plays leaves nothing behind")
{
    Arrangement s;
    auto isDone = false;
    auto running = phazite::startExport (s.get(), s.getFile ("Part.wav"), asFloats (ExportPart { { at (40.0), at (48.0) } }),
                                         [&isDone] (const ExportReport&) { isDone = true; });
    running.reset();
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (isDone);
    CHECK (s.folder.folder.getNumberOfChildFiles (juce::File::findFilesAndDirectories) == 0);
}

TEST_CASE ("The parts there are to export: the loop where one was set, then the sections, each with its bars, its length and its stems")
{
    Arrangement s (32.0);                            // four times two bars: eight, of 2 s each
    CHECK (phazite::getSongParts (s.get()).empty()); // no section, and a loop that follows the song is all of it

    const auto add = [&s] (const juce::String& name, double start, double length)
    { return phazite::insertSection (s.get(), at (start), { .name = name, .length = phazite::test::lasting (length) }); };
    add ("Intro", 0.0, 8.0);
    add ("Chorus", 8.0, 4.0);
    add (" chorus ", 12.0, 8.0);
    add ("", 20.0, 4.0);
    add ("What? / Why: \"Yes\"", 24.0, 16.0); // over the song's end
    add ("After It All", 40.0, 8.0);          // past it
    s.song.setTimeSignature (4, 4);
    phazite::loopBeats (s.get(), { at (6.0), at (13.0) });

    const auto parts = phazite::getSongParts (s.get());
    juce::StringArray names, files, loopFiles;

    for (const auto& part : parts)
    {
        names.add (part.name);
        files.add (part.fileName);
        loopFiles.add (part.loopFileName);
        CHECK (part.isLoop == (&part == &parts.front()));
    }

    CHECK (names == juce::StringArray { "", "Intro", "Chorus", "chorus", "", "What? / Why: \"Yes\"" });
    CHECK (files == juce::StringArray { "Loop", "Intro", "Chorus", "chorus 2", "Section", "What  Why Yes" });
    CHECK (loopFiles == juce::StringArray { "Loop", "Intro Loop", "Chorus Loop", "chorus 2 Loop", "Section Loop", "What  Why Yes Loop" });
    REQUIRE (parts.size() == 6);

    // The loop, from the middle of bar 2 into bar 4, whether or not looping is on.
    CHECK (parts[0].range == phazite::BeatRange (at (6.0), at (13.0)));
    CHECK (parts[0].asLoop.firstBar == 2);
    CHECK (parts[0].asLoop.lastBar == 4);
    CHECK (parts[0].asLoop.seconds == doctest::Approx (3.5));
    CHECK (parts[0].inSong.stems == juce::StringArray { "Lead", "Beat" });

    // A section on its bars, and one over the song's end, which is as long as the song goes on, or as it is as a loop.
    CHECK (parts[1].inSong.firstBar == 1);
    CHECK (parts[1].inSong.lastBar == 2);
    CHECK (parts[1].inSong.seconds == doctest::Approx (4.0));
    CHECK (parts[5].inSong.firstBar == 7);
    CHECK (parts[5].inSong.lastBar == 8);
    CHECK (parts[5].inSong.seconds == doctest::Approx (4.0));
    CHECK (parts[5].asLoop.lastBar == 10);
    CHECK (parts[5].asLoop.seconds == doctest::Approx (8.0));

    // Each part's stems are those an export of it writes.
    for (const auto& part : parts)
        for (const auto loops : { false, true })
        {
            juce::StringArray stems;

            for (const auto channel : phazite::getStemChannels (s.get(), ExportPart { part.range, loops }))
                stems.add (phazite::getTrackName (s.get(), channel));

            CHECK ((loops ? part.asLoop : part.inSong).stems == stems);
        }
}

TEST_CASE ("A part's file is named after the song's file and it, and every part has a name of its own")
{
    const auto song = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("My Song.flac");
    CHECK (phazite::getPartFile (song, "Chorus") == song.getSiblingFile ("My Song (Chorus).flac"));

    // Long names, and names that are the same once they are cut, or that Windows keeps for itself.
    Arrangement s (32.0);
    const auto longName = juce::String::repeatedString ("Very ", 40);

    for (int i = 0; i < 8; ++i)
        phazite::insertSection (s.get(), at (4.0 * i),
                                { .name = i < 4   ? longName + juce::String (i)
                                          : i < 6 ? juce::String ("CON")
                                                  : juce::String ("~ ..."),
                                  .length = phazite::test::lasting (4.0) });

    const auto parts = phazite::getSongParts (s.get());
    REQUIRE (parts.size() == 8);
    juce::StringArray names;

    for (const auto& part : parts)
        for (const auto& name : { part.fileName, part.loopFileName })
        {
            CAPTURE (name.toStdString());
            CHECK (name.isNotEmpty());
            CHECK (name.length() <= 75);
            CHECK (juce::File::createLegalFileName (name) == name);
            CHECK_FALSE (names.contains (name, true));
            names.add (name);
        }

    // A section that has the name another's loop would take keeps its own.
    Arrangement other (32.0);

    for (int i = 0; i < 4; ++i)
        phazite::insertSection (
            other.get(), at (4.0 * i),
            { .name = juce::StringArray ("Drop", "drop loop", "Loop", "Drop")[i], .length = phazite::test::lasting (4.0) });

    phazite::loopBeats (other.get(), { at (4.0), at (8.0) });
    juce::StringArray files, loops;

    for (const auto& part : phazite::getSongParts (other.get()))
    {
        files.add (part.fileName);
        loops.add (part.loopFileName);
    }

    CHECK (files == juce::StringArray { "Loop", "Drop", "drop loop", "Loop 2", "Drop 2" });
    CHECK (loops == juce::StringArray { "Loop", "Drop Loop 2", "drop loop Loop", "Loop 2 Loop", "Drop 2 Loop" });
}
