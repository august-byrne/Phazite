// SPDX-License-Identifier: AGPL-3.0-or-later
// A plan that ends before its song does, or goes round a part of it (src/engine/core/PlanEnd.h), which a render of a part of
// the song plays: each piece of it as it was up to the end and with nothing of what comes after (its notes and pedals, its
// automation, its tempo map, its audio clips), and the engine playing it whole. How an exported part of a song sounds is in
// ExportPartTests.cpp.
#include "TestHelpers.h"
#include "engine/audio/AudioRegion.h"
#include "engine/audio/FileReader.h"
#include "engine/automation/Curve.h"
#include "engine/core/Engine.h"
#include "engine/core/Plan.h"
#include "engine/core/PlanEnd.h"
#include "engine/core/TempoMap.h"
#include "engine/nodes/Container.h"
#include "engine/nodes/DeviceNode.h"
#include "engine/nodes/NoteSequence.h"
#include "engine/nodes/Strip.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace
{
namespace dev = phazite::devices;
namespace engine = phazite::engine;
using Event = engine::NoteSequence::Event;
using Type = dev::NoteEvent::Type;
constexpr double rate = 48000.0;
constexpr int blockSize = 512;

// What a sequence plays from a beat on, in its order.
std::vector<Event> getEventsFrom (const engine::NoteSequence& sequence, double beat)
{
    std::vector<Event> events;

    for (const auto& event : sequence.getEvents())
        if (event.beat >= beat)
            events.push_back (event);

    return events;
}

bool isSame (const Event& a, const Event& b)
{
    return juce::exactlyEqual (a.beat, b.beat) && a.type == b.type && a.number == b.number && juce::exactlyEqual (a.value, b.value)
           && a.channel == b.channel;
}

// A file of one level throughout, mono at the tests' rate, ten seconds long.
struct LevelReader final : engine::SampleReader
{
    int getNumChannels() const override { return 1; }
    double getSampleRate() const override { return rate; }
    std::int64_t getLength() const override { return 10 * (std::int64_t) rate; }

    bool read (juce::AudioBuffer<float>& buffer, std::int64_t, int numSamples) override
    {
        juce::FloatVectorOperations::fill (buffer.getWritePointer (0), 0.5f, numSamples);
        return true;
    }
};

// One of a tone, as long, no moment of which sounds like another near it.
struct ToneReader final : engine::SampleReader
{
    int getNumChannels() const override { return 1; }
    double getSampleRate() const override { return rate; }
    std::int64_t getLength() const override { return 10 * (std::int64_t) rate; }

    bool read (juce::AudioBuffer<float>& buffer, std::int64_t start, int numSamples) override
    {
        for (int i = 0; i < numSamples; ++i)
            buffer.setSample (0, i, 0.5f * (float) std::sin (0.031 * (double) (start + i)));

        return true;
    }
};

// What plays a file from one sample of the song to another, from a sample of the file on.
engine::AudioRegion makeRegion (const std::shared_ptr<engine::AudioFile>& file, std::int64_t start, std::int64_t end, std::int64_t from = 0)
{
    engine::AudioRegion region;
    region.file = file;
    region.state = std::make_shared<engine::RegionState> (*file, rate);
    region.start = start;
    region.length = end - start;
    region.fileStart = (double) from;
    return region;
}

engine::Plan::Strip makeStrip (std::int64_t id)
{
    engine::Plan::Strip strip;
    strip.id = id;
    strip.state = std::make_shared<engine::StripState>();
    strip.state->prepare (rate, blockSize);
    return strip;
}

// A plan at 120 BPM in 4/4 (a beat is 24000 samples) of a track (ID 1) playing these, and the master.
std::unique_ptr<engine::Plan> makePlanOf (std::vector<engine::AudioRegion> regions)
{
    auto plan = std::make_unique<engine::Plan>();
    plan->tempo = engine::TempoMap ({ { 0.0, 120.0 } }, { { 0.0, 4, 4 } }, rate);
    plan->maximumBlockSize = blockSize;
    auto track = makeStrip (1), master = makeStrip (0);
    track.audio = std::move (regions);
    master.inputs.push_back ({ 0, nullptr });
    plan->strips.push_back (std::move (track));
    plan->strips.push_back (std::move (master));
    return plan;
}

// The same of a track playing a file of one level from one sample of the song to another, once or several times.
std::unique_ptr<engine::Plan> makePlanOfClips (const std::vector<std::pair<std::int64_t, std::int64_t>>& clips)
{
    std::vector<engine::AudioRegion> regions;

    for (const auto& [start, end] : clips)
        regions.push_back (makeRegion (std::make_shared<engine::AudioFile> (std::make_unique<LevelReader>(), nullptr), start, end));

    return makePlanOf (std::move (regions));
}

// What a plan plays from the song's start, or from a beat of it, as a render plays it.
juce::AudioBuffer<float> render (std::unique_ptr<engine::Plan> plan, int numSamples, double beat = 0.0)
{
    engine::Engine player;
    player.prepare (rate, blockSize);
    player.setPlan (std::move (plan));
    player.locate (beat);
    return player.render (numSamples);
}

// How many samples of one sound aren't those of another, from a place in both on.
int countDifferent (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b, int from, int to)
{
    REQUIRE (std::min (a.getNumSamples(), b.getNumSamples()) >= to);
    auto different = 0;

    for (int channel = 0; channel < 2; ++channel)
        for (int i = from; i < to; ++i)
            different += juce::exactlyEqual (a.getSample (channel, i), b.getSample (channel, i)) ? 0 : 1;

    return different;
}
} // namespace

TEST_CASE ("Notes ended at a beat: those sounding there end there, none starts there or after it, and those before are as they were")
{
    const engine::NoteSequence song ({ { 0.0, 1.0, 60, 0.5f },                  // over before it
                                       { 1.0, 4.0, 62, 0.6f },                  // to it
                                       { 2.0, 9.0, 64, 0.7f, false, false, 3 }, // over it, on a channel of its own
                                       { 3.0, 5.0, 65, 0.8f, false, true },     // over it, a portamento
                                       { 4.0, 5.0, 67, 0.9f },                  // from it
                                       { 6.0, 7.0, 69, 0.4f } },                // after it
                                     {});
    const auto ended = song.endedAt (4.0);

    // Up to it, event for event.
    for (const auto& event : ended.getEvents())
        CHECK (event.beat <= 4.0);

    std::vector<Event> before;

    for (const auto& event : song.getEvents())
        if (event.beat < 4.0)
            before.push_back (event);

    REQUIRE (ended.getEvents().size() >= before.size());

    for (size_t i = 0; i < before.size(); ++i)
    {
        CAPTURE (i);
        CHECK (isSame (ended.getEvents()[i], before[i]));
    }

    // At it, the three that sound end, each on its channel, and nothing else happens.
    const auto there = getEventsFrom (ended, 4.0);
    REQUIRE (there.size() == 3);

    for (const auto& event : there)
        CHECK (event.type == Type::noteOff);

    CHECK (std::count_if (there.begin(), there.end(), [] (const Event& e) { return e.number == 64 && e.channel == 3; }) == 1);
    CHECK (ended.getNotes().size() == 4);

    // An end after everything takes nothing away, and one at the start everything.
    CHECK (song.endedAt (20.0).getEvents().size() == song.getEvents().size());
    CHECK (song.endedAt (0.0).isEmpty());
}

TEST_CASE ("Notes ended at a beat: a slide glides as fast as it did, and the controllers keep their values to the last bit")
{
    const engine::NoteSequence song (
        { { 0.0, 8.0, 60, 0.5f }, { 3.0, 7.0, 72, 0.0f, true } }, // a slide of four beats, a quarter of it before the end
        { { 0.5, Type::pitchBend, 0, -0.123f },
          { 1.5, Type::controller, 1, 0.61f, 2 },
          { 2.0, Type::aftertouch, 60, 0.37f },
          { 2.5, Type::channelPressure, 0, 0.9f, 5 },
          { 3.5, Type::programChange, 12, 0.0f },
          { 4.0, Type::pitchBend, 0, 0.5f },
          { 4.5, Type::controller, 1, 0.2f, 2 } });
    const auto ended = song.endedAt (4.0);
    size_t next = 0;

    for (const auto& event : song.getEvents())
    {
        if (event.beat >= 4.0)
            break;

        CAPTURE (event.beat);
        REQUIRE (next < ended.getEvents().size());
        CHECK (isSame (ended.getEvents()[next], event));
        ++next;
    }

    REQUIRE (getEventsFrom (ended, 4.0).size() == 1); // the note's end, and no bend nor controller from the beat on
    CHECK (getEventsFrom (ended, 4.0)[0].type == Type::noteOff);
}

TEST_CASE ("Notes ended at a beat: the pedals held there come up, which would hold the notes on, and no other controller moves")
{
    for (const auto pedal : { 64, 66, 69 }) // sustain, sostenuto, hold 2
    {
        CAPTURE (pedal);
        const engine::NoteSequence held ({ { 0.0, 3.0, 60, 0.5f } },
                                         { { 1.0, Type::controller, pedal, 1.0f, 4 }, // down, on a channel of its own
                                           { 1.0, Type::controller, 11, 0.8f, 4 },    // expression
                                           { 6.0, Type::controller, pedal, 0.0f, 4 } });
        const auto there = getEventsFrom (held.endedAt (4.0), 4.0);
        REQUIRE (there.size() == 1);
        CHECK (there[0].type == Type::controller);
        CHECK (there[0].number == pedal);
        CHECK (there[0].channel == 4);
        CHECK (juce::exactlyEqual (there[0].value, 0.0f));
        CHECK (juce::exactlyEqual (there[0].beat, 4.0));

        // One that came up before, and one that goes down from the beat on.
        const engine::NoteSequence up ({ { 0.0, 3.0, 60, 0.5f } },
                                       { { 1.0, Type::controller, pedal, 1.0f }, { 2.0, Type::controller, pedal, 0.0f } });
        CHECK (getEventsFrom (up.endedAt (4.0), 4.0).empty());
        const engine::NoteSequence later ({ { 0.0, 3.0, 60, 0.5f } }, { { 4.0, Type::controller, pedal, 1.0f } });
        CHECK (getEventsFrom (later.endedAt (4.0), 4.0).empty());
    }
}

TEST_CASE ("Automation held from a beat stays as it is just before it, whatever its points do there and after")
{
    const engine::Curve ramp ({ { 0.0, 0.0f, 0.0f }, { 8.0, 1.0f, 0.0f } });
    const auto heldRamp = ramp.heldFrom (4.0);

    for (const auto beat : { 0.0, 1.0, 2.5, 3.999 })
    {
        CAPTURE (beat);
        CHECK (juce::exactlyEqual (heldRamp.getPositionAt (beat), ramp.getPositionAt (beat)));
    }

    for (const auto beat : { 4.0, 4.5, 100.0 })
    {
        CAPTURE (beat);
        CHECK (heldRamp.getPositionAt (beat) == doctest::Approx (0.5f).epsilon (1.0e-6));
    }

    // A jump right there isn't made, nor is one after it; a jump just before it is.
    const engine::Curve jump ({ { 0.0, 0.25f, 0.0f }, { 4.0, 0.25f, 0.0f }, { 4.0, 0.75f, 0.0f }, { 6.0, 1.0f, 0.0f } });
    CHECK (jump.getPositionAt (4.0) == doctest::Approx (0.75f));
    CHECK (jump.heldFrom (4.0).getPositionAt (4.0) == doctest::Approx (0.25f));
    CHECK (jump.heldFrom (4.0).getPositionAt (6.0) == doctest::Approx (0.25f));
    CHECK (jump.heldFrom (4.001).getPositionAt (6.0) == doctest::Approx (0.75f).epsilon (1.0e-3));

    // Held twice, the first of the two stays; its values are in the parameter's units as they were.
    CHECK (ramp.heldFrom (2.0).heldFrom (6.0).getPositionAt (8.0) == doctest::Approx (0.25f).epsilon (1.0e-6));
    const engine::Curve pan ({ { 0.0, 0.0f, 0.0f }, { 8.0, 1.0f, 0.0f } }, dev::Travel { -1.0f, 1.0f });
    CHECK (pan.heldFrom (4.0).getValueAt (7.0) == doctest::Approx (0.0f).epsilon (1.0e-6));
}

TEST_CASE ("A tempo map held from a beat keeps its tempo and its time signature there, and is the same before it")
{
    // Jumps and a ramp, with the time signature changing twice; held in the middle of the ramp, at a change and after all.
    const engine::TempoMap song ({ { 0.0, 120.0, 1.0f }, { 8.0, 90.0, 0.0f }, { 16.0, 150.0, 1.0f }, { 24.0, 60.0, 1.0f } },
                                 { { 0.0, 4, 4 }, { 12.0, 3, 4 }, { 24.0, 6, 8 } }, rate);

    for (const auto end : { 4.0, 8.0, 12.0, 13.0, 16.0, 20.0, 24.0, 30.0 })
    {
        CAPTURE (end);
        const auto held = song.heldFrom (end);

        for (auto beat = 0.0; beat <= end; beat += 0.25)
        {
            CAPTURE (beat);
            CHECK (held.toSamples (beat) == doctest::Approx (song.toSamples (beat)).epsilon (1.0e-12));
            CHECK (held.toBeats (song.toSamples (beat)) == doctest::Approx (beat).epsilon (1.0e-9));
            CHECK (held.getBarsAt (beat) == doctest::Approx (song.getBarsAt (beat)).epsilon (1.0e-9));
        }

        // From there on, as just before it.
        const auto before = end - 1.0e-9;
        const auto tempo = song.getTempoAt (before);
        const auto signature = song.getTimeSignatureAt (before);

        for (const auto beat : { end, end + 1.0, end + 40.0 })
        {
            CAPTURE (beat);
            CHECK (held.getTempoAt (beat) == doctest::Approx (tempo).epsilon (1.0e-6));
            CHECK (held.getTimeSignatureAt (beat).numerator == signature.numerator);
            CHECK (held.getTimeSignatureAt (beat).denominator == signature.denominator);
            CHECK (held.getNextBeat (beat) > beat); // on and on, with no change of the song's in their way
            CHECK (held.getBeatAtOrAfter (beat + 0.01) > beat);
            CHECK (held.toSamples (beat) == doctest::Approx (song.toSamples (end) + (beat - end) * rate * 60.0 / tempo).epsilon (1.0e-6));
        }
    }
}

TEST_CASE ("A plan ended at a beat fades an audio clip out in its last moments up to it, and starts none there")
{
    constexpr int end = 48000; // beat 2
    const auto fade = (int) std::lround (engine::Engine::fadeSeconds * rate);

    // Over the end; up to it, and a sample less or more, as a clip's end may be rounded; from it, and from a sample before it;
    // after it.
    const std::vector<std::pair<std::int64_t, std::int64_t>> clips { { 1000, 96000 },       { 2000, end },  { 3000, end - 1 },
                                                                     { 4000, end + 1 },     { end, 96000 }, { end - 1, 96000 },
                                                                     { end + 24000, 96000 } };
    const auto song = render (makePlanOfClips (clips), 96000);
    auto plan = makePlanOfClips (clips);
    engine::endPlanAt (*plan, 2.0);
    CHECK (plan->strips[0].audio.size() == 4);
    const auto part = render (std::move (plan), 96000);
    CHECK (countDifferent (part, song, 0, end - fade) == 0);

    for (int channel = 0; channel < 2; ++channel)
    {
        CAPTURE (channel);

        // Down from there, all alike and without a step, to silence where it ends.
        const auto level = part.getSample (channel, end - fade - 1);
        CHECK (level > 0.5f);
        auto largest = 0.0f, least = level;

        for (int i = end - fade; i <= end; ++i)
        {
            const auto step = part.getSample (channel, i - 1) - part.getSample (channel, i);
            largest = std::max (largest, step);
            least = std::min (least, step);
        }

        CHECK (least > 0.0f);
        CHECK (largest < 1.5f * level / (float) fade);
        CHECK (part.getMagnitude (channel, end, 96000 - end) == 0.0f);
    }
}

TEST_CASE ("An audio clip whose own fade ends where the plan does plays as it did")
{
    constexpr int end = 48000; // beat 2

    for (const auto off : { -1, 0, 1 })
    {
        CAPTURE (off);
        const auto makePlan = [off]
        {
            auto plan = makePlanOfClips ({ { 1000, end + off } });
            plan->strips[0].audio[0].fadeOut = 4800;
            return plan;
        };
        const auto song = render (makePlan(), 96000);
        auto plan = makePlan();
        engine::endPlanAt (*plan, 2.0);
        CHECK (countDifferent (render (std::move (plan), 96000), song, 0, 96000) == 0);
        CHECK (song.getMagnitude (end - 50, 40) > 0.0f);
    }
}

TEST_CASE ("What lies so little before a plan's end that it plays on its very sample is what comes after it")
{
    for (const auto start : { std::nextafter (4.0, 0.0), 4.0 - 1.0e-10 })
    {
        CAPTURE (4.0 - start);
        auto plan = makePlanOfClips ({});
        auto& track = plan->strips[0];
        track.notes = std::make_shared<const engine::NoteSequence> (
            std::vector<engine::NoteSequence::Note> { { 1.0, 3.0, 60, 0.5f }, { start, 6.0, 64, 0.5f } },
            std::vector<engine::NoteSequence::Control> { { start, Type::controller, 64, 1.0f } });
        track.volume = std::make_shared<const engine::Curve> (
            std::vector<engine::CurvePoint> { { 0.0, 0.25f, 0.0f }, { start, 0.25f, 0.0f }, { start, 0.75f, 0.0f } });
        plan->tempo = engine::TempoMap ({ { 0.0, 120.0 }, { start, 90.0 } }, { { 0.0, 4, 4 }, { start, 3, 4 } }, rate);
        engine::endPlanAt (*plan, 4.0);

        const auto& ended = plan->strips[0];
        CHECK (ended.notes->getEvents().size() == 2); // the first note's
        CHECK (getEventsFrom (*ended.notes, 3.5).empty());
        CHECK (ended.volume->getPositionAt (8.0) == doctest::Approx (0.25f));
        CHECK (plan->tempo.getTempoAt (8.0) == doctest::Approx (120.0));
        CHECK (plan->tempo.getTimeSignatureAt (8.0).numerator == 4);
        CHECK (std::llround (plan->tempo.toSamples (4.0)) == 96000); // and the end is where it was
    }
}

namespace
{
// A part of two beats from beat 2 on, and what a track playing these sounds like going round it, three times.
constexpr int loopStart = 48000, loopEnd = 96000, loopLength = loopEnd - loopStart, rounds = 3;

juce::AudioBuffer<float> renderLoop (std::vector<engine::AudioRegion> regions)
{
    auto plan = makePlanOf (std::move (regions));
    engine::loopPlan (*plan, 2.0, 4.0);
    return render (std::move (plan), rounds * loopLength, 2.0);
}
} // namespace

TEST_CASE ("A plan that goes round a part plays a recording split at the part's ends as it plays it in one piece")
{
    const auto file = std::make_shared<engine::AudioFile> (std::make_unique<ToneReader>(), nullptr);
    const auto whole = renderLoop ({ makeRegion (file, 1000, 200000) });

    // Which fades where it goes round, rather than jump to where it starts again.
    for (int round = 1; round < rounds; ++round)
    {
        const auto seam = round * loopLength;
        CHECK (std::abs (whole.getSample (0, seam - 1)) < 0.01f);
        CHECK (std::abs (whole.getSample (0, seam)) < 0.02f);
        CHECK (whole.getMagnitude (seam - 1000, 800) > 0.3f);
        CHECK (whole.getMagnitude (seam + 200, 800) > 0.3f);
    }

    // Whichever way its places are rounded.
    for (const auto early : { -1, 0, 1 })
        for (const auto late : { -1, 0, 1 })
        {
            CAPTURE (early);
            CAPTURE (late);
            const auto start = loopStart + early, end = loopEnd + late;
            const auto split = renderLoop ({ makeRegion (file, 1000, start), makeRegion (file, start, end, start - 1000),
                                             makeRegion (file, end, 200000, end - 1000) });
            CHECK (countDifferent (split, whole, 0, rounds * loopLength) == 0);
        }

    // At one of its ends alone, the other inside the part.
    CHECK (countDifferent (renderLoop ({ makeRegion (file, 1000, loopEnd), makeRegion (file, loopEnd, 200000, loopEnd - 1000) }), whole, 0,
                           rounds * loopLength)
           == 0);
    CHECK (countDifferent (renderLoop ({ makeRegion (file, 1000, loopStart), makeRegion (file, loopStart, 200000, loopStart - 1000) }),
                           whole, 0, rounds * loopLength)
           == 0);
}

TEST_CASE ("What goes on in another clip at a part's ends is the same recording there, which neither of them fades")
{
    const auto file = std::make_shared<engine::AudioFile> (std::make_unique<ToneReader>(), nullptr);
    const auto other = std::make_shared<engine::AudioFile> (std::make_unique<ToneReader>(), nullptr);

    struct Change
    {
        const char* what;
        bool goesOn;
        std::function<void (engine::AudioRegion& before, engine::AudioRegion& after)> make;
    };

    const Change changes[] {
        { "none", true, [] (auto&, auto&) {} },
        { "its place in the file rounded another way", true, [] (auto&, auto& after) { after.fileStart += 1.4; } },
        { "another place in the file", false, [] (auto&, auto& after) { after.fileStart += 3.0; } },
        { "another file", false, [&other] (auto&, auto& after) { after.file = other; } },
        { "the first fades out", false, [] (auto& before, auto&) { before.fadeOut = 100; } },
        { "the second fades in", false, [] (auto&, auto& after) { after.fadeIn = 100; } },
        { "the first ends a little before", false, [] (auto& before, auto&) { before.length -= 5; } },
    };

    for (const auto& [what, goesOn, make] : changes)
    {
        const juce::String change (what);
        CAPTURE (change);

        for (const auto split : { loopStart, loopEnd })
        {
            CAPTURE (split);
            auto before = makeRegion (file, 24000, split), after = makeRegion (file, split, 200000, split - 24000);
            make (before, after);
            auto plan = makePlanOf ({ before, after });
            engine::loopPlan (*plan, 2.0, 4.0);
            const auto& audio = plan->strips[0].audio;
            REQUIRE (audio.size() == 1); // what the part has of them

            // From a sample before the loop, or to one behind it: the engine, which cuts it there, fades it.
            const auto isAtStart = split == loopStart;
            CHECK (audio[0].start == (isAtStart ? (goesOn ? loopStart - 1 : loopStart) : 24000));
            CHECK (audio[0].getEnd() == (isAtStart ? 200000 : goesOn ? loopEnd + 2 : before.getEnd()));
        }
    }
}

TEST_CASE ("A plan that goes round a part plays what begins and ends with it as the song does, each time from its first sample")
{
    // A drum loop laid out again and again from its first sample, two times of it in the part, sounds as in a row of them.
    const auto file = std::make_shared<engine::AudioFile> (std::make_unique<ToneReader>(), nullptr);
    std::vector<engine::AudioRegion> repeats, row;

    for (int i = 0; i < 2 * rounds; ++i)
    {
        repeats.push_back (makeRegion (file, i * 24000, (i + 1) * 24000, 50));
        row.push_back (repeats.back());
        row.back().state = std::make_shared<engine::RegionState> (*file, rate);
    }

    const auto inRow = render (makePlanOf (std::move (row)), rounds * loopLength);
    CHECK (countDifferent (renderLoop (std::move (repeats)), inRow, 0, rounds * loopLength) == 0);
    CHECK (std::abs (inRow.getSample (0, loopLength)) > 0.1f); // at once as loud as the file begins

    // And so does a clip that fills it, a sample more or less, as its places may be rounded.
    for (const auto off : { -1, 0, 1 })
    {
        CAPTURE (off);
        const auto level = std::make_shared<engine::AudioFile> (std::make_unique<LevelReader>(), nullptr);
        const auto loop = renderLoop ({ makeRegion (level, loopStart + std::min (0, off), loopEnd + off) });
        CHECK (juce::exactlyEqual (loop.getSample (0, 0), loop.getSample (0, 1000)));
        CHECK (juce::exactlyEqual (loop.getSample (0, loopLength), loop.getSample (0, 1000)));
        CHECK (juce::exactlyEqual (loop.getSample (0, loopLength - 2), loop.getSample (0, 1000)));

        // Nor are two that fill it heard at once where the one follows on the other.
        const auto start = loopStart + off, middle = start + loopLength / 2;
        const auto pair = renderLoop ({ makeRegion (level, start, middle), makeRegion (level, middle, loopEnd + off) });
        CHECK (juce::exactlyEqual (pair.getMagnitude (0, rounds * loopLength), loop.getSample (0, 1000)));
        CHECK (juce::exactlyEqual (pair.getSample (0, loopLength / 2), loop.getSample (0, 1000)));
    }
}

TEST_CASE ("A plan that goes round a part starts nothing on the sample of its end, however little before it that lies")
{
    for (const auto start : { std::nextafter (4.0, 0.0), 4.0 - 1.0e-10 })
    {
        CAPTURE (4.0 - start);
        auto plan = makePlanOfClips ({});
        engine::loopPlan (*plan, 2.0, 4.0);
        REQUIRE (plan->loop.has_value());
        CHECK (juce::exactlyEqual (plan->loop->start, 2.0));
        CHECK (plan->loop->end < start);
        CHECK (std::llround (plan->tempo.toSamples (plan->loop->end)) == loopEnd); // where the engine goes round
    }
}

TEST_CASE ("A plan ended at a beat holds every automation curve it plays from there on, each place of it, and its tempo")
{
    const auto ramp = std::make_shared<const engine::Curve> (std::vector<engine::CurvePoint> { { 0.0, 0.0f, 0.0f }, { 8.0, 1.0f, 0.0f } });
    auto plan = makePlanOfClips ({});
    auto& track = plan->strips[0];
    track.volume = ramp;
    track.pan = ramp;
    track.devices.push_back ({});
    track.devices[0].automation.push_back ({ 0, ramp });
    track.modulatorCurves = std::make_shared<const std::vector<std::shared_ptr<const engine::Curve>>> (
        std::vector<std::shared_ptr<const engine::Curve>> { nullptr, ramp });
    track.containers.emplace_back();
    track.containers[0].chains.emplace_back();
    track.containers[0].chains[0].volume = ramp;
    track.containers[0].chains[0].pan = ramp;
    track.containers[0].chains[0].crossover = ramp;
    plan->strips[1].inputs[0].levelCurve = ramp;
    plan->tempo = engine::TempoMap ({ { 0.0, 120.0 }, { 4.0, 90.0 } }, { { 0.0, 4, 4 }, { 4.0, 3, 4 } }, rate);
    engine::endPlanAt (*plan, 4.0);

    const auto& ended = plan->strips[0];
    const auto& chain = ended.containers[0].chains[0];
    REQUIRE (ended.modulatorCurves != nullptr);
    CHECK ((*ended.modulatorCurves)[0] == nullptr);

    for (const auto& curve : { ended.volume, ended.pan, ended.devices[0].automation[0].curve, (*ended.modulatorCurves)[1], chain.volume,
                               chain.pan, chain.crossover, plan->strips[1].inputs[0].levelCurve })
    {
        REQUIRE (curve != nullptr);
        CHECK (curve->getPositionAt (2.0) == doctest::Approx (0.25f));
        CHECK (curve->getPositionAt (8.0) == doctest::Approx (0.5f).epsilon (1.0e-5)); // held half a sample before it
        CHECK (curve == ended.volume);                                                 // one curve still, however many places share it
    }

    CHECK (ramp->getPositionAt (8.0) == doctest::Approx (1.0f)); // the song's own, which other plans share, as it was

    // And what follows the tempo, a delay's echoes, goes on as it was.
    CHECK (plan->tempo.getTempoAt (5.0) == doctest::Approx (120.0));
    CHECK (plan->tempo.getTimeSignatureAt (5.0).numerator == 4);
}
