// SPDX-License-Identifier: AGPL-3.0-or-later
// The Grand Piano with its real pack, Phazite Grand Piano (docs/presets.md, "Grand Piano"), which ctest skips: the pack isn't
// in Phazite's repository, and its 77 MB are downloaded only when a user asks. Run by hand, with the pack's folder (the one
// named "Phazite Grand Piano", as it is installed) and the zip its release holds:
//
//   $env:PHAZITE_PIANO_PACK = "<a folder>\Phazite Grand Piano"
//   $env:PHAZITE_PIANO_PACK_ZIP = "<a folder>\Phazite-Grand-Piano-1.zip"
//   phazite_tests --test-suite=piano-pack --no-skip
//
// Its SFZ reads with nothing unread, read at its start or left out; every file is the source's, byte for byte; the preset
// plays every key at four velocities, one in each layer, above the noise floor and under -1 dBFS, and is leveled as the
// rule says; it grows louder with velocity from 1 to 127 on a low, a middle and a high key, with no step where one layer
// gives way to the next (the whole curve printed; PHAZITE_PIANO_SFZ names another SFZ in the pack's folder to measure
// instead); a chord held by the pedal plays from disk with no note cut short, rendered and live; and the zip is the one
// Phazite pins (services/SoundPack.h).
#include "RealPaths.h"
#include "RenderHarness.h"
#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "TestPacks.h"
#include "TestSong.h"
#include "engine/nodes/LoudnessMeter.h"
#include "model/base/Json.h"
#include "model/base/internal/Schema.h"
#include "model/devices/internal/InstrumentPaths.h"
#include "model/mixer/internal/Mixer.h"
#include "model/notes/internal/Notes.h"
#include "model/presets/PresetModel.h"
#include "model/project/internal/ProjectContext.h"
#include "player/devices/InstrumentLoads.h"
#include "player/devices/internal/SamplerInstruments.h"
#include "services/SoundPack.h"

#include <juce_cryptography/juce_cryptography.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>

namespace
{
constexpr double rate = 48000.0; // as presets are leveled
constexpr int blockSize = 256;
constexpr std::array velocities { 40, 76, 92, 120 }; // one in each layer: 1 to 67, 68 to 84, 85 to 100, 101 to 127
constexpr int lowestKey = 21, highestKey = 108;      // A0 to C8

juce::File getPackFolder()
{
    const auto path = juce::SystemStats::getEnvironmentVariable ("PHAZITE_PIANO_PACK", {});
    INFO ("PHAZITE_PIANO_PACK names the folder of the installed pack, \"Phazite Grand Piano\"");
    REQUIRE (path.isNotEmpty());
    const auto folder = phazite::test::asTheFileSystemSpells (juce::File (path));
    REQUIRE (folder.getChildFile ("Grand Piano.sfz").existsAsFile());
    return folder;
}

juce::File getPreset()
{
    return phazite::test::getFactoryPresetsFolder().getChildFile ("Sampler/Keys/Grand Piano.phazitepreset");
}

juce::String hashOf (const juce::File& file)
{
    return juce::SHA256 (file).toHexString();
}

// A song with the Grand Piano preset on its first track, the pack in a packs' folder of its own, loaded.
struct PianoSong
{
    PianoSong()
    {
        REQUIRE (phazite::loadPreset (song.context, getPreset(), song.firstTrack));
        sampler = phazite::getInstrument (getSong(), song.firstTrack);
        REQUIRE (sampler.isValid());
        REQUIRE (phazite::test::runTimersUntil (
            [this]
            {
                info = phazite::getInstrumentInfo (getSong(), sampler);
                return info.state == phazite::InstrumentInfo::State::loaded || info.state == phazite::InstrumentInfo::State::failed;
            }));
    }

    phazite::Song& getSong() const { return *phazite::findSong (song.context); }

    const juce::File pack = getPackFolder();
    phazite::test::PacksFolderForTests packs { pack.getParentDirectory() };
    phazite::test::TestSong song;
    phazite::DeviceID sampler;
    phazite::InstrumentInfo info;
};

struct Heard
{
    float peak = 0.0f, loudness = -99.0f;
};

// What a stretch of a render plays: its peak, and its loudest momentary loudness (EBU R128, 400 ms) as the engine's meter
// finds it.
Heard hear (const juce::AudioBuffer<float>& audio, int start, int length)
{
    phazite::engine::LoudnessMeter meter;
    meter.prepare (rate, blockSize);
    Heard heard;
    length = std::min (length, audio.getNumSamples() - start);

    for (int done = 0; done < length; done += blockSize)
    {
        const auto n = std::min (blockSize, length - done);
        const float* channels[] = { audio.getReadPointer (0, start + done), audio.getReadPointer (1, start + done) };
        meter.process (channels, 2, n);
        heard.peak = std::max ({ heard.peak, audio.getMagnitude (0, start + done, n), audio.getMagnitude (1, start + done, n) });

        if (const auto momentary = meter.getReadings().momentary)
            heard.loudness = std::max (heard.loudness, *momentary);
    }

    return heard;
}

float toDecibels (float gain)
{
    return juce::Decibels::gainToDecibels (gain, -200.0f);
}
} // namespace

TEST_SUITE ("piano-pack")
{
    TEST_CASE ("The Grand Piano's pack: every file the source's, its SFZ read with nothing unread or left out, named by its pack"
               * doctest::skip())
    {
        const auto pack = getPackFolder();

        // Every recording, byte for byte the source's, as its sources.json says; no other file among them.
        const auto sources = phazite::parseJson (pack.getChildFile ("sources.json"));
        CHECK (sources["pack"].toString() == phazite::test::pianoPackName);
        CHECK ((int) sources["version"] == 1);
        const auto* sounds = sources["sounds"].getArray();
        REQUIRE (sounds != nullptr);
        std::map<juce::String, juce::String> listed;

        for (const auto& sound : *sounds)
            listed[sound["file"].toString()] = sound["sources"][0]["sha256"].toString();

        const auto recordings = pack.getChildFile ("Samples").findChildFiles (juce::File::findFiles, false, "*");
        CHECK (recordings.size() == (int) listed.size());
        MESSAGE ("recordings: " << recordings.size());

        for (const auto& recording : recordings)
        {
            const auto name = "Samples/" + recording.getFileName();
            CAPTURE (name.toStdString());
            REQUIRE (listed.contains (name));
            CHECK (hashOf (recording) == listed[name]);
        }

        // Loaded by Phazite, through the preset: nothing unread, nothing read at a starting value, nothing left out, no file
        // not found.
        PianoSong piano;
        const auto& info = piano.info;
        REQUIRE (info.state == phazite::InstrumentInfo::State::loaded);
        CHECK (info.name == juce::String ("Grand Piano"));
        CHECK (info.file == pack.getChildFile ("Grand Piano.sfz"));
        CHECK (info.unread.empty());
        CHECK (info.unreadOthers == 0);
        CHECK (info.readAtStart.empty());
        CHECK (info.readAtStartOthers == 0);
        CHECK (info.leftOut.total() == 0);
        CHECK (info.leftOutLoading.total() == 0);
        CHECK (info.notFoundCount == 0);
        CHECK (info.recordings == recordings.size());
        CHECK (info.recordingsOnDisk > 0); // its recordings read from disk as they play, their heads in memory
        MESSAGE ("regions: " << info.regions.size() << ", recordings: " << info.recordings << ", in memory: " << info.bytes
                             << " bytes, on disk: " << info.bytesOnDisk << " bytes");

        // Every key from A0 to C8 has a region at every velocity, and the pedal's own on every key it rings.
        for (int key = lowestKey; key <= highestKey; ++key)
        {
            CAPTURE (key);

            for (int velocity = 1; velocity <= 127; ++velocity)
            {
                CAPTURE (velocity);
                CHECK (std::any_of (info.regions.begin(), info.regions.end(),
                                    [key, velocity] (const auto& region)
                                    {
                                        return region.lowKey <= key && key <= region.highKey && region.lowVelocity <= velocity
                                               && velocity <= region.highVelocity
                                               && region.pedal == phazite::devices::SamplerInstrument::Pedal::any
                                               && region.trigger == phazite::devices::SamplerInstrument::Trigger::keyDown;
                                    }));
            }
        }

        // The song names it by its pack, which another computer's packs' folder finds.
        CHECK (phazite::test::copyDevice (piano.getSong(), piano.sampler)
                   .getChildWithName (phazite::schema::SOUNDS)[phazite::schema::samplerInstrument]
                   .toString()
               == phazite::test::pianoInstrumentPath);
    }

    TEST_CASE ("The Grand Piano plays every key at four velocities, one in each layer, above the noise floor and under -1 dBFS"
               * doctest::skip())
    {
        constexpr double spacing = 5.0, held = 2.0; // beats at 120 bpm: 2.5 s from note to note, each held 1 s

        for (const auto velocity : velocities)
        {
            CAPTURE (velocity);
            PianoSong piano; // a song for each velocity, rendered from its start
            REQUIRE (piano.info.state == phazite::InstrumentInfo::State::loaded);
            piano.song.setTempo (120.0);
            const auto clip = piano.song.addMidiClip (piano.song.firstTrack, 0.0, spacing * (highestKey - lowestKey + 1));

            for (int key = lowestKey; key <= highestKey; ++key)
                piano.song.addNote (clip, key, (key - lowestKey) * spacing, held, velocity);

            phazite::test::dispatchPendingMessages();
            const auto audio =
                phazite::test::renderOffline (piano.song.context, (highestKey - lowestKey + 1) * spacing / 2.0, rate, blockSize);
            const auto window = (int) (spacing / 2.0 * rate);
            float quietest = 1.0f, loudest = 0.0f;

            for (int key = lowestKey; key <= highestKey; ++key)
            {
                CAPTURE (key);
                const auto heard = hear (audio, (key - lowestKey) * window, window);
                CHECK (heard.peak > juce::Decibels::decibelsToGain (-60.0f));
                CHECK (heard.peak <= juce::Decibels::decibelsToGain (-1.0f));
                quietest = std::min (quietest, heard.peak);
                loudest = std::max (loudest, heard.peak);
            }

            MESSAGE ("velocity " << velocity << ": peaks from " << toDecibels (quietest) << " to " << toDecibels (loudest) << " dBFS");
            CHECK (phazite::getInstrumentInfo (piano.getSong(), piano.sampler).notesCutShort == 0);
        }
    }

    TEST_CASE ("The Grand Piano grows louder with velocity, from 1 to 127, with no step where one layer gives way to the next"
               * doctest::skip())
    {
        // Three keys (low, middle and high) at each velocity, one note to a half second, each cut by the next as the key
        // starts again; the peak of each. PHAZITE_PIANO_SFZ names another SFZ in the pack's folder, to compare a variant of
        // its velocity tracking with the pack's own.
        PianoSong piano;
        REQUIRE (piano.info.state == phazite::InstrumentInfo::State::loaded);

        if (const auto other = juce::SystemStats::getEnvironmentVariable ("PHAZITE_PIANO_SFZ", {}); other.isNotEmpty())
        {
            MESSAGE ("playing " << other);
            REQUIRE (phazite::setSamplerInstrument (piano.getSong(), piano.sampler, piano.pack.getChildFile (other)));
            REQUIRE (phazite::test::runTimersUntil (
                [&piano]
                {
                    const auto info = phazite::getInstrumentInfo (piano.getSong(), piano.sampler);
                    return info.state == phazite::InstrumentInfo::State::loaded && info.file.getFileName() != "Grand Piano.sfz";
                }));
        }

        constexpr std::array keys { 36, 60, 84 };
        constexpr double beatsEach = 1.0; // at 120 bpm: half a second
        constexpr int perKey = 127 + 8;   // velocities 1 to 127, then four seconds for the key's last note to end
        piano.song.setTempo (120.0);
        const auto clip = piano.song.addMidiClip (piano.song.firstTrack, 0.0, beatsEach * perKey * (double) keys.size());

        for (size_t k = 0; k < keys.size(); ++k)
            for (int velocity = 1; velocity <= 127; ++velocity)
                piano.song.addNote (clip, keys[k], ((double) k * perKey + velocity - 1) * beatsEach, beatsEach / 2.0, velocity);

        phazite::test::dispatchPendingMessages();
        const auto audio =
            phazite::test::renderOffline (piano.song.context, beatsEach / 2.0 * perKey * (double) keys.size(), rate, blockSize);
        const auto window = (int) (beatsEach / 2.0 * rate);
        std::array<std::array<float, 128>, keys.size()> peaks {};
        juce::String table ("velocity, peak dBFS of keys 36, 60, 84\n");

        for (int velocity = 1; velocity <= 127; ++velocity)
        {
            table << velocity;

            for (size_t k = 0; k < keys.size(); ++k)
            {
                peaks[k][(size_t) velocity] = toDecibels (hear (audio, ((int) k * perKey + velocity - 1) * window, window).peak);
                table << ", " << juce::String (peaks[k][(size_t) velocity], 1);
            }

            table << "\n";
        }

        MESSAGE (table);

        // Louder (or as loud) at each velocity than at the one under it, within a decibel, and no jump of more than 3 dB
        // where a layer starts (68, 85 and 101) beyond what the velocities around it climb.
        for (size_t k = 0; k < keys.size(); ++k)
        {
            CAPTURE (keys[k]);

            for (int velocity = 2; velocity <= 127; ++velocity)
            {
                CAPTURE (velocity);
                CHECK (peaks[k][(size_t) velocity] >= peaks[k][(size_t) velocity - 1] - 1.0f);
            }

            for (const auto first : { 68, 85, 101 })
            {
                CAPTURE (first);
                const auto step = peaks[k][(size_t) first] - peaks[k][(size_t) first - 1];
                const auto around = (peaks[k][(size_t) first - 1] - peaks[k][(size_t) first - 3]) / 2.0f;
                MESSAGE ("key " << keys[k] << ", velocity " << first - 1 << " to " << first << ": " << juce::String (step, 1)
                                << " dB (the velocities before it climb " << juce::String (around, 1) << " dB a step)");
                CHECK (std::abs (step - around) <= 3.0f);
            }
        }
    }

    TEST_CASE ("The Grand Piano is leveled as the rule says: its chord at -3 dBFS, its note at velocity 100 about -16 LUFS or "
               "as near as that lets it"
               * doctest::skip())
    {
        // As the presets' tests play a keys preset (tests/FactoryPresetTests.cpp): middle C at velocity 100, held two seconds,
        // and the four-note chord, held half a second.
        PianoSong piano;
        REQUIRE (piano.info.state == phazite::InstrumentInfo::State::loaded);
        piano.song.setTempo (120.0);
        const auto note = piano.song.addMidiClip (piano.song.firstTrack, 0.0, 10.0);
        piano.song.addNote (note, 60, 0.0, 4.0, 100);
        const auto chord = piano.song.addMidiClip (piano.song.firstTrack, 16.0, 10.0);

        for (const auto key : { 36, 48, 52, 55 })
            piano.song.addNote (chord, key, 16.0, 1.0, 100);

        phazite::test::dispatchPendingMessages();
        const auto audio = phazite::test::renderOffline (piano.song.context, 13.0, rate, blockSize);
        const auto heardNote = hear (audio, 0, (int) (5.0 * rate));
        const auto heardChord = hear (audio, (int) (8.0 * rate), (int) (5.0 * rate));
        MESSAGE ("note: " << heardNote.loudness << " LUFS, peak " << toDecibels (heardNote.peak) << " dBFS; chord: peak "
                          << toDecibels (heardChord.peak) << " dBFS");

        // The peak comes first (docs/presets.md, "Leveling"): a preset whose chord reaches -3 dBFS stays there, though its
        // note be quieter than its kind's aim, as the electric pianos' do.
        const auto chordAtCeiling = heardChord.peak >= juce::Decibels::decibelsToGain (-3.5f);
        CHECK ((std::abs (heardNote.loudness - -16.0f) <= 2.0f || (chordAtCeiling && heardNote.loudness < -16.0f)));
        CHECK (heardNote.peak <= juce::Decibels::decibelsToGain (-1.0f));
        CHECK (heardChord.peak <= juce::Decibels::decibelsToGain (-3.0f + 0.1f));
    }

    TEST_CASE ("A chord held by the Grand Piano's pedal plays from disk with no note cut short, rendered and live" * doctest::skip())
    {
        PianoSong piano;
        REQUIRE (piano.info.state == phazite::InstrumentInfo::State::loaded);
        piano.song.setTempo (120.0);
        const auto clip = piano.song.addMidiClip (piano.song.firstTrack, 0.0, 16.0);
        auto& song = piano.getSong();
        phazite::addControl (song, clip, phazite::BeatPosition(), phazite::ControlKind::controller, 64, 127);

        for (const auto key : { 36, 48, 52, 55, 60, 64, 67, 72 })
            piano.song.addNote (clip, key, 0.0, 1.0, 96);

        phazite::addControl (song, clip, phazite::BeatPosition::fromBeats (12.0), phazite::ControlKind::controller, 64, 0);
        phazite::test::dispatchPendingMessages();

        const auto seconds = 8.0;
        const auto rendered = phazite::test::renderOffline (piano.song.context, seconds, rate, blockSize);
        CHECK (phazite::getInstrumentInfo (song, piano.sampler).notesCutShort == 0);
        const auto live = phazite::test::playLive (piano.song.context, seconds, rate, blockSize);
        CHECK (phazite::getInstrumentInfo (song, piano.sampler).notesCutShort == 0);

        // Held by the pedal long after the keys came up (at 0.5 s), let go of as it comes up (at 6 s).
        const auto during = hear (rendered, (int) (4.0 * rate), (int) (1.0 * rate));
        const auto after = hear (rendered, (int) (7.5 * rate), (int) (0.5 * rate));
        MESSAGE ("held by the pedal: " << toDecibels (during.peak) << " dBFS; after it: " << toDecibels (after.peak) << " dBFS");
        CHECK (during.peak > juce::Decibels::decibelsToGain (-40.0f));
        CHECK (after.peak < during.peak * 0.1f);

        const auto differences = phazite::test::compareAudio (rendered, live, rate);
        INFO (("Played live, it sounds otherwise than its render:\n  " + differences.joinIntoString ("\n  ")).toStdString());
        CHECK (differences.isEmpty());
    }

    TEST_CASE ("The Grand Piano's zip is the one Phazite pins: its size and SHA-256" * doctest::skip())
    {
        const auto path = juce::SystemStats::getEnvironmentVariable ("PHAZITE_PIANO_PACK_ZIP", {});
        INFO ("PHAZITE_PIANO_PACK_ZIP names the zip its release holds, Phazite-Grand-Piano-1.zip");
        REQUIRE (path.isNotEmpty());
        const juce::File zip (path);
        REQUIRE (zip.existsAsFile());

        const auto release = phazite::SoundPack::getGrandPianoRelease();
        CHECK (zip.getFileName() == release.zip.getFileName());
        CHECK (zip.getSize() == release.size);
        CHECK (hashOf (zip) == release.sha256);
    }
}
