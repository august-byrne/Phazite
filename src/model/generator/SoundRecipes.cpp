// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SoundRecipes.h"
#include "SoundWords.h"
#include "model/base/Song.h"
#include "model/base/Utf8.h"
#include "model/base/WholeFile.h"
#include "model/engine/AudioFiles.h"
#include "model/project/internal/ProjectContext.h"
#include "text/Text.h"

#include <PhaziteText/model-generator.h>

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::model::generator;

using devices::drums::DrumKind;
using devices::drums::DrumRecipe;
using devices::drums::Trait;

namespace
{
    constexpr int fileBits = 24;

    // not user text in the block below: the names a recipe is written with
    namespace names
    {
        constexpr const char* recipe = "phaziteSound"; // the member a file's comment holds it under
        constexpr const char* engine = "engine";
        constexpr const char* type = "type";
        constexpr const char* seed = "seed";
        constexpr const char* traits = "traits";
    } // namespace names

    // A record's whole number within a range.
    std::optional<int> readWhole (const CommandValue& record, const juce::String& name, int least, int most)
    {
        const auto* member = record.find (name);
        const auto value = member != nullptr ? member->asInteger() : std::nullopt;
        return value.has_value() && *value >= least && *value <= most ? std::optional<int> ((int) *value) : std::nullopt;
    }

    // A file's name for a kind: what the library's tags read it by (services/Library.h: getSoundTypesIn()), the same in every
    // language.
    std::string_view getFileName (DrumKind kind)
    {
        // not user text in the block below: files' names
        switch (kind)
        {
            case DrumKind::kick:
                return "Kick";
            case DrumKind::bass808:
                return "808";
            case DrumKind::snare:
                return "Snare";
            case DrumKind::clap:
                return "Clap";
            case DrumKind::closedHat:
                return "Closed Hat";
            case DrumKind::openHat:
                return "Open Hat";
            case DrumKind::tom:
                return "Tom";
            case DrumKind::rim:
                return "Rimshot";
            case DrumKind::percussion:
                return "Percussion";
        }

        return {};
    }

    // Its traits far enough to one side to be worth a word, in words the generator knows too.
    juce::StringArray findWords (const DrumRecipe& recipe)
    {
        constexpr int little = 250, much = 750, someGrit = 400;
        juce::StringArray found;

        const auto add = [&recipe, &found] (Trait trait, bool applies, const juce::String& word)
        {
            if (applies && usesTrait (recipe.kind, trait))
                found.add (word);
        };

        add (Trait::attack, recipe.get (Trait::attack) >= much, words::described::punchy);
        add (Trait::length, recipe.get (Trait::length) <= little, words::described::shortSound);
        add (Trait::length, recipe.get (Trait::length) >= much, words::described::longSound);
        add (Trait::tone, recipe.get (Trait::tone) <= little, words::described::dark);
        add (Trait::tone, recipe.get (Trait::tone) >= much, words::described::bright);
        add (Trait::drive, recipe.get (Trait::drive) >= much, words::described::dirty);
        add (Trait::grit, recipe.get (Trait::grit) >= someGrit, words::described::loFi);
        return found;
    }
} // namespace

//==============================================================================
CommandValue writeRecipe (const DrumRecipe& recipe)
{
    auto traits = CommandValue::makeRecord();

    for (const auto trait : devices::drums::allTraits)
        traits.set (toString (devices::drums::getTraitID (trait)), recipe.get (trait));

    auto record = CommandValue::makeRecord();
    record.set (names::engine, recipe.engine);
    record.set (names::type, toString (devices::drums::getDrumKindID (recipe.kind)));
    record.set (names::seed, recipe.seed);
    record.set (names::traits, std::move (traits));
    return record;
}

std::optional<DrumRecipe> readRecipe (const CommandValue& record)
{
    constexpr int mostEngine = 1000000; // beyond any there will be

    const auto* type = record.find (names::type);
    const auto* traits = record.find (names::traits);
    const auto engine = readWhole (record, names::engine, 1, mostEngine);
    const auto seed = readWhole (record, names::seed, 1, DrumRecipe::mostSeed);
    const auto typeName = type != nullptr ? type->asText() : std::nullopt;

    if (! engine.has_value() || ! seed.has_value() || ! typeName.has_value() || traits == nullptr)
        return std::nullopt;

    const auto kind = devices::drums::findDrumKind (typeName->toStdString());

    if (! kind.has_value())
        return std::nullopt;

    DrumRecipe recipe;
    recipe.engine = *engine;
    recipe.kind = *kind;
    recipe.seed = *seed;

    for (const auto trait : devices::drums::allTraits)
    {
        const auto value = readWhole (*traits, toString (devices::drums::getTraitID (trait)), 0, devices::drums::traitMost);

        if (! value.has_value())
            return std::nullopt;

        recipe.set (trait, *value);
    }

    return recipe;
}

juce::String describeRecipe (const DrumRecipe& recipe)
{
    juce::StringArray parts;

    if (const auto span = devices::drums::getNoteSpan (recipe.kind))
    {
        const auto width = span->most - span->least;
        const auto note = span->least + (recipe.get (Trait::pitch) * width + devices::drums::traitMost / 2) / devices::drums::traitMost;
        parts.add (juce::MidiMessage::getMidiNoteName (note, true, true, 4)); // middle C is C4, as in the piano roll
    }

    parts.addArray (findWords (recipe));
    const auto name = getDrumKindName (recipe.kind);

    return parts.isEmpty() ? name : juce::String (words::sound (name, text::joinList (parts)));
}

//==============================================================================
juce::Result writeSoundFile (const DrumRecipe& recipe, const juce::File& file)
{
    const auto sound = devices::drums::makeSound (recipe, generatedSoundRate);
    auto comment = CommandValue::makeRecord();
    comment.set (names::recipe, writeRecipe (recipe));
    juce::MemoryBlock wav;

    {
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::MemoryOutputStream> (wav, false);
        const auto options = juce::AudioFormatWriterOptions {}
                                 .withSampleRate (generatedSoundRate)
                                 .withNumChannels (sound.getNumChannels())
                                 .withBitsPerSample (fileBits)
                                 .withMetadata (juce::WavAudioFormat::riffInfoComment2, toString (writeJson (comment)));
        const auto writer = juce::WavAudioFormat().createWriterFor (stream, options);

        if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (sound, 0, sound.getNumSamples()))
            return juce::Result::fail (words::couldntMake);
    } // the writer writes the file's head as it goes

    return writeWholeFile (file, wav.getData(), wav.getSize());
}

std::optional<DrumRecipe> readSoundFileRecipe (const juce::File& file)
{
    const auto reader = makeAudioReader (file);

    if (reader == nullptr)
        return std::nullopt;

    const auto comment = reader->metadataValues.getValue (juce::WavAudioFormat::riffInfoComment2, {});

    if (comment.isEmpty())
        return std::nullopt;

    const auto read = readJson (comment.toStdString());
    const auto* recipe = read.value.has_value() ? read.value->find (names::recipe) : nullptr;
    return recipe != nullptr ? readRecipe (*recipe) : std::nullopt;
}

SavedSound saveSoundIn (const juce::File& folder, const DrumRecipe& recipe)
{
    if (const auto made = folder.createDirectory(); made.failed())
        return { {}, words::couldntSave (folder.getFullPathName(), made.getErrorMessage()) };

    const auto name = toString (getFileName (recipe.kind)) + " " + juce::String (recipe.seed);
    const auto fileOf = [&folder, &name] (int which)
    { return folder.getChildFile (name + (which > 1 ? " (" + juce::String (which) + ")" : juce::String()) + ".wav"); };
    auto number = 1;

    for (; fileOf (number).exists(); ++number)
        if (readSoundFileRecipe (fileOf (number)) == recipe)
            return { fileOf (number), {} };

    const auto file = fileOf (number);

    if (const auto written = writeSoundFile (recipe, file); written.failed())
        return { {}, words::couldntSave (folder.getFullPathName(), written.getErrorMessage()) };

    return { file, {} };
}

SavedSound keepSoundInProject (const ProjectContext& context, const DrumRecipe& recipe)
{
    const auto* song = findSong (context);

    if (song == nullptr || song->getFile() == juce::File())
        return { {}, words::noProject };

    return saveSoundIn (song->getFile().getSiblingFile ("Generated"), recipe); // not user text: the project's folder of them
}
} // namespace phazite
