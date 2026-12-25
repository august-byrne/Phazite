// SPDX-License-Identifier: AGPL-3.0-or-later
// The metronome and the count-in: their commands (src/player/transport/internal/CountIn.h), and the clicks as the engine
// plays them (src/engine/transport/Metronome.h).
#include "TestEngine.h"
#include "TestHelpers.h"
#include "engine/core/TempoMap.h"
#include "engine/transport/Click.h"
#include "engine/transport/Metronome.h"
#include "model/base/internal/Selection.h"
#include "model/commands/CommandRegistry.h"
#include "model/project/internal/Project.h"
#include "model/transport/internal/Metronome.h"
#include "player/engine/internal/AudioIO.h"
#include "player/engine/internal/EngineContext.h"
#include "player/transport/internal/CountIn.h"

#include <algorithm>

TEST_CASE ("The metronome's and the count-in's commands switch them on and off, without undo steps")
{
    auto song = phazite::createSong();
    auto& audio = phazite::getAudioIO (phazite::test::getEngineContext());
    phazite::Selection selection;
    selection.setSong (song.get());
    phazite::CommandRegistry registry;
    phazite::addMetronomeCommands (registry, selection, audio);
    song->getHistory().clear();

    const auto* metronome = registry.find ("transport.metronome");
    REQUIRE (metronome != nullptr);
    CHECK_FALSE (metronome->isTicked());

    REQUIRE (registry.invoke ("transport.metronome"));
    CHECK (phazite::isMetronomeOn (*song));
    CHECK (metronome->isTicked());
    CHECK_FALSE (song->getHistory().canUndo());

    REQUIRE (registry.invoke ("transport.metronome"));
    CHECK_FALSE (phazite::isMetronomeOn (*song));

    // The count-in is the app's: every project has the same, and the song doesn't change.
    const auto* countIn = registry.find ("transport.countIn");
    REQUIRE (countIn != nullptr);
    REQUIRE_FALSE (countIn->isTicked());
    REQUIRE (registry.invoke ("transport.countIn"));
    CHECK (countIn->isTicked());
    CHECK (phazite::isCountInOn (audio));

    auto other = phazite::createSong();
    phazite::Selection otherSelection;
    otherSelection.setSong (other.get());
    phazite::CommandRegistry otherRegistry;
    phazite::addMetronomeCommands (otherRegistry, otherSelection, audio);
    CHECK (otherRegistry.find ("transport.countIn")->isTicked());

    REQUIRE (registry.invoke ("transport.countIn"));
    CHECK_FALSE (phazite::isCountInOn (audio));
    CHECK_FALSE (otherRegistry.find ("transport.countIn")->isTicked());
    CHECK_FALSE (song->getHistory().canUndo());
    selection.setSong (nullptr);
    otherSelection.setSong (nullptr);
}

TEST_CASE ("A project keeps its metronome on, as it keeps its loop, though switching it isn't an unsaved change")
{
    phazite::test::TemporaryFolder temp;
    juce::String error;
    auto project = phazite::Project::create (temp.folder, "Metronome", error);
    REQUIRE (project != nullptr);
    CHECK_FALSE (phazite::isMetronomeOn (project->getSong()));

    // It is about playing the song, not the song (design question 18).
    phazite::setMetronomeOn (project->getSong(), true);
    CHECK_FALSE (project->hasUnsavedChanges());
    REQUIRE (project->save().wasOk());

    const auto file = project->getFile();
    project = nullptr;

    auto reopened = phazite::Project::open (file, false, error);
    REQUIRE (reopened != nullptr);
    CHECK (phazite::isMetronomeOn (reopened->getSong()));
    CHECK_FALSE (reopened->hasUnsavedChanges());
}

TEST_CASE ("The engine's metronome alone clicks on each beat as late as the song's sound, a bar's first accented, across parts")
{
    // 120 BPM in 3/4 at 48 kHz: a beat every 24,000 samples, a bar every three; the song from its start, its sound 100
    // samples late. Played in parts of 1,000 samples, as the engine plays its blocks.
    constexpr double rate = 48000.0;
    constexpr int latency = 100, part = 1000, length = 96000;
    const phazite::engine::TempoMap tempo ({ { 0.0, 120.0 } }, { { 0.0, 3, 4 } }, rate);
    phazite::engine::Metronome metronome;
    metronome.prepare (rate);

    juce::AudioBuffer<float> played (1, length);
    played.clear();

    for (int start = 0; start < length; start += part)
    {
        float* outputs[] = { played.getWritePointer (0, start) };
        metronome.findClicks (tempo, start, 0, part, start, latency);
        metronome.play (outputs, 1, start, part);
    }

    const auto click = phazite::engine::makeClick (rate, false), accent = phazite::engine::makeClick (rate, true);
    juce::AudioBuffer<float> expected (1, length);
    expected.clear();

    for (int beat = 0; beat < 4; ++beat)
    {
        const auto& sound = beat % 3 == 0 ? accent : click;
        const auto at = beat * 24000 + latency;
        expected.copyFrom (0, at, sound, 0, 0, std::min (sound.getNumSamples(), length - at));
    }

    for (int i = 0; i < length; ++i)
        if (! juce::exactlyEqual (played.getSample (0, i), expected.getSample (0, i)))
            FAIL ("sample " << i << " differs");

    // Forgotten (a stop, a jump): those to come don't play.
    metronome.findClicks (tempo, length, 0, part, length, latency);
    metronome.forget();
    juce::AudioBuffer<float> after (1, part);
    after.clear();
    float* outputs[] = { after.getWritePointer (0) };
    metronome.play (outputs, 1, length, part);
    CHECK (after.getMagnitude (0, part) < 1.0e-9f);
}
