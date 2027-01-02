// SPDX-License-Identifier: AGPL-3.0-or-later
// What Phazite's devices do under a name of its own, and the other words they go by (src/model/mixer/DeviceParts.h), as the
// plug-in picker (F8) finds them: a flanger is Motion in that mode, a de-esser a band of the EQ, an echo the Delay. That each
// is found first by its name, is added as it says and as one undo step, and does what it is called.
#include "AppScreen.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "devices/core/DeviceInfo.h"
#include "devices/delay/Delay.h"
#include "devices/motion/Motion.h"
#include "devices/synth/Synth.h"
#include "model/arrangement/SongSelection.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/Utf8.h"
#include "model/base/internal/Devices.h"
#include "model/devices/DeviceHandle.h"
#include "model/engine/AudioFiles.h"
#include "model/mixer/DeviceParts.h"
#include "model/mixer/DeviceType.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/presets/PresetModel.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ProjectContext.h"
#include "player/project/Export.h"
#include "player/project/internal/Export.h"
#include "services/Library.h"
#include "services/Settings.h"
#include "ui/browser/Browser.h"
#include "ui/browser/PluginPicker.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace dev = phazite::devices;
using phazite::DevicePart;
using phazite::LibraryItem;
using phazite::test::TestSong;

namespace
{
// Phazite's own devices, as the lists offer them.
std::vector<phazite::DeviceType> getOwnTypes()
{
    TestSong song;
    std::vector<phazite::DeviceType> own;

    for (const auto& type : phazite::getDeviceTypes (song.context))
        if (type.isBuiltIn)
            own.push_back (type);

    REQUIRE (own.size() > 10);
    return own;
}

const dev::ParameterInfo* findParameter (const dev::DeviceInfo& info, const juce::String& id)
{
    for (const auto& parameter : info.parameters)
        if (phazite::toString (parameter.id) == id)
            return &parameter;

    return nullptr;
}

// A library of Phazite's devices, and what it finds.
struct Devices
{
    phazite::Settings settings; // in memory
    phazite::Library library { phazite::test::getEngineContext(), settings, {} };

    std::vector<LibraryItem> search (const juce::String& query) const { return library.searchDevices (query); }

    // What is found first, as "Flanger in Motion" or "Delay".
    juce::String getFirst (const juce::String& query) const
    {
        const auto found = search (query);

        if (found.empty())
            return "nothing";

        const auto& first = found.front();
        return first.device->start.empty() ? first.name : first.name + " in " + first.device->name;
    }

    // The item of a part, found by its name.
    LibraryItem findPart (const juce::String& name) const
    {
        for (const auto& item : search (name))
            if (item.name == name && ! item.device->start.empty())
                return item;

        FAIL (name.toStdString());
        return {};
    }
};

// A sound of a few tones, 24 bits at 48 kHz in two channels: each by its frequency and its level in decibels, from a time on for
// so long.
struct Tone
{
    double frequency = 440.0, decibels = -20.0, start = 0.0, seconds = 1.0;
};

juce::File writeTones (const juce::File& file, double seconds, const std::vector<Tone>& tones)
{
    constexpr double rate = 48000.0;
    juce::AudioBuffer<float> audio (2, (int) (seconds * rate));
    audio.clear();

    for (const auto& tone : tones)
        for (auto i = (int) (tone.start * rate); i < juce::jmin (audio.getNumSamples(), (int) ((tone.start + tone.seconds) * rate)); ++i)
            for (int channel = 0; channel < 2; ++channel)
                audio.addSample (channel, i,
                                 (float) (std::pow (10.0, tone.decibels / 20.0)
                                          * std::sin (juce::MathConstants<double>::twoPi * tone.frequency * i / rate)));

    REQUIRE (file.getParentDirectory().createDirectory());
    std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
    REQUIRE (stream != nullptr);
    const auto writer = juce::WavAudioFormat().createWriterFor (
        stream, juce::AudioFormatWriterOptions {}.withSampleRate (rate).withNumChannels (2).withBitsPerSample (24));
    REQUIRE (writer != nullptr);
    REQUIRE (writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()));
    return file;
}

// What a sound is after a part on its track, as an export has it at 48 kHz; and as it is without any.
juce::AudioBuffer<float> playThrough (const std::vector<Tone>& tones, double seconds, const std::optional<LibraryItem>& part)
{
    TestSong song;
    song.setTempo (120.0);
    const auto sound = writeTones (song.getSoundsFolder().getChildFile ("Tones.wav"), seconds, tones);
    song.addAudioClip (song.firstTrack, sound, 0.0);

    if (part.has_value())
        REQUIRE (phazite::addDeviceTo (song.context, song.firstTrack, *part->device));

    phazite::test::TemporaryFolder folder;
    phazite::ExportSettings settings;
    settings.sampleRate = 48000.0;
    settings.bitDepth = 32;
    std::optional<phazite::ExportReport> report;
    const auto file = folder.folder.getChildFile ("Song.wav");
    const auto running = phazite::startExport (*phazite::findSong (song.context), file, settings,
                                               [&report] (const phazite::ExportReport& r) { report = r; });
    REQUIRE (phazite::test::dispatchMessagesUntil ([&report] { return report.has_value(); }));
    REQUIRE (report->result.wasOk());
    const auto reader = phazite::makeAudioReader (file);
    REQUIRE (reader != nullptr);
    juce::AudioBuffer<float> audio (2, (int) reader->lengthInSamples);
    REQUIRE (reader->read (&audio, 0, audio.getNumSamples(), 0, true, true));
    return audio;
}

// How loud a tone of a frequency is in a stretch of the left channel, in decibels.
double getToneLevel (const juce::AudioBuffer<float>& audio, double frequency, double start, double end)
{
    const auto first = (int) (start * 48000.0), last = (int) (end * 48000.0);
    REQUIRE (audio.getNumSamples() >= last);
    double sine = 0.0, cosine = 0.0;

    for (int i = first; i < last; ++i)
    {
        const auto phase = juce::MathConstants<double>::twoPi * frequency * i / 48000.0;
        sine += audio.getSample (0, i) * std::sin (phase);
        cosine += audio.getSample (0, i) * std::cos (phase);
    }

    return 20.0 * std::log10 (std::max (1.0e-9, 2.0 * std::hypot (sine, cosine) / (last - first)));
}
} // namespace

TEST_CASE ("Each part of a device is one of its modes or a few of its values, within their ranges, and named once")
{
    juce::StringArray names;

    for (const auto& type : getOwnTypes())
    {
        const auto* info = phazite::findOwnDevice (type.identity.identifier.toStdString());
        REQUIRE (info != nullptr);

        for (const auto& part : phazite::getDeviceParts (type.identity.identifier))
        {
            CAPTURE (part.name.toStdString());
            CHECK (part.name.isNotEmpty());
            CHECK_FALSE (names.contains (part.name));
            names.add (part.name);
            CHECK_FALSE (part.otherWords.isEmpty());
            REQUIRE_FALSE (part.start.empty()); // what tells it from its device

            for (const auto& [id, value] : part.start)
            {
                CAPTURE (id.toStdString());
                CAPTURE (value);
                const auto* parameter = findParameter (*info, id);
                REQUIRE (parameter != nullptr);
                CHECK (value == doctest::Approx (phazite::devices::constrain (*parameter, value)).epsilon (1.0e-4));
            }
        }

        // And each of Phazite's devices goes by other words too, so that a new one isn't forgotten here.
        CAPTURE (type.name.toStdString());
        CHECK_FALSE (phazite::getOtherDeviceWords (type.identity.identifier).isEmpty());
    }

    CHECK (names.size() == 25);
    CHECK (phazite::getDeviceParts ("VST3-Serum-1234").empty());
    CHECK (phazite::getOtherDeviceWords ("VST3-Serum-1234").isEmpty());
}

TEST_CASE ("The plug-in picker finds what an effect is called elsewhere, its name first, whatever its spelling")
{
    struct Typed
    {
        const char* query;
        const char* first;
    };

    const Devices devices;

    for (const auto& typed : {
             Typed { "chorus", "Chorus in Motion" },
             Typed { "Flanger", "Flanger in Motion" },
             Typed { "flang", "Flanger in Motion" },
             Typed { "phaser", "Phaser in Motion" },
             Typed { "phase shifter", "Phaser in Motion" },
             Typed { "vibrato", "Vibrato in Motion" },
             Typed { "de-esser", "De-Esser in EQ" },
             Typed { "deesser", "De-Esser in EQ" },
             Typed { "de esser", "De-Esser in EQ" },
             Typed { "sibilance", "De-Esser in EQ" },
             Typed { "gate", "Gate in Compressor" },
             Typed { "noise gate", "Gate in Compressor" },
             Typed { "ducking", "Ducker in Compressor" },
             Typed { "transient", "Transient Shaper in Compressor" },
             Typed { "bitcrusher", "Bitcrusher in Saturator" },
             Typed { "bit crusher", "Bitcrusher in Saturator" },
             Typed { "bit-crusher", "Bitcrusher in Saturator" },
             Typed { "wavefolder", "Wavefolder in Saturator" },
             Typed { "clipper", "Clipper in Saturator" },
             Typed { "exciter", "Exciter in Saturator" },
             Typed { "vinyl", "Vinyl in Age" },
             Typed { "tape", "Tape in Age" },
             Typed { "tape stop", "Tape Stop in Time" },
             Typed { "stutter", "Stutter in Time" },
             Typed { "beat repeat", "Stutter in Time" },
             Typed { "half-time", "Half-Time in Time" },
             Typed { "halftime", "Half-Time in Time" },
             Typed { "ping pong", "Ping-Pong Delay in Delay" },
             Typed { "ping-pong", "Ping-Pong Delay in Delay" },
             Typed { "pingpong", "Ping-Pong Delay in Delay" },
             Typed { "plate", "Plate Reverb in Reverb" },
             Typed { "convolution", "Convolution Reverb in Reverb" },
             Typed { "gated reverb", "Gated Reverb in Reverb" },
             Typed { "slicer", "Slicer in Sampler" },

             // The devices themselves, by their own names first, and by other words for them.
             Typed { "delay", "Delay" },
             Typed { "reverb", "Reverb" },
             Typed { "motion", "Motion" },
             Typed { "compressor", "Compressor" },
             Typed { "time", "Time" },
             Typed { "echo", "Delay" },
             Typed { "equalizer", "EQ" },
             Typed { "distortion", "Saturator" },
             Typed { "imager", "Stereo" },
             Typed { "gain", "Stereo" },
             Typed { "maximizer", "Limiter" },
             Typed { "low-pass", "Filter" },
             Typed { "wavetable", "Synth" },
             Typed { "drum machine", "Drum Sampler" },
         })
    {
        const std::string query = typed.query;
        CAPTURE (query);
        CHECK (devices.getFirst (typed.query) == typed.first);
    }

    CHECK (devices.search ("nothing is called this").empty());
}

TEST_CASE ("With nothing typed the plug-in picker lists the devices alone, and a device's name finds its parts below it")
{
    const Devices devices;
    juce::StringArray all;

    for (const auto& item : devices.search ({}))
    {
        CHECK (item.device->start.empty());
        all.add (item.name);
    }

    CHECK (all.contains ("Motion"));
    CHECK_FALSE (all.contains ("Flanger"));

    juce::StringArray ofMotion;

    for (const auto& item : devices.search ("motion"))
        if (item.device->name == juce::String ("Motion"))
            ofMotion.add (item.name);

    REQUIRE (ofMotion.size() == 5);
    CHECK (ofMotion[0] == juce::String ("Motion"));

    for (const auto* part : { "Chorus", "Flanger", "Phaser", "Vibrato" })
        CHECK (ofMotion.contains (part));
}

TEST_CASE ("The plug-in picker says which device a part is in, and Enter adds that device as the part, in one undo step")
{
    const Devices devices;
    TestSong song;
    const phazite::test::UndoCheck undo (*phazite::findSong (song.context));
    std::optional<LibraryItem> chosen;
    phazite::ui::PluginPicker picker (devices.library, [&chosen] (const LibraryItem& item) { chosen = item; });
    phazite::test::TestWindow window (picker, 520, 400);
    picker.getSearchField().grabKeyboardFocus();
    picker.getSearchField().setText ("flanger", true);
    phazite::test::dispatchPendingMessages(); // a text field tells of changes asynchronously
    REQUIRE_FALSE (picker.getResults().empty());
    CHECK (picker.getResults()[0].name == juce::String ("Flanger"));

    const auto lists = phazite::test::findAll<juce::ListBox> (picker);
    REQUIRE (lists.size() == 1);
    REQUIRE (lists[0]->getListBoxModel() != nullptr);
    CHECK (lists[0]->getListBoxModel()->getNameForRow (0) == juce::String ("Flanger, in Motion"));
    picker.getSearchField().setText ("delay", true);
    phazite::test::dispatchPendingMessages();
    CHECK (lists[0]->getListBoxModel()->getNameForRow (0) == juce::String ("Delay, Effect - Built in"));

    picker.getSearchField().setText ("flanger", true);
    phazite::test::dispatchPendingMessages();
    window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    phazite::test::dispatchPendingMessages();
    REQUIRE (chosen.has_value());
    REQUIRE (chosen->device.has_value());

    CHECK (phazite::addDeviceTo (song.context, song.firstTrack, *chosen->device));
    const auto effects = phazite::getEffects (song.context, song.firstTrack);
    REQUIRE (effects.size() == 1);
    CHECK (effects[0].name == juce::String ("Motion"));
    const auto mode = phazite::getDeviceHandle (song.context, effects[0].id).getParameter ("mode");
    CHECK (mode.getValue() == doctest::Approx ((float) dev::Motion::Mode::flanger));

    // One step: its undo takes the device away, and its redo brings it back as it was.
    auto& history = phazite::findSong (song.context)->getHistory();
    CHECK (history.getUndoNames()[0] == juce::String ("Add Motion"));
    song.run ("edit.undo");
    CHECK (phazite::getEffects (song.context, song.firstTrack).empty());
    song.run ("edit.redo");
    REQUIRE (phazite::getEffects (song.context, song.firstTrack).size() == 1);
    const auto again = phazite::getEffects (song.context, song.firstTrack)[0].id;
    CHECK (phazite::getDeviceHandle (song.context, again).getParameter ("mode").getValue()
           == doctest::Approx ((float) dev::Motion::Mode::flanger));
}

TEST_CASE ("An effect picked while a clip, a note or a device is selected goes onto its track, not onto the master")
{
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& context = screen.session.getContext();
    auto& song = *phazite::findSong (context);
    auto& selection = context.getSongSelection();
    auto* browser = phazite::test::findAll<phazite::ui::Browser> (screen.shell).getFirst();
    REQUIRE (browser != nullptr);

    const auto first = phazite::addTrackAtEnd (song, false, nullptr);
    const auto second = phazite::addTrackAtEnd (song, false, nullptr);
    const auto clip = phazite::test::addMidiClip (song, second, { phazite::test::at (0.0), phazite::test::at (4.0) });
    const auto note = phazite::test::addMidiNote (song, clip, 60, phazite::test::at (1.0), phazite::test::lasting (1.0));

    const auto makeItem = [] (LibraryItem::Kind kind, const char* typeID)
    {
        LibraryItem item;
        item.kind = kind;
        item.device = phazite::test::findOwnDeviceType (typeID);
        item.name = item.device->name;
        return item;
    };
    const auto makePresetItem = [] (const juce::String& device)
    {
        auto files =
            phazite::test::getFactoryPresetsFolder().getChildFile (device).findChildFiles (juce::File::findFiles, true, "*.phazitepreset");
        files.sort();
        REQUIRE_FALSE (files.isEmpty());
        LibraryItem item;
        item.kind = LibraryItem::Kind::preset;
        item.file = files[0];
        item.name = item.file.getFileNameWithoutExtension();
        item.preset = phazite::readPresetInfo (item.file);
        REQUIRE (item.preset.has_value());
        return item;
    };

    // What the browser and the picker alike put into the song (Browser::place()), and the channel whose effects it came after.
    const auto put = [&] (const LibraryItem& item)
    {
        const auto count = [&]
        {
            return std::array { phazite::getEffects (context, first).size(), phazite::getEffects (context, second).size(),
                                phazite::getEffects (context, {}).size() };
        };
        const auto before = count();
        CHECK (browser->place (item));
        phazite::test::dispatchPendingMessages();
        const auto after = count();
        juce::StringArray on;

        for (size_t i = 0; i < after.size(); ++i)
            if (after[i] == before[i] + 1)
                on.add (i == 0 ? "the first track" : i == 1 ? "the second track" : "the master");

        return on.joinIntoString (", ");
    };
    const auto select = [&selection] (auto item)
    {
        selection.selectOnly (item);
        phazite::test::dispatchPendingMessages();
    };

    const auto delay = makeItem (LibraryItem::Kind::effect, dev::Delay::typeID);
    select (clip);
    REQUIRE (selection.getTracks().empty());
    CHECK (put (delay) == juce::String ("the second track"));
    CHECK (put (makePresetItem ("EQ")) == juce::String ("the second track"));

    selection.setNoteClips ({ clip });
    selection.selectNotes ({ note });
    phazite::test::dispatchPendingMessages();
    REQUIRE (selection.getClips().empty());
    REQUIRE (selection.getNotes().size() == 1);
    CHECK (put (delay) == juce::String ("the second track"));

    const auto onSecond = phazite::getEffects (context, second);
    REQUIRE_FALSE (onSecond.empty());
    select (onSecond[0].id);
    REQUIRE (selection.getDevices().size() == 1);
    CHECK (put (delay) == juce::String ("the second track"));

    // With nothing selected it is the track whose devices still show; a track that is selected, or the master, comes first.
    select (first);
    CHECK (put (delay) == juce::String ("the first track"));
    selection.clear();
    phazite::test::dispatchPendingMessages();
    CHECK (put (delay) == juce::String ("the first track"));
    select (phazite::getMasterID (song));
    CHECK (put (delay) == juce::String ("the master"));

    // An instrument still makes a track of its own: the clip's goes on playing what it played.
    const auto synth = makeItem (LibraryItem::Kind::instrument, dev::Synth::typeID);

    for (const auto& instrument : { synth, makePresetItem ("FM") })
    {
        select (clip);
        const auto numTracks = phazite::getTrackIDs (song).size();
        CHECK (put (instrument) == juce::String());
        CHECK (phazite::getTrackIDs (song).size() == numTracks + 1);
        CHECK_FALSE (phazite::getInstrument (context, second).has_value());
    }
}

TEST_CASE ("An effect picked before anything was chosen goes onto the track whose devices show, the song's first")
{
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& context = screen.session.getContext();
    auto& song = *phazite::findSong (context);
    auto* browser = phazite::test::findAll<phazite::ui::Browser> (screen.shell).getFirst();
    REQUIRE (browser != nullptr);

    // The first that can hold clips, not a folder above it, though another is the one that does.
    REQUIRE (phazite::getTrackIDs (song).empty());
    const auto folder = phazite::addTrackAtEnd (song, true, nullptr);
    const auto first = phazite::addTrackAtEnd (song, false, nullptr);
    const auto playing = phazite::addTrackAtEnd (song, false, nullptr);
    REQUIRE ((phazite::getTrackIDs (song) == std::vector { folder, first, playing }));
    phazite::test::addMidiClip (song, playing, { phazite::test::at (0.0), phazite::test::at (4.0) });
    phazite::test::dispatchPendingMessages();
    REQUIRE (context.getSongSelection().getTracks().empty());
    REQUIRE (context.getSongSelection().getClips().empty());
    REQUIRE (phazite::getShownChannel (context) == first);

    LibraryItem delay;
    delay.kind = LibraryItem::Kind::effect;
    delay.device = phazite::test::findOwnDeviceType (dev::Delay::typeID);
    delay.name = delay.device->name;
    const auto numBefore = phazite::getEffects (context, first).size();
    CHECK (browser->place (delay));
    CHECK (phazite::getEffects (context, first).size() == numBefore + 1);
    CHECK (phazite::getEffects (context, playing).empty());
    CHECK (phazite::getEffects (context, folder).empty());
    CHECK (phazite::getEffects (context, {}).empty());
}

TEST_CASE ("The Gate is silent while what comes in is quiet, and lets what is loud through as it is")
{
    // A tone that is heard for a second between two that are only noise, 40 dB under it.
    const std::vector<Tone> tones { { 440.0, -60.0, 0.0, 3.0 }, { 440.0, -20.0, 1.0, 1.0 } };
    const auto without = playThrough (tones, 3.0, std::nullopt), gated = playThrough (tones, 3.0, Devices().findPart ("Gate"));
    CHECK (getToneLevel (gated, 440.0, 0.2, 0.9) < getToneLevel (without, 440.0, 0.2, 0.9) - 30.0);
    CHECK (getToneLevel (gated, 440.0, 1.1, 1.9) == doctest::Approx (getToneLevel (without, 440.0, 1.1, 1.9)).epsilon (0.01));
    CHECK (getToneLevel (gated, 440.0, 2.6, 2.95) < getToneLevel (without, 440.0, 2.6, 2.95) - 30.0);
}

TEST_CASE ("The De-Esser turns a loud hiss down and leaves the voice under it, and a soft one, as they are")
{
    // A voice's tone throughout, with a loud hiss at 7 kHz in the second second and a soft one in the third.
    const std::vector<Tone> tones { { 300.0, -18.0, 0.0, 3.0 }, { 7000.0, -14.0, 1.0, 1.0 }, { 7000.0, -50.0, 2.0, 1.0 } };
    const auto without = playThrough (tones, 3.0, std::nullopt), deEssed = playThrough (tones, 3.0, Devices().findPart ("De-Esser"));
    CHECK (getToneLevel (deEssed, 7000.0, 1.2, 1.9) < getToneLevel (without, 7000.0, 1.2, 1.9) - 5.0);
    CHECK (getToneLevel (deEssed, 7000.0, 2.4, 2.9) > getToneLevel (without, 7000.0, 2.4, 2.9) - 1.0);

    for (const auto from : { 0.2, 1.2, 2.2 })
    {
        CAPTURE (from);
        CHECK (getToneLevel (deEssed, 300.0, from, from + 0.7)
               == doctest::Approx (getToneLevel (without, 300.0, from, from + 0.7)).epsilon (0.02));
    }
}

TEST_CASE ("The Vibrato moves the pitch up and down and the level hardly at all")
{
    const auto played = playThrough ({ { 1000.0, -12.0, 0.0, 3.0 } }, 3.0, Devices().findPart ("Vibrato"));

    // The tone's frequency over each fortieth of a second, by its rising zero crossings, and its level.
    auto lowest = 1.0e9, highest = 0.0, quietest = 1.0e9, loudest = 0.0;
    constexpr int window = 48000 / 40;

    for (int from = 48000; from + window < 2 * 48000; from += window)
    {
        auto first = -1.0, last = -1.0;
        auto crossings = 0;

        for (int i = from + 1; i < from + window; ++i)
        {
            const double before = played.getSample (0, i - 1), now = played.getSample (0, i);

            if (before < 0.0 && now >= 0.0)
            {
                last = i - now / (now - before);

                if (crossings++ == 0)
                    first = last;
            }
        }

        REQUIRE (crossings > 10);
        const auto frequency = (crossings - 1) * 48000.0 / (last - first);
        lowest = std::min (lowest, frequency);
        highest = std::max (highest, frequency);
        const double level = played.getRMSLevel (0, from, window);
        quietest = std::min (quietest, level);
        loudest = std::max (loudest, level);
    }

    const auto inCents = [] (double frequency) { return 1200.0 * std::log2 (frequency / 1000.0); };
    CAPTURE (inCents (lowest));
    CAPTURE (inCents (highest));
    CHECK (inCents (highest) > 10.0);
    CHECK (inCents (lowest) < -10.0);
    CHECK (inCents (highest) < 60.0);
    CHECK (inCents (lowest) > -60.0);
    CHECK (20.0 * std::log10 (loudest / quietest) < 1.0);
}
