// SPDX-License-Identifier: AGPL-3.0-or-later
// What a share link says of a song (src/player/project/SharedSong.h): its bars, its sections and its waveform, as the page
// that plays it takes them; and the song exported as the link's file, with them. What that file holds is in
// OpusWriterTests.cpp; how both are sent, in SharingTests.cpp.
#include "TestClips.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/engine/AudioFiles.h"
#include "model/project/internal/Project.h"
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
    wrong.stems = true;
    CHECK_FALSE (phazite::isValid (wrong));
    wrong = settings;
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
