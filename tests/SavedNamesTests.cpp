// SPDX-License-Identifier: AGPL-3.0-or-later
// The names projects and presets keep that are also words a user reads (src/text/README.md): the choices a device saves
// by name, and the factory's drums, sounds and wavetables. Each is shown from the strings table and saved from a literal
// of its own, so that changing (or translating) the shown text changes nothing a file holds: these check each is a list
// of its own beside the shown one, today's English, found by its saved name. The compiler may keep two equal literals in
// one place (MSVC's string pooling), so that a saved name and the table's text can't be told apart by their addresses while
// they are equal: tests/golden/format/devices.json, which records every choice by the name it is saved by, shows a saved
// name that moves with its text.
#include "GoldenFiles.h"
#include "TestDevices.h"
#include "TestHelpers.h"
#include "TestSong.h"

#include "devices/core/DeviceInfo.h"
#include "devices/drums/DrumSampler.h"
#include "devices/drums/FactoryDrums.h"
#include "devices/modulation/Modulators.h"
#include "devices/motion/Chorus.h"
#include "devices/motion/Flanger.h"
#include "devices/motion/Phaser.h"
#include "devices/sampler/FactorySamples.h"
#include "devices/wavetable/FactoryWavetables.h"
#include "model/devices/internal/Devices.h"
#include "model/mixer/DeviceType.h"
#include "model/mixer/internal/Mixer.h"
#include "model/presets/PresetModel.h"
#include "model/project/internal/ProjectContext.h"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
using phazite::devices::ParameterInfo;

// A parameter and whose it is: a device's type ID, or "modulator" for the modulators'.
struct OwnedParameter
{
    std::string_view owner;
    const ParameterInfo* parameter = nullptr;
};

// Every parameter of every description: Phazite's own devices, Motion's engines and the modulators.
std::vector<OwnedParameter> getEveryParameter()
{
    std::vector<OwnedParameter> every;
    const auto addAll = [&every] (std::string_view owner, std::span<const ParameterInfo> parameters)
    {
        for (const auto& parameter : parameters)
            every.push_back ({ owner, &parameter });
    };

    for (const auto* info : phazite::getOwnDevices())
        addAll (info->typeID, info->parameters);

    for (const auto* engine : { &phazite::devices::Chorus::info, &phazite::devices::Flanger::info, &phazite::devices::Phaser::info })
        addAll (engine->typeID, engine->parameters);

    using phazite::devices::ModulatorKind;

    for (const auto kind : { ModulatorKind::lfo, ModulatorKind::envelopeFollower, ModulatorKind::steps, ModulatorKind::random,
                             ModulatorKind::breakpoints, ModulatorKind::noteFollower })
        addAll ("modulator", phazite::devices::getModulatorParameters (kind));

    return every;
}

// Whether a choice is words (two letters in a row), which the table shows, rather than a number or a sign.
bool isWords (std::string_view choice)
{
    for (size_t i = 1; i < choice.size(); ++i)
        if (std::isalpha ((unsigned char) choice[i - 1]) && std::isalpha ((unsigned char) choice[i]))
            return true;

    return false;
}

// Whether a parameter's ID fits a pattern with at most one "*", which stands for any characters ("mod*Target").
bool fits (std::string_view id, std::string_view pattern)
{
    const auto star = pattern.find ('*');

    if (star == std::string_view::npos)
        return id == pattern;

    const auto before = pattern.substr (0, star), after = pattern.substr (star + 1);
    return id.size() >= before.size() + after.size() && id.starts_with (before) && id.ends_with (after);
}

// The choices whose shown name a writer has changed since it was first saved, each of one device's parameters: the saved
// name stays as it was (a saved name keeps its own spelling, resources/strings/README.md, "Terms"), and the window shows
// the new one. No other choice may differ.
bool isRenamedOnPurpose (const OwnedParameter& owned, std::string_view saved, std::string_view shown)
{
    struct Renamed
    {
        std::string_view owner, parameter, saved, shown;
    };

    // clang-format off
    static constexpr Renamed renamed[] = {
        // The modulators' rates: note values, written as the note values are everywhere ("1 bar", "1/2T").
        { "modulator", "rateType", "4 Bars", "4 bars" }, { "modulator", "rateType", "2 Bars", "2 bars" },
        { "modulator", "rateType", "1 Bar", "1 bar" },
        { "modulator", "rateType", "1/2 T", "1/2T" },    { "modulator", "rateType", "1/2 D", "1/2D" },
        { "modulator", "rateType", "1/4 T", "1/4T" },    { "modulator", "rateType", "1/4 D", "1/4D" },
        { "modulator", "rateType", "1/8 T", "1/8T" },    { "modulator", "rateType", "1/8 D", "1/8D" },
        { "modulator", "rateType", "1/16 T", "1/16T" },  { "modulator", "rateType", "1/16 D", "1/16D" },
        { "modulator", "rateType", "1/32 T", "1/32T" },  { "modulator", "rateType", "1/32 D", "1/32D" },
        { "modulator", "rateType", "1/64 T", "1/64T" },  { "modulator", "rateType", "1/64 D", "1/64D" },
        // The synth's modulation target: a voice's level; Volume is a track's fader alone.
        { "phaziteSynth", "mod*Target", "Volume", "Level" },
        // The drum sampler's pads' mode, spelled as the sampler's.
        { "phaziteDrums", "pad*Mode", "One Shot", "One-Shot" },
        // The multiband's bands' modes, named by what each does to the band.
        { "phaziteMultiband", "*Mode", "Comp Off", "No Compression" }, { "phaziteMultiband", "*Mode", "Muted", "Mute" },
        { "phaziteMultiband", "*Mode", "Off", "Bypass" },
    };
    // clang-format on

    return std::any_of (
        std::begin (renamed), std::end (renamed), [&] (const Renamed& r)
        { return r.owner == owned.owner && fits (owned.parameter->id, r.parameter) && r.saved == saved && r.shown == shown; });
}

// A factory list's saved names: a list of its own, as many as its shown names, each today's English name (so that
// projects saved before the table still open), and each found by its saved name at its place.
void checkSavedNames (std::span<const std::string_view> shown, std::span<const std::string_view> saved, int (*find) (std::string_view))
{
    REQUIRE (saved.size() == shown.size());
    CHECK (saved.data() != shown.data());

    for (size_t i = 0; i < saved.size(); ++i)
    {
        CAPTURE (std::string (saved[i]));
        CHECK (saved[i] == shown[i]);
        CHECK (find (saved[i]) == (int) i);
    }
}
} // namespace

TEST_CASE ("Saved names: a choice a device saves by name keeps a literal of its own, not the table's text")
{
    int choicesInWords = 0;

    int renamedOnPurpose = 0;

    for (const auto& owned : getEveryParameter())
    {
        const auto* parameter = owned.parameter;

        if (std::none_of (parameter->choices.begin(), parameter->choices.end(), isWords))
            continue;

        CAPTURE (std::string (parameter->id));
        ++choicesInWords;
        REQUIRE (parameter->choiceIDs.size() == parameter->choices.size());
        CHECK (parameter->choiceIDs.data() != parameter->choices.data()); // a list of its own

        for (size_t i = 0; i < parameter->choices.size(); ++i)
        {
            CAPTURE (std::string (parameter->choices[i]));
            if (parameter->choiceIDs[i] != parameter->choices[i]) // English as it is shown, until a writer changes one
            {
                CHECK (isRenamedOnPurpose (owned, parameter->choiceIDs[i], parameter->choices[i]));
                ++renamedOnPurpose;
            }

            CHECK (phazite::devices::findChoice (*parameter, parameter->choiceIDs[i]) == std::optional<int> ((int) i));
            CHECK (phazite::devices::getChoiceName (*parameter, (int) i).data() == parameter->choiceIDs[i].data()); // what is saved
        }
    }

    CHECK (choicesInWords > 50);  // every device's modes, shapes and note values, not a few
    CHECK (renamedOnPurpose > 0); // the renames above are still found where they are excused
}

TEST_CASE ("Saved names: the factory's drums, sounds and wavetables are kept by names of their own")
{
    namespace devices = phazite::devices;
    checkSavedNames (devices::getFactoryDrumNames(), devices::getFactoryDrumIDs(), devices::findFactoryDrum);
    checkSavedNames (devices::getFactorySampleNames(), devices::getFactorySampleIDs(), devices::findFactorySample);
    checkSavedNames (devices::getFactoryWavetableNames(), devices::getFactoryWavetableIDs(), devices::findFactoryWavetable);

    // A few by name, as projects and presets hold them.
    CHECK (devices::getFactoryDrumIDs()[0] == "Kick");
    CHECK (devices::findFactoryDrum ("808 Kick") == devices::DrumSampler::kitPads);
    CHECK (devices::getFactorySampleIDs()[0] == "808 Bass");
    CHECK (devices::findFactorySample ("Wide Saw") > 0);
    CHECK (devices::getFactoryWavetableIDs()[0] == "Basic Shapes");
    CHECK (devices::findFactoryWavetable ("Spectra") == (int) devices::getFactoryWavetableIDs().size() - 1);
}

TEST_CASE ("Saved names: a choice is saved by its own name or not at all, never by the text a user reads")
{
    // Every choice of every description has its saved names (numbers and signs too, which may be their own list).
    for (const auto& owned : getEveryParameter())
    {
        const auto* parameter = owned.parameter;

        if (parameter->unit != phazite::devices::Unit::choice)
            continue;

        CAPTURE (std::string (parameter->id));
        CHECK (parameter->choiceIDs.size() == parameter->choices.size());
    }

    // A description whose choices have no saved names isn't valid, and saves none of them by its shown text.
    static constexpr std::string_view shown[] = { "Room", "Hall" };
    constexpr ParameterInfo withoutNames { .id = "mode",
                                           .name = "Mode",
                                           .maximum = 1.0f,
                                           .unit = phazite::devices::Unit::choice,
                                           .choices = shown };
    CHECK_FALSE (phazite::devices::isValid (withoutNames));
    CHECK (phazite::devices::getChoiceName (withoutNames, 0).empty());
    CHECK_FALSE (phazite::devices::findChoice (withoutNames, "Room").has_value());
}

namespace
{
// A device of the tests' own whose shown name and preset folder differ, as a translated name would make them.
struct ShownFolder final : phazite::devices::Processor
{
    static constexpr const char* typeID = "phaziteTestShownFolder";
    static constexpr phazite::devices::DeviceInfo info { .typeID = typeID,
                                                         .presetFolder = "Folder",
                                                         .name = "Shown",
                                                         .kind = phazite::devices::DeviceKind::effect,
                                                         .family = phazite::devices::DeviceFamily::stereo };

    void prepare (double, int) override {}
    void reset() override {}
    phazite::devices::Played process (const phazite::devices::ProcessContext&) override { return phazite::devices::neverRests; }
};
} // namespace

TEST_CASE ("Saved names: a device's presets are kept in a folder named by a literal of its own, not the name a user reads")
{
    // The folders as the factory's presets are kept today, by type: written here, so that a name changed in the strings
    // table neither moves a preset nor fails this.
    const std::pair<std::string_view, std::string_view> wanted[] = {
        { "phaziteAge", "Age" },
        { "phaziteCompressor", "Compressor" },
        { "phaziteDelay", "Delay" },
        { "phaziteDrums", "Drum Sampler" },
        { "phaziteEq", "EQ" },
        { "phaziteFilter", "Filter" },
        { "phaziteFM", "FM" },
        { "phaziteLimiter", "Limiter" },
        { "phaziteMotion", "Motion" },
        { "phaziteMultiband", "Multiband" },
        { "phaziteReverb", "Reverb" },
        { "phaziteSampler", "Sampler" },
        { "phaziteSaturator", "Saturator" },
        { "phaziteStereo", "Stereo" },
        { "phaziteSynth", "Synth" },
        { "phaziteTime", "Time" },
        { "phaziteTuner", "Tuner" },
        { "phaziteVocoder", "Vocoder" },
    };

    CHECK (phazite::getOwnDevices().size() == std::size (wanted));

    // Motion's three, which aren't offered alone, keep theirs too.
    CHECK (phazite::devices::Chorus::info.presetFolder == "Chorus");
    CHECK (phazite::devices::Flanger::info.presetFolder == "Flanger");
    CHECK (phazite::devices::Phaser::info.presetFolder == "Phaser");

    for (const auto& [typeID, folder] : wanted)
    {
        CAPTURE (std::string (typeID));
        const auto* info = phazite::findOwnDevice (typeID);
        REQUIRE (info != nullptr);
        CHECK (info->presetFolder == folder);
    }

    // Each of the factory's folders is one of them.
    const auto presets = phazite::test::getGoldenFolder().getParentDirectory().getParentDirectory().getChildFile ("resources/presets");
    REQUIRE (presets.isDirectory());

    for (const auto& entry : juce::RangedDirectoryIterator (presets, false, "*", juce::File::findDirectories))
    {
        CAPTURE (entry.getFile().getFileName());
        CHECK (std::any_of (std::begin (wanted), std::end (wanted), [&entry] (const auto& each)
                            { return entry.getFile().getFileName() == juce::String (std::string (each.second)); }));
    }

    // A device whose shown name isn't its folder is found in its folder by both: by its type, and in a song.
    [[maybe_unused]] static const bool registered = []
    {
        phazite::registerDeviceType (ShownFolder::info,
                                     []() -> std::unique_ptr<phazite::devices::Processor> { return std::make_unique<ShownFolder>(); });
        return true;
    }();

    phazite::DeviceType type;
    type.name = "Shown";
    type.isBuiltIn = true;
    type.description.fileOrIdentifier = ShownFolder::typeID;
    CHECK (phazite::getPresetFolderName (type) == juce::String ("Folder"));

    phazite::test::TestSong song;
    const auto device = phazite::test::addTestDevice (*phazite::findSong (song.context), song.firstTrack, ShownFolder::typeID);
    REQUIRE (device.isValid());
    CHECK (phazite::getDeviceName (*phazite::findSong (song.context), device) == juce::String ("Shown"));
    CHECK (phazite::getPresetFolderName (song.context, device) == juce::String ("Folder"));
}
