// SPDX-License-Identifier: AGPL-3.0-or-later
// An SFZ instrument on a song's sampler (src/model/devices/internal/InstrumentPaths.h), and loaded
// (src/player/devices/internal/SamplerInstruments.h): the reader's regions made the device's, field by field; the
// instrument named where it is, as one undo step that plays it in Instrument mode; its load in the background, which the
// message thread never waits for, shared by every sampler that names it, stopped once let go of; the sound files it names
// found by their names in any case, inside its folder, and those left out listed and told once; a reload, which is no undo
// step; an instrument added on a track of its own; and what the window is told of it.
#include "EnginePlayback.h"
#include "InstrumentFiles.h"
#include "RealPaths.h"
#include "RenderHarness.h"
#include "SongCheck.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestPacks.h"
#include "TestSong.h"
#include "TestTracks.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "devices/sampler/Sampler.h"
#include "engine/audio/RecordingFile.h"
#include "model/arrangement/SongSelection.h"
#include "model/arrangement/internal/Import.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/WholeFile.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/SamplerInstrumentModel.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/InstrumentPaths.h"
#include "model/devices/internal/Parameters.h"
#include "model/devices/internal/SamplerSound.h"
#include "model/engine/AudioFiles.h"
#include "model/mixer/FreezeModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/presets/PresetModel.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "player/devices/InstrumentLoads.h"
#include "player/devices/PlayedDevice.h"
#include "player/devices/internal/SamplerInstruments.h"
#include "player/engine/internal/EngineContext.h"
#include "player/mixer/Freezing.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/project/Export.h"
#include "player/project/internal/Export.h"
#include "player/transport/internal/Playback.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{
using phazite::InstrumentInfo;
using phazite::devices::Sampler;
using phazite::devices::SamplerInstrument;

using phazite::test::HeldLoads;
using phazite::test::writeGrand;
using phazite::test::writeText;
using phazite::test::writeTone;

// A sampler on a project's first track, without an undo history.
struct Screen
{
    Screen()
    {
        sampler = song.setInstrument (song.firstTrack, Sampler::typeID);
        REQUIRE (sampler.isValid());
        getSong().getHistory().clear();
    }

    phazite::Song& getSong() const { return *phazite::findSong (song.context); }
    phazite::PlaybackSession& getSession() const { return *phazite::getSession (song.context); }
    juce::String describeUndo() const { return phazite::describeUndo (&getSong()); }
    InstrumentInfo getInfo() const { return phazite::getInstrumentInfo (getSong(), sampler); }

    juce::String getSaved (const juce::Identifier& property) const
    {
        return phazite::test::copyDevice (getSong(), sampler).getChildWithName (phazite::schema::SOUNDS)[property].toString();
    }

    // What Phazite's engine plays.
    const Sampler& getPlayed (phazite::DeviceID id = {}) const
    {
        getSession().update();
        const auto* played = phazite::findProcessor<Sampler> (phazite::makeDeviceHandle (getSong(), id.isValid() ? id : sampler));
        REQUIRE (played != nullptr);
        return *played;
    }

    // Waits for the sampler's instrument to load (or fail), and for what loaded to reach what plays it.
    InstrumentInfo waitForInstrument (phazite::DeviceID id = {})
    {
        const auto device = id.isValid() ? id : sampler;
        InstrumentInfo info;
        REQUIRE (phazite::test::runTimersUntil (
            [&]
            {
                info = phazite::getInstrumentInfo (getSong(), device);
                return info.state == InstrumentInfo::State::loaded || info.state == InstrumentInfo::State::failed;
            }));

        if (info.state == InstrumentInfo::State::loaded)
            REQUIRE (phazite::test::runTimersUntil ([&] { return getPlayed (device).getInstrument() != nullptr; }));

        return info;
    }

    // The notices the session tells from now on, kept in notices.
    void catchNotices()
    {
        getSession().onProblem = [this] (const juce::String& title, const juce::String& message) { notices.add (title + ": " + message); };
    }

    phazite::test::TemporaryFolder temp; // for instruments outside the project
    juce::StringArray notices;           // before the song, which may tell one as it goes
    phazite::test::TestSong song;
    phazite::DeviceID sampler;
};

// Every file loads pass on to be read, held back until let go of (as HeldLoads), and kept in their order.
struct WatchedLoads
{
    WatchedLoads()
    {
        phazite::setInstrumentReadHook (
            [this] (const juce::File& file)
            {
                {
                    const std::scoped_lock locked (lock);
                    seen.add (file);
                }

                release.wait (phazite::test::hangTimeout);
            });
    }

    ~WatchedLoads()
    {
        letGo();
        phazite::setInstrumentReadHook (nullptr);
    }

    void letGo() { release.signal(); }

    // How many of the files seen so far are in a folder (and its folders), or named so. A load names a file by where it
    // lies, so both are compared as the file system spells them (RealPaths.h).
    int countIn (const juce::File& folder)
    {
        const auto real = phazite::test::asTheFileSystemSpells (folder);
        const std::scoped_lock locked (lock);
        return (int) std::count_if (seen.begin(), seen.end(), [&real] (const juce::File& file)
                                    { return phazite::test::asTheFileSystemSpells (file).isAChildOf (real); });
    }

    int countNamed (const juce::String& name)
    {
        const std::scoped_lock locked (lock);
        return (int) std::count_if (seen.begin(), seen.end(), [&name] (const juce::File& file) { return file.getFileName() == name; });
    }

    std::mutex lock;
    juce::Array<juce::File> seen;
    juce::WaitableEvent release { true };
};

// The first load to look for a load of its file to share held there, holding itself, until let go of; the others pass.
struct HeldShares
{
    HeldShares()
    {
        phazite::setInstrumentShareHook (
            [this] (const juce::File&)
            {
                if (arrived.fetch_add (1) == 0)
                    release.wait (phazite::test::hangTimeout);
            });
    }

    ~HeldShares()
    {
        letGo();
        phazite::setInstrumentShareHook (nullptr);
    }

    void letGo() { release.signal(); }

    std::atomic<int> arrived { 0 };
    juce::WaitableEvent release { true };
};

// The bytes let-go instruments keep, for as long as this lives.
struct KeptBytes
{
    explicit KeptBytes (std::int64_t bytes) { phazite::setKeptInstrumentBytes (bytes); }
    ~KeptBytes() { phazite::setKeptInstrumentBytes (phazite::mostKeptInstrumentBytes); }
};

// What an instrument may keep in memory, for as long as this lives.
struct MostBytes
{
    explicit MostBytes (std::int64_t bytes) { phazite::setMostInstrumentBytes (bytes); }
    ~MostBytes() { phazite::setMostInstrumentBytes (phazite::mostInstrumentBytes); }
};

// Every recording read whole into memory, as an instrument read them before it read from disk, for as long as this lives.
struct ReadWhole
{
    ReadWhole() { phazite::setInstrumentsReadWhole (true); }
    ~ReadWhole() { phazite::setInstrumentsReadWhole (false); }
};

// An instrument of one recording, a sine at a frequency whose root key is given, across every key.
juce::File writeOneTone (const juce::File& folder, const juce::String& name, double frequency, int root)
{
    writeTone (folder.getChildFile ("samples/tone.wav"), frequency, 0.5);
    return writeText (folder.getChildFile (name + ".sfz"),
                      "<region> sample=samples/tone.wav pitch_keycenter=" + juce::String (root) + "\n");
}

// The samples a recording at 44.1 kHz keeps from where a region starts, for a region on keys up to a highest from its root,
// at 100 cents a key (engine/audio/RecordingFile.h): whole chunks.
std::int64_t headSamples (int root, int lowest, int highest)
{
    using phazite::engine::RecordingFile;
    const auto head = RecordingFile::getHeadLength (44100.0, RecordingFile::getSpeedOf (root, lowest, highest, 100.0, 0.0));
    return (head + RecordingFile::chunkSamples - 1) / RecordingFile::chunkSamples * RecordingFile::chunkSamples;
}

// The largest step from one sample to the next, from a sample to another (not included).
float largestStep (const juce::AudioBuffer<float>& audio, int from, int to)
{
    auto largest = 0.0f;

    for (int i = std::max (1, from); i < std::min (to, audio.getNumSamples()); ++i)
        largest = std::max (largest, std::abs (audio.getSample (0, i) - audio.getSample (0, i - 1)));

    return largest;
}

float peakBetween (const juce::AudioBuffer<float>& audio, double rate, double from, double to)
{
    const auto first = (int) (from * rate);
    return audio.getMagnitude (0, first, std::min (audio.getNumSamples(), (int) (to * rate)) - first);
}

// An instrument of one long recording ("Long"), a sine of 220 Hz at half of full scale, mono at 44.1 kHz, played by the
// regions given: long enough to be read from disk as it plays.
juce::File writeLong (const juce::File& folder, double seconds, const juce::String& regions)
{
    const auto instrument = folder.getChildFile ("Long");
    writeTone (instrument.getChildFile ("long.wav"), 220.0, seconds);
    return writeText (instrument.getChildFile ("Long.sfz"), regions);
}

// Whether two renders are the same to the last bit.
bool sameToTheBit (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
{
    if (a.getNumChannels() != b.getNumChannels() || a.getNumSamples() != b.getNumSamples())
        return false;

    for (int channel = 0; channel < a.getNumChannels(); ++channel)
        if (std::memcmp (a.getReadPointer (channel), b.getReadPointer (channel), sizeof (float) * (size_t) a.getNumSamples()) != 0)
            return false;

    return true;
}

// Whether what Phazite's engine plays on a sampler reads its first recording from disk as it plays.
bool readsFromDisk (const Sampler& played)
{
    const auto instrument = played.getInstrument();
    return instrument != nullptr && ! instrument->getSources().empty()
           && dynamic_cast<const phazite::engine::RecordingFile*> (instrument->getSources()[0].get()) != nullptr;
}

// The engine's reading thread, held back before each read of a recording from disk until let go of: a disk too slow. The
// blocks played meanwhile don't wait for it (EnginePlayback::letRecordingsCatchUp).
struct HeldDisk
{
    HeldDisk()
    {
        phazite::setRecordingReadHook ([held = release] (const juce::File&) { held->wait (phazite::test::hangTimeout); });
        phazite::test::EnginePlayback::letRecordingsCatchUp = false;
    }

    ~HeldDisk()
    {
        letGo();
        phazite::setRecordingReadHook (nullptr);
    }

    void letGo()
    {
        release->signal();
        phazite::test::EnginePlayback::letRecordingsCatchUp = true;
    }

    std::shared_ptr<juce::WaitableEvent> release = std::make_shared<juce::WaitableEvent> (true);
};

// Counts its ticks, one every 40 ms: as timers are run (runTimersUntil()) until it has ticked a few times, the session's (at
// 30 Hz) has run as often. For what mustn't happen again: on a busy machine it may check less, but never fails a sound one.
struct Ticks final : private juce::Timer
{
    Ticks() { startTimer (40); }
    ~Ticks() override { stopTimer(); }

    void timerCallback() override { ++count; }

    int count = 0;
};

phazite::sfz::Region makeSfzRegion (int sample)
{
    phazite::sfz::Region region;
    region.sample = sample;
    return region;
}

phazite::RecordingFacts makeFacts (int source, std::int64_t length)
{
    phazite::RecordingFacts facts;
    facts.source = source;
    facts.length = length;
    return facts;
}
} // namespace

//==============================================================================
TEST_CASE ("An SFZ region becomes the device's region, field by field")
{
    auto from = makeSfzRegion (0);
    from.loKey = 40;
    from.hiKey = 52;
    from.loVelocity = 20;
    from.hiVelocity = 90;
    from.root = 45;
    from.keyTrack = 50.0;
    from.tune = 12000.0; // the device keeps it within its range: no second clamp here
    from.volume = -6.0;
    from.pan = -0.5;
    from.velocityTrack = 40.0;
    from.start = 100;
    from.end = 9000;
    from.loopMode = phazite::sfz::LoopMode::sustain;
    from.loopStart = 1000;
    from.loopEnd = 5000;
    from.envelope.delay = 0.1;
    from.envelope.attack = 0.2;
    from.envelope.hold = 0.3;
    from.envelope.decay = 0.4;
    from.envelope.sustain = 25.0;
    from.envelope.release = 0.5;
    from.trigger = phazite::sfz::Trigger::release;
    from.releaseDecay = 3.0;
    from.sequenceLength = 3;
    from.sequencePosition = 2;
    from.loRandom = 0.25;
    from.hiRandom = 0.75;
    from.pedal = phazite::sfz::Pedal::down;

    const auto mapped = phazite::mapSfzRegions ({ from }, { makeFacts (7, 10000) });
    REQUIRE (mapped.regions.size() == 1);
    const auto& to = mapped.regions[0];
    CHECK (to.source == 7);
    CHECK (to.lowKey == 40);
    CHECK (to.highKey == 52);
    CHECK (to.lowVelocity == 20);
    CHECK (to.highVelocity == 90);
    CHECK (to.rootKey == 45);
    CHECK (to.keyTracking == doctest::Approx (50.0));
    CHECK (to.tune == doctest::Approx (12000.0));
    CHECK (to.volume == doctest::Approx (-6.0));
    CHECK (to.pan == doctest::Approx (-0.5));
    CHECK (to.velocityAmount == doctest::Approx (0.4));
    CHECK (to.start == 100);
    CHECK (to.end == 9000);
    CHECK (to.loop == SamplerInstrument::Loop::whileHeld);
    CHECK (to.loopStart == 1000);
    CHECK (to.loopEnd == 5000);
    CHECK_FALSE (to.oneShot);
    CHECK (to.delay == doctest::Approx (0.1));
    CHECK (to.attack == doctest::Approx (0.2));
    CHECK (to.hold == doctest::Approx (0.3));
    CHECK (to.decay == doctest::Approx (0.4));
    CHECK (to.sustain == doctest::Approx (0.25));
    CHECK (to.release == doctest::Approx (0.5));
    CHECK (to.trigger == SamplerInstrument::Trigger::keyUp);
    CHECK (to.decayPerSecond == doctest::Approx (3.0));
    CHECK (to.sequenceLength == 3);
    CHECK (to.sequencePosition == 2);
    CHECK (to.lowChance == doctest::Approx (0.25));
    CHECK (to.highChance == doctest::Approx (0.75));
    CHECK (to.pedal == SamplerInstrument::Pedal::down);
    CHECK (to.group == 0);
    CHECK (to.offBy == 0);
    CHECK (mapped.recordingLeftOut == 0);
    CHECK (mapped.startPastEnd == 0);

    SUBCASE ("Without an end it plays to its recording's end; trigger, pedal and loop at their defaults")
    {
        const auto plain = phazite::mapSfzRegions ({ makeSfzRegion (0) }, { makeFacts (0, 500) });
        REQUIRE (plain.regions.size() == 1);
        CHECK (plain.regions[0].end == SamplerInstrument::Region::toTheEnd);
        CHECK (plain.regions[0].loop == SamplerInstrument::Loop::none);
        CHECK (plain.regions[0].trigger == SamplerInstrument::Trigger::keyDown);
        CHECK (plain.regions[0].pedal == SamplerInstrument::Pedal::any);
        CHECK (plain.regions[0].rootKey == 60);
        CHECK (plain.regions[0].sustain == doctest::Approx (1.0));
        CHECK (plain.regions[0].velocityAmount == doctest::Approx (1.0));
    }

    SUBCASE ("pitch_keycenter=sample takes the file's own note, else 60")
    {
        auto region = makeSfzRegion (0);
        region.rootFromFile = true;
        region.root = 30;
        auto withNote = makeFacts (0, 500);
        withNote.rootKey = 64;
        CHECK (phazite::mapSfzRegions ({ region }, { withNote }).regions[0].rootKey == 64);
        CHECK (phazite::mapSfzRegions ({ region }, { makeFacts (0, 500) }).regions[0].rootKey == 60);
    }

    SUBCASE ("A region without loop_mode loops continuously where its file has a loop, at the file's points")
    {
        auto looped = makeFacts (0, 8000);
        looped.loop = std::pair<std::int64_t, std::int64_t> { 2000, 6000 };
        const auto mapped2 = phazite::mapSfzRegions ({ makeSfzRegion (0) }, { looped });
        CHECK (mapped2.regions[0].loop == SamplerInstrument::Loop::continuous);
        CHECK (mapped2.regions[0].loopStart == 2000);
        CHECK (mapped2.regions[0].loopEnd == 6000);

        // Its own points over the file's; a mode named without points and without a loop in the file: the whole recording.
        auto ownPoints = makeSfzRegion (0);
        ownPoints.loopStart = 100;
        CHECK (phazite::mapSfzRegions ({ ownPoints }, { looped }).regions[0].loopStart == 100);
        CHECK (phazite::mapSfzRegions ({ ownPoints }, { looped }).regions[0].loopEnd == 6000);

        auto continuous = makeSfzRegion (0);
        continuous.loopMode = phazite::sfz::LoopMode::continuous;
        const auto whole = phazite::mapSfzRegions ({ continuous }, { makeFacts (0, 8000) });
        CHECK (whole.regions[0].loop == SamplerInstrument::Loop::continuous);
        CHECK (whole.regions[0].loopStart == 0);
        CHECK (whole.regions[0].loopEnd == 8000);

        // no_loop over the file's loop, and one_shot as the device's oneShot, without a loop.
        auto none = makeSfzRegion (0);
        none.loopMode = phazite::sfz::LoopMode::none;
        CHECK (phazite::mapSfzRegions ({ none }, { looped }).regions[0].loop == SamplerInstrument::Loop::none);

        auto oneShot = makeSfzRegion (0);
        oneShot.loopMode = phazite::sfz::LoopMode::oneShot;
        const auto shot = phazite::mapSfzRegions ({ oneShot }, { looped });
        CHECK (shot.regions[0].oneShot);
        CHECK (shot.regions[0].loop == SamplerInstrument::Loop::none);
    }
}

TEST_CASE ("The groups that cut each other off are numbered from 1, and every other group is none")
{
    // Hi-hats: closed (group 100) cuts open (group 7, off_by 100); group 55 cuts nothing and nothing cuts it; an off_by of a
    // group no region is in names none.
    auto open = makeSfzRegion (0);
    open.group = 7;
    open.offBy = 100;
    auto closed = makeSfzRegion (0);
    closed.group = 100;
    closed.offBy = 7;
    auto alone = makeSfzRegion (0);
    alone.group = 55;
    auto cutByNoone = makeSfzRegion (0);
    cutByNoone.offBy = 9999;
    auto negative = makeSfzRegion (0);
    negative.group = -3;
    negative.offBy = 7;

    const auto mapped = phazite::mapSfzRegions ({ open, closed, alone, cutByNoone, negative }, { makeFacts (0, 100) });
    REQUIRE (mapped.regions.size() == 5);
    CHECK (mapped.regions[0].group == 1);
    CHECK (mapped.regions[0].offBy == 2);
    CHECK (mapped.regions[1].group == 2);
    CHECK (mapped.regions[1].offBy == 1);
    CHECK (mapped.regions[2].group == 0);
    CHECK (mapped.regions[2].offBy == 0);
    CHECK (mapped.regions[3].group == 0);
    CHECK (mapped.regions[3].offBy == 0);
    CHECK (mapped.regions[4].group == 0); // no region's off_by names -3
    CHECK (mapped.regions[4].offBy == 1);
}

TEST_CASE ("A region whose recording was left out, or that starts at or past its end, is counted and not made")
{
    auto pastEnd = makeSfzRegion (0);
    pastEnd.start = 100;
    auto atEnd = makeSfzRegion (0);
    atEnd.start = 99;
    const auto mapped =
        phazite::mapSfzRegions ({ pastEnd, atEnd, makeSfzRegion (1), makeSfzRegion (2) }, { makeFacts (0, 100), makeFacts (-1, 0) });
    CHECK (mapped.regions.size() == 1);
    CHECK (mapped.regions[0].start == 99);
    CHECK (mapped.startPastEnd == 1);
    CHECK (mapped.recordingLeftOut == 2); // its recording left out, and an index past the files
}

//==============================================================================
TEST_CASE ("An instrument is an SFZ file, named relative to a folder it is in and whole elsewhere")
{
    phazite::test::TemporaryFolder temp;
    const auto project = temp.folder.getChildFile ("Project");
    const auto inside = project.getChildFile ("Instruments/Grand/Grand.sfz");
    const auto outside = temp.folder.getChildFile ("Library/Strings.SFZ");

    CHECK (phazite::isInstrumentFile (inside));
    CHECK (phazite::isInstrumentFile (outside));
    CHECK_FALSE (phazite::isInstrumentFile (project.getChildFile ("Grand.wav")));
    CHECK_FALSE (phazite::isInstrumentFile (juce::File()));
    CHECK (phazite::getFileKind (inside) == phazite::FileKind::instrument);
    CHECK (phazite::getFileKind (outside) == phazite::FileKind::instrument);
    CHECK_FALSE (phazite::isClipFile (phazite::FileKind::instrument));

    CHECK (phazite::writeInstrumentPath (inside, project) == juce::String ("Instruments/Grand/Grand.sfz"));
    CHECK (phazite::readInstrumentPath ("Instruments/Grand/Grand.sfz", project) == inside);
    CHECK (phazite::readInstrumentPath (phazite::writeInstrumentPath (outside, project), project) == outside);
    CHECK (phazite::writeInstrumentPath (project.getChildFile ("Grand.wav"), project).isEmpty());
    CHECK (phazite::readInstrumentPath ("Audio/Grand.wav", project) == juce::File());
    CHECK (phazite::readInstrumentPath ("../../outside.sfz", project) == juce::File());
#if JUCE_WINDOWS
    CHECK (phazite::readInstrumentPath ("\\\\server\\share\\Grand.sfz", project) == juce::File());
#endif

    // Dropped on the playlist, it is no clip.
    phazite::test::TestSong song;
    const auto file = writeGrand (song.getSoundsFolder());
    auto& played = *phazite::findSong (song.context);
    CHECK (phazite::importFiles (played, juce::StringArray (file.getFullPathName()), song.firstTrack, {}).empty());
}

TEST_CASE ("An instrument put on a sampler is one undo step that plays it in Instrument mode, its sample kept")
{
    Screen screen;
    auto& song = screen.getSong();
    const auto sampleName = phazite::getSampleName (song, screen.sampler);
    const auto grand = writeGrand (screen.temp.folder);

    phazite::test::UndoCheck undo (song);
    undo.check ("put on", [&] { REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, grand)); });
    CHECK (screen.describeUndo() == juce::String ("Undo Put Grand on the Sampler"));
    CHECK (phazite::getValueSetByHand (song, { screen.sampler, "mode" }) == 3.0f);
    CHECK (phazite::getSampleName (song, screen.sampler) == sampleName);
    CHECK (phazite::findSamplerInstrument (song, screen.sampler) == grand);
    CHECK (screen.getSaved (phazite::schema::samplerInstrument) == phazite::writeSongPath (grand, song.getFile().getParentDirectory()));

    // Nothing copied into the project.
    CHECK_FALSE (song.getFile().getParentDirectory().getChildFile ("Audio").getChildFile ("low.wav").exists());
    CHECK (song.getFile().getParentDirectory().findChildFiles (juce::File::findFiles, true, "*.sfz").isEmpty());

    SUBCASE ("Not on another device, nor a file that isn't an instrument's")
    {
        const auto effect = screen.song.addEffect (screen.song.firstTrack, "phaziteDelay");
        const auto steps = screen.describeUndo();
        CHECK_FALSE (phazite::setSamplerInstrument (song, effect, grand));
        CHECK_FALSE (phazite::setSamplerInstrument (song, screen.sampler, grand.getSiblingFile ("samples/low.wav")));
        CHECK (screen.describeUndo() == steps);
    }

    SUBCASE ("Taken off as one undo step; nothing for a sampler that names none")
    {
        undo.check ("taken off", [&] { phazite::clearSamplerInstrument (song, screen.sampler); });
        CHECK (screen.describeUndo() == juce::String ("Undo Take the Instrument off the Sampler"));
        CHECK (phazite::findSamplerInstrument (song, screen.sampler) == juce::File());
        CHECK (phazite::getSampleName (song, screen.sampler) == sampleName);

        const auto steps = screen.describeUndo();
        phazite::clearSamplerInstrument (song, screen.sampler);
        CHECK (screen.describeUndo() == steps);
    }

    SUBCASE ("Taken off, what it is called is its sample again, one that came with Phazite too")
    {
        CHECK (phazite::findDevice (song, screen.sampler)->name == juce::String ("Grand"));
        phazite::setFactorySample (song, screen.sampler, 1);
        REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, grand));
        phazite::clearSamplerInstrument (song, screen.sampler);
        CHECK (phazite::findDevice (song, screen.sampler)->name == phazite::getSampleName (song, screen.sampler));
    }
}

//==============================================================================
TEST_CASE ("An instrument loads in the background, and the sampler plays it once it arrives")
{
    Screen screen;
    auto& song = screen.getSong();
    const auto grand = writeGrand (screen.temp.folder);
    CHECK (screen.getInfo().state == InstrumentInfo::State::none);

    REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, grand));
    const auto info = screen.waitForInstrument();
    REQUIRE (info.state == InstrumentInfo::State::loaded);
    CHECK (info.name == juce::String ("Grand"));
    CHECK (info.file == grand);
    CHECK (info.filesDone == 4);
    CHECK (info.filesInAll == 4);
    CHECK (info.recordings == 3);
    CHECK (info.bytes == 3 * (std::int64_t) (0.3 * 44100.0) * (std::int64_t) sizeof (float));
    REQUIRE (info.regions.size() == 3);
    CHECK (info.regions[1].lowKey == 55);
    CHECK (info.regions[1].highKey == 66);
    CHECK (info.leftOutLoading.total() == 0);
    CHECK (info.notFoundCount == 0);
    REQUIRE (info.unread.size() == 1);
    CHECK (info.unread[0].name == "cutoff");

    const auto* played = screen.getPlayed().getInstrument();
    REQUIRE (played != nullptr);
    CHECK (played->getRegions().size() == 3);
    CHECK (played->getRegions()[2].rootKey == 72);
    CHECK (played->getRegions()[0].release == doctest::Approx (0.2));
}

TEST_CASE ("The message thread waits for nothing while an instrument loads, and a render started meanwhile says why it can't")
{
    Screen screen;
    auto& song = screen.getSong();
    const auto grand = writeGrand (screen.temp.folder);
    HeldLoads held;

    REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, grand));
    REQUIRE (phazite::test::runTimersUntil ([&held] { return held.entered.load(); }));
    const auto info = screen.getInfo();
    CHECK (info.state == InstrumentInfo::State::loading);
    CHECK (info.filesDone == 0);
    CHECK (info.filesInAll == 1);
    CHECK (phazite::getInstrumentsLoading (screen.song.context) == juce::StringArray ("Grand"));
    CHECK (screen.getPlayed().getInstrument() == nullptr);

    phazite::test::TestProgressHost host;
    screen.song.addNote (screen.song.addMidiClip (screen.song.firstTrack, 0.0, 4.0), 60, 0.0, 1.0);
    screen.song.context.getSongSelection().selectOnly (screen.song.firstTrack);
    phazite::toggleFreeze (screen.song.context, host);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&host] { return ! host.finished.isEmpty(); }));
    INFO (host.finished[0]);
    CHECK (host.finished[0].contains ("Grand is still loading"));
    CHECK_FALSE (phazite::isFrozen (screen.song.context, screen.song.firstTrack));

    held.letGo();
    CHECK (screen.waitForInstrument().state == InstrumentInfo::State::loaded);
    CHECK (phazite::getInstrumentsLoading (screen.song.context).isEmpty());
}

TEST_CASE ("An instrument let go of while it loads stops between its files, and closing its project waits for none")
{
    const auto loadsBefore = phazite::countInstrumentLoadsAlive();
    phazite::test::TemporaryFolder temp;
    const auto grand = writeGrand (temp.folder);
    HeldLoads held;
    std::uint64_t readBefore = 0;

    {
        Screen screen;
        REQUIRE (phazite::setSamplerInstrument (screen.getSong(), screen.sampler, grand));
        REQUIRE (phazite::test::runTimersUntil ([&held] { return held.entered.load(); }));
        CHECK (phazite::countInstrumentLoadsAlive() == loadsBefore + 1);
        readBefore = phazite::countInstrumentFilesRead();
    } // the project closes with its load held

    held.letGo();
    REQUIRE (phazite::test::runTimersUntil ([loadsBefore] { return phazite::countInstrumentLoadsAlive() == loadsBefore; }));
    CHECK (phazite::countInstrumentFilesRead() == readBefore);
}

TEST_CASE ("Samplers that name the same instrument, in one song or two, share one load; an Undo and a Redo read it no more")
{
    Screen screen;
    auto& song = screen.getSong();
    const auto grand = writeGrand (screen.temp.folder);
    const auto readBefore = phazite::countInstrumentFilesRead();

    REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, grand));
    REQUIRE (screen.waitForInstrument().state == InstrumentInfo::State::loaded);
    CHECK (phazite::countInstrumentFilesRead() == readBefore + 4);

    // Undone, no sampler names it: kept a while, so that the Redo plays it again at once.
    phazite::undo (song);
    CHECK (phazite::getInstrumentsLoading (song).isEmpty()); // the session's loads in step with the song
    CHECK (screen.getInfo().state == InstrumentInfo::State::none);
    phazite::redo (song);
    REQUIRE (screen.waitForInstrument().state == InstrumentInfo::State::loaded);
    CHECK (phazite::countInstrumentFilesRead() == readBefore + 4);

    const auto second = screen.song.setInstrument (screen.song.addTrack ("Second"), Sampler::typeID);
    REQUIRE (phazite::setSamplerInstrument (song, second, grand));
    REQUIRE (screen.waitForInstrument (second).state == InstrumentInfo::State::loaded);
    const auto* first = screen.getPlayed().getInstrument();
    CHECK (screen.getPlayed (second).getInstrument() == first);
    CHECK (phazite::countInstrumentFilesRead() == readBefore + 4);

    // Another project's sampler: the same load too (the engine plays one project at a time, so the first project's
    // instrument is the one kept from it, which its loads still hold).
    Screen other;
    REQUIRE (phazite::setSamplerInstrument (other.getSong(), other.sampler, grand));
    REQUIRE (other.waitForInstrument().state == InstrumentInfo::State::loaded);
    CHECK (other.getPlayed().getInstrument() == first);
    CHECK (phazite::countInstrumentFilesRead() == readBefore + 4);
}

TEST_CASE (
    "A sound file is found by its name in another case; one not found, not sound, too large or outside the folder is left out, listed and told once")
{
    Screen screen;
    auto& song = screen.getSong();
    const auto folder = screen.temp.folder.getChildFile ("Library/Drums/Kit"); // its tree: Library (sfz::findFileInTree())
    writeTone (folder.getChildFile ("samples/low.wav"), 130.81, 0.2);
    writeText (folder.getChildFile ("noise.wav"), "not a sound at all");

    // At 50 Hz, its 30,870 samples last past ten minutes: read from disk as it plays, it keeps a chunk of 8,192 samples
    // (32 KB), which takes the instrument past what it may keep here, 50,000 bytes (low.wav keeps 35,280).
    const auto slow = writeTone (folder.getChildFile ("slow.wav"), 1.0, 0.7);
    phazite::test::writeWavRate (slow, 50);
    const MostBytes most (50000);

    // Outside the instrument's tree, through a link in its folder.
    const auto away = screen.temp.folder.getChildFile ("Away");
    writeTone (away.getChildFile ("far.wav"), 440.0, 0.2);
    const auto linked = phazite::test::linkFolder (folder.getChildFile ("far"), away);

    const auto kit = writeText (folder.getChildFile ("Kit.sfz"), juce::String ("<region> sample=Samples/LOW.WAV key=36\n"
                                                                               "<region> sample=missing")
                                                                     + juce::String::charToString ((juce::juce_wchar) 0x202e)
                                                                     + ".wav key=37\n"
                                                                       "<region> sample=noise.wav key=38\n"
                                                                       "<region> sample=slow.wav key=39\n"
                                                                       "<region> sample=far/far.wav key=40\n");
    screen.catchNotices();
    REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, kit));
    const auto info = screen.waitForInstrument();

    REQUIRE (info.state == InstrumentInfo::State::loaded);
    INFO ("linked " << linked << ", not found " << info.leftOutLoading.notFound << ", not sound " << info.leftOutLoading.notSound
                    << ", too large " << info.leftOutLoading.tooLarge << ", outside " << info.leftOutLoading.outsideFolder);
    CHECK (info.recordings == 1);
    REQUIRE (info.regions.size() == 1);
    CHECK (info.regions[0].lowKey == 36);
    CHECK (info.leftOutLoading.notFound == 1);
    CHECK (info.leftOutLoading.notSound == 1);
    CHECK (info.leftOutLoading.tooLarge == 1);
    CHECK (info.leftOutLoading.outsideFolder == (linked ? 1 : 0));
    CHECK (info.notFoundCount == (linked ? 1 : 2));
    REQUIRE (! info.notFound.empty());
    CHECK (info.notFound[0] == juce::String ("missing.wav")); // the bidirectional mark taken out

    REQUIRE (phazite::test::runTimersUntil ([&screen] { return ! screen.notices.isEmpty(); }));
    CHECK (screen.notices
           == juce::StringArray (
               "An instrument was loaded without some of its recordings: \"Kit\" was loaded without 4 of its 5 recordings."));

    // Told once: not again as an Undo and a Redo bring it back, nor for another sampler that names it.
    phazite::undo (song);
    phazite::redo (song);
    const auto second = screen.song.setInstrument (screen.song.addTrack ("Second"), Sampler::typeID);
    REQUIRE (phazite::setSamplerInstrument (song, second, kit));
    screen.waitForInstrument (second);
    CHECK (screen.notices.size() == 1);
}

TEST_CASE ("Two sound files whose names differ only in case leave out the region that names neither exactly")
{
    phazite::test::TemporaryFolder temp;
    const auto folder = temp.folder.getChildFile ("Alike");
    writeTone (folder.getChildFile ("hit.wav"), 200.0, 0.1);
    writeTone (folder.getChildFile ("HIT.wav"), 300.0, 0.1);

    if (folder.findChildFiles (juce::File::findFiles, false).size() < 2)
        return; // a file system that doesn't tell names apart by case: there is one file

    Screen screen;
    const auto sfz = writeText (folder.getChildFile ("Alike.sfz"), "<region> sample=Hit.wav\n<region> sample=hit.wav\n");
    REQUIRE (phazite::setSamplerInstrument (screen.getSong(), screen.sampler, sfz));
    const auto info = screen.waitForInstrument();
    CHECK (info.leftOutLoading.namesAlike == 1);
    CHECK (info.recordings == 1);
}

TEST_CASE ("An instrument whose text can't be read fails with why, plays nothing and is told once")
{
    Screen screen;
    const auto broken = screen.temp.folder.getChildFile ("Broken.sfz");
    const char bytes[] = { '<', 'r', 'e', 'g', 'i', 'o', 'n', '>', 0, 1, 2 };
    REQUIRE (broken.replaceWithData (bytes, sizeof (bytes)));
    screen.catchNotices();

    REQUIRE (phazite::setSamplerInstrument (screen.getSong(), screen.sampler, broken));
    const auto info = screen.waitForInstrument();
    CHECK (info.state == InstrumentInfo::State::failed);
    CHECK (info.problem == phazite::sfz::Problem::notText);
    CHECK (screen.getPlayed().getInstrument() == nullptr);
    REQUIRE (phazite::test::runTimersUntil ([&screen] { return ! screen.notices.isEmpty(); }));
    CHECK (screen.notices == juce::StringArray ("An instrument couldn't be read: \"Broken\" couldn't be read: it isn't text."));

    // One that isn't there at all.
    const auto gone = screen.temp.folder.getChildFile ("Gone.sfz");
    phazite::setSamplerInstrument (screen.getSong(), screen.sampler, gone);
    const auto missing = screen.waitForInstrument();
    CHECK (missing.state == InstrumentInfo::State::failed);
    CHECK (missing.problem == phazite::sfz::Problem::fileMissing);
}

TEST_CASE ("Reloading an instrument reads its files again as they are now, and is no undo step")
{
    Screen screen;
    auto& song = screen.getSong();
    const auto grand = writeGrand (screen.temp.folder);
    REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, grand));
    REQUIRE (screen.waitForInstrument().regions.size() == 3);
    const auto* before = screen.getPlayed().getInstrument();
    const auto steps = screen.describeUndo();

    writeText (grand, "<region> sample=samples/mid.wav\n");
    phazite::reloadSamplerInstrument (song, screen.sampler);
    REQUIRE (phazite::test::runTimersUntil (
        [&]
        {
            const auto* now = screen.getPlayed().getInstrument();
            return now != nullptr && now != before && now->getRegions().size() == 1;
        }));
    CHECK (screen.getInfo().regions.size() == 1);
    CHECK (screen.getPlayed().getInstrument()->getRegions().size() == 1);
    CHECK (screen.describeUndo() == steps);
}

TEST_CASE ("An instrument added from the browser plays on a track of its own named after it, as one undo step")
{
    Screen screen;
    auto& song = screen.getSong();
    const auto grand = writeGrand (screen.temp.folder);
    const auto tracksBefore = phazite::getTrackIDs (song).size();

    phazite::test::UndoCheck undo (song);
    phazite::DeviceID added;
    undo.check ("added", [&] { added = phazite::addInstrumentTrack (screen.song.context, grand, {}); });
    REQUIRE (added.isValid());
    CHECK (screen.describeUndo() == juce::String ("Undo Add Grand"));
    CHECK (phazite::getTrackIDs (song).size() == tracksBefore + 1);

    const auto track = phazite::getDeviceChannel (song, added);
    CHECK (phazite::getTrackName (song, track) == juce::String ("Grand"));
    CHECK (phazite::isSampler (song, added));
    CHECK (phazite::getValueSetByHand (song, { added, "mode" }) == 3.0f);
    CHECK (phazite::findSamplerInstrument (song, added) == grand);
    CHECK (screen.song.context.getSongSelection().isSelected (track)); // as a dropped instrument preset's new track is
    CHECK (screen.waitForInstrument (added).state == InstrumentInfo::State::loaded);

    // On a track: in place of its instrument.
    undo.check ("on a track", [&] { added = phazite::addInstrumentTrack (screen.song.context, grand, screen.song.firstTrack); });
    CHECK (phazite::getDeviceChannel (song, added) == screen.song.firstTrack);
    CHECK (phazite::getInstrument (song, screen.song.firstTrack) == added);
    CHECK (phazite::getTrackIDs (song).size() == tracksBefore + 1);

    // Not for a file that isn't one.
    CHECK_FALSE (phazite::addInstrumentTrack (screen.song.context, grand.getSiblingFile ("samples/low.wav"), {}).isValid());
}

TEST_CASE ("A project names its instrument where it is, and loads it again as it opens")
{
    Screen screen;
    const auto project = screen.getSong().getFile().getParentDirectory();
    const auto inside = writeGrand (project.getChildFile ("Instruments"));
    REQUIRE (phazite::setSamplerInstrument (screen.getSong(), screen.sampler, inside));
    CHECK (screen.getSaved (phazite::schema::samplerInstrument) == juce::String ("Instruments/Grand/Grand.sfz"));

    screen.song.reopen();
    CHECK (phazite::findSamplerInstrument (screen.getSong(), screen.sampler) == inside);
    CHECK (screen.waitForInstrument().state == InstrumentInfo::State::loaded);
}

TEST_CASE ("A project whose instrument leads elsewhere, or isn't an SFZ file, opens with none")
{
    Screen screen;
    const auto projectFile = screen.getSong().getFile();
    const auto name = [&screen] (const juce::String& path)
    {
        {
            auto& song = screen.getSong(); // another song after each reopening
            const phazite::UndoStep step (song, "Name");
            phazite::setDeviceSound (song, screen.sampler, phazite::schema::samplerInstrument, path);
        }

        screen.song.reopen();
        return phazite::findSamplerInstrument (screen.getSong(), screen.sampler);
    };

    CHECK (name ("Instruments/Grand.sfz") == projectFile.getSiblingFile ("Instruments/Grand.sfz")); // not there: kept
    CHECK (screen.getSaved (phazite::schema::samplerInstrument) == juce::String ("Instruments/Grand.sfz"));
    CHECK (name ("Audio/Notes.txt") == juce::File());
    CHECK (screen.getSaved (phazite::schema::samplerInstrument).isEmpty());
    CHECK (name ("//server/share/Grand.sfz") == juce::File());
    CHECK (screen.getSaved (phazite::schema::samplerInstrument).isEmpty());
    CHECK (name ("../../../Grand.sfz") == juce::File());
    CHECK (screen.getSaved (phazite::schema::samplerInstrument).isEmpty());
}

TEST_CASE ("A sampler's preset names its instrument from the preset's folder, or whole, and copies nothing")
{
    Screen screen;
    auto& song = screen.getSong();
    const auto presets = screen.temp.folder.getChildFile ("Presets");
    const auto beside = writeGrand (presets);
    REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, beside));

    const auto preset = presets.getChildFile ("Piano.phazitepreset");
    REQUIRE (phazite::saveDevicePreset (screen.song.context, screen.sampler, preset));
    CHECK (preset.loadFileAsString().contains ("\"Grand/Grand.sfz\""));
    CHECK_FALSE (presets.getChildFile ("Piano Sounds").exists());

    // Elsewhere: named whole, from the home folder where it is under it, the path read back the same.
    const auto elsewhere = writeGrand (screen.temp.folder.getChildFile ("Library"));
    REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, elsewhere));
    const auto second = presets.getChildFile ("Elsewhere.phazitepreset");
    REQUIRE (phazite::saveDevicePreset (screen.song.context, screen.sampler, second));
    CHECK_FALSE (presets.getChildFile ("Elsewhere Sounds").exists());
    const auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory);

    if (elsewhere.isAChildOf (home))
        CHECK_FALSE (second.loadFileAsString().contains (home.getFullPathName().replaceCharacter ('\\', '/')));

    // Into another project's sampler: named where it is, nothing copied in.
    Screen other;
    REQUIRE (phazite::loadPresetInto (other.song.context, other.sampler, preset));
    const auto loaded = phazite::getInstrument (other.getSong(), other.song.firstTrack);
    CHECK (phazite::findSamplerInstrument (other.getSong(), loaded) == beside);
    CHECK (other.getSong().getFile().getParentDirectory().findChildFiles (juce::File::findFiles, true, "*.wav").isEmpty());
    CHECK (other.waitForInstrument (loaded).state == InstrumentInfo::State::loaded);

    REQUIRE (phazite::loadPresetInto (other.song.context, loaded, second));
    const auto again = phazite::getInstrument (other.getSong(), other.song.firstTrack);
    CHECK (phazite::findSamplerInstrument (other.getSong(), again) == elsewhere);

    // One that isn't there stays named, and its load says so.
    const auto gone = presets.getChildFile ("Gone.phazitepreset");
    REQUIRE (gone.replaceWithText (preset.loadFileAsString().replace ("Grand/Grand.sfz", "Gone/Gone.sfz")));
    REQUIRE (phazite::loadPresetInto (other.song.context, again, gone));
    const auto missing = phazite::getInstrument (other.getSong(), other.song.firstTrack);
    CHECK (phazite::findSamplerInstrument (other.getSong(), missing) == presets.getChildFile ("Gone/Gone.sfz"));
    other.catchNotices();
    CHECK (other.waitForInstrument (missing).problem == phazite::sfz::Problem::fileMissing);
    REQUIRE (phazite::test::runTimersUntil ([&other] { return ! other.notices.isEmpty(); }));
    CHECK (other.notices == juce::StringArray ("An instrument couldn't be read: \"Gone\" couldn't be read: the file isn't there."));
}

//==============================================================================
TEST_CASE ("An instrument in the packs' folder is named by its pack, read back from another computer's packs, and refused "
           "where it climbs out")
{
    phazite::test::TemporaryFolder temp;
    const auto packs = temp.folder.getChildFile ("Packs");
    const auto project = temp.folder.getChildFile ("Project");
    const auto grand = packs.getChildFile ("Phazite Grand Piano/Grand Piano.sfz");
    const auto deeper = packs.getChildFile ("Phazite Grand Piano/Extra/Felt Piano.sfz");

    {
        // While no packs' folder is set, the pack's form names nothing, and a file there is named as any other.
        const phazite::test::PacksFolderForTests none ({});
        CHECK (phazite::readInstrumentPath (phazite::test::pianoInstrumentPath, project) == juce::File());
        CHECK_FALSE (phazite::writeInstrumentPath (grand, project).startsWith ("pack:"));
    }

    const phazite::test::PacksFolderForTests set (packs);
    CHECK (phazite::getPacksFolder() == packs);
    CHECK (phazite::writeInstrumentPath (grand, project) == phazite::test::pianoInstrumentPath);
    CHECK (phazite::writeInstrumentPath (deeper, project) == juce::String ("pack:Phazite Grand Piano/Extra/Felt Piano.sfz"));
    CHECK (phazite::readInstrumentPath (phazite::test::pianoInstrumentPath, project) == grand);
    CHECK (phazite::readInstrumentPath (phazite::test::pianoInstrumentPath, {}) == grand); // from any folder
    CHECK (phazite::findInstrumentPack (phazite::test::pianoInstrumentPath) == phazite::test::pianoPackName);
    CHECK (phazite::findInstrumentPack ("Instruments/Grand.sfz").isEmpty());
    CHECK (phazite::writeInstrumentPath (packs.getChildFile ("Phazite Grand Piano/Samples/C4.wav"), project).isEmpty());

    // Another computer's packs, wherever they are.
    {
        const auto otherPacks = temp.folder.getChildFile ("Elsewhere/Packs");
        const phazite::test::PacksFolderForTests other (otherPacks);
        CHECK (phazite::readInstrumentPath (phazite::test::pianoInstrumentPath, project)
               == otherPacks.getChildFile ("Phazite Grand Piano/Grand Piano.sfz"));
    }

    // Judged by its text alone: never out of its pack, never a full or network path.
    for (const auto* refused :
         { "pack:Grand Piano.sfz", "pack:../Grand Piano.sfz", "pack:Phazite Grand Piano/../../Grand.sfz",
           "pack:Phazite Grand Piano/../Other/Grand.sfz", "pack:/Phazite Grand Piano/Grand.sfz", "pack://server/share/Grand.sfz",
           "pack:\\\\server\\share\\Grand.sfz", "pack:C:/Packs/Grand.sfz", "pack:Phazite Grand Piano\\Grand.sfz",
           "pack:Phazite Grand Piano//Grand.sfz", "pack:Phazite Grand Piano/./Grand.sfz", "pack:~/Grand Piano/Grand.sfz",
           "pack:../../Grand.sfz", "pack:Phazite Grand Piano/.. /Grand.sfz", "pack:", "pack:Phazite Grand Piano/" })
    {
        CAPTURE (refused);
        CHECK_FALSE (phazite::isPackInstrumentPath (refused));
        CHECK (phazite::readInstrumentPath (refused, project) == juce::File());
        CHECK (phazite::findInstrumentPack (refused).isEmpty());
    }

    CHECK (phazite::isPackInstrumentPath (phazite::test::pianoInstrumentPath));
    CHECK (phazite::readInstrumentPath ("pack:Phazite Grand Piano/Grand Piano.txt", project) == juce::File());
}

TEST_CASE ("A sampler given an instrument in a pack names it by its pack, and its project opens on another computer's packs")
{
    Screen screen;
    const auto packs = screen.temp.folder.getChildFile ("Packs");
    const phazite::test::PacksFolderForTests set (packs);
    phazite::test::writePianoPack (packs.getChildFile (phazite::test::pianoPackName));
    const auto grand = packs.getChildFile ("Phazite Grand Piano/Grand Piano.sfz");

    REQUIRE (phazite::setSamplerInstrument (screen.getSong(), screen.sampler, grand));
    CHECK (screen.getSaved (phazite::schema::samplerInstrument) == phazite::test::pianoInstrumentPath);
    CHECK (screen.waitForInstrument().state == InstrumentInfo::State::loaded);

    // Opened where the packs are elsewhere, with the pack not installed there: named the same, its file not found.
    const auto otherPacks = screen.temp.folder.getChildFile ("Other Packs");
    const phazite::test::PacksFolderForTests other (otherPacks);
    screen.song.reopen();
    CHECK (screen.getSaved (phazite::schema::samplerInstrument) == phazite::test::pianoInstrumentPath);
    CHECK (phazite::findSamplerInstrument (screen.getSong(), screen.sampler)
           == otherPacks.getChildFile ("Phazite Grand Piano/Grand Piano.sfz"));
    CHECK (screen.waitForInstrument().problem == phazite::sfz::Problem::fileMissing);

    // A project naming one that climbs out of its pack opens with none.
    {
        auto& song = screen.getSong();
        const phazite::UndoStep step (song, "Name");
        phazite::setDeviceSound (song, screen.sampler, phazite::schema::samplerInstrument, "pack:Phazite Grand Piano/../../Grand.sfz");
    }

    screen.song.reopen();
    CHECK (screen.getSaved (phazite::schema::samplerInstrument).isEmpty());
}

TEST_CASE ("A preset of a sampler playing a pack's instrument names it by its pack, and says which pack it needs where it is "
           "missing")
{
    Screen screen;
    const auto packs = screen.temp.folder.getChildFile ("Packs");
    const phazite::test::PacksFolderForTests set (packs);
    phazite::test::writePianoPack (packs.getChildFile (phazite::test::pianoPackName));
    REQUIRE (phazite::setSamplerInstrument (screen.getSong(), screen.sampler, packs.getChildFile ("Phazite Grand Piano/Grand Piano.sfz")));

    const auto preset = screen.temp.folder.getChildFile ("Presets/Grand Piano.phazitepreset");
    REQUIRE (phazite::saveDevicePreset (screen.song.context, screen.sampler, preset));
    CHECK (preset.loadFileAsString().contains ("\"" + phazite::test::pianoInstrumentPath + "\""));
    REQUIRE (phazite::readPresetInfo (preset).has_value());
    CHECK (phazite::readPresetInfo (preset)->pack == phazite::test::pianoPackName);
    CHECK (phazite::findPackMissingFor (preset).isEmpty()); // installed here

    // A preset of no pack needs none.
    const auto grand = writeGrand (screen.temp.folder.getChildFile ("Library"));
    REQUIRE (phazite::setSamplerInstrument (screen.getSong(), screen.sampler, grand));
    const auto own = screen.temp.folder.getChildFile ("Presets/Own.phazitepreset");
    REQUIRE (phazite::saveDevicePreset (screen.song.context, screen.sampler, own));
    CHECK (phazite::readPresetInfo (own)->pack.isEmpty());
    CHECK (phazite::findPackMissingFor (own).isEmpty());

    // Nor does one of Phazite's own instruments, but one beside it from a pack does.
    const auto both =
        writeText (screen.temp.folder.getChildFile ("Presets/Both.phazitepreset"),
                   R"({ "kind": "container", "container": { "name": "Two Pianos", "instrument": true, "chains": [ { "devices": [
                                 { "sounds": { "instrument": "pack:Phazite/Piano.phaziteinstrument" } }, { "sounds": { "instrument": ")"
                       + juce::String (phazite::test::pianoInstrumentPath) + R"(" } } ] } ] } })");
    REQUIRE (phazite::readPresetInfo (both).has_value());
    CHECK (phazite::readPresetInfo (both)->pack == phazite::test::pianoPackName);

    // Where the packs are elsewhere and it isn't installed: the pack is missing; loaded anyway, it names the pack's form.
    const phazite::test::PacksFolderForTests other (screen.temp.folder.getChildFile ("Other Packs"));
    CHECK (phazite::findPackMissingFor (preset) == phazite::test::pianoPackName);
    CHECK (phazite::findPackMissingFor (both) == phazite::test::pianoPackName);
    REQUIRE (phazite::loadPresetInto (screen.song.context, screen.sampler, preset));
    const auto loaded = phazite::getInstrument (screen.getSong(), screen.song.firstTrack);
    CHECK (phazite::test::copyDevice (screen.getSong(), loaded)
               .getChildWithName (phazite::schema::SOUNDS)[phazite::schema::samplerInstrument]
               .toString()
           == phazite::test::pianoInstrumentPath);
}

TEST_CASE ("The sampler's editor reaches its instrument through its handle")
{
    Screen screen;
    const auto grand = writeGrand (screen.temp.folder);
    const auto handle = phazite::makeDeviceHandle (screen.getSong(), screen.sampler);

    CHECK (phazite::getInstrumentInfo (handle).state == InstrumentInfo::State::none);
    CHECK_FALSE (handle.setInstrument (grand.getSiblingFile ("samples/low.wav")));
    REQUIRE (handle.setInstrument (grand));
    CHECK (screen.describeUndo() == juce::String ("Undo Put Grand on the Sampler"));
    CHECK (phazite::getInstrumentInfo (handle).name == juce::String ("Grand"));
    CHECK (screen.waitForInstrument().state == InstrumentInfo::State::loaded);
    CHECK (phazite::getInstrumentInfo (handle).state == InstrumentInfo::State::loaded);

    const auto version = phazite::getInstrumentLoadsVersion();
    phazite::reloadInstrument (handle);
    CHECK (phazite::getInstrumentLoadsVersion() != version); // what shows it polls this, and asks again
    CHECK (screen.waitForInstrument().state == InstrumentInfo::State::loaded);

    handle.clearInstrument();
    CHECK (screen.describeUndo() == juce::String ("Undo Take the Instrument off the Sampler"));
    CHECK (phazite::getInstrumentInfo (handle).state == InstrumentInfo::State::none);
}

//==============================================================================
TEST_CASE ("A path's piece is found among a folder's names by its own name, else by the one name the same in another case")
{
    const phazite::FolderNames names ({ "Samples", "kick.wav", "KICK.WAV", "Snare.wav", "hat.WAV" });
    using Kind = phazite::FolderNames::Found::Kind;

    // Its own name first, even where others are the same in another case.
    CHECK (names.find ("kick.wav").kind == Kind::one);
    CHECK (names.find ("kick.wav").name == juce::String ("kick.wav"));
    CHECK (names.find ("Samples").name == juce::String ("Samples"));

    // Else the one name the same in another case.
    CHECK (names.find ("samples").kind == Kind::one);
    CHECK (names.find ("samples").name == juce::String ("Samples"));
    CHECK (names.find ("SNARE.WAV").name == juce::String ("Snare.wav"));
    CHECK (names.find ("Hat.wav").name == juce::String ("hat.WAV"));

    // Two the same in another case, neither its own: alike; none at all: none.
    CHECK (names.find ("Kick.wav").kind == Kind::alike);
    CHECK (names.find ("ride.wav").kind == Kind::none);
    CHECK (phazite::FolderNames ({}).find ("a").kind == Kind::none);
}

TEST_CASE ("Loads are shared by a file's real path, compared as the file system compares names")
{
    CHECK (phazite::makeInstrumentKey ("C:/Library/Grand/Grand.sfz", true)
           == phazite::makeInstrumentKey ("c:/library/GRAND/grand.SFZ", true));
    CHECK (phazite::makeInstrumentKey ("/library/Grand.sfz", false) != phazite::makeInstrumentKey ("/library/grand.sfz", false));
    CHECK (phazite::makeInstrumentKey ("/library/Grand.sfz", false) == phazite::makeInstrumentKey ("/library/Grand.sfz", false));

    Screen screen;
    auto& song = screen.getSong();
    const auto grand = writeGrand (screen.temp.folder);
    REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, grand));
    REQUIRE (screen.waitForInstrument().state == InstrumentInfo::State::loaded);
    const auto* played = screen.getPlayed().getInstrument();
    const auto readBefore = phazite::countInstrumentFilesRead();

    // By its name in another case, where the system finds it so.
    if (const auto otherCase = grand.getParentDirectory().getChildFile ("GRAND.SFZ"); otherCase.existsAsFile())
    {
        const auto second = screen.song.setInstrument (screen.song.addTrack ("Second"), Sampler::typeID);
        REQUIRE (phazite::setSamplerInstrument (song, second, otherCase));
        REQUIRE (screen.waitForInstrument (second).state == InstrumentInfo::State::loaded);
        CHECK (screen.getPlayed (second).getInstrument() == played);
        CHECK (phazite::countInstrumentFilesRead() == readBefore);
    }

    // Through a folder that links to its own.
    if (const auto linked = screen.temp.folder.getChildFile ("Linked"); phazite::test::linkFolder (linked, grand.getParentDirectory()))
    {
        const auto third = screen.song.setInstrument (screen.song.addTrack ("Third"), Sampler::typeID);
        REQUIRE (phazite::setSamplerInstrument (song, third, linked.getChildFile ("Grand.sfz")));
        REQUIRE (screen.waitForInstrument (third).state == InstrumentInfo::State::loaded);
        CHECK (screen.getPlayed (third).getInstrument() == played);
        CHECK (phazite::countInstrumentFilesRead() == readBefore);
    }
}

TEST_CASE ("An instrument let go of and no longer kept stops before it reads its recordings; what is kept is bounded")
{
    Screen screen;
    auto& song = screen.getSong();
    juce::Array<juce::File> instruments;

    for (const auto* name : { "A", "B", "C", "D" })
        instruments.add (writeGrand (screen.temp.folder.getChildFile (name)));

    const auto loadsBefore = phazite::countInstrumentLoadsAlive();

    {
        WatchedLoads watched;

        // A named and undone, then B and C each named and undone, then D: B and C are the last two let go of, kept; A goes.
        for (int i = 0; i < 3; ++i)
        {
            REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, instruments[i]));
            screen.getInfo(); // the session takes it in
            phazite::undo (song);
            screen.getInfo();
        }

        REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, instruments[3]));
        screen.getInfo();
        watched.letGo();

        REQUIRE (screen.waitForInstrument().state == InstrumentInfo::State::loaded);
        REQUIRE (phazite::test::runTimersUntil (
            [&]
            {
                return watched.countIn (instruments[1].getParentDirectory()) == 4
                       && watched.countIn (instruments[2].getParentDirectory()) == 4;
            }));
        REQUIRE (phazite::test::runTimersUntil ([&] { return phazite::countInstrumentLoadsAlive() == loadsBefore + 3; }));
        CHECK (watched.countIn (instruments[0].getParentDirectory()) <= 1); // its text's file passed on, nothing read
    }

    // Past the bytes kept, what is let go of isn't kept at all (B and C no more, nor D now): freed, and read again for a Redo.
    const KeptBytes kept (0);
    const auto readBefore = phazite::countInstrumentFilesRead();
    phazite::undo (song);
    screen.getInfo();
    REQUIRE (phazite::test::runTimersUntil ([&] { return phazite::countInstrumentLoadsAlive() == loadsBefore; }));
    phazite::redo (song);
    REQUIRE (screen.waitForInstrument().state == InstrumentInfo::State::loaded);
    CHECK (phazite::countInstrumentFilesRead() == readBefore + 4);
}

TEST_CASE ("Reload pressed twice while the first reload still loads reads the instrument once")
{
    Screen screen;
    auto& song = screen.getSong();
    const auto grand = writeGrand (screen.temp.folder);
    REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, grand));
    REQUIRE (screen.waitForInstrument().state == InstrumentInfo::State::loaded);
    const auto* before = screen.getPlayed().getInstrument();
    const auto loadsBefore = phazite::countInstrumentLoadsAlive();

    WatchedLoads watched;
    phazite::reloadSamplerInstrument (song, screen.sampler);
    phazite::reloadSamplerInstrument (song, screen.sampler);
    watched.letGo();

    REQUIRE (phazite::test::runTimersUntil ([&] { return screen.getPlayed().getInstrument() != before; }));
    REQUIRE (phazite::test::runTimersUntil ([&] { return phazite::countInstrumentLoadsAlive() <= loadsBefore; }));
    CHECK (watched.countNamed ("low.wav") == 1);
}

TEST_CASE ("A Reload's load that looks for its file's load only after a later Reload's took it joins that one: nothing is read twice")
{
    // The order of CI's windows-release run (2026-12-08): the first Reload's job, holding its load as it looks for one to share,
    // while the second Reload lets go of it and the second's job takes the file first.
    Screen screen;
    auto& song = screen.getSong();
    const auto grand = writeGrand (screen.temp.folder);
    REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, grand));
    REQUIRE (screen.waitForInstrument().state == InstrumentInfo::State::loaded);
    const auto* before = screen.getPlayed().getInstrument();
    const auto loadsBefore = phazite::countInstrumentLoadsAlive();
    const auto readBefore = phazite::countInstrumentFilesRead();

    WatchedLoads watched;
    HeldShares held;
    phazite::reloadSamplerInstrument (song, screen.sampler);
    REQUIRE (phazite::test::runTimersUntil ([&held] { return held.arrived.load() >= 1; })); // the first held, holding itself
    phazite::reloadSamplerInstrument (song, screen.sampler);                                // which nothing else holds now
    REQUIRE (phazite::test::runTimersUntil ([&watched] { return watched.countNamed ("Grand.sfz") >= 1; })); // the second's took it
    held.letGo();

    // The first's look over: its job gone (joined), or at its file's read (took the file past the second's).
    REQUIRE (phazite::test::runTimersUntil (
        [&] { return phazite::countInstrumentLoadsAlive() <= loadsBefore + 1 || watched.countNamed ("Grand.sfz") >= 2; }));
    watched.letGo();

    REQUIRE (phazite::test::runTimersUntil ([&] { return screen.getPlayed().getInstrument() != before; }));
    REQUIRE (phazite::test::runTimersUntil ([&] { return phazite::countInstrumentLoadsAlive() <= loadsBefore; }));
    CHECK (watched.countNamed ("Grand.sfz") == 1);
    CHECK (watched.countNamed ("low.wav") == 1);
    CHECK (phazite::countInstrumentFilesRead() == readBefore + 4);
}

TEST_CASE ("A load that finds a later load of its file done reads anew where the file changed since, for everything that names it")
{
    // A render's own load, held as it looks for one to share; meanwhile the session's later load of the same file lands, and
    // then the file's text changes. Let go, the render's load reads the changed text, and the session takes what it read.
    Screen screen;
    auto& song = screen.getSong();
    const auto grand = writeGrand (screen.temp.folder);
    const auto other = phazite::createSong();
    const auto otherSampler = phazite::test::setOwnInstrument (*other, phazite::ensureTracks (*other, 1)[0], Sampler::typeID);
    REQUIRE (phazite::setSamplerInstrument (*other, otherSampler, grand));

    HeldShares held;
    auto loaded = false;
    phazite::OwnInstrumentLoads own (*other);
    own.whenLoaded ([&loaded] { loaded = true; });
    const juce::ScopeGuard letGoBeforeTheLoadsEnd { [&held] { held.letGo(); } };            // a failed REQUIRE leaves no load held
    REQUIRE (phazite::test::runTimersUntil ([&held] { return held.arrived.load() >= 1; })); // the render's, holding itself

    REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, grand)); // begun later, and lands
    REQUIRE (screen.waitForInstrument().state == InstrumentInfo::State::loaded);
    REQUIRE (screen.getInfo().regions.size() == 3);

    writeText (grand, "<region> sample=samples/low.wav pitch_keycenter=48\n"); // another size: changed, as the load checks
    const auto readBefore = phazite::countInstrumentFilesRead();
    held.letGo();
    REQUIRE (phazite::test::runTimersUntil ([&loaded] { return loaded; }));

    REQUIRE (phazite::countInstrumentFilesRead() == readBefore + 2); // the text, and the one recording it names now
    CHECK (own.describeFailed().isEmpty());
    REQUIRE (phazite::test::runTimersUntil ([&screen] { return screen.getInfo().regions.size() == 1; }));
    CHECK (phazite::countInstrumentFilesRead() == readBefore + 2); // the session followed to it: nothing read again
}

TEST_CASE ("A load that finds a later load of its file failed reports that failure and reads nothing")
{
    Screen screen;
    auto& song = screen.getSong();
    const auto missing = screen.temp.folder.getChildFile ("Missing/Grand.sfz");
    const auto other = phazite::createSong();
    const auto otherSampler = phazite::test::setOwnInstrument (*other, phazite::ensureTracks (*other, 1)[0], Sampler::typeID);
    REQUIRE (phazite::setSamplerInstrument (*other, otherSampler, missing));

    HeldShares held;
    auto loaded = false;
    phazite::OwnInstrumentLoads own (*other);
    own.whenLoaded ([&loaded] { loaded = true; });
    const juce::ScopeGuard letGoBeforeTheLoadsEnd { [&held] { held.letGo(); } }; // a failed REQUIRE leaves no load held
    REQUIRE (phazite::test::runTimersUntil ([&held] { return held.arrived.load() >= 1; }));

    REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, missing)); // begun later, and fails
    REQUIRE (screen.waitForInstrument().state == InstrumentInfo::State::failed);

    const auto readBefore = phazite::countInstrumentFilesRead();
    held.letGo();
    REQUIRE (phazite::test::runTimersUntil ([&loaded] { return loaded; }));
    CHECK (phazite::countInstrumentFilesRead() == readBefore);
    CHECK (own.describeFailed().size() == 1);
}

TEST_CASE ("What a Reload reads anew replaces what was loaded once it lands, however large that was: a sampler made meanwhile plays")
{
    // None kept of what is let go of (an instrument past the bound): the one loaded is still what a plan made while the
    // Reload reads finds, until the Reload's load lands. Pressed twice, until the second's lands.
    const KeptBytes none (0);
    Screen screen;
    auto& song = screen.getSong();
    const auto grand = writeGrand (screen.temp.folder);
    REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, grand));
    REQUIRE (screen.waitForInstrument().state == InstrumentInfo::State::loaded);
    const auto* before = screen.getPlayed().getInstrument();
    const auto loadsBefore = phazite::countInstrumentLoadsAlive();

    WatchedLoads watched;
    phazite::reloadSamplerInstrument (song, screen.sampler);
    phazite::reloadSamplerInstrument (song, screen.sampler);
    REQUIRE (phazite::test::runTimersUntil ([&] { return watched.countNamed ("Grand.sfz") >= 1; }));

    const auto second = screen.song.setInstrument (screen.song.addTrack ("Second"), Sampler::typeID);
    REQUIRE (phazite::setSamplerInstrument (song, second, grand));
    CHECK (screen.getPlayed (second).getInstrument() != nullptr);
    CHECK (screen.getPlayed().getInstrument() == before);

    // Landed: both play what it read, and what they played before is let go of.
    watched.letGo();
    REQUIRE (phazite::test::runTimersUntil ([&] { return screen.getPlayed().getInstrument() != before; }));
    REQUIRE (
        phazite::test::runTimersUntil ([&] { return screen.getPlayed (second).getInstrument() == screen.getPlayed().getInstrument(); }));
    // (the second sampler holds a load of its own, which joined the Reload's)
    REQUIRE (phazite::test::runTimersUntil ([&] { return phazite::countInstrumentLoadsAlive() <= loadsBefore + 1; }));
}

TEST_CASE ("The loads of a song no session plays may be let go of by what they call back, at once or later")
{
    phazite::test::TemporaryFolder temp;
    const auto song = phazite::createSong();
    auto calls = 0;

    // Nothing to load: called back at once, inside whenLoaded().
    auto own = std::make_unique<phazite::OwnInstrumentLoads> (*song);
    own->whenLoaded (
        [&own, &calls]
        {
            ++calls;
            own = nullptr;
        });
    CHECK (calls == 1);
    CHECK (own == nullptr);

    // An instrument to load: called back at a tick of its timer.
    const auto track = phazite::ensureTracks (*song, 1)[0];
    const auto sampler = phazite::test::setOwnInstrument (*song, track, Sampler::typeID);
    REQUIRE (phazite::setSamplerInstrument (*song, sampler, writeOneTone (temp.folder.getChildFile ("Tone"), "Tone", 220.0, 60)));
    own = std::make_unique<phazite::OwnInstrumentLoads> (*song);
    own->whenLoaded (
        [&own, &calls]
        {
            ++calls;
            own = nullptr;
        });
    REQUIRE (phazite::test::runTimersUntil ([&calls] { return calls == 2; }));
    CHECK (own == nullptr);
}

TEST_CASE ("An instrument whose load failed loads anew for a new naming once its file is there")
{
    Screen screen;
    auto& song = screen.getSong();
    const auto late = screen.temp.folder.getChildFile ("Late/Grand.sfz");
    REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, late));
    REQUIRE (screen.waitForInstrument().state == InstrumentInfo::State::failed);

    late.getParentDirectory().createDirectory();
    writeTone (late.getSiblingFile ("tone.wav"), 220.0, 0.2);
    writeText (late, "<region> sample=tone.wav\n");

    const auto second = screen.song.setInstrument (screen.song.addTrack ("Second"), Sampler::typeID);
    REQUIRE (phazite::setSamplerInstrument (song, second, late));
    CHECK (screen.waitForInstrument (second).state == InstrumentInfo::State::loaded);

    // The first sampler's too, once its failed load is replaced for everyone who names it.
    CHECK (screen.waitForInstrument().state == InstrumentInfo::State::loaded);
}

TEST_CASE ("A new naming of a loaded instrument whose text or an include changed on disk loads it anew for every sampler")
{
    Screen screen;
    auto& song = screen.getSong();
    const auto grand = writeGrand (screen.temp.folder);
    REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, grand));
    REQUIRE (screen.waitForInstrument().regions.size() == 3);

    // Its own text: one region now.
    writeText (grand, "<region> sample=samples/mid.wav\n");
    const auto second = screen.song.setInstrument (screen.song.addTrack ("Second"), Sampler::typeID);
    REQUIRE (phazite::setSamplerInstrument (song, second, grand));
    REQUIRE (phazite::test::runTimersUntil ([&] { return screen.getInfo().regions.size() == 1; }));
    REQUIRE (phazite::test::runTimersUntil (
        [&]
        {
            const auto* first = screen.getPlayed().getInstrument();
            return first != nullptr && first->getRegions().size() == 1 && first == screen.getPlayed (second).getInstrument();
        }));

    // A file its text includes: two regions there now.
    const auto withInclude = writeText (grand.getSiblingFile ("Split.sfz"), "#include \"regions.sfzh\"\n");
    writeText (grand.getSiblingFile ("regions.sfzh"), "<region> sample=samples/low.wav\n");
    const auto third = screen.song.setInstrument (screen.song.addTrack ("Third"), Sampler::typeID);
    REQUIRE (phazite::setSamplerInstrument (song, third, withInclude));
    REQUIRE (screen.waitForInstrument (third).regions.size() == 1);

    writeText (grand.getSiblingFile ("regions.sfzh"),
               "<region> sample=samples/low.wav hikey=59\n<region> sample=samples/high.wav lokey=60\n");
    const auto fourth = screen.song.setInstrument (screen.song.addTrack ("Fourth"), Sampler::typeID);
    REQUIRE (phazite::setSamplerInstrument (song, fourth, withInclude));
    REQUIRE (phazite::test::runTimersUntil ([&] { return phazite::getInstrumentInfo (song, third).regions.size() == 2; }));
    CHECK (screen.waitForInstrument (fourth).regions.size() == 2);
}

TEST_CASE ("Undo, Redo and a duplicated track while an instrument's load is held back read it once, and each sampler plays it")
{
    Screen screen;
    auto& song = screen.getSong();
    const auto grand = writeGrand (screen.temp.folder);
    const auto readBefore = phazite::countInstrumentFilesRead();
    phazite::DeviceID copied;

    {
        HeldLoads held;
        REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, grand));
        REQUIRE (phazite::test::runTimersUntil ([&held] { return held.entered.load(); }));
        phazite::undo (song);
        screen.getInfo();
        phazite::redo (song);
        screen.getInfo();

        {
            const phazite::UndoStep step (song, "Duplicate");
            const auto copies = phazite::duplicateTracks (song, { screen.song.firstTrack }, nullptr);
            REQUIRE (copies.size() == 1);
            copied = phazite::getInstrument (song, copies[0]);
        }

        CHECK (phazite::getInstrumentInfo (song, copied).state == InstrumentInfo::State::loading);
        phazite::undo (song);
        screen.getInfo();
        phazite::redo (song);
        CHECK (phazite::getInstrumentInfo (song, copied).state == InstrumentInfo::State::loading);
    }

    CHECK (screen.waitForInstrument().state == InstrumentInfo::State::loaded);
    CHECK (screen.waitForInstrument (copied).state == InstrumentInfo::State::loaded);
    CHECK (screen.getPlayed (copied).getInstrument() == screen.getPlayed().getInstrument());
    CHECK (phazite::countInstrumentFilesRead() == readBefore + 4);
}

TEST_CASE ("A project saved and opened again before its instrument has loaded plays it once it has")
{
    Screen screen;
    const auto inside = writeGrand (screen.getSong().getFile().getParentDirectory().getChildFile ("Audio/Instruments"));

    {
        HeldLoads held;
        REQUIRE (phazite::setSamplerInstrument (screen.getSong(), screen.sampler, inside));
        REQUIRE (phazite::test::runTimersUntil ([&held] { return held.entered.load(); }));
        screen.song.reopen();
        CHECK (phazite::getInstrumentInfo (screen.getSong(), screen.sampler).state == InstrumentInfo::State::loading);
    }

    CHECK (screen.waitForInstrument().state == InstrumentInfo::State::loaded);
    CHECK (screen.getPlayed().getInstrument()->getRegions().size() == 3);
}

TEST_CASE ("Each key and velocity plays its recording at its pitch, as Phazite's engine plays the song")
{
    // Two layers across the keys from root 57 (A3): soft, 220 Hz; loud, 330 Hz.
    Screen screen;
    auto& song = screen.getSong();
    const auto folder = screen.temp.folder.getChildFile ("Layers");
    writeTone (folder.getChildFile ("soft.wav"), 220.0, 1.0);
    writeTone (folder.getChildFile ("loud.wav"), 330.0, 1.0);
    const auto layers = writeText (folder.getChildFile ("Layers.sfz"), "<group> pitch_keycenter=57 ampeg_release=0.05\n"
                                                                       "<region> sample=soft.wav hivel=63\n"
                                                                       "<region> sample=loud.wav lovel=64\n");
    REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, layers));
    REQUIRE (screen.waitForInstrument().state == InstrumentInfo::State::loaded);

    // One note a second (120 BPM), half a second long.
    const auto clip = screen.song.addMidiClip (screen.song.firstTrack, 0.0, 8.0);
    screen.song.addNote (clip, 57, 0.0, 1.0, 40);  // soft, at its root: 220 Hz
    screen.song.addNote (clip, 57, 2.0, 1.0, 120); // loud: 330 Hz
    screen.song.addNote (clip, 69, 4.0, 1.0, 40);  // soft, an octave up: 440 Hz
    screen.song.addNote (clip, 62, 6.0, 1.0, 120); // loud, five semitones up: 440.5 Hz

    phazite::test::EnginePlayback playback;
    phazite::playOrStop (song);
    const auto audio = playback.play (4.0);
    phazite::playOrStop (song);

    const auto rate = playback.getSampleRate();
    CHECK (phazite::test::estimateFrequency (audio, 0, rate, 0.1, 0.3) == doctest::Approx (220.0).epsilon (0.01));
    CHECK (phazite::test::estimateFrequency (audio, 0, rate, 1.1, 0.3) == doctest::Approx (330.0).epsilon (0.01));
    CHECK (phazite::test::estimateFrequency (audio, 0, rate, 2.1, 0.3) == doctest::Approx (440.0).epsilon (0.01));
    CHECK (phazite::test::estimateFrequency (audio, 0, rate, 3.1, 0.3)
           == doctest::Approx (330.0 * std::pow (2.0, 5.0 / 12.0)).epsilon (0.01));
}

TEST_CASE ("One of Phazite's own instruments plays on a sampler in tune, and its project names it by its pack as it opens again")
{
    Screen screen;
    const juce::String path ("pack:Phazite/Nylon Guitar.phaziteinstrument");
    const auto guitar = phazite::getOwnInstrumentsFolder().getChildFile ("Nylon Guitar.phaziteinstrument");
    REQUIRE (phazite::setSamplerInstrument (screen.getSong(), screen.sampler, guitar));
    CHECK (screen.getSaved (phazite::schema::samplerInstrument) == path);

    const auto loaded = screen.waitForInstrument();
    REQUIRE (loaded.state == InstrumentInfo::State::loaded);
    CHECK (loaded.name == juce::String ("Nylon Guitar"));
    CHECK (loaded.recordings == 0); // its notes are made, not read
    CHECK (loaded.bytes > 1 << 20);
    CHECK (loaded.regions.size() > 30);

    // A4 and the E over the next one, a second apart (120 BPM).
    const auto clip = screen.song.addMidiClip (screen.song.firstTrack, 0.0, 4.0);
    screen.song.addNote (clip, 69, 0.0, 1.5, 90);
    screen.song.addNote (clip, 76, 2.0, 1.5, 40);
    screen.song.reopen();
    CHECK (screen.getSaved (phazite::schema::samplerInstrument) == path);
    phazite::test::checkSong (screen.getSong());
    REQUIRE (screen.waitForInstrument().state == InstrumentInfo::State::loaded);

    phazite::test::EnginePlayback playback;
    phazite::playOrStop (screen.getSong());
    const auto audio = playback.play (2.0);
    phazite::playOrStop (screen.getSong());

    for (const auto& [from, note] : { std::pair { 0.1, 69.0 }, std::pair { 1.1, 76.0 } })
    {
        // By its period, as a guitar's second partial can be its loudest.
        const auto rate = playback.getSampleRate();
        juce::AudioBuffer<float> ringing (1, (int) (0.5 * rate));
        ringing.copyFrom (0, 0, audio, 0, (int) (from * rate), ringing.getNumSamples());
        const auto pitch = phazite::devices::detectPitch (ringing, rate);
        REQUIRE (pitch.has_value());
        CHECK (*pitch == doctest::Approx (note).epsilon (0.002));
    }
}

TEST_CASE ("A damaged file of the kind of Phazite's own instruments is refused, and one that would take more memory than any may")
{
    Screen screen;

    const auto problemOf = [&screen] (const char* name, const juce::String& text)
    {
        const auto file = writeText (screen.temp.folder.getChildFile (name), text);
        REQUIRE (phazite::setSamplerInstrument (screen.getSong(), screen.sampler, file));
        const auto info = screen.waitForInstrument();
        CHECK (info.state == InstrumentInfo::State::failed);
        return info.problem;
    };

    CHECK (problemOf ("Damaged.phaziteinstrument", "{ \"name\": \"Damaged\" }") == phazite::sfz::Problem::damaged);

    // 1,024 notes that never fade, each 10 s at 48 kHz for its noise up to 15 kHz: 1.8 GB, of a file of some 100 kB.
    juce::StringArray notes, layers;

    for (int key = 0; key < 128; ++key)
        notes.add ("{ \"key\": " + juce::String (key) + ", \"level\": 0, \"partials\": [\"1 0 AA\"], \"noise\": [\"AA\"] }");

    for (int layer = 0; layer < 8; ++layer)
        layers.add ("{ \"velocities\": [1, 127], \"notes\": [" + notes.joinIntoString (",") + "] }");

    const auto endless =
        "{ \"name\": \"Endless\", \"source\": \"\", \"release\": 0.1, \"spread\": 0, \"times\": [0, 9000], \"noiseBands\": "
        "[9000, 15000], \"noiseTimes\": [0, 9000], \"layers\": ["
        + layers.joinIntoString (",") + "] }";
    CHECK (endless.length() < 200000);
    CHECK (problemOf ("Endless.phaziteinstrument", endless) == phazite::sfz::Problem::tooLarge);

    // And one of more than a megabyte, whatever it holds.
    CHECK (problemOf ("Long.phaziteinstrument", juce::String::repeatedString (" ", 1 << 20) + "{}") == phazite::sfz::Problem::tooLarge);
}

TEST_CASE ("An instrument's name is shown without the marks that would hide or reorder it, wherever it is shown")
{
    Screen screen;
    auto& song = screen.getSong();
    const auto mark = juce::String::charToString ((juce::juce_wchar) 0x202e);
    const auto folder = screen.temp.folder.getChildFile ("Marked");
    writeTone (folder.getChildFile ("tone.wav"), 220.0, 0.2);
    const auto marked =
        writeText (folder.getChildFile ("Grand" + mark + "Piano.sfz"), "<region> sample=tone.wav\n<region> sample=gone.wav\n");
    screen.catchNotices();

    {
        HeldLoads held;
        REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, marked));
        CHECK (screen.describeUndo() == juce::String ("Undo Put GrandPiano on the Sampler"));
        CHECK (screen.getInfo().name == juce::String ("GrandPiano"));
        CHECK (phazite::getInstrumentsLoading (song) == juce::StringArray ("GrandPiano"));
    }

    REQUIRE (screen.waitForInstrument().state == InstrumentInfo::State::loaded);
    REQUIRE (phazite::test::runTimersUntil ([&screen] { return ! screen.notices.isEmpty(); }));
    CHECK_FALSE (screen.notices[0].contains (mark));
    CHECK (screen.notices[0].contains ("\"GrandPiano\""));

    const auto added = phazite::addInstrumentTrack (screen.song.context, marked, {});
    CHECK (screen.describeUndo() == juce::String ("Undo Add GrandPiano"));
    CHECK (phazite::getTrackName (song, phazite::getDeviceChannel (song, added)) == juce::String ("GrandPiano 2")); // the second to play it
}

TEST_CASE ("An instrument the project couldn't name back isn't put on a sampler")
{
    Screen screen;
    auto& song = screen.getSong();
#if JUCE_WINDOWS
    const juce::File share ("\\\\server\\share\\Grand.sfz");
    CHECK_FALSE (phazite::setSamplerInstrument (song, screen.sampler, share));
    CHECK_FALSE (phazite::addInstrumentTrack (screen.song.context, share, {}).isValid());
    CHECK (screen.getSaved (phazite::schema::samplerInstrument).isEmpty());
    CHECK (phazite::getValueSetByHand (song, { screen.sampler, "mode" }) != 3.0f);
#endif
    CHECK_FALSE (phazite::setSamplerInstrument (song, screen.sampler, juce::File()));
}

TEST_CASE ("An instrument added on a track that can't hold one goes on a new track of its own")
{
    Screen screen;
    auto& song = screen.getSong();
    const auto grand = writeGrand (screen.temp.folder);
    const auto audio = screen.song.addTrack ("Audio");
    screen.song.addAudioClip (audio, phazite::test::writeSound (screen.temp.folder.getChildFile ("Loop.wav"), 1.0), 0.0);
    phazite::TrackID folder;

    {
        const phazite::UndoStep step (song, "Tracks");
        folder = phazite::insertFolder (song, {}, nullptr);
    }

    for (const auto target : { audio, folder })
    {
        const auto tracksBefore = phazite::getTrackIDs (song).size();
        const auto added = phazite::addInstrumentTrack (screen.song.context, grand, target);
        REQUIRE (added.isValid());
        const auto track = phazite::getDeviceChannel (song, added);
        CHECK (track != target);
        CHECK (phazite::getTrackName (song, track) == juce::String (target == audio ? "Grand" : "Grand 2")); // the second to play it
        CHECK (phazite::getTrackIDs (song).size() == tracksBefore + 1);
        CHECK_FALSE (phazite::getInstrument (song, target).isValid());
    }
}

TEST_CASE ("A render says which instrument couldn't be read and why, and renders on as it does without a sound file")
{
    Screen screen;
    auto& song = screen.getSong();
    screen.song.addNote (screen.song.addMidiClip (screen.song.firstTrack, 0.0, 4.0), 60, 0.0, 1.0);
    REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, screen.temp.folder.getChildFile ("Gone.sfz")));
    REQUIRE (screen.waitForInstrument().state == InstrumentInfo::State::failed);

    std::optional<phazite::ExportReport> report;
    const auto running = phazite::startExport (song, screen.temp.folder.getChildFile ("Song.wav"), {},
                                               [&report] (const phazite::ExportReport& done) { report = done; });
    REQUIRE (phazite::test::dispatchMessagesUntil ([&report] { return report.has_value(); }));
    CHECK (report->result.wasOk());
    CHECK (report->notices == juce::StringArray ("Gone couldn't be read: the file isn't there."));
}

TEST_CASE ("A song no session plays loads its instruments in the background for its own render, which waits for them")
{
    phazite::test::TemporaryFolder temp;
    const auto tone = writeOneTone (temp.folder.getChildFile ("Tone"), "Tone", 220.0, 60);
    const auto song = phazite::createSong();
    const auto track = phazite::ensureTracks (*song, 1)[0];
    const auto sampler = phazite::test::setOwnInstrument (*song, track, Sampler::typeID);
    REQUIRE (phazite::setSamplerInstrument (*song, sampler, tone));
    const auto clip = phazite::test::addMidiClip (*song, track, phazite::BeatRange (phazite::test::at (0.0), phazite::test::at (4.0)));
    phazite::test::addMidiNote (*song, clip, 60, phazite::test::at (0.0), phazite::test::lasting (2.0));

    const auto exportOf = [&] (bool ownPlugins)
    {
        std::optional<phazite::ExportReport> report;
        const auto file = temp.folder.getChildFile (ownPlugins ? "Own.wav" : "Plain.wav");
        const auto done = [&report] (const phazite::ExportReport& finished) { report = finished; };
        const auto running =
            ownPlugins ? phazite::startBackgroundExport (*song, phazite::getPluginHost (phazite::test::getEngineContext()), file, {}, done)
                       : phazite::startExport (*song, file, {}, done);
        REQUIRE (phazite::test::dispatchMessagesUntil ([&report] { return report.has_value(); }));
        REQUIRE (report->result.wasOk());
        const auto reader = phazite::makeAudioReader (file);
        REQUIRE (reader != nullptr);
        juce::AudioBuffer<float> audio (2, (int) std::min<juce::int64> (reader->lengthInSamples, 44100));
        REQUIRE (reader->read (&audio, 0, audio.getNumSamples(), 0, true, true));
        return audio.getMagnitude (0, 0, audio.getNumSamples());
    };

    CHECK (exportOf (true) > 0.05f);
    CHECK (exportOf (false) > 0.05f);
}

TEST_CASE ("Save As names an instrument kept in the project's folder, outside what it copies, by its whole path")
{
    Screen screen;
    auto& project = screen.song.getProject();
    const auto folder = project.getFile().getParentDirectory();
    const auto outside = writeGrand (folder.getChildFile ("Instruments"));
    const auto copied = writeGrand (folder.getChildFile ("Audio/Kept"));
    const auto second = screen.song.setInstrument (screen.song.addTrack ("Second"), Sampler::typeID);
    REQUIRE (phazite::setSamplerInstrument (screen.getSong(), screen.sampler, outside));
    REQUIRE (phazite::setSamplerInstrument (screen.getSong(), second, copied));

    phazite::test::TemporaryFolder elsewhere;
    juce::String error;
    const auto copy = phazite::test::saveCopyAs (project, elsewhere.folder, "Copy", error);
    REQUIRE (copy != juce::File());
    const auto text = copy.loadFileAsString();
    CHECK (text.contains ("instrument=\"" + phazite::writeInstrumentPath (outside, copy.getParentDirectory()) + "\""));
    CHECK_FALSE (text.contains ("instrument=\"Instruments/Grand/Grand.sfz\""));
    CHECK (text.contains ("instrument=\"Audio/Kept/Grand/Grand.sfz\"")); // copied with it
    CHECK (copy.getSiblingFile ("Audio/Kept/Grand/Grand.sfz").existsAsFile());

    // The project itself names it as it did.
    CHECK (screen.getSaved (phazite::schema::samplerInstrument) == juce::String ("Instruments/Grand/Grand.sfz"));
}

TEST_CASE ("A sampler's handle names its instrument's file and path, none for none, after an undo, for another device or one gone")
{
    Screen screen;
    auto& song = screen.getSong();
    const auto handle = phazite::makeDeviceHandle (song, screen.sampler);
    CHECK (handle.getInstrumentFile() == juce::File());
    CHECK (handle.getInstrumentPath().isEmpty());

    const auto grand = writeGrand (screen.temp.folder);
    REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, grand));
    CHECK (handle.getInstrumentFile() == grand);
    CHECK (handle.getInstrumentPath() == screen.getSaved (phazite::schema::samplerInstrument));
    CHECK (handle.getInstrumentPath().isNotEmpty());

    phazite::undo (song);
    CHECK (handle.getInstrumentFile() == juce::File());
    CHECK (handle.getInstrumentPath().isEmpty());
    phazite::redo (song);
    CHECK (handle.getInstrumentFile() == grand);

    // Another device names none, and so does a sampler that is gone.
    const auto effect = screen.song.addEffect (screen.song.firstTrack, "phaziteDelay");
    const auto other = phazite::makeDeviceHandle (song, effect);
    CHECK (other.getInstrumentFile() == juce::File());
    CHECK (other.getInstrumentPath().isEmpty());

    {
        const phazite::UndoStep step (song, "Remove Device");
        phazite::removeDevice (song, screen.sampler);
    }

    CHECK (handle.getInstrumentFile() == juce::File());
    CHECK (handle.getInstrumentPath().isEmpty());
}

TEST_CASE ("A sound put on a sampler playing an instrument plays in the mode asked for, in the same undo step, its instrument "
           "still named")
{
    Screen screen;
    auto& song = screen.getSong();
    const auto grand = writeGrand (screen.temp.folder);
    const auto vox = writeTone (screen.temp.folder.getChildFile ("Vox.wav"), 440.0, 0.3);
    const auto settings = phazite::readSampleSettings (vox);
    REQUIRE (settings.has_value());
    const phazite::ParameterRef mode { screen.sampler, "mode" };
    const auto modeIs = [&song, &mode] (Sampler::Mode expected)
    { return juce::roundToInt (phazite::getValueSetByHand (song, mode)) == static_cast<int> (expected); };

    REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, grand));
    REQUIRE (modeIs (Sampler::Mode::instrument));

    phazite::test::UndoCheck undo (song);
    undo.check ("sound put on", [&] { REQUIRE (phazite::setSampleFile (song, screen.sampler, vox, *settings, Sampler::Mode::oneShot)); });
    CHECK (screen.describeUndo() == juce::String ("Undo Put Vox on the Sampler"));
    CHECK (modeIs (Sampler::Mode::oneShot));
    CHECK (phazite::findSamplerInstrument (song, screen.sampler) == grand);

    // Undo puts the instrument's mode back with the sound.
    phazite::undo (song);
    CHECK (modeIs (Sampler::Mode::instrument));

    // Without a mode asked for, or in another mode than Instrument, the mode stays.
    REQUIRE (phazite::setSampleFile (song, screen.sampler, vox, *settings));
    CHECK (modeIs (Sampler::Mode::instrument));
    phazite::test::setValueAsControl (song, mode, (float) static_cast<int> (Sampler::Mode::slice));
    REQUIRE (phazite::setSampleFile (song, screen.sampler, vox, *settings, Sampler::Mode::classic));
    CHECK (modeIs (Sampler::Mode::slice));
}

//==============================================================================
// Recordings read from disk as they play (engine/audio/RecordingFile.h; docs/design/devices/sampler.md, "Kept and read as it
// plays").
TEST_CASE ("An instrument's long recording keeps its head in memory, reads only that as it loads, and the rest from disk as it plays")
{
    // A recording of 3 s on key 60, its root: its head is what 0.4 s of it played 3.5 semitones up takes, in whole chunks.
    Screen screen;
    auto& song = screen.getSong();
    const auto length = (std::int64_t) (3.0 * 44100.0);
    const auto head = headSamples (60, 60, 60);
    REQUIRE (head * 2 < length);
    const auto instrument = writeLong (screen.temp.folder, 3.0, "<region> sample=long.wav key=60 ampeg_release=0.05\n");
    const auto readBefore = phazite::countInstrumentSamplesRead();
    const auto openBefore = phazite::countInstrumentFilesOpen();

    REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, instrument));
    const auto info = screen.waitForInstrument();
    REQUIRE (info.state == InstrumentInfo::State::loaded);
    CHECK (info.recordings == 1);
    CHECK (info.recordingsOnDisk == 1);
    CHECK (info.bytes == head * (std::int64_t) sizeof (float));                   // mono
    CHECK (info.bytesOnDisk == instrument.getSiblingFile ("long.wav").getSize()); // its file's size, as the disk holds it
    CHECK (info.bytesOnDisk != length * (std::int64_t) sizeof (float));
    CHECK (info.bytesReading == 0);
    CHECK (info.notesCutShort == 0);
    CHECK (info.recordingsUnreadable == 0);
    CHECK (phazite::countInstrumentSamplesRead() - readBefore == head);
    CHECK (phazite::countInstrumentFilesOpen() == openBefore); // closed once its head was read
    CHECK (readsFromDisk (screen.getPlayed()));
    CHECK (phazite::findLoadedInstrument (song, screen.getSaved (phazite::schema::samplerInstrument), false).get()
           == screen.getPlayed().getInstrument()); // played live as it was loaded, read by the engine's reading thread

    // A note of 2 s plays it on past its head, read as it plays; what was read for it is let go of once it has ended.
    const auto clip = screen.song.addMidiClip (screen.song.firstTrack, 0.0, 8.0);
    screen.song.addNote (clip, 60, 0.0, 4.0);
    phazite::test::EnginePlayback playback;
    phazite::playOrStop (song);
    const auto audio = playback.play (1.5);
    CHECK (screen.getInfo().bytesReading > 0);
    playback.play (1.0);
    phazite::playOrStop (song);

    const auto rate = playback.getSampleRate();
    const auto heard = peakBetween (audio, rate, 0.1, 0.5);
    CHECK (heard > 0.05f);
    CHECK (peakBetween (audio, rate, 0.7, 1.5) > heard * 0.9f); // past its head
    CHECK (phazite::test::estimateFrequency (audio, 0, rate, 0.9, 0.4) == doctest::Approx (220.0).epsilon (0.01));
    CHECK (largestStep (audio, 0, audio.getNumSamples()) < heard * 0.04f); // a sine's steps: no seam where its head ends
    CHECK (screen.getInfo().notesCutShort == 0);

    auto& reader = phazite::getPlaybackHost (phazite::test::getEngineContext()).getFileReader();

    for (int blocks = 0; blocks < 1000 && screen.getInfo().bytesReading > 0; ++blocks)
    {
        reader.waitUntilCaughtUp();
        playback.playSamples (playback.getBlockSize());
    }

    CHECK (screen.getInfo().bytesReading == 0);
}

TEST_CASE ("A render of an instrument read from disk is the same to the last bit as one read whole into memory, on one thread or four")
{
    // Two samplers on two tracks naming it, notes transposed down and up held long past their heads.
    Screen screen;
    auto& song = screen.getSong();
    const auto instrument =
        writeLong (screen.temp.folder, 4.0, "<region> sample=long.wav lokey=48 hikey=72 pitch_keycenter=60 ampeg_release=0.1\n");
    const auto secondTrack = screen.song.addTrack ("Second");
    const auto second = screen.song.setInstrument (secondTrack, Sampler::typeID);
    REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, instrument));
    REQUIRE (phazite::setSamplerInstrument (song, second, instrument));
    REQUIRE (screen.waitForInstrument().recordingsOnDisk == 1);
    screen.waitForInstrument (second);
    REQUIRE (readsFromDisk (screen.getPlayed()));

    const auto first = screen.song.addMidiClip (screen.song.firstTrack, 0.0, 8.0);
    screen.song.addNote (first, 48, 0.0, 6.0);
    screen.song.addNote (first, 72, 1.0, 5.0);
    const auto other = screen.song.addMidiClip (secondTrack, 0.0, 8.0);
    screen.song.addNote (other, 60, 0.5, 6.0);
    screen.song.addNote (other, 67, 2.0, 4.0);
    phazite::test::dispatchPendingMessages();

    constexpr double rate = 48000.0;
    const auto numSamples = (int) (4.0 * rate);
    const auto streamed = phazite::renderWithOwnEngine (song, numSamples, rate, 512, 1);
    const auto streamedOnFour = phazite::renderWithOwnEngine (song, numSamples, rate, 512, 4);
    CHECK (peakBetween (streamed, rate, 2.0, 3.0) > 0.05f); // long past every head
    CHECK (screen.getInfo().notesCutShort == 0);

    // Loaded again, read whole.
    const ReadWhole whole;
    phazite::reloadSamplerInstrument (song, screen.sampler);
    REQUIRE (phazite::test::runTimersUntil (
        [&screen]
        {
            const auto now = screen.getInfo();
            return now.state == InstrumentInfo::State::loaded && now.recordingsOnDisk == 0;
        }));
    REQUIRE (phazite::test::runTimersUntil (
        [&screen, second] { return ! readsFromDisk (screen.getPlayed()) && ! readsFromDisk (screen.getPlayed (second)); }));

    const auto inMemory = phazite::renderWithOwnEngine (song, numSamples, rate, 512, 1);
    const auto inMemoryOnFour = phazite::renderWithOwnEngine (song, numSamples, rate, 512, 4);
    CHECK (sameToTheBit (streamed, inMemory));
    CHECK (sameToTheBit (streamedOnFour, inMemory));
    CHECK (sameToTheBit (inMemoryOnFour, inMemory));
}

TEST_CASE ("At every condition an instrument read from disk plays live as its render does, no note cut short")
{
    phazite::test::atEveryCondition (
        [] (const phazite::test::PlaybackCondition& condition)
        {
            phazite::test::TestSong song;
            song.setTempo (condition.getTempo());
            const auto sampler = song.setInstrument (song.firstTrack, Sampler::typeID);
            const auto instrument = writeLong (song.getSoundsFolder(), 4.0,
                                               "<region> sample=long.wav lokey=48 hikey=72 pitch_keycenter=60 ampeg_release=0.1\n");
            auto& played = *phazite::findSong (song.context);
            REQUIRE (phazite::setSamplerInstrument (played, sampler, instrument));
            REQUIRE (phazite::test::runTimersUntil (
                [&played, sampler]
                {
                    const auto* processor = phazite::findProcessor<Sampler> (phazite::makeDeviceHandle (played, sampler));
                    return processor != nullptr && readsFromDisk (*processor);
                }));

            const auto clip = song.addMidiClip (song.firstTrack, 0.0, 8.0);
            song.addNote (clip, 48, 0.0, 6.0);
            song.addNote (clip, 60, 0.5, 2.0);
            song.addNote (clip, 72, 1.0, 5.0);
            song.addNote (clip, 67, 3.0, 4.0);
            phazite::test::dispatchPendingMessages();

            const auto rate = condition.getSampleRate();
            const auto seconds = std::ceil ((8.0 * 60.0 / condition.getTempo() + 0.3) * 10.0) / 10.0;
            const auto rendered = phazite::test::renderOffline (song.context, seconds, rate, condition.blockSize);
            const auto live = phazite::test::playLive (song.context, seconds, rate, condition.blockSize);
            const auto differences = phazite::test::compareAudio (rendered, live, rate);
            INFO (("Played live, it sounds otherwise than its render:\n  " + differences.joinIntoString ("\n  ")).toStdString());
            CHECK (differences.isEmpty());
            CHECK (peakBetween (live, rate, seconds - 1.0, seconds - 0.5) > 0.05f); // long past the heads
            CHECK (phazite::getInstrumentInfo (played, sampler).notesCutShort == 0);
        });
}

TEST_CASE ("A recording whose file is deleted or cut short after its instrument loaded plays its head, then nothing; it is told "
           "once, and a Reload reads it anew")
{
    Screen screen;
    auto& song = screen.getSong();
    const auto instrument =
        writeLong (screen.temp.folder, 3.0, "<region> sample=long.wav hikey=60 pitch_keycenter=60 ampeg_release=0.05\n");
    const auto recording = instrument.getSiblingFile ("long.wav");
    REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, instrument));
    REQUIRE (screen.waitForInstrument().recordingsOnDisk == 1);
    screen.catchNotices();

    SUBCASE ("Deleted")
    {
        REQUIRE (recording.deleteFile());
    }

    SUBCASE ("Cut short, within its head")
    {
        writeTone (recording, 220.0, 0.5);
    }

    // Two notes: the first fails as it reads past its head; the second plays its head alone.
    const auto clip = screen.song.addMidiClip (screen.song.firstTrack, 0.0, 16.0);
    screen.song.addNote (clip, 60, 0.0, 4.0); // 0 to 2 s
    screen.song.addNote (clip, 60, 6.0, 2.0); // 3 to 4 s
    phazite::test::EnginePlayback playback;
    phazite::playOrStop (song);
    const auto audio = playback.play (4.0);
    phazite::playOrStop (song);

    const auto rate = playback.getSampleRate();
    const auto heard = peakBetween (audio, rate, 0.1, 0.4);
    CHECK (heard > 0.05f);
    CHECK (peakBetween (audio, rate, 0.75, 2.9) < 0.001f); // its head lasts 0.56 s
    CHECK (largestStep (audio, 0, (int) (2.9 * rate)) < heard * 0.04f);
    CHECK (peakBetween (audio, rate, 3.1, 3.4) > heard * 0.9f);
    CHECK (peakBetween (audio, rate, 3.75, 4.0) < 0.001f);

    const auto info = screen.getInfo();
    CHECK (info.recordingsUnreadable == 1);
    CHECK (info.notesCutShort == 0); // failed, not late
    REQUIRE (phazite::test::runTimersUntil ([&screen] { return ! screen.notices.isEmpty(); }));

    {
        Ticks ticks;
        phazite::test::runTimersUntil ([&ticks] { return ticks.count >= 5; });
    }

    CHECK (screen.notices
           == juce::StringArray ("An instrument's recordings couldn't be read: \"Long\" couldn't read some of its recordings from "
                                 "the disk as it played: they were moved, deleted or changed. Reload it to read them again."));

    // Put back, and reloaded: it plays whole again, and nothing more is told.
    writeTone (recording, 220.0, 3.0);
    const auto failed = phazite::findLoadedInstrument (song, screen.getSaved (phazite::schema::samplerInstrument), false);
    REQUIRE (failed.get() == screen.getPlayed().getInstrument()); // played live as it was loaded
    phazite::reloadSamplerInstrument (song, screen.sampler);
    REQUIRE (phazite::test::runTimersUntil ([&screen, &failed] { return screen.getPlayed().getInstrument() != failed.get(); }));
    const auto reloaded = screen.getInfo();
    CHECK (reloaded.recordingsUnreadable == 0);
    CHECK (reloaded.recordingsOnDisk == 1);

    phazite::playOrStop (song);
    const auto again = playback.play (1.5);
    phazite::playOrStop (song);
    CHECK (peakBetween (again, rate, 0.8, 1.4) > heard * 0.9f);
    CHECK (screen.getInfo().recordingsUnreadable == 0);
    CHECK (screen.notices.size() == 1);
}

TEST_CASE ("A disk too slow cuts a note short where its head ends, without a click, and counts it; the next note plays whole once "
           "it caught up")
{
    Screen screen;
    auto& song = screen.getSong();
    const auto instrument = writeLong (screen.temp.folder, 3.0, "<region> sample=long.wav key=60 ampeg_release=0.05\n");
    REQUIRE (phazite::setSamplerInstrument (song, screen.sampler, instrument));
    REQUIRE (screen.waitForInstrument().recordingsOnDisk == 1);

    const auto clip = screen.song.addMidiClip (screen.song.firstTrack, 0.0, 16.0);
    screen.song.addNote (clip, 60, 0.0, 4.0); // 0 to 2 s
    screen.song.addNote (clip, 60, 6.0, 4.0); // 3 to 5 s
    phazite::test::EnginePlayback playback;
    HeldDisk disk;
    phazite::playOrStop (song);
    const auto held = playback.play (2.5);
    CHECK (screen.getInfo().notesCutShort == 1);
    disk.letGo();
    const auto caughtUp = playback.play (2.5); // 2.5 to 5 s
    phazite::playOrStop (song);

    const auto rate = playback.getSampleRate();
    const auto heard = peakBetween (held, rate, 0.1, 0.4);
    CHECK (heard > 0.05f);
    CHECK (peakBetween (held, rate, 0.75, 2.5) < 0.001f); // its head lasts 0.56 s
    CHECK (largestStep (held, 0, held.getNumSamples()) < heard * 0.04f);
    CHECK (peakBetween (caughtUp, rate, 1.3, 2.4) > heard * 0.9f); // 3.8 to 4.9 s: the second note past its head

    const auto info = screen.getInfo();
    CHECK (info.notesCutShort == 1);
    CHECK (info.recordingsUnreadable == 0);
}

TEST_CASE ("A sampler that goes while its note reads from disk ends its reading, and what was read ahead of it is let go: its "
           "track removed, its making undone, every device made anew")
{
    // A track added with the instrument (one undo step), a note on it held long past its head.
    Screen screen;
    auto& song = screen.getSong();
    const auto instrument = writeLong (screen.temp.folder, 3.0, "<region> sample=long.wav key=60 ampeg_release=0.05\n");
    const auto added = phazite::addInstrumentTrack (screen.song.context, instrument, {});
    REQUIRE (added.isValid());
    REQUIRE (screen.waitForInstrument (added).recordingsOnDisk == 1);
    const auto track = phazite::getDeviceChannel (song, added);
    const auto named =
        phazite::test::copyDevice (song, added).getChildWithName (phazite::schema::SOUNDS)[phazite::schema::samplerInstrument];
    const auto held = phazite::findLoadedInstrument (song, named.toString(), false); // its recording, held past the sampler
    REQUIRE (held != nullptr);
    const auto* recording = dynamic_cast<const phazite::engine::RecordingFile*> (held->getSources()[0].get());
    REQUIRE (recording != nullptr);

    const auto clip = screen.song.addMidiClip (track, 0.0, 8.0);
    screen.song.addNote (clip, 60, 0.0, 6.0);
    auto& host = phazite::getPlaybackHost (phazite::test::getEngineContext());
    const auto readingBefore = phazite::engine::RecordingFile::countReading();
    phazite::test::EnginePlayback playback;
    phazite::playOrStop (song);
    playback.play (1.0);
    const auto* playedBefore = &screen.getPlayed (added);
    REQUIRE (recording->countReaders() == 1);
    REQUIRE (phazite::engine::RecordingFile::countReading() == readingBefore + 1);
    REQUIRE (recording->getBytesReading() > 0);

    const auto hasTrack = [&song, track]
    {
        const auto tracks = phazite::getTrackIDs (song);
        return std::find (tracks.begin(), tracks.end(), track) != tracks.end();
    };

    SUBCASE ("Its track removed")
    {
        phazite::deleteTracks (song, { track }, nullptr);
        REQUIRE (! hasTrack());
    }

    SUBCASE ("Its making undone")
    {
        for (int steps = 0; steps < 10 && hasTrack(); ++steps)
            phazite::undo (song);

        REQUIRE (! hasTrack());
    }

    SUBCASE ("Every device made anew, for another block size")
    {
        host.prepare (phazite::test::EnginePlayback::sampleRate, 2 * phazite::test::EnginePlayback::blockSize, 2, 0);
        CHECK (&screen.getPlayed (added) != playedBefore); // a new sampler, which begins no voice of its own
    }

    // The plan without it plays, stops, and what the engine played before goes (the sampler with it, on this thread).
    playback.play (0.2);
    phazite::playOrStop (song);
    playback.play (0.3);
    REQUIRE (host.dropPlan());
    CHECK (recording->countReaders() == 0);
    CHECK (phazite::engine::RecordingFile::countReading() == readingBefore);

    host.getFileReader().waitUntilCaughtUp();
    CHECK (recording->getBytesReading() == 0);
    CHECK (recording->countBytesHeld() == recording->getBytesKept());
}
