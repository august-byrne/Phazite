// SPDX-License-Identifier: AGPL-3.0-or-later
// What another tool needs to read Phazite's files (docs/versions-format.md, docs/project-format.md), pinned by golden
// files in tests/golden/format: the song's rules as data (song-rules.json); the song's description (song-schema.json);
// Phazite's own devices' parameters, with the
// names their choices are saved by (devices.json); and test vectors: a small song's pieces in a pack (song.pack) and what
// they hold, as tools/read-versions.pl lists them (song.txt), which CI checks that reader against; and the control
// channel's messages between Phazite and a helper (control-messages.txt), which change only with protocolVersion. And,
// for Phazite's own code rather than another tool, every field of every description of its devices (its traits too:
// devices::DeviceTraits), of Motion's engines and of its modulators (tests/golden/devices/descriptions.txt), so that a change
// to a parameter table or a trait shows.
#include "ControlMessages.h"
#include "GoldenFiles.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestSong.h"
#include "TestSongTrees.h"
#include "TreeForm.h"
#include "devices/eq/Equalizer.h"
#include "devices/modulation/Modulators.h"
#include "devices/motion/Chorus.h"
#include "devices/motion/Flanger.h"
#include "devices/motion/Phaser.h"
#include "devices/synth/Synth.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongText.h"
#include "model/base/internal/WholeState.h"
#include "model/devices/internal/Devices.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/internal/Mixer.h"
#include "model/project/internal/Project.h"
#include "model/versions/internal/VersionStore.h"

#include <juce_cryptography/juce_cryptography.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <span>
#include <string>
#include <vector>

namespace
{
using namespace phazite::test;
namespace schema = phazite::schema;

juce::StringArray compareTexts (const juce::String& expected, const juce::String& actual)
{
    return compareLines (expected, actual, 40);
}

// A number as a description holds it, in the fewest digits that read back as its float.
juce::var asNumber (float value)
{
    return phazite::writeValue (value).getDoubleValue();
}

const char* getUnitName (phazite::devices::Unit unit)
{
    using phazite::devices::Unit;

    switch (unit)
    {
        case Unit::none:
            return "none";
        case Unit::decibels:
            return "decibels";
        case Unit::hertz:
            return "hertz";
        case Unit::milliseconds:
            return "milliseconds";
        case Unit::seconds:
            return "seconds";
        case Unit::percent:
            return "percent";
        case Unit::semitones:
            return "semitones";
        case Unit::cents:
            return "cents";
        case Unit::note:
            return "note";
        case Unit::ratio:
            return "ratio";
        case Unit::pan:
            return "pan";
        case Unit::choice:
            return "choice";
        case Unit::toggle:
            return "toggle";
        case Unit::degrees:
            return "degrees";
    }

    return "none";
}

juce::String toString (std::string_view text)
{
    return juce::String::fromUTF8 (text.data(), (int) text.size());
}

// The small song the test vectors hold: two tracks, one with one of Phazite's synths with a value set and a clip of 130
// notes (in runs), the other with a plug-in's element and its state's bytes; made through the model, so its IDs are the
// same each time.
phazite::Song::Ptr makeVectorSong()
{
    auto song = phazite::createSong();
    const auto tracks = phazite::ensureTracks (*song, 2);
    phazite::setTrackName (*song, tracks[0], "Keys");
    phazite::setTrackName (*song, tracks[1], "Effects");
    phazite::setChannelVolume (*song, tracks[0], -6.0f);

    phazite::test::setOwnInstrument (*song, tracks[0], phazite::devices::Synth::typeID);

    const auto clip = addMidiClip (*song, tracks[0], { at (0.0), at (32.0) }, "Arpeggio");

    for (int i = 0; i < 130; ++i)
        addMidiNote (*song, clip, 48 + (i * 7) % 24, at (i * 0.25), lasting (0.25), 64 + i % 48);

    juce::MemoryBlock state;

    for (int i = 0; i < 64; ++i)
        state.append (&i, 1);

    juce::ValueTree device (schema::DEVICE);
    device.setProperty (schema::deviceID, (juce::int64) song->makeID(), nullptr);
    device.setProperty (schema::deviceType, schema::deviceIsPlugin, nullptr);
    device.setProperty (schema::pluginName, "Test Effect", nullptr);
    device.setProperty (schema::pluginState, phazite::writeBytes (state), nullptr);
    return phazite::makeSong (phazite::test::copyWholeSongWithDevice (*song, tracks[1], device)); // as a file holds it
}

// A pack's pieces as tools/read-versions.pl lists them: a line each, in the order of their names, with its name, its size
// and what it holds, its text or, for bytes, "base64:" and them.
juce::String listPieces (const phazite::PieceStore& pieces)
{
    auto names = pieces.getNames();
    names.sort (false);
    juce::String listing;

    for (const auto& name : names)
    {
        const auto piece = pieces.read (name);
        REQUIRE (piece.has_value());
        const auto isText = piece->getSize() > 0 && static_cast<const char*> (piece->getData())[0] == '<';
        listing << name << ' ' << juce::String ((juce::int64) piece->getSize()) << ' '
                << (isText ? piece->toString() : "base64:" + juce::Base64::toBase64 (piece->getData(), piece->getSize())) << '\n';
    }

    return listing;
}

// A float in the fewest digits that read back as it.
std::string writeExactly (float value)
{
    std::array<char, 32> text {};
    const auto written = std::to_chars (text.data(), text.data() + text.size(), value);
    return { text.data(), written.ptr };
}

std::string writeTexts (std::span<const std::string_view> texts)
{
    std::string written = "[";

    for (size_t i = 0; i < texts.size(); ++i)
        written += (i > 0 ? "|" : "") + std::string (texts[i]);

    return written + "]";
}

// The names a choice parameter's choices are saved by, where they differ from the names shown: none where every saved name
// is the shown text (the strings table's English, tests/SavedNamesTests.cpp), so that a moved text changes nothing here.
std::string writeSavedNames (std::span<const std::string_view> choices, std::span<const std::string_view> choiceIDs)
{
    if (std::ranges::equal (choices, choiceIDs))
        return "[]";

    return writeTexts (choiceIDs);
}

// Every field of each parameter of a description, a line each, in its place's order.
std::string describeParameters (std::span<const phazite::devices::ParameterInfo> parameters, int (*findByID) (std::string_view))
{
    std::string described;

    for (size_t i = 0; i < parameters.size(); ++i)
    {
        const auto& p = parameters[i];
        described += std::to_string (i) + " id=" + std::string (p.id) + " name=\"" + std::string (p.name)
                     + "\" unit=" + getUnitName (p.unit) + " min=" + writeExactly (p.minimum) + " max=" + writeExactly (p.maximum)
                     + " default=" + writeExactly (p.defaultValue) + " midpoint=" + (p.midpoint ? writeExactly (*p.midpoint) : "-")
                     + " step=" + (p.step ? writeExactly (*p.step) : "-") + " scale="
                     + (p.scale == phazite::devices::Scale::logarithmic ? "logarithmic" : "linear") + " choices=" + writeTexts (p.choices)
                     + " choiceIDs=" + writeSavedNames (p.choices, p.choiceIDs) + (p.choicesAreAScale ? " aScale=yes" : "");

        if (findByID != nullptr)
            described += " foundAt=" + std::to_string (findByID (p.id));

        described += "\n";
    }

    return described;
}

// Phazite's own devices (and the engines Motion plays, which are no devices of their own), then its modulators, each with
// every field of its description.
std::string describeEverything()
{
    using namespace phazite::devices;
    std::vector<const DeviceInfo*> infos (phazite::getOwnDevices().begin(), phazite::getOwnDevices().end());

    for (const auto* engine : { &Chorus::info, &Flanger::info, &Phaser::info })
        if (std::find (infos.begin(), infos.end(), engine) == infos.end())
            infos.push_back (engine);

    std::string described;

    for (const auto* info : infos)
    {
        const auto& traits = info->traits;
        described += "device " + std::string (info->typeID) + " name=\"" + std::string (info->name)
                     + "\" kind=" + (info->kind == DeviceKind::instrument ? "instrument" : "effect")
                     + " sidechain=" + (info->hasSidechain ? "yes" : "no") + " findByID=" + (info->findByID != nullptr ? "yes" : "no")
                     + " takesWholeBlocks=" + (traits.takesWholeBlocks ? "yes" : "no") + " startsEarly="
                     + (traits.startsEarly ? "yes" : "no") + " playsChannelsApart=" + (traits.playsChannelsApart ? "yes" : "no")
                     + " delaysDry=" + (traits.delaysDry ? "yes" : "no") + " parameters=" + std::to_string (info->parameters.size()) + "\n";
        described += describeParameters (info->parameters, info->findByID);
    }

    for (const auto& [kind, name] :
         { std::pair { ModulatorKind::lfo, "lfo" }, std::pair { ModulatorKind::envelopeFollower, "envelopeFollower" },
           std::pair { ModulatorKind::steps, "steps" }, std::pair { ModulatorKind::random, "random" },
           std::pair { ModulatorKind::breakpoints, "breakpoints" }, std::pair { ModulatorKind::noteFollower, "noteFollower" } })
    {
        const auto parameters = getModulatorParameters (kind);
        described += std::string ("modulator ") + name + " parameters=" + std::to_string (parameters.size()) + "\n";
        described += describeParameters (parameters, nullptr);
    }

    return described;
}
} // namespace

TEST_SUITE ("golden")
{
    TEST_CASE ("Golden format: every description of Phazite's own devices, Motion's engines and the modulators, in full")
    {
        checkGoldenText ("devices/descriptions.txt", juce::String::fromUTF8 (describeEverything().c_str()), compareTexts);
    }

    TEST_CASE ("Golden format: the song's rules as data")
    {
        checkGoldenText ("format/song-rules.json", juce::JSON::toString (phazite::schema::describeSongRules()) + "\n", compareTexts);
    }

    TEST_CASE ("Golden format: the song's description, every element and property with its type, range, words, default and kind")
    {
        checkGoldenText ("format/song-schema.json", juce::JSON::toString (phazite::schema::describeSchema()) + "\n", compareTexts);
    }

    TEST_CASE ("Golden format: Phazite's own devices' parameters, each choice by the name songs save it by")
    {
        juce::Array<juce::var> devices;

        for (const auto* info : phazite::getOwnDevices())
        {
            auto* device = new juce::DynamicObject();
            device->setProperty ("type", toString (info->typeID));
            device->setProperty ("name", toString (info->name));
            device->setProperty ("kind", info->kind == phazite::devices::DeviceKind::instrument ? "instrument" : "effect");
            juce::Array<juce::var> parameters;

            for (const auto& parameter : info->parameters)
            {
                auto* entry = new juce::DynamicObject();
                entry->setProperty ("id", toString (parameter.id));
                entry->setProperty ("name", toString (parameter.name));
                entry->setProperty ("unit", getUnitName (parameter.unit));
                entry->setProperty ("minimum", asNumber (parameter.minimum));
                entry->setProperty ("maximum", asNumber (parameter.maximum));
                entry->setProperty ("default", phazite::toSavedValue (parameter, parameter.defaultValue));

                // The knob's travel, which an automation point's position is along (docs/project-format.md): logarithmic, or
                // skewed so that the midpoint is halfway along (as JUCE's NormalisableRange::setSkewForCentre() skews), or
                // linear without either.
                if (parameter.scale == phazite::devices::Scale::logarithmic)
                    entry->setProperty ("scale", "logarithmic");
                else if (parameter.midpoint.has_value())
                    entry->setProperty ("midpoint", asNumber (*parameter.midpoint));

                if (parameter.unit == phazite::devices::Unit::choice)
                {
                    juce::Array<juce::var> choices;

                    for (int i = 0; i < (int) parameter.choices.size(); ++i)
                        choices.add (toString (phazite::devices::getChoiceName (parameter, i)));

                    entry->setProperty ("choices", choices);
                }

                parameters.add (juce::var (entry));
            }

            device->setProperty ("parameters", parameters);
            devices.add (juce::var (device));
        }

        checkGoldenText ("format/devices.json", juce::JSON::toString (devices) + "\n", compareTexts);
    }

    TEST_CASE ("Golden format: a small song's pieces in a pack, which another tool reads (test vectors)")
    {
        TemporaryFolder temporary;
        auto song = makeVectorSong();
        const auto versions = temporary.folder.getChildFile ("Versions");
        const phazite::test::VersionsTime clock (1793800000000); // each piece's time in the pack, the same each time

        {
            phazite::VersionStore store (versions, "test-vectors");
            phazite::VersionRecord record;
            record.name = "Test vectors";
            record.saved = 1793800000000;
            record.phazite = "test";
            REQUIRE (store.writeVersion (record, phazite::splitSong (phazite::getSongState (*song))).isNotEmpty());
            checkGoldenText ("format/song.txt", listPieces (store.getPieces()), compareTexts);
        }

        // The pack itself, which tools/read-versions.pl lists in CI: written while updating, and read here as it lists.
        const auto packs = versions.getChildFile ("pieces").findChildFiles (juce::File::findFiles, false, "*.pack");
        REQUIRE (packs.size() == 1);
        const auto golden = getGoldenFolder().getChildFile ("format").getChildFile ("song.pack");

        if (isUpdatingGoldenFiles())
        {
            REQUIRE (golden.getParentDirectory().createDirectory());
            REQUIRE (packs[0].copyFileTo (golden));
        }

        // Copied under its own name, the SHA-256 of its index and its writer, as a store finds a pack.
        REQUIRE (golden.existsAsFile());
        juce::MemoryBlock bytes;
        REQUIRE (golden.loadFileAsData (bytes));
        REQUIRE (bytes.getSize() > 32);
        const auto* end = static_cast<const char*> (bytes.getData()) + bytes.getSize() - 32;
        const auto count = (size_t) juce::ByteOrder::littleEndianInt (end);
        const auto indexStart = (size_t) juce::ByteOrder::littleEndianInt64 (end + 4);
        REQUIRE (indexStart + count * 56 <= bytes.getSize());
        juce::MemoryBlock named (static_cast<const char*> (bytes.getData()) + indexStart, count * 56);
        named.append (end + 12, 16);
        const auto name = juce::SHA256 (named.getData(), named.getSize()).toHexString();
        CHECK (packs[0].getFileNameWithoutExtension() == name);

        const auto copy = temporary.folder.getChildFile ("Golden").getChildFile ("pieces");
        REQUIRE (copy.createDirectory());
        REQUIRE (golden.copyFileTo (copy.getChildFile (name + ".pack")));
        const phazite::PieceStore committed (copy);
        CHECK (committed.getNumPieces() > 0);
        CHECK (listPieces (committed) == listPieces (phazite::PieceStore (versions.getChildFile ("pieces"))));
    }

    TEST_CASE ("Golden format: the control channel's messages between Phazite and a helper, under their protocol version")
    {
        // Each example's bytes in hexadecimal, one a line; one longer than a few kilobytes (a plug-in's nonsense, written
        // whole) as its size and its SHA-256, which a change of a byte changes as well.
        juce::String text;
        text << "protocolVersion " << phazite::sandbox::protocolVersion << "\n";

        for (const auto& example : makeControlMessageExamples())
        {
            if (example.getSize() <= 2048)
                text << juce::String::toHexString (example.getData(), (int) example.getSize(), 0) << "\n";
            else
                text << example.getSize() << " bytes, SHA-256 " << juce::SHA256 (example.getData(), example.getSize()).toHexString()
                     << "\n";
        }

        checkGoldenText ("format/control-messages.txt", text,
                         [] (const juce::String& expected, const juce::String& actual)
                         {
                             auto differences = compareTexts (expected, actual);

                             if (! differences.isEmpty())
                                 differences.insert (0,
                                                     "The control channel's bytes changed: if the change is meant, raise protocolVersion "
                                                     "(src/sandbox/core/Messages.h) with it, then update this file");

                             return differences;
                         });
    }
}
