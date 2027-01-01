// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SoundGenerator.h"
#include "Library.h"
#include "Settings.h"
#include "model/base/Beats.h"
#include "model/base/RealPath.h"
#include "model/base/Utf8.h"
#include "model/chords/ChordModel.h"
#include "model/commands/CommandRegistry.h"
#include "model/project/ProjectContext.h"
#include "model/transport/TempoModel.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/services.h>

#include <algorithm>

namespace phazite
{
namespace words = ::phazite::text::services::soundGenerator;
namespace categories = ::phazite::text::model::commands::categories;

using devices::drums::DrumKind;
using devices::drums::DrumRecipe;
using devices::drums::Trait;

static_assert (SoundSetRequest::mostSounds == (int) Settings::soundsPerSet.range.greatest);
static_assert (SoundSetRequest::mostSeed == (int) Settings::soundsNextSeed.range.greatest);

SoundGenerator::SoundGenerator (Settings& s, Library& l, const juce::File& folder)
    : settings (s),
      library (l),
      favoritesFolder (folder),
      // Its own among those of every Phazite that runs, as it is made with its first file and goes with this generator.
      temporaryFolder (getTemporaryFolder().getChildFile ("Generated sounds " + juce::Uuid().toString())) // not user text: a folder's name
{
}

SoundGenerator::~SoundGenerator()
{
    temporaryFolder.deleteRecursively();
}

juce::File SoundGenerator::getDefaultFavoritesFolder()
{
    return Library::getDefaultPresetsFolder().getSiblingFile ("Generated Sounds"); // not user text: a folder's name
}

//==============================================================================
juce::Result SoundGenerator::generate (const Ask& ask, const ProjectContext& context)
{
    const auto read = readSoundWords (ask.words);
    const auto kind = read.kind.has_value() ? read.kind : ask.kind;

    if (! kind.has_value() && ! ask.around.has_value())
        return juce::Result::fail (words::noKind);

    SoundSetRequest request;
    request.held = held;

    if (ask.around.has_value())
    {
        request.around = ask.around;
        request.kind = ask.around->kind;
        request.distance = ask.distance;
    }
    else
    {
        request.kind = *kind;
        request.characters = ask.characters;

        for (const auto character : read.characters)
            if (std::find (request.characters.begin(), request.characters.end(), character) == request.characters.end())
                request.characters.push_back (character);
    }

    if (const auto* set = getSet())
        for (std::size_t place = 0; place < set->sounds.size(); ++place)
            if (set->sounds[place].locked)
                request.locked.push_back ({ place, set->sounds[place].recipe });

    if (ask.fitToSong && context.hasProject())
    {
        request.keyRoot = getLaneKeyAt (context, BeatPosition()).root;
        request.beatSeconds = 60.0 / getTempoAt (context, BeatPosition());
        request.barBeats = getTimeSignatureAt (context, BeatPosition()).getBarLength().inBeats();
    }

    request.count = ask.count.has_value() ? *ask.count : juce::roundToInt (settings.get (Settings::soundsPerSet));
    request.seed = ask.seed.has_value() ? *ask.seed : takeNextSeed();

    // Later than every set there is, wherever the history stands, so that going back and making another loses none.
    if (sets.size() >= mostSets)
        sets.erase (sets.begin());

    sets.push_back ({ request.kind, request.characters, read.unused, request.seed, makeSoundSet (request) });
    shown = sets.size() - 1;
    sendChangeMessage();
    return juce::Result::ok();
}

juce::Result SoundGenerator::generateLike (std::size_t place, int distance, bool fitToSong, const ProjectContext& context)
{
    const auto* recipe = findRecipe (place);

    if (recipe == nullptr)
        return juce::Result::fail (words::noKind);

    return generate ({ .fitToSong = fitToSong, .around = *recipe, .distance = distance }, context);
}

int SoundGenerator::takeNextSeed()
{
    const auto seed = juce::roundToInt (settings.get (Settings::soundsNextSeed));
    settings.set (Settings::soundsNextSeed, seed < SoundSetRequest::mostSeed ? seed + 1 : 1);
    return seed;
}

const SoundGenerator::Set* SoundGenerator::getSet() const noexcept
{
    return shown < sets.size() ? &sets[shown] : nullptr;
}

const DrumRecipe* SoundGenerator::findRecipe (std::size_t place) const noexcept
{
    const auto* set = getSet();
    return set != nullptr && place < set->sounds.size() ? &set->sounds[place].recipe : nullptr;
}

void SoundGenerator::goBack()
{
    if (! canGoBack())
        return;

    --shown;
    sendChangeMessage();
}

void SoundGenerator::goForward()
{
    if (! canGoForward())
        return;

    ++shown;
    sendChangeMessage();
}

//==============================================================================
void SoundGenerator::setLocked (std::size_t place, bool locked)
{
    if (findRecipe (place) == nullptr || sets[shown].sounds[place].locked == locked)
        return;

    sets[shown].sounds[place].locked = locked;
    sendChangeMessage();
}

void SoundGenerator::setHeld (Trait trait, std::optional<int> value)
{
    if (held[(std::size_t) trait] == value)
        return;

    held[(std::size_t) trait] = value;
    sendChangeMessage();
}

std::optional<int> SoundGenerator::getHeld (Trait trait) const
{
    return held[(std::size_t) trait];
}

SavedSound SoundGenerator::keep (std::size_t place, const ProjectContext& context)
{
    const auto* recipe = findRecipe (place);

    if (recipe == nullptr)
        return { {}, words::noKind };

    auto saved = keepSoundInProject (context, *recipe);

    if (saved.error.isEmpty())
        library.noteUsed (library.makeFileItem (saved.file, saved.file.getParentDirectory()));

    return saved;
}

juce::String SoundGenerator::setFavorite (std::size_t place, bool favorite)
{
    const auto* recipe = findRecipe (place);

    if (recipe == nullptr)
        return words::noKind;

    const auto known = std::find_if (favorites.begin(), favorites.end(), [recipe] (const auto& each) { return each.first == *recipe; });

    // The star alone goes: a file the user deleted meanwhile isn't made again for it.
    if (! favorite)
    {
        if (known != favorites.end())
            library.setFavorite (library.makeFileItem (known->second, favoritesFolder), false);

        sendChangeMessage();
        return {};
    }

    const auto saved = saveSoundIn (favoritesFolder, *recipe); // the file there already, where it is one

    if (saved.error.isNotEmpty())
        return saved.error;

    library.setFavorite (library.makeFileItem (saved.file, favoritesFolder), true);

    if (known == favorites.end())
        favorites.push_back ({ *recipe, saved.file });
    else
        known->second = saved.file;

    sendChangeMessage();
    return {};
}

bool SoundGenerator::isFavorite (std::size_t place) const
{
    const auto* recipe = findRecipe (place);

    if (recipe == nullptr)
        return false;

    // The browser may have taken the star away since.
    return std::any_of (favorites.begin(), favorites.end(), [this, recipe] (const auto& each)
                        { return each.first == *recipe && library.isFavorite (library.makeFileItem (each.second, favoritesFolder)); });
}

SavedSound SoundGenerator::getTemporaryFile (std::size_t place)
{
    const auto* recipe = findRecipe (place);
    return recipe != nullptr ? saveSoundIn (temporaryFolder, *recipe) : SavedSound { {}, words::noKind };
}

//==============================================================================
namespace
{
    using Kind = CommandValue::Kind;
    namespace params = words::parameters;

    // not user text in the block below: the names scripts give the arguments and read the result by
    namespace names
    {
        constexpr const char* type = "type";
        constexpr const char* characters = "characters";
        constexpr const char* words = "words";
        constexpr const char* seed = "seed";
        constexpr const char* count = "count";
        constexpr const char* fitToSong = "fitToSong";
        constexpr const char* around = "around";
        constexpr const char* distance = "distance";
        constexpr const char* unusedWords = "unusedWords";
        constexpr const char* sounds = "sounds";
        constexpr const char* recipe = "recipe";
        constexpr const char* description = "description";
        constexpr const char* locked = "locked";
        constexpr const char* engine = "engine";
        constexpr const char* traits = "traits";
    } // namespace names

    CommandParameter makeParameter (const juce::String& name, Kind kind, const juce::String& description, bool required,
                                    std::optional<double> minimum = {}, std::optional<double> maximum = {})
    {
        return { .name = name, .kind = kind, .description = description, .required = required, .minimum = minimum, .maximum = maximum };
    }

    juce::StringArray getDrumKindIDs()
    {
        juce::StringArray ids;

        for (const auto kind : devices::drums::allDrumKinds)
            ids.add (toString (devices::drums::getDrumKindID (kind)));

        return ids;
    }

    // A recipe as writeRecipe() writes one.
    CommandParameter makeRecipeParameter()
    {
        auto type = makeParameter (names::type, Kind::text, params::recipeType, true);
        type.choices = getDrumKindIDs();
        auto traits = makeParameter (names::traits, Kind::record, params::traits, true);

        for (const auto trait : devices::drums::allTraits)
            traits.parts.push_back (makeParameter (toString (devices::drums::getTraitID (trait)), Kind::integer, getTraitName (trait), true,
                                                   0.0, devices::drums::traitMost));

        auto recipe = makeParameter (names::around, Kind::record, params::around, false);
        recipe.parts = { makeParameter (names::engine, Kind::integer, params::engine, true, 1.0), std::move (type),
                         makeParameter (names::seed, Kind::integer, params::recipeSeed, true, 1.0, SoundSetRequest::mostSeed),
                         std::move (traits) };
        return recipe;
    }

    std::vector<CommandParameter> makeParameters()
    {
        auto type = makeParameter (names::type, Kind::text, params::type, false);
        type.choices = getDrumKindIDs();

        return { makeParameter (names::words, Kind::text, params::words, false),
                 std::move (type),
                 makeParameter (names::seed, Kind::integer, params::seed, false, 1.0, SoundSetRequest::mostSeed),
                 makeParameter (names::count, Kind::integer, params::count, false, 1.0, SoundSetRequest::mostSounds),
                 makeParameter (names::fitToSong, Kind::boolean, params::fitToSong, false),
                 makeRecipeParameter(),
                 makeParameter (names::distance, Kind::integer, params::distance, false, 0.0, devices::drums::traitMost) };
    }

    std::optional<int> findWhole (const CommandValue& arguments, const juce::String& name)
    {
        const auto* argument = arguments.find (name);
        const auto value = argument != nullptr ? argument->asInteger() : std::nullopt;
        return value.has_value() ? std::optional<int> ((int) *value) : std::nullopt; // within its range: checked before it runs
    }

    juce::String findText (const CommandValue& arguments, const juce::String& name)
    {
        const auto* argument = arguments.find (name);
        return argument != nullptr ? argument->asText().value_or (juce::String()) : juce::String();
    }

    CommandValue describeSet (const SoundGenerator::Set& set)
    {
        auto characters = CommandValue::makeList(), unused = CommandValue::makeList(), sounds = CommandValue::makeList();

        for (const auto character : set.characters)
            characters.add (toString (getSoundCharacterID (character)));

        for (const auto& word : set.unusedWords)
            unused.add (word);

        for (const auto& sound : set.sounds)
        {
            auto record = CommandValue::makeRecord();
            record.set (names::description, describeRecipe (sound.recipe));
            record.set (names::locked, sound.locked);
            record.set (names::recipe, writeRecipe (sound.recipe));
            sounds.add (std::move (record));
        }

        auto described = CommandValue::makeRecord();
        described.set (names::type, toString (devices::drums::getDrumKindID (set.kind)));
        described.set (names::characters, std::move (characters));
        described.set (names::seed, set.seed);
        described.set (names::unusedWords, std::move (unused));
        described.set (names::sounds, std::move (sounds));
        return described;
    }

    CommandResult runGenerate (SoundGenerator& generator, const ProjectContext& context, const CommandValue& arguments)
    {
        SoundGenerator::Ask ask;
        ask.kind = devices::drums::findDrumKind (findText (arguments, names::type).toStdString());
        ask.words = findText (arguments, names::words);
        ask.seed = findWhole (arguments, names::seed);
        ask.count = findWhole (arguments, names::count);
        ask.distance = findWhole (arguments, names::distance).value_or (SoundGenerator::defaultDistance);

        if (const auto* fit = arguments.find (names::fitToSong))
            ask.fitToSong = fit->asBoolean().value_or (true);

        if (const auto* around = arguments.find (names::around); around != nullptr && ! around->isNone())
        {
            // The recipe says what drum it is and how it sounds: words beside it would be ignored.
            if (ask.kind.has_value() || ask.words.isNotEmpty())
                return CommandResult::failure (words::aroundAlone);

            ask.around = readRecipe (*around);

            if (! ask.around.has_value())
                return CommandResult::failure (words::badRecipe);
        }

        if (const auto made = generator.generate (ask, context); made.failed())
            return CommandResult::failure (made.getErrorMessage());

        return CommandResult::success (describeSet (*generator.getSet()));
    }
} // namespace

void addSoundGeneratorCommands (CommandRegistry& registry, SoundGenerator& generator, const ProjectContext& context)
{
    registry.add (
        { .id = "sound.generate",
          .name = words::commands::sound::generate::name,
          .category = categories::browser,
          .description = words::commands::sound::generate::description,
          .parameters = makeParameters(),
          .performWith = [&generator, &context] (const CommandValue& arguments) { return runGenerate (generator, context, arguments); },
          .leavesSong = true, // the sounds are the generator's, no part of the song until the user keeps one
          .assistant = AssistantTools::small });
}
} // namespace phazite
