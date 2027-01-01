// SPDX-License-Identifier: AGPL-3.0-or-later
// The sound generator below its window: a drum's recipe and the sound it makes (src/devices/drums/DrumRecipe.h), the words
// it knows, its sets, a sound's file with its recipe in it and the pad it is tried on (src/model/generator/), and what the
// app keeps of it, with the command an assistant runs (src/services/SoundGenerator.h).
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "app/AppServices.h"
#include "devices/drums/DrumRecipe.h"
#include "devices/drums/DrumSampler.h"
#include "devices/synth/Synth.h"
#include "model/base/internal/Selection.h"
#include "model/base/internal/SongHistory.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/CommandValue.h"
#include "model/commands/internal/Undo.h"
#include "model/generator/SoundRecipes.h"
#include "model/generator/SoundSets.h"
#include "model/generator/SoundTarget.h"
#include "model/generator/SoundWords.h"
#include "model/notes/NotesModel.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "services/SoundGenerator.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
namespace drums = phazite::devices::drums;
using drums::DrumKind;
using drums::DrumRecipe;
using drums::Trait;
using phazite::SoundCharacter;
using phazite::SoundSetRequest;
using phazite::test::TemporaryFolder;
using phazite::test::TestSong;

constexpr double rate = 48000.0;

// Whether two sounds have the very same samples.
bool isSameSound (const drums::Sound& a, const drums::Sound& b)
{
    if (a.getNumChannels() != b.getNumChannels() || a.getNumSamples() != b.getNumSamples())
        return false;

    for (int channel = 0; channel < a.getNumChannels(); ++channel)
        if (std::memcmp (a.getReadPointer (channel), b.getReadPointer (channel), (std::size_t) a.getNumSamples() * sizeof (float)) != 0)
            return false;

    return true;
}

// The MIDI note a kick, an 808 or a tom is tuned to.
int getNote (const DrumRecipe& recipe)
{
    const auto span = drums::getNoteSpan (recipe.kind);
    REQUIRE (span.has_value());
    return span->least + juce::roundToInt ((double) recipe.get (Trait::pitch) * (span->most - span->least) / drums::traitMost);
}

// A song with a drum sampler on its first track, and the app's services, whose files stay in a folder of the test's.
struct GeneratorScreen
{
    GeneratorScreen() { phazite::addSoundGeneratorCommands (registry, generator, song.context); }

    ~GeneratorScreen()
    {
        phazite::test::runTimersUntil ([this] { return ! services.library.isIndexing(); });
    }

    // Runs sound.generate as an assistant does.
    phazite::CommandResult run (const phazite::CommandValue& arguments)
    {
        std::optional<phazite::CommandResult> result;
        registry.invoke ("sound.generate", arguments, [&result] (phazite::CommandResult given) { result = std::move (given); });
        REQUIRE (result.has_value());
        return *result;
    }

    TemporaryFolder temp;
    TestSong song;
    phazite::AppServices services { phazite::test::getEngineContext(),
                                    { .settingsInMemory = true,
                                      .packsFolder = temp.folder.getChildFile ("Packs"),
                                      .presetsFolder = temp.folder.getChildFile ("Presets"),
                                      .generatedSoundsFolder = temp.folder.getChildFile ("Generated Sounds"),
                                      .pluginInstalls = { .folder = temp.folder.getChildFile ("Plug-ins"),
                                                          .discard = phazite::PluginInstalls::deleteInstead } } };
    phazite::SoundGenerator& generator = services.soundGenerator;
    phazite::CommandRegistry registry;
};

// The recipes sound.generate gave back.
std::vector<DrumRecipe> readRecipes (const phazite::CommandValue& result)
{
    std::vector<DrumRecipe> recipes;
    const auto* sounds = result.find ("sounds");
    REQUIRE (sounds != nullptr);

    for (int i = 0; i < sounds->size(); ++i)
    {
        const auto* recipe = (*sounds)[i].find ("recipe");
        REQUIRE (recipe != nullptr);
        const auto read = phazite::readRecipe (*recipe);
        REQUIRE (read.has_value());
        recipes.push_back (*read);
    }

    return recipes;
}

std::vector<DrumRecipe> getRecipes (const phazite::SoundGenerator& generator)
{
    std::vector<DrumRecipe> recipes;
    const auto* set = generator.getSet();
    REQUIRE (set != nullptr);

    for (const auto& sound : set->sounds)
        recipes.push_back (sound.recipe);

    return recipes;
}
} // namespace

//==============================================================================
TEST_CASE ("A drum's recipe makes the same sound every time, at -6 dB, ending in silence, and one of every kind can be heard")
{
    for (const auto kind : drums::allDrumKinds)
    {
        INFO (std::string (drums::getDrumKindID (kind)));
        DrumRecipe recipe;
        recipe.kind = kind;
        recipe.seed = 7;

        const auto sound = drums::makeSound (recipe, rate);
        CHECK (isSameSound (sound, drums::makeSound (recipe, rate)));
        REQUIRE (sound.getNumSamples() > 0);
        CHECK (sound.getMagnitude (0, sound.getNumSamples()) == doctest::Approx (0.501187).epsilon (0.001));
        CHECK (std::abs (sound.getSample (0, sound.getNumSamples() - 1)) < 1.0e-4f);
        CHECK_FALSE (drums::isWeak (kind, drums::measureSound (sound, rate)));

        // At another rate it is as long.
        const auto higher = drums::makeSound (recipe, 2.0 * rate);
        CHECK (higher.getNumSamples() == doctest::Approx (2.0 * sound.getNumSamples()).epsilon (0.01));

        // Every trait at either end still makes a sound of finite numbers.
        for (const auto value : { 0, drums::traitMost })
        {
            for (const auto trait : drums::allTraits)
                recipe.set (trait, value);

            const auto extreme = drums::makeSound (recipe, rate);
            const auto level = extreme.getMagnitude (0, extreme.getNumSamples());
            CHECK (std::isfinite (level));
            CHECK (level > 0.4f);
        }
    }

    drums::Sound silence (1, 4800);
    silence.clear();
    CHECK (drums::isWeak (DrumKind::kick, drums::measureSound (silence, rate)));
    CHECK (drums::isWeak (DrumKind::kick, drums::measureSound ({}, rate)));
}

TEST_CASE ("The same seed gives the same set twice, its recipes and its samples; another seed gives another set")
{
    for (const auto kind : drums::allDrumKinds)
    {
        INFO (std::string (drums::getDrumKindID (kind)));
        SoundSetRequest request;
        request.kind = kind;
        request.characters = { SoundCharacter::punchy, SoundCharacter::loFi };
        request.seed = 42;
        request.keyRoot = 2;
        request.beatSeconds = 0.5;

        const auto first = phazite::makeSoundSet (request);
        const auto second = phazite::makeSoundSet (request);
        REQUIRE (first.size() == 5);
        REQUIRE ((first == second));

        for (std::size_t i = 0; i < first.size(); ++i)
        {
            CHECK (first[i].recipe.kind == kind);
            CHECK (isSameSound (drums::makeSound (first[i].recipe, rate), drums::makeSound (second[i].recipe, rate)));

            for (std::size_t other = 0; other < i; ++other)
                CHECK_FALSE ((first[i] == first[other]));
        }

        request.seed = 43;
        const auto another = phazite::makeSoundSet (request);
        REQUIRE (another.size() == first.size());

        for (std::size_t i = 0; i < first.size(); ++i)
            CHECK_FALSE ((another[i] == first[i]));
    }

    // A longer set of the same seed begins with the shorter one's sounds.
    SoundSetRequest request;
    const auto five = phazite::makeSoundSet (request);
    request.count = 12;
    const auto twelve = phazite::makeSoundSet (request);
    REQUIRE (twelve.size() == 12);
    CHECK (std::equal (five.begin(), five.end(), twelve.begin()));
}

TEST_CASE ("Each sound of a set comes with its outline, how loud each part of it is beside its loudest, and so does a locked one")
{
    SoundSetRequest request;
    request.kind = DrumKind::snare;
    request.locked = { { 1, phazite::makeSoundSet (request)[2].recipe } };
    const auto set = phazite::makeSoundSet (request);
    REQUIRE (set.size() == 5);
    REQUIRE (set[1].locked);

    for (const auto& sound : set)
    {
        const auto samples = drums::makeSound (sound.recipe, phazite::generatedSoundRate);
        const auto length = samples.getNumSamples();
        const auto loudest = samples.getMagnitude (0, length);
        const auto numParts = (int) sound.outline.size();
        REQUIRE (loudest > 0.0f);
        CHECK (*std::max_element (sound.outline.begin(), sound.outline.end()) == doctest::Approx (1.0f));

        for (const auto part : { 0, 1, numParts / 2, numParts - 1 })
        {
            INFO ("part " << part);
            const auto start = length * part / numParts, end = length * (part + 1) / numParts;
            CHECK (sound.outline[(std::size_t) part] == doctest::Approx (samples.getMagnitude (start, end - start) / loudest));
        }
    }
}

TEST_CASE ("A character word sets what it means: a dark sound is darker than a bright one, a short one shorter than a long one")
{
    const auto findMean = [] (SoundCharacter character, Trait trait)
    {
        SoundSetRequest request;
        request.kind = DrumKind::snare;
        request.characters = { character };
        request.count = SoundSetRequest::mostSounds;
        auto sum = 0;

        for (const auto& sound : phazite::makeSoundSet (request))
            sum += sound.recipe.get (trait);

        return sum / SoundSetRequest::mostSounds;
    };

    CHECK (findMean (SoundCharacter::dark, Trait::tone) + 400 < findMean (SoundCharacter::bright, Trait::tone));
    CHECK (findMean (SoundCharacter::shortSound, Trait::length) + 400 < findMean (SoundCharacter::longSound, Trait::length));
    CHECK (findMean (SoundCharacter::dirty, Trait::drive) > findMean (SoundCharacter::dark, Trait::drive));
    CHECK (findMean (SoundCharacter::loFi, Trait::grit) > 500);
    CHECK (findMean (SoundCharacter::punchy, Trait::grit) == 0);
}

TEST_CASE ("Kicks, 808s and toms are tuned to the key's root or fifth, and a sound dies away within its beat unless asked to be long")
{
    for (const auto kind : { DrumKind::kick, DrumKind::bass808, DrumKind::tom })
        for (int root = 0; root < 12; ++root)
        {
            INFO (std::string (drums::getDrumKindID (kind)) << ", root " << root);
            SoundSetRequest request;
            request.kind = kind;
            request.keyRoot = root;

            for (const auto& sound : phazite::makeSoundSet (request))
            {
                const auto step = (getNote (sound.recipe) - root + 24) % 12;
                CHECK ((step == 0 || step == 7));
            }
        }

    SoundSetRequest request;
    request.kind = DrumKind::openHat;
    request.beatSeconds = 0.3;

    for (const auto& sound : phazite::makeSoundSet (request))
        CHECK (drums::getRingSeconds (sound.recipe) <= 0.3);

    request.characters = { SoundCharacter::longSound };

    for (const auto& sound : phazite::makeSoundSet (request))
        CHECK (sound.recipe.get (Trait::length) >= 800);
}

TEST_CASE ("A locked sound stays at its place while the others are made again, as they would be without it; a held trait stays")
{
    SoundSetRequest request;
    request.kind = DrumKind::snare;
    request.seed = 5;
    const auto before = phazite::makeSoundSet (request);
    request.seed = 6;
    const auto without = phazite::makeSoundSet (request);

    request.locked = { { 1, before[1].recipe }, { 3, before[3].recipe } };
    const auto after = phazite::makeSoundSet (request);
    REQUIRE (after.size() == 5);

    for (std::size_t i = 0; i < after.size(); ++i)
    {
        INFO ("place " << i);
        const auto isLocked = i == 1 || i == 3;
        CHECK (after[i].locked == isLocked);
        CHECK ((after[i].recipe == (isLocked ? before[i].recipe : without[i].recipe)));
    }

    // In a shorter set none is lost: one past its end takes a free place, and the set is as long as there are locked ones.
    request.count = 1;
    const auto shorter = phazite::makeSoundSet (request);
    REQUIRE (shorter.size() == 2);
    CHECK (shorter[0].locked);
    CHECK (shorter[1].locked);

    // Held: in every sound, whatever the key and the beat ask.
    request = {};
    request.keyRoot = 0;
    request.beatSeconds = 0.2;
    request.held[(std::size_t) Trait::pitch] = 123;
    request.held[(std::size_t) Trait::length] = 987;

    for (const auto& sound : phazite::makeSoundSet (request))
    {
        CHECK (sound.recipe.get (Trait::pitch) == 123);
        CHECK (sound.recipe.get (Trait::length) == 987);
    }
}

TEST_CASE ("More like this stays within its distance of the sound it varies, and at none is that sound")
{
    SoundSetRequest request;
    request.kind = DrumKind::percussion;
    const auto origin = phazite::makeSoundSet (request).front().recipe;

    SoundSetRequest like;
    like.around = origin;
    like.kind = DrumKind::kick; // the sound's own kind counts
    like.keyRoot = 3;
    like.count = 12;

    for (const auto distance : { 50, 200, 600 })
    {
        INFO ("distance " << distance);
        like.distance = distance;
        auto furthest = 0;

        for (const auto& sound : phazite::makeSoundSet (like))
        {
            CHECK (sound.recipe.kind == origin.kind);
            CHECK (sound.recipe.seed == origin.seed);
            CHECK (phazite::getSoundDistance (sound.recipe, origin) <= distance);
            furthest = std::max (furthest, phazite::getSoundDistance (sound.recipe, origin));
        }

        CHECK (furthest > distance / 2); // and uses the room it has
    }

    like.distance = 0;

    for (const auto& sound : phazite::makeSoundSet (like))
        CHECK ((sound.recipe == origin));

    auto kick = origin;
    kick.kind = DrumKind::kick;
    CHECK (phazite::getSoundDistance (origin, kick) == drums::traitMost);
}

//==============================================================================
TEST_CASE ("Words typed are read as a drum and its character, and those nothing came of are given back")
{
    using Characters = std::vector<SoundCharacter>;

    struct Case
    {
        const char* typed = "";
        std::optional<DrumKind> kind {};
        Characters characters {};
        juce::StringArray unused {};
    };

    const std::vector<Case> cases {
        { "punchy dark kick", DrumKind::kick, { SoundCharacter::punchy, SoundCharacter::dark }, {} },
        { "A Tight, Bright CLOSED HI-HAT", DrumKind::closedHat, { SoundCharacter::tight, SoundCharacter::bright }, {} },
        { "open hat", DrumKind::openHat, {}, {} },
        { "hats", DrumKind::closedHat, {}, {} },
        { "closed hihats", DrumKind::closedHat, {}, {} },
        { "dusty lo-fi snare", DrumKind::snare, { SoundCharacter::loFi }, {} },
        { "808 kick with a long boom", DrumKind::bass808, { SoundCharacter::longSound, SoundCharacter::boomy }, {} },
        { "808 snare", DrumKind::snare, {}, { "808" } },
        { "kick and snare", DrumKind::kick, {}, { "snare" } },
        { "glassy underwater rimshot", DrumKind::rim, {}, { "glassy", "underwater" } },
        { "kick, not dark", DrumKind::kick, {}, { "not", "dark" } },
        { "not a dark kick", DrumKind::kick, {}, { "not", "dark" } },
        { "warm", std::nullopt, { SoundCharacter::dark }, {} },
        { "Xylophone-like clap", DrumKind::clap, {}, { "Xylophone-like" } },
        { "  ", std::nullopt, {}, {} },
        { "!!! ???", std::nullopt, {}, {} },
        { "without", std::nullopt, {}, { "without" } },
    };

    for (const auto& [typed, kind, characters, unused] : cases)
    {
        INFO (typed);
        const auto read = phazite::readSoundWords (typed);
        CHECK ((read.kind == kind));
        CHECK ((read.characters == characters));
        CHECK (read.unused.joinIntoString ("|") == unused.joinIntoString ("|"));
    }

    // Every kind and character is known by the word that shows it, and by its name for scripts.
    for (const auto kind : drums::allDrumKinds)
    {
        INFO (phazite::getDrumKindName (kind));
        CHECK ((phazite::readSoundWords (phazite::getDrumKindName (kind)).kind == kind));
        CHECK ((drums::findDrumKind (drums::getDrumKindID (kind)) == kind));
    }

    for (const auto character : phazite::allSoundCharacters)
    {
        INFO (phazite::getSoundCharacterName (character));
        CHECK ((phazite::readSoundWords (phazite::getSoundCharacterName (character)).characters == Characters { character }));
        CHECK ((phazite::findSoundCharacter (phazite::getSoundCharacterID (character)) == character));
    }
}

//==============================================================================
TEST_CASE ("A recipe is written and read back the same, as JSON too, and one that lacks a part or goes past its range is refused")
{
    SoundSetRequest request;
    request.kind = DrumKind::tom;
    request.seed = SoundSetRequest::mostSeed;
    const auto recipe = phazite::makeSoundSet (request).front().recipe;
    const auto written = phazite::writeRecipe (recipe);
    CHECK ((phazite::readRecipe (written) == recipe));

    const auto json = phazite::readJson (phazite::writeJson (written));
    REQUIRE (json.value.has_value());
    CHECK ((phazite::readRecipe (*json.value) == recipe));

    CHECK_FALSE (phazite::readRecipe ({}).has_value());
    CHECK_FALSE (phazite::readRecipe (phazite::CommandValue::makeRecord()).has_value());

    const auto isRefusedWith = [&written] (const char* name, const phazite::CommandValue& value)
    {
        auto changed = written;
        changed.set (name, value);
        return ! phazite::readRecipe (changed).has_value();
    };

    CHECK (isRefusedWith ("type", "gong"));
    CHECK (isRefusedWith ("type", 3));
    CHECK (isRefusedWith ("seed", 0));
    CHECK (isRefusedWith ("seed", 1.0e12));
    CHECK (isRefusedWith ("engine", 0));
    CHECK (isRefusedWith ("traits", phazite::CommandValue::makeRecord()));

    auto traits = *written.find ("traits");
    traits.set ("tone", drums::traitMost + 1);
    CHECK (isRefusedWith ("traits", traits));

    // In words: its note, then its characters.
    DrumRecipe plain;
    plain.set (Trait::pitch, 0);
    plain.set (Trait::length, 100);
    plain.set (Trait::tone, 900);
    CHECK (phazite::describeRecipe (plain) == juce::String ("Kick: E1, short and bright"));
    plain.kind = DrumKind::clap;
    CHECK (phazite::describeRecipe (plain) == juce::String ("Clap: short and bright"));
    plain.set (Trait::length, 500);
    plain.set (Trait::tone, 500);
    CHECK (phazite::describeRecipe (plain) == juce::String ("Clap"));
}

TEST_CASE ("A sound's file holds its recipe, and the same sound saved twice in a folder is one file")
{
    TemporaryFolder temp;
    const auto folder = temp.folder.getChildFile ("Made here");
    DrumRecipe recipe;
    recipe.kind = DrumKind::snare;
    recipe.seed = 1234;

    const auto saved = phazite::saveSoundIn (folder, recipe);
    CHECK (saved.error == juce::String());
    REQUIRE (saved.file.existsAsFile());
    CHECK (saved.file.getFileName() == juce::String ("Snare 1234.wav"));
    CHECK ((phazite::readSoundFileRecipe (saved.file) == recipe));
    CHECK (phazite::saveSoundIn (folder, recipe).file == saved.file);

    // Another sound of the same seed has a name of its own.
    auto other = recipe;
    other.set (Trait::tone, 900);
    const auto second = phazite::saveSoundIn (folder, other);
    CHECK (second.file.getFileName() == juce::String ("Snare 1234 (2).wav"));
    CHECK ((phazite::readSoundFileRecipe (second.file) == other));
    CHECK (folder.getNumberOfChildFiles (juce::File::findFiles) == 2);

    // Any other sound's file has none, nor has a file that is no sound.
    CHECK_FALSE (phazite::readSoundFileRecipe (phazite::test::writeSound (temp.folder.getChildFile ("Tone.wav"), 0.1)).has_value());
    const auto text = temp.folder.getChildFile ("Text.wav");
    REQUIRE (text.replaceWithText ("no sound"));
    CHECK_FALSE (phazite::readSoundFileRecipe (text).has_value());

    // A folder that can't be made is said.
    const auto failed = phazite::saveSoundIn (text.getChildFile ("Below a file"), recipe);
    CHECK (failed.error.isNotEmpty());
    CHECK (failed.file == juce::File());
}

TEST_CASE ("A sound is tried on the selected track's drum sampler, on the pad for its kind, and nowhere else")
{
    TestSong song;
    auto& selection = getSelection (song.context);
    const auto synthTrack = song.addTrack ("Lead");
    song.setInstrument (synthTrack, phazite::devices::Synth::typeID);
    const auto sampler = song.setInstrument (song.firstTrack, phazite::devices::DrumSampler::typeID);
    song.rename (song.firstTrack, "Beat");

    selection.selectOnly (song.firstTrack);
    const auto target = phazite::findSoundTarget (song.context, DrumKind::kick);
    REQUIRE (target.has_value());
    CHECK (target->device == sampler);
    CHECK (target->pad == 36);
    CHECK (target->trackName == juce::String ("Beat"));
    CHECK (phazite::findSoundTarget (song.context, DrumKind::openHat)->pad == 46);

    selection.selectOnly (synthTrack);
    CHECK_FALSE (phazite::findSoundTarget (song.context, DrumKind::kick).has_value());
    CHECK (phazite::hasDrumSampler (song.context, song.firstTrack));
    CHECK_FALSE (phazite::hasDrumSampler (song.context, synthTrack));

    // Drum mode switched on by hand gives a track no pads to try a sound on.
    phazite::setDrumTrack (song.context, synthTrack, true);
    CHECK (phazite::isDrumTrack (song.context, synthTrack));
    CHECK_FALSE (phazite::hasDrumSampler (song.context, synthTrack));
}

//==============================================================================
TEST_CASE ("sound.generate gives back the set the generator's own function makes, with the words it didn't use, and leaves the song")
{
    GeneratorScreen screen;
    const auto stepBefore = screen.song.context.getSongHistory()->getUndoName();

    // An assistant's makes no branch, and its app isn't told that it only reads: it makes a set.
    const auto* command = screen.registry.find ("sound.generate");
    REQUIRE (command != nullptr);
    CHECK (command->leavesSong);
    CHECK_FALSE (command->readsOnly);

    auto arguments = phazite::CommandValue::makeRecord();
    arguments.set ("words", "punchy glassy kick");
    arguments.set ("seed", 77);
    arguments.set ("count", 4);
    const auto result = screen.run (arguments);
    INFO (result.error);
    REQUIRE (result.ok);
    const auto given = readRecipes (result.value);
    CHECK (given.size() == 4);
    CHECK ((given == getRecipes (screen.generator))); // the window shows what the command made
    REQUIRE (result.value.find ("type") != nullptr);
    CHECK ((result.value.find ("type")->asText() == juce::String ("kick")));
    REQUIRE (result.value.find ("unusedWords") != nullptr);
    REQUIRE (result.value.find ("unusedWords")->size() == 1);
    CHECK (((*result.value.find ("unusedWords"))[0].asText() == juce::String ("glassy")));

    // As the window asks.
    phazite::SoundGenerator::Ask ask;
    ask.words = "punchy glassy kick";
    ask.seed = 77;
    ask.count = 4;
    REQUIRE (screen.generator.generate (ask, screen.song.context).wasOk());
    CHECK ((getRecipes (screen.generator) == given));
    CHECK (screen.generator.getSet()->unusedWords == juce::StringArray { "glassy" });

    // More like one of them, by its recipe.
    auto around = phazite::CommandValue::makeRecord();
    around.set ("around", phazite::writeRecipe (given[2]));
    around.set ("distance", 100);
    const auto like = screen.run (around);
    INFO (like.error);
    REQUIRE (like.ok);

    for (const auto& recipe : readRecipes (like.value))
        CHECK (phazite::getSoundDistance (recipe, given[2]) <= 100);

    // What it refuses, making nothing.
    const auto shown = getRecipes (screen.generator);
    CHECK_FALSE (screen.run (phazite::CommandValue::makeRecord()).ok); // which drum?
    around.set ("type", "kick");
    CHECK_FALSE (screen.run (around).ok); // a recipe and a type
    auto tooMany = phazite::CommandValue::makeRecord();
    tooMany.set ("type", "clap");
    tooMany.set ("count", SoundSetRequest::mostSounds + 1);
    CHECK_FALSE (screen.run (tooMany).ok);
    CHECK ((getRecipes (screen.generator) == shown));

    CHECK (screen.song.context.getSongHistory()->getUndoName() == stepBefore);
}

TEST_CASE ("The generator: a new seed each time, locks and holds kept across Generate, and the sets before gone back to")
{
    GeneratorScreen screen;
    auto& generator = screen.generator;
    CHECK (generator.getSet() == nullptr);
    CHECK_FALSE (generator.canGoBack());

    phazite::SoundGenerator::Ask ask;
    CHECK (generator.generate (ask, screen.song.context).failed()); // no drum named
    CHECK (generator.getSet() == nullptr);

    ask.kind = DrumKind::snare;
    REQUIRE (generator.generate (ask, screen.song.context).wasOk());
    const auto first = getRecipes (generator);
    CHECK (first.size() == 5); // the setting's
    const auto firstSeed = generator.getSet()->seed;

    generator.setLocked (2, true);
    generator.setHeld (Trait::tone, 321);
    REQUIRE (generator.generate (ask, screen.song.context).wasOk());
    const auto second = getRecipes (generator);
    CHECK (generator.getSet()->seed != firstSeed);
    REQUIRE (second.size() == 5);
    CHECK ((second[2] == first[2]));
    CHECK (generator.getSet()->sounds[2].locked);

    for (std::size_t i = 0; i < second.size(); ++i)
        if (i != 2)
        {
            CHECK_FALSE ((second[i] == first[i]));
            CHECK (second[i].get (Trait::tone) == 321);
        }

    // Back, and making another there loses none of the sets.
    REQUIRE (generator.canGoBack());
    generator.goBack();
    CHECK ((getRecipes (generator) == first));
    CHECK (generator.canGoForward());
    generator.setHeld (Trait::tone, std::nullopt);
    REQUIRE (generator.generateLike (0, 100, true, screen.song.context).wasOk());
    CHECK_FALSE (generator.canGoForward());
    generator.goBack();
    CHECK ((getRecipes (generator) == second));

    // A number of sounds chosen counts from then on.
    screen.services.settings.set (phazite::Settings::soundsPerSet, 12.0);
    ask.words = "clap";
    REQUIRE (generator.generate (ask, screen.song.context).wasOk());
    CHECK (generator.getSet()->kind == DrumKind::clap); // the words before the list
    CHECK (generator.getSet()->sounds.size() == 12);
}

TEST_CASE ("More like a sound fits the song's key only where it is asked to, as a set of any kind does")
{
    GeneratorScreen screen;
    auto& generator = screen.generator;
    phazite::SoundGenerator::Ask ask;
    ask.kind = DrumKind::kick;
    REQUIRE (generator.generate (ask, screen.song.context).wasOk());
    const auto around = getRecipes (generator).front();

    for (const auto fits : { false, true })
    {
        ask = { .around = around, .distance = 300 };
        REQUIRE (generator.generate (ask, screen.song.context).wasOk()); // the sound to vary, or one like it, in the first place
        const auto first = getRecipes (generator).front();
        REQUIRE (generator.generateLike (0, 300, fits, screen.song.context).wasOk());
        const auto made = getRecipes (generator);

        // The same seed gives them again, asked for so, and others asked for the other way.
        ask = { .seed = generator.getSet()->seed, .fitToSong = fits, .around = first, .distance = 300 };
        REQUIRE (generator.generate (ask, screen.song.context).wasOk());
        CHECK ((getRecipes (generator) == made));
        ask.fitToSong = ! fits;
        REQUIRE (generator.generate (ask, screen.song.context).wasOk());
        CHECK_FALSE ((getRecipes (generator) == made));
    }
}

TEST_CASE ("An 808 made for the song rings longer than a beat and has died away by the next bar, in any time signature")
{
    GeneratorScreen screen;
    screen.song.setTempo (180.0); // a beat of a third of a second, and two of them shorter than an 808 is by itself
    static constexpr auto beat = 60.0 / 180.0;

    for (const auto beats : { 4, 3, 2 })
    {
        INFO (beats);
        screen.song.setTimeSignature (beats, 4);
        REQUIRE (screen.generator.generate ({ .kind = DrumKind::bass808, .count = 24 }, screen.song.context).wasOk());
        const auto made = getRecipes (screen.generator);
        CHECK (made.size() == 24);
        CHECK (std::all_of (made.begin(), made.end(), [beats] (const DrumRecipe& recipe)
                            { return drums::getRingSeconds (recipe) > beat && drums::getRingSeconds (recipe) <= beats * beat; }));
    }
}

TEST_CASE ("A sound kept is in the project's folder and the browser's Recent; a favorite has the browser's star")
{
    GeneratorScreen screen;
    auto& generator = screen.generator;
    auto& library = screen.services.library;
    phazite::SoundGenerator::Ask ask;
    ask.kind = DrumKind::kick;
    REQUIRE (generator.generate (ask, screen.song.context).wasOk());
    const auto recipes = getRecipes (generator);

    const auto kept = generator.keep (1, screen.song.context);
    CHECK (kept.error == juce::String());
    REQUIRE (kept.file.existsAsFile());
    CHECK (kept.file.getParentDirectory() == screen.song.getProject().getFile().getSiblingFile ("Generated"));
    CHECK ((phazite::readSoundFileRecipe (kept.file) == recipes[1]));
    const auto recent = library.getRecent();
    REQUIRE_FALSE (recent.empty());
    CHECK (recent.front().file == kept.file);

    CHECK_FALSE (generator.isFavorite (0));
    CHECK (generator.setFavorite (0, true) == juce::String());
    CHECK (generator.isFavorite (0));
    CHECK_FALSE (generator.isFavorite (1));
    const auto favorites = library.getFavorites();
    REQUIRE (favorites.size() == 1);
    CHECK ((phazite::readSoundFileRecipe (favorites.front().file) == recipes[0]));

    // The star taken away: the file stays, and one the user deleted isn't made again for it.
    CHECK (generator.setFavorite (0, false) == juce::String());
    CHECK_FALSE (generator.isFavorite (0));
    CHECK (favorites.front().file.existsAsFile());
    CHECK (generator.setFavorite (0, true) == juce::String());
    REQUIRE (favorites.front().file.deleteFile());
    CHECK (generator.setFavorite (0, false) == juce::String());
    CHECK_FALSE (favorites.front().file.exists());

    // Past the set's end there is nothing to keep.
    CHECK (generator.keep (99, screen.song.context).error.isNotEmpty());
}
