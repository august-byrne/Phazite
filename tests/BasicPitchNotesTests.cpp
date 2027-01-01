// SPDX-License-Identifier: AGPL-3.0-or-later
// Basic Pitch's note making as Phazite ports it (src/services/BasicPitchNotes.h), on answers of the model written by hand, and
// the windows a sound is cut into for the model (src/services/BasicPitch.h), with a stand-in for it: neither needs the model.
// The model itself is heard in BasicPitchNetworkTests.cpp and AudioToMidiTests.cpp.
#include "TestHelpers.h"
#include "services/BasicPitch.h"
#include "services/BasicPitchNotes.h"

#include <cstddef>
#include <vector>

namespace
{
using phazite::getFrameTime;
using phazite::HeardNote;
using phazite::makeNotes;
using phazite::NoteActivations;
using phazite::NoteFinding;
namespace basicPitch = phazite::basicPitch;

constexpr int middleC = 60 - 21; // among the piano's 88, from the lowest A

// What the model would answer for silence, with sounds put into it.
struct Answer
{
    NoteActivations heard;

    explicit Answer (int frames)
    {
        heard.frames = frames;
        heard.notes.resize ((std::size_t) frames * NoteActivations::notesWide);
        heard.onsets.resize ((std::size_t) frames * NoteActivations::notesWide);
        heard.contours.resize ((std::size_t) frames * NoteActivations::pitchesWide);
    }

    // A note sounding from a frame up to another, with nothing said of how it starts; and a start.
    void sound (int note, int first, int last, float sure = 0.8f)
    {
        for (int frame = first; frame < last; ++frame)
            heard.notes[(std::size_t) (frame * NoteActivations::notesWide + note)] = sure;
    }

    void start (int note, int frame, float sure = 0.9f) { heard.onsets[(std::size_t) (frame * NoteActivations::notesWide + note)] = sure; }

    // A pitch, in thirds of a semitone from a note's.
    void pitch (int note, int thirds, int first, int last, float sure)
    {
        for (int frame = first; frame < last; ++frame)
            heard.contours[(std::size_t) (frame * NoteActivations::pitchesWide + note * 3 + thirds)] = sure;
    }
};

void checkNote (const HeardNote& note, int pitch, int first, int last)
{
    CHECK (note.pitch == pitch);
    CHECK (note.start == doctest::Approx (getFrameTime (first)));
    CHECK (note.end == doctest::Approx (getFrameTime (last)));
}
} // namespace

TEST_CASE ("Basic Pitch's frames are 256 samples apart, less what each of the model's windows adds")
{
    CHECK (getFrameTime (0) == doctest::Approx (0.0));
    CHECK (getFrameTime (171) == doctest::Approx (171.0 * 256.0 / 22050.0));

    // 172 frames are 188 samples longer than a window's 43,844, and 1.8 ms go with them.
    CHECK (getFrameTime (172) == doctest::Approx (43844.0 / 22050.0 - 0.0018));
    CHECK (getFrameTime (344) == doctest::Approx (2.0 * getFrameTime (172)));
}

TEST_CASE ("A note is heard from its start until it goes quiet, as loud as it was sure")
{
    Answer answer (100);
    answer.start (middleC, 20);
    answer.sound (middleC, 20, 60);
    answer.sound (middleC + 1, 25, 55, 0.4f); // the key beside it, which sounds along: no note of its own

    const auto notes = makeNotes (answer.heard);
    REQUIRE (notes.size() == 1);
    checkNote (notes[0], 60, 20, 60);
    CHECK (notes[0].loudness == doctest::Approx (0.8f));

    // A gap of ten frames is still the same note, and one of eleven ends it. It comes back quietly, as a rise of more than half
    // the surest one would be a start of its own.
    Answer gaps (160);
    gaps.start (middleC, 20);
    gaps.sound (middleC, 20, 60);
    gaps.sound (middleC, 70, 90, 0.35f);
    gaps.start (middleC + 12, 20);
    gaps.sound (middleC + 12, 20, 60);
    gaps.sound (middleC + 12, 71, 75, 0.35f);
    const auto two = makeNotes (gaps.heard);
    REQUIRE (two.size() == 2);
    checkNote (two[0], 60, 20, 90);
    checkNote (two[1], 72, 20, 60);
}

TEST_CASE ("The notes of a chord are each their own, and a note struck again is two")
{
    Answer answer (120);

    for (const auto note : { middleC, middleC + 4, middleC + 7 })
    {
        answer.start (note, 10);
        answer.sound (note, 10, 50);
    }

    answer.sound (middleC, 50, 90);
    answer.start (middleC, 50);

    const auto notes = makeNotes (answer.heard);
    REQUIRE (notes.size() == 4);
    checkNote (notes[0], 60, 10, 50);
    checkNote (notes[1], 64, 10, 50);
    checkNote (notes[2], 67, 10, 50);
    checkNote (notes[3], 60, 50, 90);
}

TEST_CASE ("A note as short as the shortest or shorter is left out")
{
    // 127.7 ms are eleven frames.
    for (const auto length : { 11, 12 })
    {
        INFO ("frames: " << length);
        Answer answer (100);
        answer.start (middleC, 30);
        answer.sound (middleC, 30, 30 + length);
        CHECK (makeNotes (answer.heard).size() == (length > 11 ? 1u : 0u));
        CHECK (makeNotes (answer.heard, { .shortestMilliseconds = 50.0 }).size() == 1);
    }
}

TEST_CASE ("The thresholds say how sure a start and a sound must be")
{
    Answer answer (100);
    answer.start (middleC, 20, 0.45f);
    answer.sound (middleC, 20, 60, 0.25f);
    CHECK (makeNotes (answer.heard).empty());
    CHECK (makeNotes (answer.heard, { .onsetThreshold = 0.4 }).empty()); // quiet from its start on
    CHECK (makeNotes (answer.heard, { .onsetThreshold = 0.4, .soundThreshold = 0.2 }).size() == 1);
}

TEST_CASE ("A sound that rises at once starts a note though the model heard no start, and one that was always there is a note too")
{
    Answer rises (120);
    rises.start (middleC, 10);
    rises.sound (middleC, 10, 50);
    rises.sound (middleC + 12, 60, 100);
    const auto two = makeNotes (rises.heard);
    REQUIRE (two.size() == 2);
    checkNote (two[1], 72, 60, 100);

    // Nothing rises or starts at all: what sounds surely is a note by itself, its last frame lost, as Basic Pitch counts it.
    Answer leftOver (100);
    leftOver.sound (middleC, 30, 60);
    const auto one = makeNotes (leftOver.heard);
    REQUIRE (one.size() == 1);
    checkNote (one[0], 60, 30, 59);
}

TEST_CASE ("A note that plays alone gives its bend, a frame at a time, and notes that sound together none")
{
    Answer answer (160);
    answer.start (middleC, 20);
    answer.sound (middleC, 20, 60);
    answer.pitch (middleC, 0, 20, 40, 0.8f);
    answer.pitch (middleC, 1, 40, 60, 0.8f);
    answer.pitch (middleC, 12, 20, 60, 0.9f); // another note's, too far off to be this one's bend

    const auto notes = makeNotes (answer.heard);
    REQUIRE (notes.size() == 1);
    REQUIRE (notes[0].bend.size() == 40);
    CHECK (notes[0].bend.front() == doctest::Approx (0.0f));
    CHECK (notes[0].bend[19] == doctest::Approx (0.0f));
    CHECK (notes[0].bend[20] == doctest::Approx (1.0f / 3.0f));
    CHECK (notes[0].bend.back() == doctest::Approx (1.0f / 3.0f));
    CHECK (makeNotes (answer.heard, { .bends = false })[0].bend.empty());

    // Another that starts while it sounds; and a third, alone.
    answer.start (middleC + 7, 50);
    answer.sound (middleC + 7, 50, 90);
    answer.start (middleC, 110);
    answer.sound (middleC, 110, 140);
    const auto three = makeNotes (answer.heard);
    REQUIRE (three.size() == 3);
    CHECK (three[0].bend.empty());
    CHECK (three[1].bend.empty());
    CHECK (three[2].bend.size() == 30);
}

TEST_CASE ("Nothing comes of silence, of an answer that isn't whole, or of one stopped")
{
    CHECK (makeNotes (Answer (100).heard).empty());
    CHECK (makeNotes ({}).empty());

    Answer answer (100);
    answer.start (middleC, 20);
    answer.sound (middleC, 20, 60);
    CHECK (makeNotes (answer.heard, {}, [] { return true; }).empty());
    answer.heard.contours.pop_back();
    CHECK (makeNotes (answer.heard).empty());
}

//==============================================================================
namespace
{
// Answers each window with its own number and the frame's, and keeps the windows.
struct StandIn
{
    std::vector<std::vector<float>> windows;

    juce::Result operator() (const std::vector<float>& window, NoteActivations& answer)
    {
        answer = Answer (basicPitch::windowFrames).heard;

        for (int frame = 0; frame < answer.frames; ++frame)
        {
            const auto number = (float) ((int) windows.size() * 1000 + frame);
            answer.notes[(std::size_t) (frame * NoteActivations::notesWide)] = number;
            answer.onsets[(std::size_t) (frame * NoteActivations::notesWide)] = number;
            answer.contours[(std::size_t) (frame * NoteActivations::pitchesWide)] = number;
        }

        windows.push_back (window);
        return juce::Result::ok();
    }
};
} // namespace

TEST_CASE ("A sound goes through the model in windows that overlap, whose middles are put together as long as the sound")
{
    // Three seconds, each sample its own number.
    std::vector<float> sound (66150);

    for (std::size_t i = 0; i < sound.size(); ++i)
        sound[i] = (float) (i + 1);

    StandIn model;
    NoteActivations all;
    std::vector<double> told;
    REQUIRE (basicPitch::runInWindows (
                 sound, [&model] (const std::vector<float>& window, NoteActivations& answer) { return model (window, answer); }, all, {},
                 [&told] (double done) { told.push_back (done); })
                 .wasOk());

    // Half an overlap of silence (15 frames of 256 samples), then the sound; the next window 142 frames on.
    REQUIRE (model.windows.size() == 2);
    const auto &first = model.windows[0], &second = model.windows[1];
    REQUIRE (first.size() == (std::size_t) basicPitch::windowSamples);
    CHECK (juce::exactlyEqual (first[3839], 0.0f));
    CHECK (juce::exactlyEqual (first[3840], 1.0f));
    CHECK (juce::exactlyEqual (second[0], (float) (36164 - 3840 + 1)));
    CHECK (juce::exactlyEqual (second[33825], 66150.0f)); // the sound's last
    CHECK (juce::exactlyEqual (second[33826], 0.0f));     // and silence after it

    CHECK (all.isWhole());
    CHECK (all.frames == 259); // 66,150 samples, at 142 frames for each 36,164
    CHECK (juce::exactlyEqual (all.notes[0], 15.0f));
    CHECK (juce::exactlyEqual (all.notes[(std::size_t) (141 * NoteActivations::notesWide)], 156.0f));
    CHECK (juce::exactlyEqual (all.notes[(std::size_t) (142 * NoteActivations::notesWide)], 1015.0f));
    CHECK (juce::exactlyEqual (all.contours[(std::size_t) (142 * NoteActivations::pitchesWide)], 1015.0f));
    REQUIRE (told.size() == 2);
    CHECK (told[0] < told[1]);
    CHECK (told[1] == doctest::Approx (1.0));
}

TEST_CASE ("Between two windows it stops when asked, and what fails in one is told")
{
    const std::vector<float> sound (200000);
    StandIn model;
    NoteActivations all;
    const auto run = [&model] (const std::vector<float>& window, NoteActivations& answer) { return model (window, answer); };
    CHECK (basicPitch::runInWindows (sound, run, all, [&model] { return model.windows.size() == 2; }, {}).wasOk());
    CHECK (model.windows.size() == 2);

    const auto failed = basicPitch::runInWindows (sound, [] (const std::vector<float>&, NoteActivations&)
                                                  { return juce::Result::fail ("no"); }, all, {}, {});
    CHECK (failed.getErrorMessage() == "no");

    // An answer of another size isn't this model's.
    const auto odd = basicPitch::runInWindows (sound,
                                               [] (const std::vector<float>&, NoteActivations& answer)
                                               {
                                                   answer = Answer (10).heard;
                                                   return juce::Result::ok();
                                               },
                                               all, {}, {});
    CHECK (odd.failed());
}
