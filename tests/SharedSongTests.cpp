// SPDX-License-Identifier: AGPL-3.0-or-later
// What a share link says of a song (src/player/project/SharedSong.h): its bars, its sections, its waveform and its stems, as
// the page that plays it takes them; and the song exported as the link's file, with them, and its stems in theirs. What those
// files hold is in OpusWriterTests.cpp and SharedStemsTests.cpp; how all of it is sent, in SharingTests.cpp.
#include "DspProbe.h"
#include "OpusFiles.h"
#include "TestClips.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/engine/AudioFiles.h"
#include "model/mixer/internal/Mixer.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Tempo.h"
#include "player/project/Export.h"
#include "player/project/SharedSong.h"
#include "player/project/internal/Export.h"
#include "player/project/internal/SharedSong.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using phazite::BeatDuration;
using phazite::BeatPosition;
using phazite::ExportReport;
using phazite::ExportSettings;
using phazite::SharedSong;

namespace
{
// A song of so many bars of 4/4 at 120 BPM (2 s each), which a clip of a quiet A holds to its end.
struct LongSong
{
    explicit LongSong (int numBars)
    {
        phazite::askFileIdentity (sound); // as it is now, not as the test before left it (model/engine/AudioFiles.h)
        const auto track = phazite::ensureTracks (*song, 1)[0];

        for (int bar = 0; bar < numBars; ++bar)
            REQUIRE (phazite::test::addAudioClip (*song, track, "A", sound, 2.0 * bar, 2.0).isValid());
    }

    phazite::test::TemporaryFolder temp;
    const juce::File sound = phazite::test::writeSound (temp.folder.getChildFile ("A.wav"), 2.0);
    phazite::Song::Ptr song = phazite::createSong();
};

phazite::SectionInfo makeSection (const juce::String& name, double beats, const juce::String& role = {})
{
    phazite::SectionInfo info;
    info.name = name;
    info.length = BeatDuration::fromBeats (beats);
    info.role = role;
    return info;
}

// A sound of one level after another, each for so many samples, in a file's place.
std::unique_ptr<juce::AudioFormatReader> makeSound (const std::vector<std::pair<float, int>>& parts, double sampleRate,
                                                    bool isInverted = false)
{
    auto length = 0;

    for (const auto& part : parts)
        length += part.second;

    juce::AudioBuffer<float> sound (2, length);
    auto at = 0;

    for (const auto& [level, samples] : parts)
        for (int i = 0; i < samples; ++i, ++at)
        {
            const auto sample = (float) (level * std::sin (0.3 * at));
            sound.setSample (0, at, sample);
            sound.setSample (1, at, isInverted ? -sample : sample);
        }

    juce::MemoryBlock bytes;

    {
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::MemoryOutputStream> (bytes, false);
        const auto writer = juce::WavAudioFormat().createWriterFor (
            stream, juce::AudioFormatWriterOptions {}
                        .withSampleRate (sampleRate)
                        .withNumChannels (2)
                        .withBitsPerSample (32)
                        .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (sound, 0, length));
    }

    std::unique_ptr<juce::AudioFormatReader> reader (
        juce::WavAudioFormat().createReaderFor (std::make_unique<juce::MemoryInputStream> (bytes, true).release(), true));
    REQUIRE (reader != nullptr);
    return reader;
}

const auto goOn = [] { return false; };

ExportReport exportAndWait (phazite::Song& song, const juce::File& file, const ExportSettings& settings)
{
    std::optional<ExportReport> report;
    const auto running = phazite::startExport (song, file, settings, [&report] (const ExportReport& r) { report = r; });
    REQUIRE (phazite::test::dispatchMessagesUntil ([&report] { return report.has_value(); }));
    return *report;
}
} // namespace

TEST_CASE ("A link has where each bar of the song starts, through its changes of tempo and time signature, and where the last ends")
{
    LongSong four (4);
    CHECK (phazite::describeForLink (*four.song).bars == std::vector<double> { 0.0, 2.0, 4.0, 6.0, 8.0 });

    // Twice as fast from the third bar on, whose clips begin at the same beats: the fourth ends at 6 s.
    phazite::addTempoChange (*four.song, BeatPosition::fromBeats (8.0), 240.0);
    auto bars = phazite::describeForLink (*four.song).bars;
    REQUIRE (bars.size() >= 5);
    CHECK (std::vector<double> (bars.begin(), bars.begin() + 5) == std::vector<double> { 0.0, 2.0, 4.0, 5.0, 6.0 });

    // In 3/4 from the second bar on, and 7/8 from the third: seconds to a tenth of a millisecond.
    LongSong odd (3);
    phazite::setTempo (*odd.song, 124.0);
    phazite::addTimeSignatureChange (*odd.song, BeatPosition::fromBeats (4.0), { 3, 4 });
    phazite::addTimeSignatureChange (*odd.song, BeatPosition::fromBeats (7.0), { 7, 8 });
    bars = phazite::describeForLink (*odd.song).bars;
    REQUIRE (bars.size() >= 4);
    CHECK (bars[0] == 0.0);
    CHECK (bars[1] == 1.9355); // four beats at 124 BPM
    CHECK (bars[2] == 3.3871); // three more
    CHECK (bars[3] == 5.0806); // three and a half
    CHECK (bars.back() == doctest::Approx (phazite::toSeconds (*odd.song, phazite::getExportRange (*odd.song).getEnd())).epsilon (0.0001));
    CHECK (std::is_sorted (bars.begin(), bars.end()));

    // A song without a clip has no bar.
    CHECK (phazite::describeForLink (*phazite::createSong()).bars == std::vector<double> { 0.0 });
}

TEST_CASE ("A link has each section by the bar it starts with, in its colour, as far as the song goes")
{
    LongSong song (8);
    const auto add = [&song] (const juce::String& name, double start, double length, const juce::String& role = {})
    { return phazite::insertSection (*song.song, BeatPosition::fromBeats (start), makeSection (name, length, role)); };

    add ("Intro", 0.0, 7.5, "intro");
    add ("A little early", 7.5, 4.5, "drop"); // half a beat before the third bar
    add ("Cut short", 12.0, 1.0);
    add ("In its place", 13.0, 7.0, "verse");                 // both by the fourth bar's line: the later stays
    add (juce::String::fromUTF8 ("\xe2\x80\x8b"), 20.0, 8.0); // a name that shows nothing
    add ("After the song", 32.0, 16.0);
    phazite::setSectionColour (*song.song, phazite::getSections (*song.song)[1].id, phazite::TrackColourKey::blue);

    const auto sections = phazite::describeForLink (*song.song).sections;
    REQUIRE (sections.size() == 4);
    CHECK (sections[0].name == "Intro");
    CHECK (sections[0].bar == 1);
    CHECK (sections[0].colour == phazite::TrackColourKey::gray);
    CHECK (sections[1].name == "A little early");
    CHECK (sections[1].bar == 3);
    CHECK (sections[1].colour == phazite::TrackColourKey::blue); // its own, not its role's
    CHECK (sections[2].name == "In its place");
    CHECK (sections[2].bar == 4);
    CHECK (sections[3].name == "Section");
    CHECK (sections[3].bar == 6);

    CHECK (phazite::describeForLink (*LongSong (1).song).sections.empty());

    // No more of them than a link takes: the first.
    LongSong many (1);
    const auto track = phazite::ensureTracks (*many.song, 1)[0];
    REQUIRE (phazite::test::addAudioClip (*many.song, track, "End", many.sound, 2.0 * phazite::maxSharedSections + 20.0, 2.0).isValid());

    for (int bar = 0; bar < phazite::maxSharedSections + 5; ++bar)
        phazite::insertSection (*many.song, BeatPosition::fromBeats (4.0 * bar), makeSection ("Part " + juce::String (bar + 1), 4.0));

    const auto kept = phazite::describeForLink (*many.song).sections;
    REQUIRE ((int) kept.size() == phazite::maxSharedSections);
    CHECK (kept.front().name == "Part 1");
    CHECK (kept.back().bar == phazite::maxSharedSections);
}

TEST_CASE ("A name for a link is one line, and no longer than its page counts")
{
    CHECK (phazite::toSharedText ("  My\tsong\n(mix 2) ", 200) == "My song (mix 2)");
    CHECK (phazite::toSharedText (" \n ", 200).isEmpty());
    CHECK (phazite::toSharedText (juce::String::repeatedString ("abc ", 100), 100).length() == 100 - 1); // no space at its end
    const auto grinning = juce::String (juce::CharPointer_UTF8 ("\xf0\x9f\x98\x80"));                    // two of JavaScript's letters
    CHECK (phazite::toSharedText (juce::String::repeatedString (grinning, 80), 100) == juce::String::repeatedString (grinning, 50));
    CHECK (phazite::toSharedText ("a" + juce::String::repeatedString (grinning, 80), 100).length() == 1 + 49);

    // One of nothing but letters that show nothing by themselves is none, as the server has it: a Hangul filler, a blank of
    // Braille, an accent. Beside others they stay: a heart has one that makes it red.
    for (const auto* blank : { "\xe3\x85\xa4", "\xe2\xa0\x80 \xe3\x85\xa4", "\xcc\x81", "\xf3\xa0\x81\xa7" })
        CHECK (phazite::toSharedText (juce::String::fromUTF8 (blank), 100).isEmpty());

    for (const auto* shown : { "\xe2\x9d\xa4\xef\xb8\x8f", "e\xcc\x81", "\xe3\x85\xa4 A \xe3\x85\xa4", "\xea\xb0\x80" })
        CHECK (phazite::toSharedText (juce::String::fromUTF8 (shown), 100) == juce::String::fromUTF8 (shown));

    // Nor has one other white space at its ends than the server takes off them: a space that keeps a line together, say, or as
    // wide as a Japanese letter. Two names that differ by it alone would be one there.
    for (const juce::juce_wchar space : { 0xa0, 0x1680, 0x2000, 0x200a, 0x2028, 0x2029, 0x202f, 0x205f, 0x3000, 0xfeff })
    {
        CAPTURE ((int) space);
        const auto blank = juce::String::charToString (space);
        CHECK (phazite::toSharedText (blank, 100).isEmpty());
        CHECK (phazite::toSharedText (blank + "Bass " + blank, 100) == "Bass");
    }
}

TEST_CASE ("A link's waveform says how loud each slice of each bar is, next to the loudest")
{
    // Two bars, one of 2 s and one of 1 s: the first half at a half, the rest of it at a quarter; and silence, which ends loud.
    constexpr double sampleRate = 48000.0;
    const auto sound = makeSound ({ { 0.5f, 48000 }, { 0.25f, 48000 }, { 0.0f, 46500 }, { 1.0f, 1500 } }, sampleRate);
    const auto waveform = phazite::measureWaveform (*sound, { 0.0, 2.0, 3.0 }, goOn);
    REQUIRE (waveform.size() == 2 * phazite::waveformSlices);

    for (size_t i = 0; i < waveform.size(); ++i)
    {
        INFO ("slice ", i);
        const auto expected = i < 16 ? 128 : i < 32 ? 64 : i < 63 ? 0 : 255;
        CHECK (std::abs ((int) waveform[i] - expected) <= 1);
    }

    // As both channels sound together: one the other's opposite is silent. And silence is silent.
    const auto opposite = makeSound ({ { 0.5f, 96000 } }, sampleRate, true), silence = makeSound ({ { 0.0f, 96000 } }, sampleRate);
    const std::vector<unsigned char> nothing (phazite::waveformSlices, 0);
    CHECK (phazite::measureWaveform (*opposite, { 0.0, 2.0 }, goOn) == nothing);
    CHECK (phazite::measureWaveform (*silence, { 0.0, 2.0 }, goOn) == nothing);

    // Bars after the sound's end are silent, and a sample that is no number.
    const auto wrong = makeSound ({ { 0.5f, 48000 }, { std::numeric_limits<float>::quiet_NaN(), 48000 } }, sampleRate);
    const auto after = phazite::measureWaveform (*wrong, { 0.0, 1.0, 2.0, 3.0 }, goOn);
    REQUIRE (after.size() == 3 * phazite::waveformSlices);
    CHECK (*std::min_element (after.begin(), after.begin() + phazite::waveformSlices) > 250);
    CHECK (*std::max_element (after.begin() + phazite::waveformSlices, after.end()) == 0);

    // So many bars that a link takes no more than fewer slices of each.
    std::vector<double> many (9'001);

    for (size_t i = 0; i < many.size(); ++i)
        many[i] = (double) i * 0.0003;

    const auto coarse = phazite::measureWaveform (*sound, many, goOn);
    CHECK (coarse.size() == 9'000 * 27);
    CHECK (coarse.size() <= (size_t) phazite::maxWaveformBytes);

    CHECK (phazite::measureWaveform (*sound, { 0.0, 2.0, 3.0 }, [] { return true; }).empty()); // stopped
    CHECK (phazite::measureWaveform (*sound, { 0.0 }, goOn).empty());                          // no bar
}

TEST_CASE ("A song too long for a link is told so before anything is made of it")
{
    phazite::SharedSong song;
    CHECK (phazite::findWhyNotShared (song).isEmpty()); // that there is nothing in it, the export says
    song.bars = { 0.0, phazite::maxSharedSeconds };
    CHECK (phazite::findWhyNotShared (song).isEmpty());
    song.bars.push_back (phazite::maxSharedSeconds + 2.0);
    CHECK (phazite::findWhyNotShared (song).contains ("45 minutes"));

    song.bars.assign ((size_t) phazite::maxSharedBars + 1, 1.0);
    CHECK (phazite::findWhyNotShared (song).isEmpty());
    song.bars.push_back (2.0);
    CHECK (phazite::findWhyNotShared (song).contains ("10000"));
}

TEST_CASE ("A song exports as a link's file, at its own level, with its waveform")
{
    LongSong song (3);
    const auto folder = song.temp.folder.getChildFile ("Shared");
    ExportSettings settings;
    settings.format = ExportSettings::Format::opus;
    CHECK_FALSE (phazite::isValid (settings)); // at 44.1 kHz
    settings.sampleRate = phazite::opusSampleRate;
    CHECK (phazite::isValid (settings));
    CHECK (phazite::getFileSuffix (settings.format) == ".mp4");

    auto wrong = settings;
    wrong.loudnessTarget = -14.0;
    CHECK_FALSE (phazite::isValid (wrong));

    settings.waveformBars = phazite::describeForLink (*song.song).bars;
    REQUIRE (settings.waveformBars.size() == 4);
    const auto report = exportAndWait (*song.song, folder.getChildFile ("Song.mp4"), settings);
    REQUIRE (report.result.wasOk());
    CHECK (folder.getNumberOfChildFiles (juce::File::findFilesAndDirectories) == 1);

    // An MP4 file, a small one.
    juce::MemoryBlock bytes;
    REQUIRE (report.file.loadFileAsData (bytes));
    CHECK (std::string (bytes.begin() + 4, bytes.begin() + 12) == "ftypisom");
    CHECK (bytes.getSize() > 10000);
    CHECK (bytes.getSize() < 240000); // 6 s at 256 kbit/s are 192 kB

    // What is said of it is what a WAV file of the song says.
    ExportSettings asWav;
    asWav.sampleRate = phazite::opusSampleRate;
    asWav.bitDepth = 32;
    const auto wav = exportAndWait (*song.song, song.temp.folder.getChildFile ("Song.wav"), asWav);
    REQUIRE (wav.result.wasOk());
    CHECK (report.seconds == doctest::Approx (wav.seconds));
    CHECK (report.seconds >= 6.0);
    CHECK (report.integratedLufs == doctest::Approx (wav.integratedLufs).epsilon (0.001));
    CHECK (report.truePeakDb == doctest::Approx (wav.truePeakDb).epsilon (0.001));
    CHECK (wav.waveform.empty()); // which it wasn't asked for

    // A steady tone, each slice as loud as the next but where one clip follows another.
    REQUIRE (report.waveform.size() == 3 * phazite::waveformSlices);
    CHECK (std::count_if (report.waveform.begin(), report.waveform.end(), [] (unsigned char level) { return level > 245; }) > 90);
}

TEST_CASE ("A link has the song's stems in the mixer's order, each by a name of its own and in its track's colour")
{
    // Two of one name, one that is called as the second of them is then, one whose name shows nothing, and two whose long
    // names are the same as far as a link takes them; then one that plays nothing, and one that is muted.
    LongSong song (1);
    const auto tracks = phazite::ensureTracks (*song.song, 8);
    const auto letters = juce::String::repeatedString ("x", phazite::maxSharedName);
    const juce::StringArray names { "Bass",        "Bass",        "Bass 2", juce::String::fromUTF8 ("\xe2\x80\x8b"),
                                    letters + "1", letters + "2", "Empty",  "Muted" };

    for (int i = 0; i < names.size(); ++i)
    {
        phazite::setTrackName (*song.song, tracks[(size_t) i], names[i]);

        if (i > 0 && names[i] != "Empty")
            REQUIRE (phazite::test::addAudioClip (*song.song, tracks[(size_t) i], "A", song.sound, 0.0, 1.0).isValid());
    }

    phazite::setTrackMuted (*song.song, tracks[7], true);
    phazite::setTrackColour (*song.song, tracks[1], phazite::TrackColourKey::vermilion);

    const auto stems = phazite::describeForLink (*song.song).stems;
    REQUIRE (stems.size() == 6);
    const juce::StringArray expected { "Bass", "Bass 2", "Bass 2 2", "Track", letters, letters.dropLastCharacters (2) + " 2" };

    for (size_t i = 0; i < stems.size(); ++i)
    {
        CAPTURE (i);
        CHECK (stems[i].name == expected[(int) i]);
        CHECK (stems[i].track == tracks[i]);
        CHECK (stems[i].colour == phazite::getTrackColour (*song.song, tracks[i], (int) i));
    }

    CHECK (stems[1].colour == phazite::TrackColourKey::vermilion);
    CHECK (phazite::describeForLink (*phazite::createSong()).stems.empty());
}

TEST_CASE ("The track whose stem a link made now would call so is found by that name")
{
    LongSong song (1);
    const auto tracks = phazite::ensureTracks (*song.song, 3);

    for (const auto track : tracks)
        phazite::setTrackName (*song.song, track, "Bass");

    REQUIRE (phazite::test::addAudioClip (*song.song, tracks[1], "A", song.sound, 0.0, 1.0).isValid());
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    CHECK_FALSE (phazite::findTrackOfStem (context, "Bass").isValid()); // no project is open
    phazite::setSong (context, song.song.get());
    CHECK (phazite::findTrackOfStem (context, "Bass") == tracks[0]);
    CHECK (phazite::findTrackOfStem (context, "Bass 2") == tracks[1]);
    CHECK_FALSE (phazite::findTrackOfStem (context, "Bass 3").isValid()); // it plays nothing, and so makes no stem
    CHECK_FALSE (phazite::findTrackOfStem (context, {}).isValid());
    phazite::setSong (context, nullptr);
}

TEST_CASE ("A link has a song's stems where there are two or more, and no more than it takes")
{
    SharedSong song;
    song.bars = { 0.0, 60.0 };
    song.stems.resize (1);
    CHECK (phazite::findWhyNoStems (song).contains ("at least two tracks"));
    song.stems.resize (2);
    CHECK (phazite::findWhyNoStems (song).isEmpty());
    song.stems.resize ((size_t) phazite::maxSharedStems);
    CHECK (phazite::findWhyNoStems (song).isEmpty());
    song.stems.resize ((size_t) phazite::maxSharedStems + 1);
    CHECK (phazite::findWhyNoStems (song).contains ("up to 32 stems, and this song has 33."));

    // Five hours of sound in all.
    song.stems.resize (10);
    song.bars.back() = 30.0 * 60.0;
    CHECK (phazite::findWhyNoStems (song).isEmpty());
    song.bars.back() += 1.0;
    CHECK (phazite::findWhyNoStems (song).contains ("too large"));
}

namespace
{
// A song for a link of two bars, with an A throughout and a higher note in the second, and a master that turns them down; and
// where it goes, and its stems.
struct SongWithStems : LongSong
{
    SongWithStems()
        : LongSong (2)
    {
        const auto high = phazite::test::writeSound (temp.folder.getChildFile ("E.wav"), 2.0, 1320.0);
        REQUIRE (phazite::test::addAudioClip (*song, phazite::ensureTracks (*song, 2)[1], "E", high, 2.0, 2.0).isValid());
        phazite::setChannelVolume (*song, phazite::getMasterID (*song), -12.0f);
        settings.format = ExportSettings::Format::opus;
        settings.sampleRate = phazite::opusSampleRate;
        settings.stems = true;
        REQUIRE (phazite::isValid (settings));
    }

    int countFiles() const { return folder.getNumberOfChildFiles (juce::File::findFilesAndDirectories | juce::File::ignoreHiddenFiles); }

    const juce::File folder = temp.folder.getChildFile ("Shared"), file = folder.getChildFile ("My 1. Song.mp4"),
                     stemsFile = folder.getChildFile ("My 1. Song Stems.mp4");
    ExportSettings settings;
};
} // namespace

TEST_CASE ("A song exports for a link with its stems in one file beside it, each as the song has it")
{
    SongWithStems made;
    CHECK (phazite::getStemsFile (made.file) == made.stemsFile);

    std::optional<ExportReport> report;
    const auto running = phazite::startExport (*made.song, made.file, made.settings, [&report] (const ExportReport& r) { report = r; });
    auto progress = 0.0f;
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&]
        {
            const auto now = report.has_value() ? 1.0f : running->getProgress();
            CHECK (now >= progress);
            CHECK (now <= 1.0f);
            progress = now;

            // The song and its two stems are played first, each into a file, which takes four fifths; then their file is written.
            const auto numPlayed = made.folder.getNumberOfChildFiles (juce::File::findFiles, "*.wav");

            if (numPlayed < 3 && made.folder.getNumberOfChildFiles (juce::File::findFiles, "*Stems*") == 0)
                CHECK (now < 0.8 * numPlayed / 3.0 + 0.001);

            return report.has_value();
        }));
    REQUIRE_MESSAGE (report->result.wasOk(), report->result.getErrorMessage());
    CHECK (report->file == made.file);
    CHECK (report->stems == juce::Array<juce::File> { made.stemsFile });
    CHECK (made.countFiles() == 2);

    const auto stemsBytes = phazite::test::readBytes (made.stemsFile);
    REQUIRE (phazite::test::Boxes (stemsBytes).numTracks == 2);
    const auto song = phazite::test::playTrack (phazite::test::readBytes (made.file));
    CHECK (song.getNumSamples() >= 4 * 48000);

    // Each note is in its own stem alone, as loud as in the song.
    for (int track = 1; track <= 2; ++track)
    {
        const auto stem = phazite::test::playTrack (stemsBytes, track);
        CHECK (stem.getNumSamples() == song.getNumSamples());

        for (const auto hertz : { 220.0, 1320.0 })
        {
            CAPTURE (track);
            CAPTURE (hertz);
            const auto getLevel = [hertz] (const juce::AudioBuffer<float>& sound)
            { return phazite::test::probe::getToneLevel (sound, 0, hertz, phazite::opusSampleRate, 3 * 48000, 24000); };
            const auto expected = (hertz < 1000.0) == (track == 1) ? getLevel (song) : 0.0;
            CHECK (std::abs (getLevel (stem) - expected) < 0.001);
            CHECK (getLevel (song) > 0.03);
        }
    }
}

TEST_CASE ("A song for a link whose export with stems is canceled leaves nothing")
{
    SongWithStems made;

    for (const auto until : { 0.0f, 0.4f, 0.8f, 0.9f })
    {
        CAPTURE (until);
        auto isFinished = false;

        {
            const auto running =
                phazite::startExport (*made.song, made.file, made.settings, [&isFinished] (const ExportReport&) { isFinished = true; });
            REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return isFinished || running->getProgress() >= until; }));
        }

        // Unless it was quicker than this test.
        CHECK (made.countFiles() == (isFinished ? 2 : 0));
        made.file.deleteFile();
        made.stemsFile.deleteFile();
    }
}

TEST_CASE ("A song for a link isn't there without its stems where theirs can't be, nor they without it")
{
    SongWithStems made;

    // A folder with something in it in the place of either.
    for (const auto& taken : { made.stemsFile, made.file })
    {
        CAPTURE (taken.getFileName().toStdString());
        REQUIRE (taken.getChildFile ("Something").createDirectory().wasOk());
        const auto report = exportAndWait (*made.song, made.file, made.settings);
        CHECK (report.result.getErrorMessage().contains (taken.getFileName()));
        CHECK (report.stems.isEmpty());
        CHECK (made.countFiles() == 1);
        REQUIRE (taken.deleteRecursively());
    }

    // And the song alone is as it was.
    made.settings.stems = false;
    const auto report = exportAndWait (*made.song, made.file, made.settings);
    CHECK (report.result.wasOk());
    CHECK (report.stems.isEmpty());
    CHECK (made.countFiles() == 1);
}
