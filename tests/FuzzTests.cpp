// SPDX-License-Identifier: AGPL-3.0-or-later
// Every reader of what Phazite takes from files, and from its plug-ins' helpers, fed damaged inputs (Fuzzer.h): each must
// refuse an input or read it into something consistent (SongCheck.h for a song), and never crash, hang or assert. The
// seeds are real inputs: the golden projects and pack, the presets and keymaps that ship, and what Phazite writes itself.
// PHAZITE_FUZZ_TIMES runs each case's own rounds that many times over (a nightly run: 30), and PHAZITE_FUZZ_ROUND one
// round alone.
#include "CatalogueTestHelpers.h"
#include "ChatStreams.h"
#include "ControlMessages.h"
#include "EnginePlayback.h"
#include "Fuzzer.h"
#include "GoldenFiles.h"
#include "M4aFiles.h"
#include "RealPaths.h"
#include "SfzCheck.h"
#include "SongCheck.h"
#include "TestCaptures.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestModels.h"
#include "TestPacks.h"
#include "TestSong.h"
#include "TestSongTrees.h"
#include "TreeForm.h"
#include "UiTestHelpers.h"
#include "devices/amp/Amp.h"
#include "devices/amp/Capture.h"
#include "devices/amp/CaptureFile.h"
#include "devices/core/OutsideXml.h"
#include "devices/core/Processor.h"
#include "devices/drums/DrumRecipe.h"
#include "devices/sampler/MeasuredInstrument.h"
#include "devices/sampler/Sampler.h"
#include "devices/synth/Synth.h"
#include "engine/audio/RecordingFile.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/Import.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/arrangement/internal/Transients.h"
#include "model/base/Json.h"
#include "model/base/Utf8.h"
#include "model/base/internal/ElementView.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongOwnValue.h"
#include "model/base/internal/SongState.h"
#include "model/base/internal/XmlReader.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/CommandValue.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/MeasuredInstrumentFile.h"
#include "model/devices/internal/AmpSound.h"
#include "model/devices/internal/InstrumentPaths.h"
#include "model/engine/AudioFiles.h"
#include "model/engine/Mp3File.h"
#include "model/generator/SoundRecipes.h"
#include "model/mixer/internal/Mixer.h"
#include "model/presets/PresetModel.h"
#include "model/presets/internal/Presets.h"
#include "model/project/internal/DawProject.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/TransportModel.h"
#include "model/transport/internal/Loop.h"
#include "model/transport/internal/Tempo.h"
#include "model/versions/VersionsModel.h"
#include "model/versions/internal/PieceStore.h"
#include "model/versions/internal/SongPieces.h"
#include "model/versions/internal/StoreSweep.h"
#include "model/versions/internal/VersionStore.h"
#include "player/devices/internal/SamplerInstruments.h"
#include "player/engine/EngineContext.h"
#include "player/engine/internal/LiveInput.h"
#include "player/engine/internal/PluginScanner.h"
#include "player/playback/internal/PlaybackHost.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/playback/internal/SongPlayer.h"
#include "player/project/internal/Mp3Writer.h"
#include "player/transport/RecordingModel.h"
#include "player/transport/internal/Playback.h"
#include "player/transport/internal/Recording.h"
#include "player/transport/internal/TakeJournal.h"
#include "player/transport/internal/TakeRecovery.h"
#include "sandbox/core/BlockChannel.h"
#include "sandbox/core/PluginInfo.h"
#include "sandbox/core/Protocol.h"
#include "sandbox/core/Vst3State.h"
#include "services/AiTools.h"
#include "services/BasicPitchNetwork.h"
#include "services/Catalogue.h"
#include "services/CatalogueInstalls.h"
#include "services/ChatFormats.h"
#include "services/CrashReports.h"
#include "services/Download.h"
#include "services/HttpAnswerReader.h"
#include "services/HttpServer.h"
#include "services/Library.h"
#include "services/McpServer.h"
#include "services/Settings.h"
#include "services/SharingServer.h"
#include "services/UsageNumbers.h"
#include "ui/components/ListenerNoteText.h"
#include "ui/input/Keymap.h"
#include "ui/shell/SharedSongsPanel.h"
#include "ui/theme/ThemeFile.h"

#include <juce_cryptography/juce_cryptography.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace
{
using namespace phazite::test;
namespace fuzz = phazite::test::fuzz;
namespace schema = phazite::schema;

juce::MemoryBlock readBytes (const juce::File& file)
{
    juce::MemoryBlock bytes;
    file.loadFileAsData (bytes);
    return bytes;
}

juce::File getRepository()
{
    return getGoldenFolder().getParentDirectory().getParentDirectory();
}

// A project read as Project::open() reads it: refused with a reason, or a song that holds together.
std::string openProject (const juce::File& file, const juce::MemoryBlock& input)
{
    // Without the backups the round before left: each save here keeps the file it replaces (Project.h), every one of the
    // last two hours is kept, and a save lists them all, so that a round among thousands cost several times the first.
    file.getSiblingFile ("Backups").deleteRecursively();
    file.replaceWithData (input.getData(), input.getSize());
    juce::String error;
    auto project = phazite::Project::open (file, false, error);

    if (project == nullptr)
        return error.isNotEmpty() ? std::string() : "refused without saying why";

    if (const auto problems = fuzz::joinProblems (findSongProblems (project->getSong())); ! problems.empty())
        return problems;

    // What Phazite saved of it is Phazite's own: opened again and saved, the same bytes (makeConsistent() changes nothing in
    // a project Phazite can save; known bugs 179 and 25).
    if (project->save().failed())
        return "it opened, and couldn't be saved";

    const auto saved = file.loadFileAsString();
    project = nullptr;
    project = phazite::Project::open (file, false, error);

    if (project == nullptr || project->save().failed())
        return "what it saved doesn't open and save again: " + error.toStdString();

    if (const auto again = file.loadFileAsString(); again != saved)
    {
        auto before = juce::StringArray::fromLines (saved), after = juce::StringArray::fromLines (again);
        int line = 0;

        while (line < before.size() && line < after.size() && before[line] == after[line])
            ++line;

        return ("saved, opened again and saved, it changed at line " + juce::String (line + 1) + ": \"" + before[line].trim() + "\" to \""
                + after[line].trim() + "\"")
            .toStdString();
    }

    return {};
}

// Every file in a folder and below is one whose name says it is audio.
std::string findNonAudio (const juce::File& folder)
{
    for (const auto& file : folder.findChildFiles (juce::File::findFiles, true))
        if (phazite::getFileKind (file) != phazite::FileKind::audio)
            return "a file that isn't audio copied in: " + file.getFileName().toStdString();

    return {};
}

// The seeds of the presets' cases: a preset of each kind of device Phazite has (the first that ships for each), the golden
// presets of each kind, one with numbers past every type's range, and a track's made here.
std::vector<juce::MemoryBlock> getPresetSeeds (TestSong& s, const juce::File& folder)
{
    std::vector<juce::MemoryBlock> seeds;

    // In the order of their names: a folder lists its files in an order of its own, which on Linux is another on each machine.
    auto devices = getFactoryPresetsFolder().findChildFiles (juce::File::findDirectories, false);
    devices.sort();

    for (const auto& device : devices)
    {
        auto presets = device.findChildFiles (juce::File::findFiles, true, juce::String ("*") + phazite::presetExtension);
        presets.sort();

        if (! presets.isEmpty())
            seeds.push_back (readBytes (presets[0]));
    }

    // A preset of each kind as Save Preset writes it (tests/golden/presets: a sampler with its sound, a plug-in that isn't
    // installed, a container of effects and an instrument container, and two tracks'), in the order of their names.
    auto golden = getGoldenFolder().getChildFile ("presets").findChildFiles (juce::File::findFiles, false,
                                                                             juce::String ("*") + phazite::presetExtension);
    golden.sort();
    REQUIRE (golden.size() == 6);

    for (const auto& preset : golden)
        seeds.push_back (readBytes (preset));

    // And one with numbers past every type's range where it holds whole numbers.
    const auto huge = getHugeNumbersPreset();
    seeds.push_back (juce::MemoryBlock (huge.toRawUTF8(), huge.getNumBytesAsUTF8()));

    auto& song = *phazite::findSong (s.context);
    const auto track = s.addTrack ("Lead");
    s.setInstrument (track, phazite::devices::Synth::typeID);
    s.setVolume (track, -6.0f);
    const auto made = folder.getChildFile ("Track.phazitepreset");
    REQUIRE (phazite::writePreset (phazite::makeTrackPreset (song, track), made));
    seeds.push_back (readBytes (made));
    return seeds;
}
} // namespace

TEST_CASE ("Fuzz: project files open as a song that holds together, or not at all")
{
    TemporaryFolder temporary;
    const auto folder = temporary.folder.getChildFile ("Fuzzed");
    REQUIRE (folder.createDirectory());
    const auto file = folder.getChildFile ("Fuzzed.phazite");
    const auto golden = getGoldenFolder();
    // And the empty project with its track's ID just below the largest an ID can be (what only another program writes).
    auto nearTheLast = juce::parseXML (golden.getChildFile ("projects/empty.xml"));
    REQUIRE (nearTheLast != nullptr);
    auto* track = nearTheLast->getChildByName ("TRACKS")->getChildByName ("TRACK");
    REQUIRE (track != nullptr);
    track->setAttribute ("id", juce::String ((juce::int64) (phazite::schema::maxID - 1)));
    const auto nearTheLastText = nearTheLast->toString();

    // And the representative project with its sound files and plug-ins named from the user's home folder, as Phazite
    // writes a file there it couldn't copy in ("~/..."; model/base/WholeFile.h: writeSongPath()), one of them out of it,
    // and some that name a root, a share or a drive instead (isBrokenHomePath()).
    auto fromHome = juce::parseXML (golden.getChildFile ("projects/representative.xml"));
    REQUIRE (fromHome != nullptr);
    const juce::StringArray homePaths { "~/Music/Kick.wav", "~/../Elsewhere/Hat.wav", "~///server/share/Snare.wav",
                                        "~/\\\\server\\share\\Tom.wav", "~//server/share/Ride.wav", "~/C:/Windows/Clap.wav",
                                        // Climbs past the home folder or a root, which juce::File would make a share's path or
                                        // a relative one of (JUCE workaround W66), every count of them in one file.
                                        "~/a/../../..///server/share/Up2.wav", "~/a/../../../..///server/share/Up3.wav",
                                        "~/a/../../../../..///server/share/Up4.wav", "~/a/../../../../../../../../../x.wav",
                                        "~/a/../../../../D:/x.wav", "C:/..///server/share/Root.wav", "/..///server/share/Root.wav",
                                        "Audio/../../..//server/share/Out.wav", "~/1:/x.wav", "~/" };
    auto named = 0;
    const std::function<void (juce::XmlElement&)> nameFromHome = [&named, &nameFromHome, &homePaths] (juce::XmlElement& element)
    {
        if (element.hasTagName ("CLIP") && element.hasAttribute ("file"))
            element.setAttribute ("file", homePaths[named++ % homePaths.size()]);

        if (element.hasTagName ("SOUNDS"))
            for (int i = 0; i < element.getNumAttributes(); ++i)
                if (element.getAttributeName (i).endsWith ("File"))
                    element.setAttribute (element.getAttributeName (i), homePaths[named++ % homePaths.size()]);

        if (element.hasTagName ("DEVICE") && element.hasAttribute ("identifier"))
            element.setAttribute ("identifier", homePaths[named++ % homePaths.size()]);

        for (auto* child : element.getChildIterator())
            nameFromHome (*child);
    };
    nameFromHome (*fromHome);
    REQUIRE (named > 0);
    const auto fromHomeText = fromHome->toString();

    // And the representative project with each channel's sound into the next one's, the last into the first: loops of
    // sound, and outputs naming what has no sound (TRACK's output, Schema.h: trackOutput).
    auto round = juce::parseXML (golden.getChildFile ("projects/representative.xml"));
    REQUIRE (round != nullptr);
    std::vector<juce::XmlElement*> channels;
    const std::function<void (juce::XmlElement&)> findChannels = [&channels, &findChannels] (juce::XmlElement& element)
    {
        for (auto* child : element.getChildIterator())
        {
            if (child->hasTagName ("TRACK"))
                channels.push_back (child);

            findChannels (*child);
        }
    };
    findChannels (*round);
    REQUIRE (channels.size() > 2);

    for (size_t i = 0; i < channels.size(); ++i)
        channels[i]->setAttribute ("output", channels[(i + 1) % channels.size()]->getStringAttribute ("id"));

    const auto roundText = round->toString();

    // And with each channel sending to the next two, every third one without an output: loops of sends through every kind of
    // channel, sends to and on what has no sound, and a channel's second send to another where the two meet.
    auto sending = juce::parseXML (golden.getChildFile ("projects/representative.xml"));
    REQUIRE (sending != nullptr);
    channels.clear();
    findChannels (*sending);

    for (size_t i = 0; i < channels.size(); ++i)
    {
        for (const auto step : { (size_t) 1, (size_t) 2, channels.size() + 1 })
        {
            auto* send = channels[i]->createNewChildElement ("SEND");
            send->setAttribute ("id", (int) (800000 + 10 * i + step % 10));
            send->setAttribute ("to", channels[(i + step) % channels.size()]->getStringAttribute ("id"));
        }

        if (i % 3 == 0)
            channels[i]->setAttribute ("output", "0");
    }

    const auto sendingText = sending->toString();

    std::vector seeds { readBytes (golden.getChildFile ("projects/representative.xml")),
                        readBytes (golden.getChildFile ("projects/empty.xml")),
                        readBytes (golden.getChildFile ("commands/script.xml")),
                        juce::MemoryBlock (nearTheLastText.toRawUTF8(), nearTheLastText.getNumBytesAsUTF8()),
                        juce::MemoryBlock (fromHomeText.toRawUTF8(), fromHomeText.getNumBytesAsUTF8()),
                        juce::MemoryBlock (roundText.toRawUTF8(), roundText.getNumBytesAsUTF8()),
                        juce::MemoryBlock (sendingText.toRawUTF8(), sendingText.getNumBytesAsUTF8()) };

    // And the representative project with its sampler's instrument named in a sound pack's form (SamplerInstrumentModel.h:
    // isPackInstrumentPath()), and in forms its judge refuses.
    for (const juce::String& name :
         { juce::String (phazite::test::pianoInstrumentPath), juce::String ("pack:Phazite Grand Piano/Keys/Soft Piano.sfz"),
           juce::String ("pack:Phazite Grand Piano/../Grand Piano.sfz"), juce::String ("PACK:Phazite Grand Piano/Grand Piano.sfz"),
           juce::String ("pack:C:/Grand Piano.sfz") })
    {
        auto packed = juce::parseXML (golden.getChildFile ("projects/representative.xml"));
        REQUIRE (packed != nullptr);
        auto renamed = 0;
        const std::function<void (juce::XmlElement&)> rename = [&] (juce::XmlElement& element)
        {
            if (element.hasTagName ("SOUNDS") && element.hasAttribute ("instrument"))
            {
                element.setAttribute ("instrument", name);
                ++renamed;
            }

            for (auto* child : element.getChildIterator())
                rename (*child);
        };
        rename (*packed);
        REQUIRE (renamed > 0);
        const auto text = packed->toString();
        seeds.emplace_back (text.toRawUTF8(), text.getNumBytesAsUTF8());
    }

    fuzz::run ("project files", seeds, fuzz::Shape::xml, 300, [&] (const juce::MemoryBlock& input) { return openProject (file, input); });
}

namespace
{
// What Phazite's reader of XML made of a text (model/base/internal/XmlReader.h), its text between tags skipped and kept
// (xml::Text::kept, as a DAWproject's metadata is read): the same refusal with a reason either way, or a Document every
// element and value of which reads (each value's text unescaped, UTF-8), within the reader's bounds, and, kept, each
// element's text UTF-8 too.
std::string checkXmlReadAs (const juce::MemoryBlock& input, phazite::xml::Text mode)
{
    const auto read = phazite::xml::read (std::make_shared<const juce::MemoryBlock> (input), phazite::schema::getNameTable(), {}, mode);

    if (read.problem != phazite::xml::Problem::none)
        return read.document.isEmpty() && read.describe().isNotEmpty() ? std::string() : "refused, a Document kept or no reason given";

    if (read.document.isEmpty())
        return "read, and no element";

    std::string problem;
    const std::function<void (const phazite::NodeView&, int)> visit = [&] (const phazite::NodeView& element, int depth)
    {
        if (depth > 256)
            problem = "an element deeper than the reader's bound";

        for (int i = 0; i < element.getNumProperties() && problem.empty(); ++i)
        {
            const auto text = element.getProperty (i).text();

            if (! juce::CharPointer_UTF8::isValidString (text.toRawUTF8(), (int) text.getNumBytesAsUTF8()))
                problem = "a value that isn't UTF-8";
        }

        for (const auto child : element)
            if (problem.empty())
                visit (child, depth + 1);
    };

    visit (phazite::NodeView::root (read.document), 1);

    for (std::uint32_t i = 0; i < read.document.getNumNodes() && problem.empty() && mode == phazite::xml::Text::kept; ++i)
    {
        const auto text = read.document.getText (i);

        if (! juce::CharPointer_UTF8::isValidString (text.toRawUTF8(), (int) text.getNumBytesAsUTF8()))
            problem = "an element's text that isn't UTF-8";
    }

    return problem;
}

std::string checkXmlRead (const juce::MemoryBlock& input)
{
    const auto bytes = std::make_shared<const juce::MemoryBlock> (input);
    const auto skipped = phazite::xml::read (bytes, phazite::schema::getNameTable());
    const auto kept = phazite::xml::read (bytes, phazite::schema::getNameTable(), {}, phazite::xml::Text::kept);

    if (skipped.problem != kept.problem || skipped.document.getNumNodes() != kept.document.getNumNodes())
        return "the text between tags kept and skipped read otherwise";

    for (const auto mode : { phazite::xml::Text::skipped, phazite::xml::Text::kept })
        if (auto problem = checkXmlReadAs (input, mode); ! problem.empty())
            return problem;

    return {};
}

std::string repeat (const std::string& text, int times)
{
    std::string repeated;

    for (int i = 0; i < times; ++i)
        repeated += text;

    return repeated;
}
} // namespace

TEST_CASE ("Fuzz: Phazite's reader of XML reads within its bytes or refuses")
{
    // The golden projects and a version's pieces, damaged as a song's text is; and texts made here of what a reader trips on.
    const auto golden = getGoldenFolder();
    const auto representative = readBytes (golden.getChildFile ("projects/representative.xml"));
    std::vector<juce::MemoryBlock> seeds { representative, readBytes (golden.getChildFile ("projects/empty.xml")) };
    {
        TemporaryFolder temporary;
        const auto file = temporary.folder.getChildFile ("Pieces.phazite");
        REQUIRE (golden.getChildFile ("projects/representative.xml").copyFileTo (file));
        juce::String error;
        const auto project = phazite::Project::open (file, false, error);
        REQUIRE (project != nullptr);

        for (const auto& [name, bytes] : phazite::splitSong (phazite::test::copyWholeSong (project->getSong())).pieces)
            if (seeds.size() < 12)
                seeds.push_back (bytes);
    }

    // And a DAWproject's metadata, text between its tags, as kept text is read.
    seeds.push_back (fuzz::toBlock ("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<MetaData>\n  <Title>Song &amp; more</Title>\n"
                                    "  <Comment>Exported &#x41; <![CDATA[<raw>]]> (0123456789abcdef)<!-- note --> end</Comment>\n"
                                    "</MetaData>\n"));

    const auto check = [] (const std::string& text, const char* what)
    {
        CAPTURE (what);
        const auto problem = checkXmlRead (juce::MemoryBlock (text.data(), text.size()));
        INFO (problem);
        CHECK (problem.empty());
    };

    const std::string whole (static_cast<const char*> (representative.getData()), representative.getSize());

    for (size_t cut = 0; cut < whole.size(); cut += 97)
        check (whole.substr (0, cut), "cut short");

    for (const auto depth : { 255, 256, 257, 100000 })
        check (repeat ("<A>", depth) + repeat ("</A>", depth), "nested");

    std::string manyAttributes = "<PHAZITE ";

    for (int i = 0; i < 70000; ++i)
        manyAttributes += "a" + std::to_string (i) + "=\"1\" ";

    check (manyAttributes + "/>", "70,000 attributes");
    check ("<PHAZITE notes=\"" + std::string ((size_t) 64 * 1024 * 1024, 'x') + "\"/>", "a value of 64 MB");

    for (const auto* entity : { "&amp;", "&AMP;", "&#0;", "&#xD800;", "&#x110000;", "&#99999999999999;", "&#;", "&" })
        check (std::string ("<PHAZITE notes=\"a") + entity + "b\"/>", entity);

    check ("<!DOCTYPE lolz [<!ENTITY lol \"lol\"><!ENTITY lol2 \"&lol;&lol;&lol;&lol;\"><!ENTITY lol3 \"&lol2;&lol2;&lol2;\">]>"
           "<PHAZITE notes=\"&lol3;\"/>",
           "a billion laughs");
    check ("<!DOCTYPE x [<!ENTITY a \"b\">]><PHAZITE/>", "a document type");

    check (std::string ("\xff\xfe<\0P\0/\0>\0", 10), "UTF-16 little-endian");
    check (std::string ("\xfe\xff\0<\0P\0/\0>", 10), "UTF-16 big-endian");
    check (std::string ("<\0P\0/\0>\0", 8), "UTF-16 without its mark");
    check (std::string ("\xff\xfe<\0P\0 \0n\0=\0\"\0\x00\xd8\"\0/\0>\0", 22), "UTF-16 with a lone surrogate");
    check ("<PHAZITE notes=\"\xc0\xaf\"/>", "an overlong sequence");
    check ("<PHAZITE notes=\"\x80\x80\"/>", "continuation bytes alone");
    check ("<PHAZITE notes=\"\xf0\x9f\x98", "a sequence cut at the end");
    check ("<PHAZITE notes=\"\xed\xa0\x80\"/>", "a surrogate in UTF-8");
    check (std::string ("<PHAZITE notes=\"a\0b\"/>", 22), "a NUL in a value");
    check (std::string ("<PHA\0ZITE/>", 11), "a NUL in a name");
    check (std::string ("<PHAZITE/>\0\0\0", 13), "NUL bytes after the root");
    check ("<PHAZITE notes=\"a\r\nb\tc\"/>", "line ends and tabs in a value");
    check ("<PHAZITE notes=\"a<b\"/>", "'<' in a value");
    check ("<PHAZITE notes=\"a\" notes=\"b\"/>", "an attribute twice");
    check ("<PHAZITE><!-- never ends", "a comment that never ends");
    check ("<PHAZITE>]]><![CDATA[ x ]]>text</PHAZITE>", "CDATA and text");
    check ("<PHAZITE/><PHAZITE/>", "a root followed by another");

    fuzz::run ("Phazite's reader of XML", seeds, fuzz::Shape::xml, 300, checkXmlRead);
}

TEST_CASE ("Fuzz: a message from an assistant is read as JSON within its limits or refused, and its arguments checked")
{
    // The messages an assistant's client sends first (MCP's initialize) and to run a command (a tools/call of note.write),
    // with text that escapes, nests and holds characters of every width.
    const std::vector seeds {
        fuzz::toBlock (R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18",)"
                       R"("capabilities":{"roots":{"listChanged":true},"sampling":{}},"clientInfo":{"name":"client","version":"1.0.0"}}})"),
        fuzz::toBlock (juce::String::fromUTF8 (
            "{\"jsonrpc\": \"2.0\", \"id\": \"call-7\", \"method\": \"tools/call\",\n \"params\": {\"name\": \"note.write\", "
            "\"arguments\": {\"track\": 1004, \"start\": 8.5, \"replace\": false,\n  \"notes\": [{\"pitch\": 60, \"start\": 0, "
            "\"length\": 1.5e0, \"velocity\": 100}, {\"pitch\": 64, \"start\": 0.25, \"length\": 0.75}],\n  \"name\": "
            "\"Lead \\\"hook\\\" \\u00e9\\ud83c\\udfb5 \xe4\xb8\xad\"}}}")),
    };

    phazite::test::TestSong song;
    const auto* noteWrite = song.commands.find ("note.write");
    REQUIRE (noteWrite != nullptr);

    for (const auto& seed : seeds)
        REQUIRE (phazite::readJson ({ static_cast<const char*> (seed.getData()), seed.getSize() }).value.has_value());

    fuzz::run ("messages from an assistant", seeds, fuzz::Shape::json, 300,
               [&] (const juce::MemoryBlock& input) -> std::string
               {
                   const auto read = phazite::readJson ({ static_cast<const char*> (input.getData()), input.getSize() });

                   if (read.value.has_value() == read.error.isNotEmpty())
                       return "a read that both gave a value and refused, or neither";

                   if (! read.value.has_value())
                       return {};

                   // What is read writes as JSON that reads back the same.
                   const auto written = phazite::writeJson (*read.value);
                   const auto again = phazite::readJson (written);

                   if (! again.value.has_value() || phazite::writeJson (*again.value) != written)
                       return "a value that doesn't read back as it was written: " + written;

                   // The call's arguments, whatever they hold, are checked, and refused with why, or found right.
                   if (const auto* params = read.value->find ("params"))
                       if (const auto* arguments = params->find ("arguments"))
                           if (const auto checked = phazite::CommandRegistry::checkArguments (*noteWrite, *arguments);
                               checked.ok == checked.error.isNotEmpty())
                               return "arguments neither refused with why nor found right";

                   return {};
               });
}

// What is wrong with a recipe read, or nothing: none is right too.
static std::string checkRecipe (const std::optional<phazite::devices::drums::DrumRecipe>& recipe)
{
    namespace drums = phazite::devices::drums;

    if (! recipe.has_value())
        return {};

    for (const auto trait : drums::allTraits)
        if (recipe->get (trait) < 0 || recipe->get (trait) > drums::traitMost)
            return "a trait past its range";

    if (recipe->seed < 1 || recipe->seed > drums::DrumRecipe::mostSeed)
        return "a seed past its range";

    if (phazite::readRecipe (phazite::writeRecipe (*recipe)) != recipe)
        return "a recipe that doesn't read back as it was written";

    return {};
}

TEST_CASE ("Fuzz: a generated sound's recipe, as JSON from a file's comment or an assistant, is read within its ranges, or refused")
{
    namespace drums = phazite::devices::drums;
    std::vector<juce::MemoryBlock> seeds;

    for (const auto kind : { drums::DrumKind::kick, drums::DrumKind::openHat, drums::DrumKind::percussion })
    {
        drums::DrumRecipe recipe;
        recipe.kind = kind;
        recipe.seed = drums::DrumRecipe::mostSeed;
        seeds.push_back (fuzz::toBlock (phazite::toString (phazite::writeJson (phazite::writeRecipe (recipe)))));
    }

    fuzz::run ("generated sounds' recipes", seeds, fuzz::Shape::json, 300,
               [] (const juce::MemoryBlock& input) -> std::string
               {
                   const auto read = phazite::readJson ({ static_cast<const char*> (input.getData()), input.getSize() });
                   return checkRecipe (read.value.has_value() ? phazite::readRecipe (*read.value) : std::nullopt);
               });
}

TEST_CASE ("Fuzz: a generated sound's file gives its recipe within its ranges, or none")
{
    const phazite::test::TemporaryFolder folder;
    const auto file = folder.folder.getChildFile ("Kick.wav");
    phazite::devices::drums::DrumRecipe recipe;
    REQUIRE (phazite::writeSoundFile (recipe, file).wasOk());
    REQUIRE ((phazite::readSoundFileRecipe (file) == recipe));

    // Its head, which holds the recipe, and a few of its samples: the rest would take most of the damage.
    auto seed = readBytes (file);
    const auto* bytes = static_cast<const char*> (seed.getData());
    const std::string_view data ("data");
    const auto* samples = std::search (bytes, bytes + seed.getSize(), data.begin(), data.end());
    REQUIRE (samples != bytes + seed.getSize());
    seed.setSize (std::min (seed.getSize(), (std::size_t) (samples - bytes) + 72));

    fuzz::run ("generated sounds' files", { seed }, fuzz::Shape::bytes, 300,
               [&file] (const juce::MemoryBlock& input) -> std::string
               {
                   if (! file.replaceWithData (input.getData(), input.getSize()))
                       return "a file that can't be written";

                   return checkRecipe (phazite::readSoundFileRecipe (file));
               });
}

TEST_CASE ("The fuzzer takes a text that isn't UTF-8 by the bytes it holds, not past them")
{
    // What the nightly's fuzzer found in itself under AddressSanitizer (2026-12-04): a text made of a damaged file's bytes
    // holds them as they are, and JUCE counts three bytes for each of them, or start of a character cut short, that is no
    // character (getNumBytesAsUTF8()), so the harness, which took that count, read past the text's end.
    const std::string_view broken ("<a b=\"&#x41;\xff\xe2\x82\"/>"); // a byte that is none, and the first two of three
    const juce::String text (juce::CharPointer_UTF8 (broken.data()), juce::CharPointer_UTF8 (broken.data() + broken.size()));
    REQUIRE (text.getNumBytesAsUTF8() > broken.size()); // JUCE's count, which is why

    const auto block = fuzz::toBlock (text);
    REQUIRE (block.getSize() == broken.size());
    CHECK (std::memcmp (block.getData(), broken.data(), broken.size()) == 0);
    phazite::devices::parseOutsideXml (text); // read within its bytes, which a sanitizer sees
}

TEST_CASE ("The fuzzer's rounds are as good as chance: each of a case's inputs is damaged in about its share of them")
{
    for (const std::string name : { "the sharing server's answer", "another", "one more" })
    {
        std::array<int, 3> picked {};
        const auto totals = fuzz::runRounds (name, 300,
                                             [&picked] (fuzz::Mutator& mutator, juce::MemoryBlock&) -> std::string
                                             {
                                                 ++picked[(size_t) mutator.random.nextInt ((int) picked.size())];
                                                 return {};
                                             });

        if (totals.rounds == 1)
            return; // PHAZITE_FUZZ_ROUND: one round alone

        CAPTURE (name);

        for (const auto times : picked)
            CHECK (times > totals.rounds / 5);
    }
}

TEST_CASE ("A number in a project file whose text ends in half a character is read by the bytes it holds, not past them")
{
    // What the fuzzer found under AddressSanitizer (CI, 2026-11-18): the loader took a number's text as the count of bytes its
    // characters need as UTF-8 (getNumBytesAsUTF8()), which for bytes that aren't UTF-8, the first byte of a longer
    // character at the end, is more than the text holds, and read past its end. Every number of the empty project in
    // turn: read as no number and given its default or refused, the song holding together. Only a sanitizer sees the
    // read itself.
    TemporaryFolder temporary;
    const auto file = temporary.folder.getChildFile ("Half.phazite");
    const auto whole = readBytes (getGoldenFolder().getChildFile ("projects/empty.xml")).toString().toStdString();
    int tried = 0;

    for (const std::string name : { "nextID", "bpm", "numerator", "denominator", "fader", "beat" })
        for (const std::string half : { "�", "�", "�", "�" })
        {
            const auto at = whole.find (" " + name + "=\"");
            REQUIRE (at != std::string::npos);
            const auto end = whole.find ('"', at + name.size() + 3);
            REQUIRE (end != std::string::npos);
            auto text = whole;
            text.insert (end, half);
            CAPTURE (name);
            CHECK (openProject (file, juce::MemoryBlock (text.data(), text.size())).empty());
            ++tried;
        }

    CHECK (tried == 24);
}

TEST_CASE ("Fuzz: a version's pieces join into a song that holds together, or not at all")
{
    // The representative project's song in pieces, one of them damaged each round.
    TemporaryFolder temporary;
    const auto file = temporary.folder.getChildFile ("Fuzzed.phazite");
    REQUIRE (getGoldenFolder().getChildFile ("projects/representative.xml").copyFileTo (file));
    juce::String error;
    const auto project = phazite::Project::open (file, false, error);
    REQUIRE (project != nullptr);
    const auto pieces = phazite::splitSong (phazite::test::copyWholeSong (project->getSong()));
    std::vector<juce::String> names;

    for (const auto& [name, bytes] : pieces.pieces)
        names.push_back (name);

    fuzz::runRounds ("version pieces", 200,
                     [&] (fuzz::Mutator& mutator, juce::MemoryBlock& fed) -> std::string
                     {
                         const auto& damagedName = names[(size_t) mutator.random.nextInt ((int) names.size())];
                         fed = mutator.mutate (pieces.pieces.at (damagedName), fuzz::Shape::xml);
                         const auto joined = phazite::test::toTree (
                             phazite::joinSong (pieces.song,
                                                [&] (const juce::String& name) -> std::optional<juce::MemoryBlock>
                                                {
                                                    if (name == damagedName)
                                                        return fed;

                                                    if (const auto found = pieces.pieces.find (name); found != pieces.pieces.end())
                                                        return found->second;

                                                    return std::nullopt;
                                                }));

                         if (! joined.isValid())
                             return {};

                         const auto song = phazite::makeSong (joined, file);
                         return song != nullptr ? fuzz::joinProblems (findSongProblems (*song)) : std::string();
                     });
}

TEST_CASE (
    "Fuzz: a song another computer wrote into the versions goes into the song holding together, as its branch is switched to, merged, restored or brought back from Local History")
{
    // The representative project's song, damaged each round as anyone could write it, kept as another computer's version on a
    // branch of its own and as a snapshot of this computer's Local History, with each piece's name what it holds (so that
    // the store reads it); the project opened again, the song made it in each way the versions make it, and checked.
    TestSong s;
    juce::String error;
    const auto golden = getGoldenFolder().getChildFile ("projects/representative.xml");
    const auto copy = s.getProject().getFolder().getChildFile ("Representative.phazite");
    REQUIRE (golden.copyFileTo (copy));
    const auto representative = phazite::Project::open (copy, false, error);
    REQUIRE (representative != nullptr);
    const auto seed = phazite::writeElement (phazite::test::copyWholeSong (representative->getSong()));
    const auto versions = s.getProject().getFolder().getChildFile ("Versions");
    auto round = 0;

    fuzz::runRounds (
        "versions from elsewhere", 20,
        [&] (fuzz::Mutator& mutator, juce::MemoryBlock& fed) -> std::string
        {
            fed = mutator.mutate (seed, fuzz::Shape::xml);
            const auto hostile = phazite::readElement (fed);

            if (! hostile.hasType (schema::PHAZITE))
                return {};

            REQUIRE (waitForVersionHistory (s.context));
            const auto head = phazite::getLastVersion (s.context)->id;
            const auto main = phazite::getCurrentBranch (s.context)->id;
            const auto time = juce::Time::currentTimeMillis() + ++round;
            juce::String id;

            {
                phazite::VersionStore other (versions, "fuzz-computer");
                phazite::VersionRecord record;
                record.parents = { head };
                record.branch = "fuzz-" + juce::String (round);
                record.saved = time;
                const auto pieces = phazite::splitSong (hostile);
                id = other.writeVersion (record, pieces);
                REQUIRE (id.isNotEmpty());
                phazite::BranchRecord branch;
                branch.id = record.branch;
                branch.name = record.branch;
                branch.head = id;
                branch.computer = "fuzz-computer";
                branch.changed = time;
                REQUIRE (other.writeBranch (branch));
                other.getPieces().closeFiles();

                phazite::VersionStore mine (versions, phazite::getThisComputer());
                auto snapshots = mine.readSnapshots();
                snapshots.push_back ({ time, main, pieces.song, "auto" });
                REQUIRE (mine.writeSnapshots (snapshots));
            }

            s.reopen (false);
            REQUIRE (waitForVersionHistory (s.context));
            std::vector<std::string> problems;
            const auto check = [&] (const char* how)
            {
                for (const auto& problem : findSongProblems (*phazite::findSong (s.context)))
                    problems.push_back (std::string (how) + ": " + problem);
            };

            if (finished (s.context, [&] { return phazite::switchBranch (s.context, "fuzz-" + juce::String (round), s.save); }))
            {
                check ("switched to");
                REQUIRE (finished (s.context, [&] { return phazite::switchBranch (s.context, main, s.save); }));
            }

            if (finished (s.context, [&] { return phazite::startMerge (s.context, id); }))
            {
                phazite::finishMerge (s.context);
                check ("merged");
                phazite::cancelMerge (s.context);
                check ("merge cancelled");
            }

            if (finished (s.context, [&] { return phazite::bringBackVersion (s.context, id); }))
            {
                check ("restored");
                phazite::undo (*phazite::findSong (s.context));
            }

            if (finished (s.context, [&] { return phazite::restoreSnapshot (s.context, time); }))
            {
                check ("Local History restored");
                phazite::undo (*phazite::findSong (s.context));
            }

            return fuzz::joinProblems (problems);
        });
}

TEST_CASE ("Fuzz: a pack of a version's pieces is read whole or not at all")
{
    TemporaryFolder temporary;
    const auto pieces = temporary.folder.getChildFile ("Versions").getChildFile ("pieces");
    REQUIRE (pieces.createDirectory());
    const auto file = temporary.folder.getChildFile ("Fuzzed.phazite");
    const std::vector seeds { readBytes (getGoldenFolder().getChildFile ("format/song.pack")) };

    fuzz::run ("version packs", seeds, fuzz::Shape::bytes, 150,
               [&] (const juce::MemoryBlock& input) -> std::string
               {
                   // Named as a store finds a pack, by the SHA-256 of its index, where the end of it says the index is, and
                   // its writer.
                   juce::String name ("0000000000000000000000000000000000000000000000000000000000000000");

                   if (input.getSize() > 32)
                   {
                       const auto* end = static_cast<const char*> (input.getData()) + input.getSize() - 32;
                       const auto count = (juce::uint64) juce::ByteOrder::littleEndianInt (end);
                       const auto start = (juce::uint64) juce::ByteOrder::littleEndianInt64 (end + 4);

                       if (start <= input.getSize() && count <= (input.getSize() - start) / 56)
                       {
                           juce::MemoryBlock named (static_cast<const char*> (input.getData()) + start, (size_t) (count * 56));
                           named.append (end + 12, 16);
                           name = juce::SHA256 (named.getData(), named.getSize()).toHexString();
                       }
                   }

                   for (const auto& old : pieces.findChildFiles (juce::File::findFiles, false))
                       old.deleteFile();

                   pieces.getChildFile (name + ".pack").replaceWithData (input.getData(), input.getSize());
                   const phazite::PieceStore store (pieces);

                   for (const auto& piece : store.getNames())
                   {
                       const auto joined = phazite::test::toTree (
                           phazite::joinSong (piece, [&store] (const juce::String& wanted) { return store.read (wanted); }));

                       if (joined.hasType (phazite::schema::PHAZITE))
                           if (const auto song = phazite::makeSong (joined, file))
                               if (const auto problems = findSongProblems (*song); ! problems.empty())
                                   return fuzz::joinProblems (problems);
                   }

                   store.closeFiles();
                   return {};
               });
}

TEST_CASE ("Fuzz: a project's versions' records, branches, logs, messages and local history are read or left out")
{
    TemporaryFolder temporary;
    const auto versions = temporary.folder.getChildFile ("Versions");
    const auto songFile = temporary.folder.getChildFile ("Fuzzed.phazite");
    const phazite::test::VersionsTime clock (1793800000003); // Local History's snapshot is minutes old, not thinned away
    juce::String branchID, versionID;

    {
        phazite::VersionStore store (versions, "fuzz-computer");
        auto song = phazite::createSong();
        phazite::VersionRecord record;
        record.name = "First";
        record.note = "A note";
        record.saved = 1793800000000;
        record.files.push_back ({ "Audio/Kick.wav", 1234, juce::String::repeatedString ("ab", 32) });
        const auto pieces = phazite::splitSong (phazite::test::copyWholeSong (*song));
        versionID = store.writeVersion (record, pieces);
        record.song = pieces.song; // which the snapshot names below
        REQUIRE (versionID.isNotEmpty());

        phazite::BranchRecord branch;
        branch.id = "branch-1";
        branch.name = "main";
        branch.colour = phazite::TrackColourKey::orange;
        branch.head = versionID;
        branch.changed = 1793800000000;
        REQUIRE (store.writeBranch (branch));
        REQUIRE (store.writeCurrentBranch (branch.id));
        REQUIRE (store.logBranchMove (branch.id, {}, versionID, "commit"));
        REQUIRE (store.writeMessage (versionID, { "First, again", "Edited", 1793800000001 }));
        REQUIRE (store.writeSnapshots ({ { 1793800000002, branch.id, record.song, "closed" } }));
        branchID = branch.id;
    }

    // Each file but the packs, damaged one at a time and put back after.
    juce::Array<juce::File> files;

    for (const auto& file : versions.findChildFiles (juce::File::findFiles, true))
        if (! file.hasFileExtension ("pack"))
            files.add (file);

    REQUIRE (files.size() >= 4);

    fuzz::runRounds ("version records", 150,
                     [&] (fuzz::Mutator& mutator, juce::MemoryBlock& fed) -> std::string
                     {
                         const auto file = files[mutator.random.nextInt (files.size())];
                         const auto original = readBytes (file);
                         fed = mutator.mutate (original, file.hasFileExtension ("xml") ? fuzz::Shape::xml : fuzz::Shape::bytes);
                         file.replaceWithData (fed.getData(), fed.getSize());
                         std::string problems;

                         {
                             const phazite::VersionStore store (versions, "fuzz-computer");
                             const auto branches = store.readBranches();
                             const auto current = store.readCurrentBranch();
                             const auto log = store.readBranchLog (branchID);
                             const auto messages = store.readMessages();
                             const auto snapshots = store.readSnapshots();
                             const auto version = store.readVersion (versionID);
                             juce::ignoreUnused (branches, current, log, messages);

                             // The songs they name read from their pieces, as Local History and a commit are: a whole
                             // song that holds together, or none.
                             juce::StringArray songs;

                             for (const auto& snapshot : snapshots)
                                 songs.add (snapshot.song);

                             for (const auto& branch : branches)
                                 songs.add (branch.working);

                             if (version.has_value())
                                 songs.add (version->song);

                             for (const auto& piece : songs)
                             {
                                 if (const auto read = phazite::test::toTree (store.readSong (piece));
                                     read.hasType (phazite::schema::PHAZITE))
                                 {
                                     if (const auto song = phazite::makeSong (read, songFile))
                                     {
                                         if (const auto found = findSongProblems (*song); ! found.empty())
                                             problems = fuzz::joinProblems (found);
                                     }
                                 }
                             }

                             store.getPieces().closeFiles();
                         }

                         file.replaceWithData (original.getData(), original.getSize());
                         return problems;
                     });
}

TEST_CASE ("Fuzz: a sweep of a folder whose records anyone may have damaged never takes what a sound record names")
{
    // A store with what each kind of record names (another computer's branch, logs, a song left on a branch, Local History,
    // the last sweep), a month old; each file but the packs and this computer's record of main damaged in turn, and the
    // store swept (model/versions/internal/StoreSweep.h). It may keep more, never less: main's version and another
    // computer's always read; where a file that names something no longer reads whole (VersionStore::areRecordsWhole()),
    // nothing is left out at all; else the song left on main and Local History's read unless their own file was the one
    // damaged. And it never loops or crashes.
    TemporaryFolder temporary;
    const auto pristine = temporary.folder.getChildFile ("Pristine"), versions = temporary.folder.getChildFile ("Versions");
    phazite::test::VersionsTime clock (1793800000000);
    const auto mainRecord = pristine.getChildFile ("branches").getChildFile ("main").getChildFile ("fuzz-computer.xml");
    juce::String kept, theirs, nothing, leftSong, snapshotSong;

    {
        phazite::VersionStore store (pristine, "fuzz-computer"), other (pristine, "other-computer");
        auto song = phazite::createSong();
        const auto track = phazite::ensureTracks (*song, 1)[0];
        const auto write = [&song, track] (phazite::VersionStore& into, float volume, juce::StringArray parents)
        {
            phazite::setChannelVolume (*song, track, volume);
            phazite::VersionRecord record;
            record.parents = std::move (parents);
            record.saved = 1793800000000;
            const auto id = into.writeVersion (record, phazite::splitSong (phazite::test::copyWholeSong (*song)));
            REQUIRE (id.isNotEmpty());
            return id;
        };

        const auto keep = [&song, track, &store] (float volume)
        {
            phazite::setChannelVolume (*song, track, volume);
            const auto pieces = phazite::splitSong (phazite::test::copyWholeSong (*song));
            REQUIRE (store.writeSong (pieces));
            return pieces.song;
        };

        kept = write (store, -1.0f, {});
        const auto undone = write (store, -2.0f, { kept });
        theirs = write (other, -3.0f, { kept });
        nothing = write (store, -4.0f, {}); // named by nothing
        leftSong = keep (-5.0f);
        snapshotSong = keep (-6.0f);

        phazite::BranchRecord main;
        main.id = "main";
        main.name = "main";
        main.head = kept;
        main.computer = "fuzz-computer";
        main.changed = 1793800000000;
        main.working = leftSong;
        REQUIRE (store.writeBranch (main));
        main.computer = "other-computer";
        main.head = theirs;
        main.working = {};
        REQUIRE (other.writeBranch (main));
        REQUIRE (store.logBranchMove ("main", undone, kept, "undo", "main"));
        REQUIRE (other.logBranchMove ("idea", theirs, {}, "delete", "idea", leftSong));
        REQUIRE (store.writeMessage (undone, { "Undone", {}, 1793800000000 }));
        store.getPieces().closeFiles();
        other.getPieces().closeFiles();
    }

    // A month on, swept a week before, Local History's snapshot of a minute ago.
    clock.addDays (31.0);

    {
        phazite::VersionStore store (pristine, "fuzz-computer");
        REQUIRE (store.writeSnapshots ({ { clock.get() - 60000, "main", snapshotSong, "auto" } }));
        REQUIRE (store.writeSwept ({ clock.get() - 7LL * 24 * 60 * 60 * 1000, {} }));
    }

    REQUIRE (mainRecord.existsAsFile());
    juce::StringArray files;

    for (const auto& file : pristine.findChildFiles (juce::File::findFiles, true))
        if (! file.hasFileExtension ("pack") && file != mainRecord)
            files.add (file.getRelativePathFrom (pristine));

    REQUIRE (files.size() >= 6);

    fuzz::runRounds (
        "version sweeps", 100,
        [&] (fuzz::Mutator& mutator, juce::MemoryBlock& fed) -> std::string
        {
            versions.deleteRecursively();
            REQUIRE (pristine.copyDirectoryTo (versions));
            const auto file = versions.getChildFile (files[mutator.random.nextInt (files.size())]);
            fed = mutator.mutate (readBytes (file), file.hasFileExtension ("xml") ? fuzz::Shape::xml : fuzz::Shape::bytes);
            file.replaceWithData (fed.getData(), fed.getSize());

            phazite::VersionStore store (versions, "fuzz-computer");
            const auto whole = store.areRecordsWhole();
            phazite::sweepStore (store, {}, 50, [] { return false; }, true);

            const auto readsVersion = [&store] (const juce::String& id)
            {
                const auto version = store.readVersion (id);
                return version.has_value() && phazite::test::toTree (store.readSong (version->song)).isValid();
            };

            std::vector<std::string> problems;

            if (! readsVersion (kept))
                problems.push_back ("main's last version can't be read after the sweep");

            if (! readsVersion (theirs))
                problems.push_back ("another computer's version can't be read after the sweep");

            if (! whole && ! readsVersion (nothing))
                problems.push_back ("a file that names something didn't read whole, yet the sweep left something out");

            if ((! whole || file.getFileName() != "working.xml") && ! phazite::test::toTree (store.readSong (leftSong)).isValid())
                problems.push_back ("the song left on main can't be read after the sweep");

            if ((! whole || file.getFileName() != "history") && ! phazite::test::toTree (store.readSong (snapshotSong)).isValid())
                problems.push_back ("Local History's song can't be read after the sweep");

            store.getPieces().closeFiles();
            return fuzz::joinProblems (problems);
        });
}
TEST_CASE ("Fuzz: a song's merge waiting, damaged, waits whole or not at all, and the song holds together through Cancel Merge")
{
    // A real merge waiting, its element (Schema.h: MERGING) as Phazite writes it, and one whose song before it names a
    // track's piece; each damaged, put into the song's file, and the project opened again, as one from anyone would be.
    TestSong s;
    const auto bass = s.addTrack ("Bass");
    const auto commit = [&s]
    {
        REQUIRE (waitForVersionHistory (s.context));
        std::optional<juce::Result> result;
        REQUIRE (phazite::saveVersion (s.context, [&result] (juce::Result r) { result = r; }));
        REQUIRE (dispatchMessagesUntil ([&result] { return result.has_value(); }, versionHistoryTimeout));
        REQUIRE (result->wasOk());
        REQUIRE (waitForVersionHistory (s.context));
        return phazite::getLastVersion (s.context)->id;
    };

    commit();
    const auto main = phazite::getCurrentBranch (s.context)->id;
    REQUIRE (phazite::test::finished (s.context, [&] { return phazite::newBranch (s.context, {}, s.save); }));
    s.setVolume (bass, -12.0f);
    s.addTrack ("Keys");
    const auto theirs = commit();
    REQUIRE (phazite::test::finished (s.context, [&] { return phazite::switchBranch (s.context, main, s.save); }));
    s.setVolume (bass, -6.0f);
    commit();
    REQUIRE (phazite::test::finished (s.context, [&] { return phazite::startMerge (s.context, theirs); }));
    phazite::finishMerge (s.context);
    REQUIRE (phazite::isMerging (s.context));

    const auto state = phazite::test::copyWholeSong (*phazite::findSong (s.context));
    const auto element = state.getChildWithName (schema::MERGING);
    REQUIRE (element.isValid());
    auto pointingAtATrack = element.createCopy();

    for (const auto& [name, piece] : phazite::splitSong (state).pieces)
        if (piece.toString().startsWith ("<" + schema::TRACK.toString()))
            pointingAtATrack.setProperty (schema::mergingBefore, name, nullptr);

    std::vector<juce::MemoryBlock> seeds;

    for (const auto& seed : { element, pointingAtATrack })
    {
        const auto text = seed.toXmlString();
        seeds.emplace_back (text.toRawUTF8(), text.getNumBytesAsUTF8());
    }

    fuzz::run ("merges waiting", seeds, fuzz::Shape::xml, 40,
               [&] (const juce::MemoryBlock& input) -> std::string
               {
                   auto song = state.createCopy();
                   song.removeChild (song.getChildWithName (schema::MERGING), nullptr);

                   // Its attributes, as a file's reader takes them: the element's type and names checked, never fromXml().
                   if (const auto xml = phazite::devices::parseOutsideXml (input.toString());
                       xml != nullptr && xml->getTagName() == schema::MERGING.toString())
                   {
                       juce::ValueTree merging (schema::MERGING);

                       for (const auto& attribute : xml->getAttributeIterator())
                           merging.setProperty (attribute.name, attribute.value, nullptr);

                       song.appendChild (merging, nullptr);
                   }

                   s.openSong (song);

                   if (! waitForVersionHistory (s.context))
                       return "the history didn't open";

                   auto& opened = *phazite::findSong (s.context);
                   juce::ignoreUnused (phazite::getClashes (s.context), phazite::getMergeProblem (s.context),
                                       phazite::describeNextCommit (withChangesIn (s.context)));

                   for (int clash = 0; clash < (int) phazite::getClashes (s.context).size(); ++clash)
                       phazite::chooseClash (s.context, clash, 2);

                   phazite::cancelMerge (s.context);

                   if (phazite::getTrackIDs (opened).empty())
                       return "Cancel Merge emptied the song";

                   return fuzz::joinProblems (findSongProblems (opened));
               });
}

TEST_CASE ("Fuzz: the merge waiting a version's piece holds is read as its record, or none")
{
    // A real merge waiting, and the song's own piece and its whole text that hold it as Phazite writes them, which the versions
    // read a song's merge waiting from without reading the song (SongPieces.h: readPieceMerging()); each damaged. What it
    // reads is a record it writes and reads again the same.
    TestSong s;
    const auto bass = s.addTrack ("Bass");
    const auto commit = [&s]
    {
        REQUIRE (waitForVersionHistory (s.context));
        std::optional<juce::Result> result;
        REQUIRE (phazite::saveVersion (s.context, [&result] (juce::Result r) { result = r; }));
        REQUIRE (dispatchMessagesUntil ([&result] { return result.has_value(); }, versionHistoryTimeout));
        REQUIRE (result->wasOk());
        REQUIRE (waitForVersionHistory (s.context));
        return phazite::getLastVersion (s.context)->id;
    };

    commit();
    const auto main = phazite::getCurrentBranch (s.context)->id;
    REQUIRE (phazite::test::finished (s.context, [&] { return phazite::newBranch (s.context, {}, s.save); }));
    s.setVolume (bass, -12.0f);
    const auto theirs = commit();
    REQUIRE (phazite::test::finished (s.context, [&] { return phazite::switchBranch (s.context, main, s.save); }));
    s.setVolume (bass, -6.0f);
    commit();
    REQUIRE (phazite::test::finished (s.context, [&] { return phazite::startMerge (s.context, theirs); }));
    phazite::finishMerge (s.context);
    REQUIRE (phazite::isMerging (s.context));

    const auto state = phazite::getSongState (*phazite::findSong (s.context));
    REQUIRE (state.songOwn.merging.has_value());
    const auto pieces = phazite::splitSong (state);
    juce::MemoryOutputStream whole;
    phazite::writeProjectText (whole, state);
    const std::vector<juce::MemoryBlock> seeds { pieces.pieces.at (pieces.song), whole.getMemoryBlock() };

    for (const auto& seed : seeds)
        REQUIRE (phazite::readPieceMerging (seed) == state.songOwn.merging);

    fuzz::run ("merges waiting in a piece", seeds, fuzz::Shape::xml, 40,
               [] (const juce::MemoryBlock& input) -> std::string
               {
                   const auto record = phazite::readPieceMerging (input);

                   if (! record.has_value())
                       return {};

                   juce::ValueTree song (schema::PHAZITE);
                   song.appendChild (phazite::writeMergingElement (*record), nullptr);
                   const auto text = song.toXmlString();

                   if (phazite::readPieceMerging (juce::MemoryBlock (text.toRawUTF8(), text.getNumBytesAsUTF8())) != record)
                       return "a record read isn't the same once written and read again";

                   return {};
               });
}

TEST_CASE ("Fuzz: presets of every kind load into a song that holds together, or not at all")
{
    TestSong s;
    TemporaryFolder temporary;
    const auto seeds = getPresetSeeds (s, temporary.folder);
    const auto target = s.addTrack ("Target");
    const auto file = temporary.folder.getChildFile ("Fuzzed.phazitepreset");
    auto& song = *phazite::findSong (s.context);
    const auto audio = s.getProject().getAudioFolder();

    fuzz::run ("presets", seeds, fuzz::Shape::json, 150,
               [&] (const juce::MemoryBlock& input) -> std::string
               {
                   file.replaceWithData (input.getData(), input.getSize());

                   if (! phazite::readPreset (file).isObject())
                       return {};

                   const auto loaded = phazite::loadPreset (s.context, file, target);
                   auto problems = findSongProblems (song);

                   if (const auto copied = findNonAudio (audio); ! copied.empty())
                       problems.push_back (copied);

                   if (loaded)
                       phazite::undo (song);

                   return fuzz::joinProblems (problems);
               });
}

TEST_CASE ("Fuzz: a device's preset loads into it within its parameters' ranges, or not at all")
{
    TestSong s;
    TemporaryFolder temporary;
    const auto track = s.addTrack ("Drums");
    const auto drums = s.setInstrument (track, "phaziteDrums");
    const auto synthTrack = s.addTrack ("Synth");
    const auto synth = s.setInstrument (synthTrack, phazite::devices::Synth::typeID);
    auto& song = *phazite::findSong (s.context);
    const auto audio = s.getProject().getAudioFolder();
    std::vector<juce::MemoryBlock> seeds;

    for (const auto* device : { "Drum Sampler", "Synth" })
    {
        auto presets = getFactoryPresetsFolder().getChildFile (device).findChildFiles (juce::File::findFiles, true, "*.phazitepreset");
        presets.sort();

        for (int i = 0; i < juce::jmin (3, presets.size()); ++i)
            seeds.push_back (readBytes (presets[i]));
    }

    const auto file = temporary.folder.getChildFile ("Fuzzed.phazitepreset");

    fuzz::run ("presets into devices", seeds, fuzz::Shape::json, 100,
               [&] (const juce::MemoryBlock& input) -> std::string
               {
                   file.replaceWithData (input.getData(), input.getSize());
                   auto problems = std::vector<std::string>();

                   for (const auto device : { drums, synth })
                   {
                       const auto loaded = phazite::loadPresetInto (s.context, device, file);

                       for (const auto& problem : findSongProblems (song))
                           problems.push_back (problem);

                       if (loaded)
                           phazite::undo (song);
                   }

                   if (const auto copied = findNonAudio (audio); ! copied.empty())
                       problems.push_back (copied);

                   return fuzz::joinProblems (problems);
               });
}

TEST_CASE ("Fuzz: a MIDI file is imported into a song that holds together, or not at all")
{
    // A track with a name in more than ASCII, notes, a pedal, a bend, pressures and a program, with the file's tempos and time
    // signatures in it, or on a track of their own before it; and one timed in frames.
    const auto write = [] (bool conductorTrack, bool inFrames)
    {
        juce::MidiMessageSequence notes, conductor;
        auto& times = conductorTrack ? conductor : notes;
        notes.addEvent (juce::MidiMessage::textMetaEvent (3, juce::String::fromUTF8 ("Cl\xc3\xa9 \xe2\x99\xaa")), 0.0);

        for (const auto& [beat, microseconds] : { std::pair { 0.0, 500000 }, std::pair { 4.0, 1000000 } })
            times.addEvent (juce::MidiMessage::tempoMetaEvent (microseconds), beat * 96.0);

        for (const auto& [beat, numerator, denominator] : { std::tuple { 0.0, 4, 4 }, std::tuple { 4.0, 7, 8 }, std::tuple { 7.5, 3, 4 } })
            times.addEvent (juce::MidiMessage::timeSignatureMetaEvent (numerator, denominator), beat * 96.0);

        for (int i = 0; i < 8; ++i)
        {
            notes.addEvent (juce::MidiMessage::noteOn (1 + i % 2, 60 + i, (juce::uint8) 100), i * 96.0);
            notes.addEvent (juce::MidiMessage::noteOff (1 + i % 2, 60 + i), i * 96.0 + 72.0);
        }

        notes.addEvent (juce::MidiMessage::controllerEvent (1, 64, 127), 48.0);
        notes.addEvent (juce::MidiMessage::pitchWheel (1, 12000), 96.0);
        notes.addEvent (juce::MidiMessage::channelPressureChange (1, 80), 144.0);
        notes.addEvent (juce::MidiMessage::aftertouchChange (1, 61, 70), 150.0);
        notes.addEvent (juce::MidiMessage::programChange (1, 12), 160.0);
        juce::MidiFile midi;

        if (inFrames)
            midi.setSmpteTimeFormat (25, 40);
        else
            midi.setTicksPerQuarterNote (96);

        if (conductorTrack)
            midi.addTrack (conductor);

        midi.addTrack (notes);
        juce::MemoryOutputStream out;
        REQUIRE (midi.writeTo (out));
        return out.getMemoryBlock();
    };

    TemporaryFolder temporary;
    const auto file = temporary.folder.getChildFile ("Fuzzed.mid");
    const auto import = [&file] (const juce::MemoryBlock& input)
    {
        // What JUCE's reader asserts against in a damaged file, in Debug builds, and goes on from: an event whose first byte
        // starts no short message, and the note off it makes for a note numbered past 127 that has none. JUCE workaround T8
        // (docs/juce-workarounds.md).
        const phazite::test::ExpectedAssertion ofReader ("juce_MidiMessage.cpp:119|juce_MidiMessage.cpp:638");
        file.replaceWithData (input.getData(), input.getSize());
        auto song = phazite::createSong();
        const auto clip = phazite::importFile (*song, phazite::getTrackIDs (*song).front(), file, at (4.0));
        return std::pair { clip.isValid(), fuzz::joinProblems (findSongProblems (*song)) };
    };
    const std::vector<juce::MemoryBlock> seeds { write (false, false), write (true, false), write (true, true) };

    for (const auto& seed : seeds)
        CHECK (import (seed) == std::pair { true, std::string() });

    fuzz::run ("MIDI files", seeds, fuzz::Shape::bytes, 200, [&import] (const juce::MemoryBlock& input) { return import (input).second; });
}

TEST_CASE ("Fuzz: a DAWproject is taken into a song that holds together, or refused")
{
    TemporaryFolder temporary;
    const auto archive = temporary.folder.getChildFile ("Seed.dawproject");
    const auto closeArchive = temporary.folder.getChildFile ("Close.dawproject");

    // A song with a MIDI clip and an audio clip, and two changes of its time signature, written as Phazite exports one.
    {
        TestSong s;
        const auto lead = s.addTrack ("Lead");
        s.setInstrument (lead, phazite::devices::Synth::typeID);
        const auto clip = s.addMidiClip (lead, 0.0, 4.0);
        s.addNote (clip, 60, 0.0, 1.0);
        const auto drums = s.addTrack ("Drums");
        s.addAudioClip (drums, writeSound (s.getSoundsFolder().getChildFile ("Loop.wav"), 0.25), 4.0);
        s.setVolume (drums, -3.0f);
        phazite::setTimeSignatureChanges (*phazite::findSong (s.context),
                                          { { at (0.0), { 4, 4 } }, { at (8.0), { 7, 8 } }, { at (11.5), { 3, 4 } } });
        auto content = phazite::describeDawProject (*phazite::findSong (s.context), "Seed", "A comment");
        content.bounces.clear();
        REQUIRE (phazite::writeDawProject (content, {}, archive).wasOk());

        // And the same with 50 time-signature points a thousandth of a beat apart, 7/8 and 5/4 in turn, as no program writes
        // them: what the import makes one of.
        auto closeContent = phazite::describeDawProject (*phazite::findSong (s.context), "Seed", "A comment");
        closeContent.bounces.clear();
        auto* points = closeContent.project->getChildByName ("Arrangement")->getChildByName ("TimeSignatureAutomation");
        REQUIRE (points != nullptr);
        points->deleteAllChildElementsWithTagName ("TimeSignaturePoint");

        for (auto i = 0; i < 50; ++i)
        {
            auto* point = points->createNewChildElement ("TimeSignaturePoint");
            point->setAttribute ("time", juce::String (2.0 + i * 0.001, 3));
            point->setAttribute ("numerator", i % 2 == 0 ? 7 : 5);
            point->setAttribute ("denominator", i % 2 == 0 ? 8 : 4);
        }

        REQUIRE (phazite::writeDawProject (closeContent, {}, closeArchive).wasOk());
    }

    const auto seedArchive = readBytes (archive);
    const auto closeSeedArchive = readBytes (closeArchive);
    juce::String seedText;
    std::vector<std::pair<juce::String, juce::MemoryBlock>> otherEntries;

    {
        juce::ZipFile zip (archive);

        for (int i = 0; i < zip.getNumEntries(); ++i)
        {
            const std::unique_ptr<juce::InputStream> stream (zip.createStreamForEntry (i));
            juce::MemoryBlock bytes;
            stream->readIntoMemoryBlock (bytes);

            if (zip.getEntry (i)->filename == "project.xml")
                seedText = bytes.toString();
            else
                otherEntries.push_back ({ zip.getEntry (i)->filename, bytes });
        }
    }

    REQUIRE (seedText.isNotEmpty());
    const auto project = temporary.folder.getChildFile ("Imported").getChildFile ("Imported.phazite");
    const auto fed = temporary.folder.getChildFile ("Fuzzed.dawproject");

    const auto take = [&] (const juce::File& file) -> std::string
    {
        // A damaged archive names dates that are none, which JUCE asserts against as its ZipFile reads them (in Debug
        // builds; in Release builds the C library makes a date of them as for any other, which Phazite never uses), as it
        // is read and as its files are copied: expected here, while the archive is read, and nowhere else. JUCE workaround
        // T8 (docs/juce-workarounds.md).
        const phazite::test::ExpectedAssertion ofZipDates ("juce_Time.cpp:170-175");
        const auto read = phazite::readDawProject (file);

        if (read.project == nullptr)
            return read.error.isNotEmpty() ? std::string() : "refused without saying why";

        project.getParentDirectory().deleteRecursively();
        project.getParentDirectory().createDirectory();

        // What the project's Audio folder held before: a file of its own, and one of an entry's name with other bytes.
        const auto audio = project.getSiblingFile ("Audio");
        audio.createDirectory();
        const std::vector<std::pair<juce::String, juce::String>> before { { "Kept.wav", "kept" }, { "Loop.wav", "not the loop" } };

        for (const auto& [name, bytes] : before)
            audio.getChildFile (name).replaceWithText (bytes);

        // As an import takes one in: its audio unpacked first, off the message thread in the app; what nothing plays then gone.
        auto song = phazite::createSong (project);
        const auto unpacked = phazite::unpackDawProjectAudio (read, audio);
        phazite::takeDawProject (*song, read, unpacked);
        phazite::forgetUnusedAudio (unpacked, *song);
        auto problems = findSongProblems (*song);

        for (const auto& [name, bytes] : before)
            if (audio.getChildFile (name).loadFileAsString() != bytes)
                problems.push_back ("the Audio folder's " + name.toStdString() + " was changed or deleted");

        if (const auto copied = findNonAudio (project.getSiblingFile ("Audio")); ! copied.empty())
            problems.push_back (copied);

        return fuzz::joinProblems (problems);
    };

    SUBCASE ("The archive's bytes")
    {
        fuzz::run ("DAWproject archives", { seedArchive, closeSeedArchive }, fuzz::Shape::bytes, 100,
                   [&] (const juce::MemoryBlock& input)
                   {
                       fed.replaceWithData (input.getData(), input.getSize());
                       return take (fed);
                   });
    }

    // The archive again with one of its texts given in place of its own, the rest as they were.
    const auto zipWith = [&] (const juce::String& entry, const juce::MemoryBlock& input)
    {
        fed.deleteFile();
        juce::ZipFile::Builder builder;
        const juce::Time when (2026, 0, 1, 0, 0);
        builder.addEntry (std::make_unique<juce::MemoryInputStream> (input, true), 0, entry, when);

        if (entry != "project.xml")
            builder.addEntry (std::make_unique<juce::MemoryInputStream> (fuzz::toBlock (seedText), true), 0, "project.xml", when);

        for (const auto& [name, bytes] : otherEntries)
            if (name != entry)
                builder.addEntry (std::make_unique<juce::MemoryInputStream> (bytes, true), 0, name, when);

        juce::FileOutputStream out (fed);
        REQUIRE (builder.writeToStream (out, nullptr));
    };

    SUBCASE ("Its metadata.xml, read with the text between its tags, zipped again with the rest")
    {
        // As Phazite writes it, and as it names the version it came from, in a comment that holds entities, CDATA and a
        // comment of XML's.
        juce::MemoryBlock metadata;

        for (const auto& [name, bytes] : otherEntries)
            if (name == "metadata.xml")
                metadata = bytes;

        REQUIRE (! metadata.isEmpty());
        const auto id = juce::String::repeatedString ("0123456789abcdef", 4);
        const auto naming = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<MetaData><Title>Seed &amp; more</Title><Comment>Exported "
                            "<![CDATA[from \"First\"]]> &#40;"
                            + id + ")<!-- x --> again</Comment></MetaData>\n";
        zipWith ("metadata.xml", fuzz::toBlock (naming));
        CHECK (phazite::readDawProject (fed).fromVersion == id);

        fuzz::run ("DAWproject metadata.xml", { metadata, fuzz::toBlock (naming) }, fuzz::Shape::xml, 100,
                   [&] (const juce::MemoryBlock& input)
                   {
                       zipWith ("metadata.xml", input);
                       const auto read = phazite::readDawProject (fed);

                       if (read.fromVersion.isNotEmpty()
                           && (read.fromVersion.length() != 64 || ! read.fromVersion.containsOnly ("0123456789abcdef")))
                           return std::string ("a version named that is no version's id");

                       return take (fed);
                   });
    }

    SUBCASE ("Its project.xml, zipped again with its files")
    {
        // A project.xml nested a thousand and a hundred thousand levels deep, of lanes in lanes: refused as it is read, with
        // why, by a reader that never calls itself (XmlReader.h), so that no stack is deep enough to end the program.
        std::vector<juce::MemoryBlock> seeds { fuzz::toBlock (seedText) };

        for (const auto depth : { 1000, 100000 })
        {
            const auto deep = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Project version=\"1.0\"><Arrangement>"
                              + juce::String::repeatedString ("<Lanes timeUnit=\"beats\">", depth)
                              + juce::String::repeatedString ("</Lanes>", depth) + "</Arrangement></Project>\n";
            const auto block = fuzz::toBlock (deep);
            zipWith ("project.xml", block);
            CAPTURE (depth);

            // A seed of the rounds below at a thousand levels alone: three megabytes changed and zipped again for a round
            // made this case most of the file's time, and say no more than the thousand do.
            if (depth == 1000)
                seeds.push_back (block);

            const auto read = phazite::readDawProject (fed);
            CHECK (read.project == nullptr);
            CHECK (read.error.isNotEmpty());
        }

        // A track in 500 folders, one in another, and its lane's points in 500 lanes: within what a DAWproject is read to (512
        // deep), and taken in by readers that walk folders and lanes without calling themselves.
        {
            constexpr auto folders = 500;
            juce::String nested;

            for (int i = 0; i < folders; ++i)
                nested << "<Track contentType=\"tracks\" id=\"f" << i << "\" name=\"Folder " << i << "\">";

            nested << "<Track contentType=\"notes\" id=\"deep\" name=\"Deep\"><Channel role=\"regular\" id=\"c\"/></Track>"
                   << juce::String::repeatedString ("</Track>", folders);
            const auto lanes = juce::String::repeatedString ("<Lanes>", folders) + "<Points id=\"p\"/>"
                               + juce::String::repeatedString ("</Lanes>", folders);
            seeds.push_back (fuzz::toBlock ("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Project version=\"1.0\"><Structure>" + nested
                                            + "</Structure><Arrangement><Lanes timeUnit=\"beats\"><Lanes track=\"deep\">" + lanes
                                            + "</Lanes></Lanes></Arrangement></Project>\n"));
            zipWith ("project.xml", seeds.back());
            const auto read = phazite::readDawProject (fed);
            REQUIRE (read.project != nullptr);
            CHECK (take (fed).empty());

            auto song = phazite::createSong (project);
            const auto said = phazite::takeDawProject (*song, read).joinIntoString ("\n");
            CHECK (said.contains ("Folder 499: a group"));
            CHECK (said.contains ("Deep: its automation"));
            REQUIRE (phazite::getTrackIDs (*song).size() == 1);
            CHECK (phazite::getTrackName (*song, phazite::getTrackIDs (*song).front()) == "Deep");
        }

        fuzz::run ("DAWproject project.xml", seeds, fuzz::Shape::xml, 150,
                   [&] (const juce::MemoryBlock& input)
                   {
                       zipWith ("project.xml", input);
                       return take (fed);
                   });
    }
}

TEST_CASE ("Fuzz: XML from outside is handed to JUCE's reader only where no character reference is left open, nor a document type")
{
    // Known bug 266: JUCE's reader steps over what should end "&#x41" without looking, and reads past a text ending there,
    // which an entity's value read again as a text of its own can be. Every reader of XML from outside reads through
    // parseOutsideXml(), which refuses such a text and one that declares a document type, and only those.
    std::vector<juce::MemoryBlock> seeds;

    for (const auto* text :
         { "<PLUGIN name=\"x&#x41;\" format=\"VST3\"><A b=\"&#65;&amp;\">&#x42;&lt;c&gt;</A></PLUGIN>",
           "<KEYMAP name=\"&#x4B;eys\"><KEY id=\"edit.undo\" keys=\"command + Z\"/></KEYMAP>", "<VST3PluginState><IComponent>&#x41",
           "<A>&#65", "<A b=\"&#x41<B/>\"/>", "<!DOCTYPE d [<!ENTITY a \"<e>&#38;#x41\">]><d>&a;</d>" })
        seeds.push_back (fuzz::toBlock (text));

    fuzz::run ("XML from outside", seeds, fuzz::Shape::xml, 300,
               [] (const juce::MemoryBlock& input) -> std::string
               {
                   const auto text = input.toString();
                   const auto read = phazite::devices::parseOutsideXml (text);

                   if (phazite::devices::holdsOpenCharacterReference (phazite::getBytes (text)) && read != nullptr)
                       return "a character reference left open, read";

                   if (phazite::devices::holdsDocumentType (phazite::getBytes (text)) && read != nullptr)
                       return "a document type, read";

                   return {};
               });
}

TEST_CASE ("Fuzz: a VST3's state as its preset file, and as JUCE keeps it, is read within its bytes or refused")
{
    phazite::sandbox::Vst3State state;
    state.classID = "0123456789ABCDEF0123456789ABCDEF";
    state.component = fuzz::toBlock ("The processor's own state");
    state.hasComponent = true;
    state.controller = fuzz::toBlock ("The controller's");
    state.hasController = true;
    const auto written = phazite::sandbox::writeJuceVst3State (state);

    // As JUCE keeps a state, with its text ending in a character reference left open, which JUCE's reader of XML read on past
    // (known bug 266): refused.
    juce::MemoryBlock openReference (written.getData(), 4); // JUCE's mark
    {
        const std::string_view text ("<VST3PluginState><IComponent>&#x41");
        juce::MemoryOutputStream out (openReference, true);
        out.writeInt ((int) text.size());
        out.write (text.data(), text.size());
    }
    CHECK_FALSE (phazite::sandbox::readJuceVst3State (openReference, "0123456789ABCDEF0123456789ABCDEF").has_value());

    // And with a part whose count of bytes, before its base 64, is more than its text holds: JUCE's decoder made a block of
    // that size unchecked (known bug 266's review), so a count of 1,500,000,000 took that much memory.
    juce::MemoryBlock largeCount (written.getData(), 4);
    {
        const std::string_view text ("<VST3PluginState><IComponent>1500000000.QUJD</IComponent></VST3PluginState>");
        juce::MemoryOutputStream out (largeCount, true);
        out.writeInt ((int) text.size());
        out.write (text.data(), text.size());
    }
    CHECK_FALSE (phazite::sandbox::readJuceVst3State (largeCount, "0123456789ABCDEF0123456789ABCDEF").has_value());

    const std::vector seeds { phazite::sandbox::writeVst3Preset (state), written, openReference, largeCount };

    fuzz::run ("vstpreset", seeds, fuzz::Shape::bytes, 2000,
               [] (const juce::MemoryBlock& input) -> std::string
               {
                   for (const auto& read : { phazite::sandbox::readVst3Preset (input),
                                             phazite::sandbox::readJuceVst3State (input, "0123456789ABCDEF0123456789ABCDEF") })
                       if (read.has_value() && read->component.getSize() + read->controller.getSize() > input.getSize() * 2)
                           return "a state larger than what held it";

                   juce::ignoreUnused (phazite::sandbox::readVst3ClassID (input));
                   return {};
               });
}

TEST_CASE ("Fuzz: every control message, Phazite's and the helper's, is read whole within its bytes, or refused")
{
    // Each message and answer there is (ControlMessages.h), damaged, read as every message it could be: nothing read past its
    // bytes, no list, text or block longer than they could hold, a message cut short refused, and what each side takes of it
    // within what it can be (known bug 181). What the helper reads of a channel: opened only by the limits it was made with.
    using namespace phazite::sandbox;
    const auto seeds = makeControlMessageExamples();
    BlockChannel::Limits limits;
    limits.maxSamples = 512;
    const auto name = makeChannelName();
    const auto made = BlockChannel::create (name, limits);
    REQUIRE (made != nullptr);

    // A value as Phazite takes it: from 0 to 1, or none.
    const auto isUnitValue = [] (std::optional<float> value) { return ! value.has_value() || (*value >= 0.0f && *value <= 1.0f); };

    const auto checkParameters = [isUnitValue] (const std::vector<ParameterInfo>& parameters) -> std::string
    {
        for (const auto& parameter : parameters)
            if (! isUnitValue (parameter.defaultValue) || ! isUnitValue (parameter.value) || parameter.numSteps < 0
                || parameter.numSteps > maxSteps || parameter.id.length() > maxIDLength || parameter.name.length() > maxTextLength
                || parameter.label.length() > maxTextLength)
                return "a parameter beyond what Phazite takes";

        return {};
    };

    fuzz::run ("control messages", seeds, fuzz::Shape::bytes, 3000,
               [&] (const juce::MemoryBlock& input) -> std::string
               {
                   std::string problem;
                   const auto note = [&problem] (const std::string& found)
                   {
                       if (problem.empty())
                           problem = found;
                   };

                   juce::MemoryBlock cut (input.getData(), input.getSize() > 0 ? input.getSize() - 1 : 0);

                   phazite::test::forEachReading (
                       input,
                       [&] (const auto& message)
                       {
                           using Message = std::decay_t<decltype (message)>;
                           WithinBytes within (input.getSize());
                           Message::fields (message, within);
                           note (within.problem);

                           if (input.getSize() > 0 && decode<Message> (cut).has_value())
                               note ("a message cut short read");

                           if constexpr (std::is_same_v<Message, messages::OpenInstance::Reply>)
                           {
                               const auto& info = message.info;

                               if (info.latencySamples < 0 || info.latencySamples > maxLatencySamples || ! std::isfinite (info.tailSeconds)
                                   || info.tailSeconds < 0.0 || info.numInputChannels < 0 || info.numInputChannels > 64
                                   || info.numOutputChannels < 0 || info.numOutputChannels > 64 || info.name.length() > maxTextLength
                                   || info.program < 0 || (info.program > 0 && info.program >= (int) info.programs.size()))
                                   note ("a plug-in beyond what one can have");

                               for (const auto& program : info.programs)
                                   if (program.length() > maxTextLength)
                                       note ("a program's name longer than Phazite takes");

                               note (checkParameters (info.parameters));
                           }
                           else if constexpr (std::is_same_v<Message, messages::ParametersChanged>)
                           {
                               note (checkParameters (message.parameters));
                           }
                           else if constexpr (std::is_same_v<Message, messages::ParameterChanged>
                                              || std::is_same_v<Message, messages::ParameterValue::Reply>)
                           {
                               if (! isUnitValue (keepUnitValue (message.value)))
                                   note ("a value beyond 0 to 1, or no number");
                           }
                           else if constexpr (std::is_same_v<Message, messages::ParameterText::Reply>)
                           {
                               if (keepText (message.text).length() > maxTextLength)
                                   note ("a text longer than Phazite takes");
                           }
                           else if constexpr (std::is_same_v<Message, messages::EditorResized>
                                              || std::is_same_v<Message, messages::OpenEditor::Reply>)
                           {
                               for (const auto side : { keepEditorSide (message.width), keepEditorSide (message.height) })
                                   if (side < 1 || side > maxEditorSide)
                                       note ("a side beyond an editor's");
                           }
                           else if constexpr (std::is_same_v<Message, messages::EditorKey>)
                           {
                               if ((keepModifiers (message.modifiers) & ~0x0f) != 0)
                                   note ("a key held with a mouse button");
                           }
                           else if constexpr (std::is_same_v<Message, messages::StateChanged>
                                              || std::is_same_v<Message, messages::ProgramPlayed>)
                           {
                               for (const auto numPrograms : { 0, 1, 7 })
                                   if (const auto program = keepProgram (message.program, numPrograms);
                                       program < 0 || (numPrograms > 0 && program >= numPrograms))
                                       note ("a program beyond the plug-in's");
                           }
                           else if constexpr (std::is_same_v<Message, messages::OpenInstance>
                                              || std::is_same_v<Message, messages::PrepareInstance>)
                           {
                               // As the helper opens the channel a request names: only with the limits it was made with.
                               if (BlockChannel::open (name, message.limits) != nullptr && ! (message.limits == limits))
                                   note ("a channel opened with limits other than it was made with");
                           }
                       });

                   return problem;
               });
}

TEST_CASE ("Fuzz: what a helper's scan says a file holds is read within its message, in counts and texts Phazite keeps")
{
    // Known bug 181's review: the count was read as it came (up to 2^31 turns), and every description's texts went into the
    // plug-in list and the settings at any length.
    using namespace phazite::sandbox;
    juce::PluginDescription plugin;
    plugin.name = "Plug-in";
    plugin.pluginFormatName = "VST3";
    plugin.manufacturerName = "Maker";
    plugin.fileOrIdentifier = "C:/Plug-ins/Plug-in.vst3";
    plugin.uniqueId = 7;
    const auto xmlOf = [] (const juce::PluginDescription& description)
    { return description.createXml()->toString (juce::XmlElement::TextFormat().withoutHeader().singleLine()); };

    auto endless = plugin;
    endless.name = endless.manufacturerName = endless.category = juce::String::repeatedString ("x", 5000);
    endless.fileOrIdentifier = juce::String::repeatedString ("y", 6000);
    const std::vector seeds { encode (messages::Scan::Reply { 2, { xmlOf (plugin), xmlOf (plugin) } }, 3),
                              encode (messages::Scan::Reply { std::numeric_limits<std::int32_t>::max(), { xmlOf (endless) } }, 4),
                              // A description whose text ends in a character reference left open (known bug 266).
                              encode (messages::Scan::Reply { 1, { "<PLUGIN name=\"x&#x41" } }, 5) };

    fuzz::run ("scan answers", seeds, fuzz::Shape::bytes, 2000,
               [] (const juce::MemoryBlock& input) -> std::string
               {
                   const auto answer = decode<messages::Scan::Reply> (input);

                   if (! answer.has_value())
                       return {};

                   const auto found = phazite::readScannedPlugins (answer->found, answer->descriptions);

                   if (found.size() > phazite::maxScannedPlugins || found.size() > (int) input.getSize())
                       return "more plug-ins than a file or its message holds";

                   for (const auto* description : found)
                       if (description->name.length() > maxTextLength || description->manufacturerName.length() > maxTextLength
                           || description->category.length() > maxTextLength
                           || description->fileOrIdentifier.length() > phazite::maxScannedPath)
                           return "a text longer than Phazite keeps";

                   return {};
               });
}

TEST_CASE ("Fuzz: the settings file, and the library's facts file, are read into values Phazite can use")
{
    TemporaryFolder temporary;
    const auto file = temporary.folder.getChildFile ("Phazite.settings");
    juce::PropertiesFile::Options options;
    options.applicationName = "Phazite";

    {
        juce::PropertiesFile properties (file, options);
        phazite::Settings settings (&properties);
        settings.set (phazite::Settings::interfaceScale, 1.25);
        settings.set (phazite::Settings::exportSampleRate, 48000.0);
        settings.set (phazite::Settings::browserFolders, juce::StringArray { "C:/Sounds", "D:/More" });
        settings.set (phazite::Settings::theme, juce::String ("light"));
        settings.set (phazite::Settings::playlistHeaderWidth, 240.0);
        settings.set (phazite::Settings::recordingCorrection, 3.5);
        settings.set (phazite::Settings::undoSteps, 500.0);
        settings.set (phazite::Settings::exportFormat, juce::String ("flac"));
        settings.saveNow();
    }

    SUBCASE ("Settings")
    {
        fuzz::run ("settings", { readBytes (file) }, fuzz::Shape::xml, 150,
                   [&] (const juce::MemoryBlock& input) -> std::string
                   {
                       file.replaceWithData (input.getData(), input.getSize());
                       juce::PropertiesFile properties (file, options);
                       const phazite::Settings settings (&properties);

                       for (const auto* number : { &phazite::Settings::interfaceScale, &phazite::Settings::exportSampleRate,
                                                   &phazite::Settings::exportBitDepth, &phazite::Settings::exportBitRate,
                                                   &phazite::Settings::exportLoudnessTarget, &phazite::Settings::exportTruePeakCeiling,
                                                   &phazite::Settings::recordingCorrection, &phazite::Settings::playlistHeaderWidth,
                                                   &phazite::Settings::pianoRollVelocityHeight, &phazite::Settings::undoSteps,
                                                   &phazite::Settings::audioToMidiSensitivity, &phazite::Settings::audioToMidiShortest })
                       {
                           const auto value = settings.get (*number);

                           if (! std::isfinite (value) || ! number->range.contains (value))
                               return std::string ("not a number within its range: ") + number->key;
                       }

                       const auto volume = settings.get (phazite::Settings::browserPreviewVolume, 0.5);

                       if (! std::isfinite (volume) || ! phazite::Settings::browserPreviewVolume.range.contains (volume))
                           return "not a number within its range: the preview's volume";

                       for (const auto* choice : { &phazite::Settings::theme, &phazite::Settings::exportFormat })
                           if (! choice->allows (settings.get (*choice).toRawUTF8()))
                               return std::string ("not one of its words: ") + choice->key;

                       juce::ignoreUnused (settings.get (phazite::Settings::browserFolders));
                       return {};
                   });
    }

    SUBCASE ("The library's facts file")
    {
        const auto sounds = temporary.folder.getChildFile ("Sounds");
        const auto facts = temporary.folder.getChildFile ("Library facts.txt");
        writeSound (sounds.getChildFile ("Loop 120 BPM.wav"), 0.1);
        phazite::Settings settings;
        settings.set (phazite::Settings::browserFolders, juce::StringArray { sounds.getFullPathName() });

        const auto index = [&]
        {
            phazite::Library library (getEngineContext(), settings, {}, {}, {}, facts);
            REQUIRE (runTimersUntil ([&library] { return ! library.isIndexing(); }));
            dispatchPendingMessages();
        };

        index();
        REQUIRE (facts.existsAsFile());

        fuzz::run ("library facts", { readBytes (facts) }, fuzz::Shape::bytes, 30,
                   [&] (const juce::MemoryBlock& input) -> std::string
                   {
                       facts.replaceWithData (input.getData(), input.getSize());
                       index();
                       return {};
                   });
    }
}

TEST_CASE ("Fuzz: a download follows a redirect's Location only to HTTPS, or refuses it")
{
    using phazite::Download;

    // What a server answers: a redirect from the first address to the Location fed, and the file at any other.
    struct Answer final : Download::Connection
    {
        Answer (bool redirect, juce::String where)
            : isRedirect (redirect),
              location (std::move (where))
        {
        }

        bool connect() override { return true; }
        int getStatusCode() override { return isRedirect ? 302 : 200; }
        juce::String getLocation() override { return location; }
        juce::InputStream& getBody() override { return body; }
        void cancel() override {}

        bool isRedirect;
        juce::String location;
        juce::MemoryInputStream body { "PK", 2, false };
    };

    TemporaryFolder temporary;
    const juce::String start ("https://github.com/august-byrne/phazite-sounds/releases/download/v1/Phazite-Sounds-1.zip");

    std::vector<juce::MemoryBlock> seeds;

    for (const auto* location :
         { "https://release-assets.githubusercontent.com/github-production-release-asset/1/2?sp=r&sig=a%2Fb",
           "http://release-assets.githubusercontent.com/1/2", "/august-byrne/phazite-sounds/releases/1", "https://[::1]:443/a b" })
        seeds.push_back (fuzz::toBlock (location));

    fuzz::run ("download redirects", seeds, fuzz::Shape::bytes, 300,
               [&] (const juce::MemoryBlock& input) -> std::string
               {
                   // A header's text: bytes that are no UTF-8 never reach the download as a Location.
                   if (! juce::CharPointer_UTF8::isValidString (static_cast<const char*> (input.getData()), (int) input.getSize()))
                       return {};

                   const auto location = input.toString();
                   juce::StringArray asked;
                   Download download;
                   auto result = download.fetch (juce::URL (start), temporary.folder.getChildFile ("Sounds.zip"),
                                                 { .maxSize = 100,
                                                   .open = [&] (const juce::URL& address) -> std::unique_ptr<Download::Connection>
                                                   {
                                                       asked.add (address.toString (false));
                                                       return std::make_unique<Answer> (asked.size() == 1, location);
                                                   } });

                   for (const auto& address : asked)
                       if (! address.startsWithIgnoreCase ("https://"))
                           return "asked for " + address.toStdString();

                   if (asked.size() > 2)
                       return "followed more than the one redirect";

                   const auto allowed = Download::isAllowedRedirect (location);

                   if (result.arrived() && ! allowed)
                       return "followed a redirect it doesn't allow";

                   // White space or a control character anywhere in a Location refuses it.
                   const auto hasBlankOrControl = [&location]
                   {
                       for (auto text = location.getCharPointer(); ! text.isEmpty();)
                           if (const auto c = text.getAndAdvance();
                               c <= 0x20 || c == 0x7f || (c >= 0x80 && c < 0xa0) || juce::CharacterFunctions::isWhitespace (c))
                               return true;

                       return false;
                   };

                   if (result.arrived() && hasBlankOrControl())
                       return "followed a Location with white space or a control character in it";

                   // One it allows, it follows, unless the address it makes of it isn't HTTPS after all.
                   if (! result.arrived() && result.problem != (allowed ? Download::Problem::notHttps : Download::Problem::refusedRedirect))
                       return "stopped for another reason";

                   result.file = nullptr;

                   if (! temporary.folder.findChildFiles (juce::File::findFiles, false).isEmpty())
                       return "left a file";

                   return {};
               });
}

TEST_CASE ("Fuzz: the library's kept index is read into an index of files within the library's roots, or none")
{
    TemporaryFolder temporary;
    const auto sounds = temporary.folder.getChildFile ("Sounds"), presets = temporary.folder.getChildFile ("Presets");
    const auto facts = temporary.folder.getChildFile ("Library facts.txt"), kept = facts.getSiblingFile ("Library index.bin");
    writeSound (sounds.getChildFile ("Drums/Kicks/Deep Kick.wav"), 0.1);
    writeSound (sounds.getChildFile ("Loops/Break 120 BPM.wav"), 0.5);
    REQUIRE (sounds.getChildFile ("Melodies/Lead.mid").create());
    REQUIRE (presets.getChildFile ("EQ").createDirectory());
    REQUIRE (
        presets.getChildFile ("EQ/Bright.phazitepreset")
            .replaceWithText ("{ \"kind\": \"device\", \"device\": { \"type\": \"phaziteEq\", \"name\": \"EQ\", \"instrument\": false, "
                              "\"parameters\": { } } }"));

    phazite::Settings settings;
    settings.set (phazite::Settings::browserFolders, juce::StringArray { sounds.getFullPathName() });

    {
        phazite::Library library (getEngineContext(), settings, {}, presets, {}, facts);
        REQUIRE (runTimersUntil ([&library] { return ! library.isIndexing(); }));
    }

    const juce::Array<juce::File> roots { juce::File(), sounds, presets, juce::File() };
    const auto extensions = getEngineContext().getAudioFileExtensions();
    const auto seed = readBytes (kept);
    const auto readFrom = [&] (const juce::MemoryBlock& bytes)
    { return phazite::Library::readKeptIndex (bytes.getData(), bytes.getSize(), roots, extensions); };

    REQUIRE (readFrom (seed) != nullptr);
    REQUIRE (readFrom (seed)->files.size() == 4);

    fuzz::runRounds ("library kept index", 400,
                     [&] (fuzz::Mutator& mutator, juce::MemoryBlock& fed) -> std::string
                     {
                         fed = mutator.mutate (seed, fuzz::Shape::bytes);

                         // In half the rounds its checksum made right again (64-bit FNV-1a of what comes before it), so that
                         // the damage reaches what the checksum guards.
                         if (mutator.random.nextBool() && fed.getSize() >= 8)
                         {
                             auto* bytes = static_cast<std::uint8_t*> (fed.getData());
                             auto hash = (std::uint64_t) 14695981039346656037ull;

                             for (size_t i = 0; i + 8 < fed.getSize(); ++i)
                                 hash = (hash ^ bytes[i]) * (std::uint64_t) 1099511628211ull;

                             for (size_t i = 0; i < 8; ++i)
                                 bytes[fed.getSize() - 8 + i] = (std::uint8_t) (hash >> (8 * i));
                         }

                         const auto read = readFrom (fed);

                         if (read == nullptr)
                             return {};

                         if (read->fileKeys.size() != read->files.size() || read->folderKeys.size() != read->folders.size())
                             return "a search key for each item";

                         for (const auto& root : read->walkedRoots)
                             if (root == juce::File() || ! roots.contains (root))
                                 return "a root walked that the library hasn't: " + root.getFullPathName().toStdString();

                         const auto isWithin = [&read] (const juce::File& file)
                         {
                             return std::any_of (read->walkedRoots.begin(), read->walkedRoots.end(),
                                                 [&file] (const juce::File& root) { return file.isAChildOf (root); });
                         };

                         std::vector<const phazite::LibraryItem*> indexed;

                         for (const auto& file : read->files)
                             indexed.push_back (&file);

                         for (const auto& folder : read->folders)
                             indexed.push_back (&folder);

                         // Within the roots by its path's text, and with no step out of a folder ("Sounds/../x" would pass
                         // the first).
                         for (const auto* each : indexed)
                         {
                             const auto path = each->file.getFullPathName();

                             if (! isWithin (each->file) || each->name.isEmpty()
                                 || juce::StringArray::fromTokens (path, "/\\", "").contains (".."))
                                 return "an item outside the roots, or without a name: " + path.toStdString();
                         }

                         for (const auto& file : read->files)
                             if (file.kind == phazite::LibraryItem::Kind::preset ? ! file.preset.has_value() : file.preset.has_value())
                                 return "a preset without what its header says, or a sound with it";

                         return {};
                     });
}

TEST_CASE ("Fuzz: a sound pack's record gives folders of its instruments and programs within the pack, or none; a name in the "
           "pack's form names a file within the packs' folder, or nothing")
{
    phazite::test::TemporaryFolder temp;
    const auto packs = temp.folder.getChildFile ("Packs");
    const phazite::test::PacksFolderForTests set (packs);
    const auto pack = phazite::test::writePianoPack (packs.getChildFile (phazite::test::pianoPackName));
    const auto record = pack.getChildFile (phazite::SoundPack::recordFileName);
    const auto bytesOf = [] (const juce::String& text) { return juce::MemoryBlock (text.toRawUTF8(), text.getNumBytesAsUTF8()); };
    const auto sha = juce::String::repeatedString ("a", 64);

    // The stand-in's own, a catalogue pack's (no instruments' folders), and ones that name folders deeper, twice, climbing,
    // absolute or of a drive, too many, or not as text.
    const std::vector<juce::MemoryBlock> seeds {
        readBytes (record),
        bytesOf (R"({ "id": "phazite-sounds", "version": "1", "sha256": ")" + sha
                 + R"(", "programs": [], "instrumentFolders": [], "licenceFile": "LICENSE.txt" })"),
        bytesOf (R"({ "id": "upright-piano", "version": "2022-02-21", "sha256": ")" + sha
                 + R"(", "programs": [ "Piano.sfz", "Keys/Soft.sfz" ], "instrumentFolders": [ "Piano/Samples", "Samples", "Samples" ] })"),
        bytesOf (R"({ "id": "x", "version": "1", "sha256": ")" + sha
                 + R"(", "programs": [ "../Other.sfz", 7 ], "instrumentFolders": [ "../Other", "/Samples", "C:\\Samples", "" ] })"),
    };

    fuzz::run ("pack records", seeds, fuzz::Shape::json, 300,
               [&] (const juce::MemoryBlock& input) -> std::string
               {
                   if (! record.replaceWithData (input.getData(), input.getSize()))
                       return "the stand-in's record couldn't be written";

                   if (const auto contents = phazite::Library::readPackContents (pack))
                   {
                       for (const auto& folder : contents->instrumentFolders)
                           if (! folder.isAChildOf (pack))
                               return "an instrument's folder outside its pack: " + folder.getFullPathName().toStdString();

                       for (const auto& program : contents->programs)
                           if (! program.isAChildOf (pack))
                               return "a program outside its pack: " + program.getFullPathName().toStdString();
                   }

                   if (const auto read = phazite::SoundPack::readRecord (pack))
                       if (! phazite::isCatalogueId (read->id) || read->programs.size() > phazite::maxCataloguePrograms)
                           return "a record read with an id or a list the catalogue's rules refuse";

                   return {};
               });

    // The names a project or a preset may hold: judged by their text, and what one names within its pack's folder.
    const std::vector<juce::MemoryBlock> names {
        bytesOf (phazite::test::pianoInstrumentPath),
        bytesOf ("pack:Phazite Grand Piano/Keys/Soft/Grand Piano.sfz"),
        bytesOf ("pack:Phazite Grand Piano/../Grand Piano.sfz"),
        bytesOf ("pack:/Grand Piano.sfz"),
        bytesOf ("Instruments/Grand/Grand.sfz"),
        bytesOf ("pack:Phazite/Nylon Guitar.phaziteinstrument"),
        bytesOf ("pack:Phazite/Soft/Grand Piano.sfz"),
    };

    fuzz::run ("pack names", names, fuzz::Shape::bytes, 300,
               [&] (const juce::MemoryBlock& input) -> std::string
               {
                   if (! juce::CharPointer_UTF8::isValidString (static_cast<const char*> (input.getData()), (int) input.getSize()))
                       return {};

                   const auto path = input.toString();
                   const auto named = phazite::readInstrumentPath (path, temp.folder.getChildFile ("Project"));

                   if (! phazite::isPackInstrumentPath (path))
                   {
                       if (phazite::findInstrumentPack (path).isNotEmpty())
                           return "a pack found in a name the judge refuses: " + path.toStdString();

                       if (phazite::isInPackForm (path) && named != juce::File())
                           return "a name the judge refuses names a file: " + path.toStdString();

                       return {};
                   }

                   // One of Phazite's own instruments is in no pack: every Phazite has it, in a folder of its own.
                   if (phazite::isOwnInstrumentPath (path))
                   {
                       if (phazite::findInstrumentPack (path).isNotEmpty())
                           return "a pack found in the name of an instrument of Phazite's own: " + path.toStdString();

                       if (named != juce::File() && ! named.isAChildOf (phazite::getOwnInstrumentsFolder()))
                           return "the name of an instrument of Phazite's own names a file elsewhere: "
                                  + named.getFullPathName().toStdString();

                       return {};
                   }

                   if (phazite::findInstrumentPack (path).isEmpty())
                       return "no pack in a name in the pack's form: " + path.toStdString();

                   if (named != juce::File() && ! named.isAChildOf (packs.getChildFile (phazite::findInstrumentPack (path))))
                       return "a name in the pack's form names a file outside its pack: " + named.getFullPathName().toStdString();

                   return {};
               });
}

TEST_CASE ("Fuzz: a keymap is read or refused")
{
    std::vector<juce::MemoryBlock> seeds;

    // In the order of their names, so that a round feeds the same on every machine (CI's linux-debug met a round no other
    // run had, 2026-11-15: a folder's own order).
    auto keymaps = getRepository().getChildFile ("resources/keymaps").findChildFiles (juce::File::findFiles, false, "*.json");
    keymaps.sort();

    for (const auto& file : keymaps)
        seeds.push_back (readBytes (file));

    REQUIRE (seeds.size() >= 3);

    fuzz::run ("keymaps", seeds, fuzz::Shape::json, 500,
               [] (const juce::MemoryBlock& input) -> std::string
               {
                   // The keymaps are text: bytes that are no UTF-8 are no keymap, which only what reads text sees.
                   if (juce::CharPointer_UTF8::isValidString (static_cast<const char*> (input.getData()), (int) input.getSize()))
                       juce::ignoreUnused (phazite::ui::Keymap::fromJSON (input.toString()));

                   return {};
               });
}

TEST_CASE ("Fuzz: a measured instrument's file is read into one whose notes can be made, or refused")
{
    // Small ones, as each that is read is made: a string of two notes, a bar in two layers, and a horn that is held.
    const auto bytesOf = [] (const char* text) { return juce::MemoryBlock (text, std::strlen (text)); };
    const std::vector seeds {
        bytesOf (
            R"({ "name": "String", "source": "", "release": 0.1, "spread": 0.2, "times": [0, 3, 6.5, 40, 300], "noiseBands": [60, 200, 900],
    "noiseTimes": [0, 5, 50], "layers": [ { "velocities": [1, 127], "notes": [ { "key": 60, "level": 4, "partials": ["1.0000 0.25 AABCZ",
    "2.0010 0 CDEFz"], "noise": ["ZZz", "zaz"] }, { "key": 64, "level": -3.5, "partials": ["1.0000 0.5 AAAAA"], "noise": ["ABz", "CDz"] } ] } ] })"),
        bytesOf (
            R"({ "name": "Bar", "source": "", "release": 1, "spread": 0, "times": [0, 20], "noiseBands": [500, 4000], "noiseTimes": [0, 9],
    "layers": [ { "velocities": [1, 80], "notes": [ { "key": 72, "level": 0, "partials": ["1 0 Az", "3.9 0.1 Bz"], "noise": ["Cz"] } ] },
    { "velocities": [81, 127], "notes": [ { "key": 72, "level": 0, "partials": ["1 1 Az", "3.9 0 Az"], "noise": ["Az"] } ] } ] })"),
        bytesOf (
            R"({ "name": "Horn", "source": "", "release": 0.2, "spread": 0, "held": { "players": 2, "detune": 6, "vibratoRate": 5, "vibratoDepth": 9,
    "shimmer": 1, "drift": 2, "sway": 0.1, "width": 0.5 }, "times": [0, 20, 400], "noiseBands": [500, 4000], "noiseTimes": [0, 90], "layers": [
    { "velocities": [1, 127], "notes": [ { "key": 60, "level": 0, "slide": [-30, 4, 0], "partials": ["1 0.2 GCA", "2 0.7 NDB"], "noise": ["ZS"] } ] } ] })")
    };

    fuzz::run ("measured instruments", seeds, fuzz::Shape::json, 300,
               [] (const juce::MemoryBlock& input) -> std::string
               {
                   const auto read = phazite::readMeasuredInstrument ({ static_cast<const char*> (input.getData()), input.getSize() });

                   if (! read.has_value())
                       return {};

                   for (const auto& layer : read->layers)
                       for (const auto& note : layer.notes)
                       {
                           for (const auto& partial : note.partials)
                               if (partial.levels.size() != read->times.size())
                                   return "a partial's line has another length than the times";

                           if (note.noise.size() + 1 != read->noiseEdges.size())
                               return "a note has another number of noise's lines than there are bands";
                       }

                   const auto made = phazite::devices::makeInstrument (*read);

                   if (made == nullptr)
                       return "an instrument that was read couldn't be made";

                   std::int64_t frames = 0;

                   for (const auto& source : made->getSources())
                       frames += source->getLength() * source->getNumChannels();

                   if (frames * (std::int64_t) sizeof (float) != phazite::devices::getBytesMade (*read))
                       return "an instrument takes other than the bytes a loader judged it by";

                   for (const auto& source : made->getSources())
                   {
                       for (int channel = 0; channel < source->getNumChannels(); ++channel)
                       {
                           auto wanted = (int) source->getLength();

                           if (const auto* samples = source->getSamples (channel, 0, wanted))
                               for (int i = 0; i < wanted; ++i)
                                   if (! std::isfinite (samples[i]))
                                       return "a note has a sample that is no number";
                       }
                   }

                   return {};
               });
}

TEST_CASE ("Fuzz: an SFZ instrument's text is read into an instrument that holds together, or refused")
{
    std::vector<juce::MemoryBlock> seeds;

    for (const auto& text : getSfzTestTexts())
    {
        seeds.emplace_back (text.main.data(), text.main.size());

        for (const auto& file : text.files)
            seeds.emplace_back (file.second.data(), file.second.size());
    }

    // A tenth of the limits, so that a text that includes itself under other names stops soon.
    phazite::sfz::Limits limits;
    limits.mostMainBytes = 1 << 20;
    limits.mostBytes = 1 << 20;

    fuzz::run ("SFZ instruments", seeds, fuzz::Shape::bytes, 300,
               [&limits] (const juce::MemoryBlock& input) -> std::string
               {
                   const std::string text (static_cast<const char*> (input.getData()), input.getSize());

                   // An include is answered, by its path, with nothing, the damaged text itself (an include of itself under
                   // another name), a part of it, or a region naming the path.
                   const phazite::sfz::Includes includes = [&text] (const std::string& path) -> std::optional<std::string>
                   {
                       std::uint32_t hash = 2166136261u;

                       for (const auto c : path)
                           hash = (hash ^ (unsigned char) c) * 16777619u;

                       switch (hash % 4)
                       {
                           case 0:
                               return std::nullopt;
                           case 1:
                               return text;
                           case 2:
                               return text.substr ((hash / 4) % (text.size() + 1));
                           default:
                               return "<region> sample=" + path + ".wav";
                       }
                   };

                   return checkSfzInstrument (phazite::sfz::read (text, includes, limits), limits);
               });
}

namespace
{
// Watches what a load opens (setInstrumentReadHook()) for as long as it lives: a file outside the instrument's tree (its
// folder and the two above it) is counted, as the load must never open one. Both are compared as the file system spells
// them (RealPaths.h).
struct OpensWithin
{
    explicit OpensWithin (const juce::File& treeRoot)
        : root (phazite::test::asTheFileSystemSpells (treeRoot))
    {
        phazite::setInstrumentReadHook (
            [this] (const juce::File& file)
            {
                if (! phazite::test::asTheFileSystemSpells (file).isAChildOf (root))
                    ++outside;
            });
    }

    ~OpensWithin() { phazite::setInstrumentReadHook (nullptr); }

    juce::File root;
    std::atomic<int> outside { 0 };

    JUCE_DECLARE_NON_COPYABLE (OpensWithin)
};

// What the sampler holds of a loaded instrument, checked as the fuzz cases check it: why it doesn't hold together, or
// nothing.
std::string checkLoadedInstrument (const phazite::devices::Sampler& sampler)
{
    const auto* instrument = sampler.getInstrument();

    if (instrument == nullptr)
        return {};

    const auto sources = instrument->getSources();

    for (const auto& region : instrument->getRegions())
    {
        if (region.source < 0 || (size_t) region.source >= sources.size())
            return "a region plays a recording the instrument hasn't";

        if (region.lowKey > region.highKey || region.lowVelocity > region.highVelocity)
            return "a region's range is upside down";

        if (region.group > instrument->getRegions().size() || region.offBy > instrument->getRegions().size())
            return "a group past the groups the regions are in";

        const auto length = sources[(size_t) region.source]->getLength();

        if (region.loop != phazite::devices::SamplerInstrument::Loop::none
            && (region.loopStart < 0 || region.loopEnd > length || region.loopStart >= region.loopEnd))
            return "a loop outside its recording";
    }

    return {};
}

} // namespace

TEST_CASE ("Fuzz: an SFZ instrument loads into the sampler as one that holds together, or none, its sound files found within its folder")
{
    // A folder of real recordings: one with its own note and loop, one named in another case, one that isn't sound; and
    // seeds that name them, by every rule the load finds a file by, and one outside the instrument's tree.
    phazite::test::TemporaryFolder temp;
    const auto library = temp.folder.getChildFile ("Library");
    const auto kit = library.getChildFile ("Drums/Kit");
    phazite::test::writeSound (kit.getChildFile ("samples/a.wav"), 0.2, 220.0);
    phazite::test::writeSound (kit.getChildFile ("B.WAV"), 0.1, 440.0);
    phazite::test::writeSound (temp.folder.getChildFile ("outside.wav"), 0.1, 440.0);
    REQUIRE (kit.getChildFile ("noise.wav").replaceWithText ("not a sound"));
    const auto main = kit.getChildFile ("Fuzz.sfz");
    const auto song = phazite::createSong (temp.folder.getChildFile ("Song.phazite"));
    const juce::String instrument ("Library/Drums/Kit/Fuzz.sfz"); // as a sampler names it, from the song's folder
    OpensWithin opens (library);

    std::vector<juce::MemoryBlock> seeds;

    for (const auto* text : { "<region> sample=samples/a.wav lokey=0 hikey=60 loop_mode=loop_continuous\n"
                              "<region> sample=b.wav lokey=61 group=2 off_by=3 trigger=release\n"
                              "<region> sample=noise.wav <region> sample=../Kit/samples/A.WAV offset=99999 end=10\n",
                              "<group> seq_length=3 lorand=0.2 hirand=0.9 <region> sample=samples\\a.wav seq_position=2 "
                              "pitch_keycenter=sample loop_start=10 loop_end=4000 group=3 off_by=2\n"
                              "<region> sample=missing.wav <region> sample=SAMPLES/A.wav loop_mode=loop_sustain\n",
                              "<region> sample=../../../outside.wav <region> sample=../../../Library/Drums/Kit/B.wav\n" })
        seeds.emplace_back (text, std::strlen (text));

    for (const auto& text : getSfzTestTexts())
        seeds.emplace_back (text.main.data(), text.main.size());

    fuzz::run ("SFZ instruments loaded", seeds, fuzz::Shape::bytes, 100,
               [&] (const juce::MemoryBlock& input) -> std::string
               {
                   if (! main.replaceWithData (input.getData(), input.getSize()))
                       return "the instrument couldn't be written";

                   phazite::devices::Sampler sampler;
                   phazite::loadSamplerInstrument (sampler, *song, instrument, true);

                   if (opens.outside.load() != 0)
                       return "the load opened a file outside the instrument's tree";

                   return checkLoadedInstrument (sampler);
               });
}

TEST_CASE ("Fuzz: an SFZ instrument's sound files, their headers and smpl chunks damaged, load as recordings that hold together, "
           "or none")
{
    // The instrument's text stays; what it names is damaged: a looped recording with its own note (its smpl chunk) and one
    // without, written by JUCE's writer as a recording tool would, then each round's bytes written over the first.
    phazite::test::TemporaryFolder temp;
    const auto library = temp.folder.getChildFile ("Library");
    const auto kit = library.getChildFile ("Piano/Kit");
    const auto damaged = kit.getChildFile ("samples/a.wav");
    REQUIRE (damaged.getParentDirectory().createDirectory().wasOk());
    phazite::test::writeSound (kit.getChildFile ("b.wav"), 0.05, 440.0);
    REQUIRE (kit.getChildFile ("Fuzz.sfz")
                 .replaceWithText ("<region> sample=samples/a.wav lokey=0 hikey=60 pitch_keycenter=sample\n"
                                   "<region> sample=samples/a.wav lokey=61 hikey=99 loop_mode=loop_continuous end=100000\n"
                                   "<region> sample=b.wav key=100 loop_mode=loop_sustain loop_start=0 loop_end=500\n"));
    const auto song = phazite::createSong (temp.folder.getChildFile ("Song.phazite"));
    const juce::String instrument ("Library/Piano/Kit/Fuzz.sfz"); // as a sampler names it, from the song's folder
    OpensWithin opens (library);

    std::vector<juce::MemoryBlock> seeds;

    for (const auto withChunk : { true, false })
    {
        juce::AudioBuffer<float> buffer (1, 2205);

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            buffer.setSample (0, i, 0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * 441.0 * i / 44100.0));

        std::unordered_map<juce::String, juce::String> metadata;

        if (withChunk)
        {
            metadata["MidiUnityNote"] = "64";
            metadata["NumSampleLoops"] = "1";
            metadata["Loop0Type"] = "0";
            metadata["Loop0Start"] = "100";
            metadata["Loop0End"] = "1099";
        }

        juce::MemoryBlock bytes;
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::MemoryOutputStream> (bytes, false);
        auto writer = juce::WavAudioFormat().createWriterFor (
            stream,
            juce::AudioFormatWriterOptions {}.withSampleRate (44100.0).withNumChannels (1).withBitsPerSample (16).withMetadataValues (
                metadata));
        REQUIRE (writer != nullptr);
        writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
        writer.reset();
        seeds.push_back (std::move (bytes));
    }

    fuzz::run ("SFZ instruments' sound files", seeds, fuzz::Shape::bytes, 150,
               [&] (const juce::MemoryBlock& input) -> std::string
               {
                   if (! damaged.replaceWithData (input.getData(), input.getSize()))
                       return "the recording couldn't be written";

                   phazite::devices::Sampler sampler;
                   phazite::loadSamplerInstrument (sampler, *song, instrument, true);

                   if (opens.outside.load() != 0)
                       return "the load opened a file outside the instrument's tree";

                   return checkLoadedInstrument (sampler);
               });
}

TEST_CASE ("Fuzz: an SFZ instrument's long recording, read from disk as it plays, damaged on the disk after it loaded, gives its "
           "samples or ends, never past what its file holds")
{
    // A recording long enough to be read from disk as it plays (engine/audio/RecordingFile.h), loaded whole and sound; then
    // each round's bytes written over its file, as a file changed, cut short or ruined under a song that plays it; then every
    // sample of it asked for, as a render's voice asks (what it lacks read from the disk there and then). What the reader
    // promises: a file that opens again as it was (its channels and rate, at least as long) gives, sample for sample, what
    // a whole read of the file as it is now gives (as sound: devices::soundOf()), where it is read in pieces of a format
    // that reads a place again the same; one that doesn't open so gives nothing. Each run given is the length asked at
    // most, and sound: those two can't fail as the code is (soundOf() makes every sample a number, and a run is cut to what
    // is asked by construction), which leaves them a net for crashes and assertions.
    phazite::test::TemporaryFolder temp;
    const auto library = temp.folder.getChildFile ("Library");
    const auto kit = library.getChildFile ("Piano/Kit");
    const auto recording = kit.getChildFile ("samples/long.wav");
    REQUIRE (recording.getParentDirectory().createDirectory());
    REQUIRE (kit.getChildFile ("Long.sfz").replaceWithText ("<region> sample=samples/long.wav key=60 pitch_keycenter=60\n"));
    const auto song = phazite::createSong (temp.folder.getChildFile ("Song.phazite"));
    const juce::String instrument ("Library/Piano/Kit/Long.sfz");

    const auto writeLong = [] (bool withChunk, int bits)
    {
        juce::AudioBuffer<float> buffer (2, 60000); // past twice its head of 3 chunks
        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < buffer.getNumSamples(); ++i)
                buffer.setSample (channel, i,
                                  0.5f * (float) std::sin (juce::MathConstants<double>::twoPi * (441.0 + channel) * i / 44100.0));

        std::unordered_map<juce::String, juce::String> metadata;

        if (withChunk)
        {
            metadata["MidiUnityNote"] = "60";
            metadata["NumSampleLoops"] = "1";
            metadata["Loop0Type"] = "0";
            metadata["Loop0Start"] = "30000";
            metadata["Loop0End"] = "50000";
        }

        juce::MemoryBlock bytes;
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::MemoryOutputStream> (bytes, false);
        auto writer = juce::WavAudioFormat().createWriterFor (
            stream,
            juce::AudioFormatWriterOptions {}.withSampleRate (44100.0).withNumChannels (2).withBitsPerSample (bits).withMetadataValues (
                metadata));
        REQUIRE (writer != nullptr);
        writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
        writer.reset();
        return bytes;
    };

    const auto sound = writeLong (true, 16);
    std::vector<juce::MemoryBlock> seeds { sound, writeLong (false, 24) };

    fuzz::run (
        "SFZ instruments' recordings read from disk", seeds, fuzz::Shape::bytes, 60,
        [&] (const juce::MemoryBlock& input) -> std::string
        {
            if (! recording.replaceWithData (sound.getData(), sound.getSize()))
                return "the recording couldn't be written";

            phazite::devices::Sampler sampler;
            phazite::loadSamplerInstrument (sampler, *song, instrument, true);
            const auto* loaded = sampler.getInstrument();

            if (loaded == nullptr || loaded->getSources().size() != 1)
                return "the sound recording didn't load";

            if (dynamic_cast<const phazite::engine::RecordingFile*> (loaded->getSources()[0].get()) == nullptr)
                return "the long recording isn't read from disk";

            if (! recording.replaceWithData (input.getData(), input.getSize()))
                return "the damaged recording couldn't be written";

            // The file as it is now, read whole as the recording's reader reads it, if it opens as it was.
            auto& source = *loaded->getSources()[0];
            const auto length = source.getLength();
            auto opensAsItWas = false;
            std::optional<juce::AudioBuffer<float>> whole;

            if (auto opened = phazite::makeAudioReader (recording))
            {
                const auto now = phazite::makeSampleReader (std::move (opened));
                opensAsItWas = juce::jlimit (1, 2, now->getNumChannels()) == source.getNumChannels()
                               && juce::exactlyEqual (now->getSampleRate(), source.getSampleRate()) && now->getLength() >= length;

                if (juce::AudioBuffer<float> samples (source.getNumChannels(), (int) length);
                    opensAsItWas && now->readsAgainTheSame() && now->read (samples, 0, (int) length))
                    whole = std::move (samples);
            }

            for (int channel = 0; channel < source.getNumChannels(); ++channel)
            {
                for (std::int64_t at = 0; at < source.getLength();)
                {
                    const auto asked = (int) std::min<std::int64_t> (5000, source.getLength() - at);
                    auto count = asked;
                    const auto* samples = source.getSamples (channel, at, count);

                    if (samples == nullptr)
                        break; // its file no longer what it was: nothing from here on

                    if (! opensAsItWas)
                        return "a file that no longer opens as it was gave samples";

                    if (count < 1 || count > asked)
                        return "a run longer than asked, or empty";

                    for (int i = 0; i < count; ++i)
                    {
                        if (! std::isfinite (samples[i]))
                            return "a sample that isn't a number";

                        if (whole.has_value()
                            && ! juce::exactlyEqual (samples[i], phazite::devices::soundOf (whole->getSample (channel, (int) at + i))))
                            return "a sample other than the file's own there";
                    }

                    at += count;
                }
            }

            return {};
        });
}

TEST_CASE ("Fuzz: an amp's capture is read into one that plays numbers, its texts and its rate within their limits, or refused with why")
{
    namespace amps = phazite::devices::amp;
    using phazite::test::makeCaptureText;

    // One of each network the Amp plays, one after another, at sizes and with every text; and the examples of the library that
    // plays them, but for the large ones, which take too long a round.
    const juce::String metadata = "{ \"name\": \"Plexi\", \"modeled_by\": \"Ada\", \"gear_make\": \"Works\", \"gear_model\": \"Mark I\", "
                                  "\"tone_type\": \"crunch\", \"loudness\": -18.5 }";
    const auto linear = phazite::test::makeLinearText ("48000", metadata), lstm = phazite::test::makeLstmText();
    const auto waveNet = phazite::test::makeWaveNetText (phazite::test::waveNetWeights, metadata);
    std::vector<juce::MemoryBlock> seeds;

    for (const auto& text : { linear, lstm, waveNet, makeCaptureText ("Sequential", "{ \"models\": [" + linear + ", " + lstm + "] }", 0),
                              makeCaptureText ("SlimmableContainer",
                                               "{ \"submodels\": [{ \"max_value\": 0.5, \"model\": " + lstm
                                                   + " }, { \"max_value\": 1.0, \"model\": " + waveNet + " }] }",
                                               0) })
        seeds.push_back (fuzz::toBlock (text));

    for (const auto& file : juce::File (juce::String (PHAZITE_NAM_EXAMPLES)).findChildFiles (juce::File::findFiles, false, "*.nam"))
        if (file.getSize() < 64 * 1024)
            seeds.push_back (readBytes (file));

    // Each seed is a capture as it is.
    for (const auto& seed : seeds)
        CHECK (amps::checkCapture (phazite::parseJson (seed.toString())).problem == amps::CaptureProblem::none);

    fuzz::run ("captures", seeds, fuzz::Shape::json, 300,
               [] (const juce::MemoryBlock& input) -> std::string
               {
                   // Checked first, for what the check says of it; and then read as a file is.
                   const auto* bytes = static_cast<const char*> (input.getData());
                   const auto size = (int) input.getSize();

                   if (size > 0 && juce::CharPointer_UTF8::isValidString (bytes, size))
                   {
                       const auto checked = amps::checkCapture (phazite::parseJson (juce::String::fromUTF8 (bytes, size)));

                       if (checked.problem == amps::CaptureProblem::none)
                       {
                           if (! checked.model.isObject())
                               return "a capture taken has no model";

                           if (const auto rate = checked.details.sampleRate; ! (rate >= 8000.0 && rate <= 384000.0))
                               return "a capture's rate is " + std::to_string (rate);

                           for (const auto& said :
                                { checked.details.name, checked.details.author, checked.details.gear, checked.details.tone })
                               if (said.length() > 401 || said.containsAnyOf ("\r\n"))
                                   return "a text of a capture's is longer than an editor shows";
                       }
                   }

                   const auto read = phazite::decodeCapture (input);

                   if ((read.capture == nullptr) == (read.problem == amps::CaptureProblem::none))
                       return "a capture and why there is none don't go together";

                   if (read.capture == nullptr)
                       return {};

                   // In the Amp: numbers alone come out, whatever its weights.
                   phazite::devices::Amp amp;
                   const auto values = phazite::test::probe::getDefaultValues (phazite::devices::Amp::info);
                   amp.setCapture (read.capture);
                   amp.takeValuesBeforePrepare (values);
                   amp.prepare (48000.0, 256);
                   auto sound = phazite::test::probe::makeNoise (512, 1);
                   phazite::test::playAmp (amp, values, sound, 256);
                   return phazite::test::probe::isFinite (sound) ? std::string() : "what a capture plays isn't a number";
               });
}

TEST_CASE ("Fuzz: a theme's token file is read into every colour, or refused with its mistake")
{
    std::vector<juce::MemoryBlock> seeds;

    for (const auto theme : phazite::ui::everyTheme)
        seeds.push_back (
            readBytes (getRepository().getChildFile ("resources/design").getChildFile (phazite::ui::getThemeFileName (theme))));

    fuzz::run ("theme files", seeds, fuzz::Shape::json, 300,
               [] (const juce::MemoryBlock& input) -> std::string
               {
                   if (! juce::CharPointer_UTF8::isValidString (static_cast<const char*> (input.getData()), (int) input.getSize()))
                       return {};

                   const auto reading = phazite::ui::readThemeFile (input.toString());

                   if (reading.colours.has_value() == reading.mistake.has_value())
                       return "a reading has its colours or its mistake, one of them";

                   if (reading.mistake.has_value() && reading.mistake->message.isEmpty())
                       return "a mistake says what it is";

                   if (reading.colours.has_value()
                       && (reading.colours->families.size() != std::size (phazite::ui::familyTokens)
                           || reading.colours->changes.size() != std::size (phazite::ui::changeTokens)
                           || reading.colours->tracks.size() != std::size (phazite::ui::trackTokens)))
                       return "a theme read has every family's, every change's and every track colour's colour";

                   return {};
               });
}

namespace
{
// The bytes of a short MP3, of LAME's.
juce::MemoryBlock makeMp3 (const juce::File& file, double sampleRate, int bitRate)
{
    juce::AudioBuffer<float> sound (2, 9000);

    for (int i = 0; i < sound.getNumSamples(); ++i)
        for (int c = 0; c < 2; ++c)
            sound.setSample (c, i, (i / 1500 % 2 == 0 ? 0.25f : 0.02f) * (float) std::sin ((0.05 + 0.03 * c) * i));

    file.deleteFile();
    const auto writer = phazite::Mp3Writer::create (file, sampleRate, bitRate);
    REQUIRE (writer != nullptr);
    REQUIRE (writer->writeFromAudioSampleBuffer (sound, 0, sound.getNumSamples()));
    REQUIRE (writer->finish());
    return readBytes (file);
}

// The bytes of two MP3s joined, without tags, with a silent stretch in mono between them.
juce::MemoryBlock makeMp3PartlyInMono (const juce::File& file)
{
    constexpr size_t frameBytes = 384; // of every frame at 48 kHz and 128 kbps
    const auto mp3 = makeMp3 (file, 48000.0, 128);
    const auto* bytes = static_cast<const char*> (mp3.getData());
    juce::MemoryOutputStream joined;
    joined.write (bytes + frameBytes, 5 * frameBytes);

    for (int i = 0; i < 8; ++i) // so many that a jump past them begins among them
    {
        joined.write (bytes, 3); // a frame's header, then in mono
        joined.writeByte ((char) (bytes[3] | 0xc0));
        joined.writeRepeatedByte (0, frameBytes - 4);
    }

    joined.write (bytes + frameBytes, mp3.getSize() - frameBytes);
    return joined.getMemoryBlock();
}
} // namespace

TEST_CASE ("Fuzz: a damaged MP3 is read to its end, no longer than its bytes can be, and the same however a place is reached")
{
    TemporaryFolder temporary;
    const auto file = temporary.folder.getChildFile ("Sound.mp3");
    const std::vector<juce::MemoryBlock> seeds { makeMp3 (file, 44100.0, 128), makeMp3 (file, 48000.0, 320), makeMp3 (file, 22050.0, 64),
                                                 makeMp3PartlyInMono (file) };

    fuzz::run ("MP3 files", seeds, fuzz::Shape::bytes, 300,
               [] (const juce::MemoryBlock& input) -> std::string
               {
                   std::unique_ptr<juce::AudioFormatReader> made (
                       juce::MP3AudioFormat().createReaderFor (std::make_unique<juce::MemoryInputStream> (input, false).release(), true));
                   const auto* asItWas = made.get();
                   const auto reader = phazite::readMp3InPlace (std::move (made));

                   if (reader == nullptr || reader.get() == asItWas) // no MP3, or one whose frames can't be made out
                       return {};

                   constexpr int samplesPerFrame = 1152, smallestFrame = 24;

                   if (reader->lengthInSamples < 0
                       || reader->lengthInSamples > ((juce::int64) input.getSize() / smallestFrame + 1) * samplesPerFrame)
                       return "a length its bytes can't hold: " + std::to_string (reader->lengthInSamples);

                   const auto length = (int) reader->lengthInSamples;
                   juce::AudioBuffer<float> whole (2, length), part (2, 1000);

                   if (! reader->read (&whole, 0, length, 0, true, true))
                       return "a read failed";

                   juce::Random random (2);

                   for (int i = 0; i < 20 && length > 0; ++i)
                   {
                       const auto start = random.nextInt (length);
                       const auto numSamples = std::min (part.getNumSamples(), length - start);

                       if (! reader->read (&part, 0, numSamples, start, true, true))
                           return "a read failed after a jump";

                       for (int c = 0; c < 2; ++c)
                           if (std::memcmp (part.getReadPointer (c), whole.getReadPointer (c, start), (size_t) numSamples * sizeof (float))
                               != 0)
                               return "other samples after a jump to " + std::to_string (start) + " of " + std::to_string (length);
                   }

                   return {};
               });
}

TEST_CASE ("Fuzz: a damaged M4A file is read to its end, no longer than its bytes can be, and the same however a place is reached, or "
           "refused with its reason")
{
    namespace m4a = phazite::test::m4a;
    using Pieces = m4a::Form::Pieces;
    juce::Random random (2701);
    std::vector<juce::MemoryBlock> seeds;

    // Short ones of both codings: the file's outline before the sound, after it, and in pieces with some of it each.
    const auto addAac = [&] (int rateIndex, int numChannels, const m4a::Form& form, const std::vector<m4a::Edit>& edits = {})
    {
        m4a::Track track { .description = m4a::describeAac (rateIndex, numChannels, form.version), .packets = {}, .edits = edits };

        for (const auto& packet : m4a::makeRandomAac (random, rateIndex, numChannels, 6))
            track.packets.push_back (m4a::writeAac (packet, rateIndex));

        if (form.sizes == m4a::Form::Sizes::oncePerPiece)
            m4a::makeEvenlyLong (track);

        seeds.push_back (m4a::makeFile ({ track }, form));
    };
    addAac (4, 2, { .gapNote = " 00000000 00000840 000001C0 0000000000000E00" }, { { 0.08, 2112 } });
    addAac (3, 1, { .pieces = Pieces::fromPiece });
    addAac (7, 2, { .pieces = Pieces::fromFile, .packetsInPiece = 2 });
    addAac (4, 1,
            { .pieces = Pieces::fromLast, .sizes = m4a::Form::Sizes::oncePerPiece, .length = m4a::Form::Length::inLong, .saysMore = true });
    addAac (4, 6, { .isOutlineLast = true, .sizes = m4a::Form::Sizes::inShort });

    const auto addLossless = [&] (const m4a::Lossless& lossless, const m4a::Form& form)
    {
        std::vector<std::vector<int>> samples ((size_t) lossless.numChannels);

        for (auto& channel : samples)
            for (int i = 0; i < 1500; ++i)
                channel.push_back ((int) std::lround (std::sin (0.05 * i) * (double) (1 << (lossless.bitsPerSample - 3)))
                                   + random.nextInt (i < 700 ? 5 : 500));

        seeds.push_back (m4a::makeFile ({ { .description = m4a::describeLossless (lossless, form.version),
                                            .packets = m4a::writeLossless (samples, lossless, random),
                                            .samplesPerPacket = lossless.samplesPerPacket,
                                            .samplesInLast = 1500 % lossless.samplesPerPacket } },
                                        form));
    };
    addLossless ({ .samplesPerPacket = 400 }, { .isOutlineLast = true });
    addLossless ({ .bitsPerSample = 24, .numChannels = 1, .samplesPerPacket = 400 }, { .hasFarPlaces = true, .version = 1 });

    const TemporaryFolder temporary;
    const auto file = temporary.folder.getChildFile ("Memo.m4a");

    fuzz::run ("M4A files", seeds, fuzz::Shape::bytes, 1000,
               [&file] (const juce::MemoryBlock& input) -> std::string
               {
                   if (! file.replaceWithData (input.getData(), input.getSize()))
                       return "a file that can't be written";

                   const auto reader = phazite::makeAudioReader (file);
                   const auto whyNot = phazite::findWhyNoSound (file, file.getFileName());

                   if (reader == nullptr)
                       return whyNot.contains (file.getFileName()) ? std::string() : "a file refused without its reason";

                   const auto length = reader->lengthInSamples;
                   const auto numChannels = (int) reader->numChannels;
                   constexpr int mostChannels = 6, mostInByte = 2048; // 16384 samples in 8 bytes

                   if (whyNot.isNotEmpty())
                       return "a reason why what can be read can't be: " + whyNot.toStdString();

                   if (numChannels < 1 || numChannels > mostChannels)
                       return std::to_string (numChannels) + " channels";

                   if (length <= 0 || length > (juce::int64) input.getSize() * mostInByte)
                       return "a length its bytes can't hold: " + std::to_string (length);

                   const auto read = [&reader, numChannels] (juce::int64 start, int numSamples)
                   {
                       std::vector<std::vector<int>> samples ((size_t) numChannels, std::vector<int> ((size_t) numSamples, 1));
                       std::vector<int*> channels;

                       for (auto& channel : samples)
                           channels.push_back (channel.data());

                       reader->read (channels.data(), numChannels, start, numSamples, false);
                       return samples;
                   };

                   // Its start, its end and places between, each read by itself and with what is before it.
                   juce::Random places (length);

                   for (int i = 0; i < 12; ++i)
                   {
                       constexpr int numSamples = 700;
                       const auto anywhere = std::min ((juce::int64) (places.nextDouble() * (double) length), length - 1);
                       const auto start = i == 0 ? 0 : i == 1 ? std::max<juce::int64> (0, length - 300) : anywhere;
                       const auto before = (int) std::min<juce::int64> (start, places.nextInt (3000));
                       const auto through = read (start - before, before + numSamples), alone = read (start, numSamples);

                       for (size_t channel = 0; channel < alone.size(); ++channel)
                           if (! std::equal (alone[channel].begin(), alone[channel].end(), through[channel].begin() + before))
                               return "other samples at " + std::to_string (start) + " of " + std::to_string (length)
                                      + " by themselves than after those before them";
                   }

                   return {};
               });
}

TEST_CASE ("Fuzz: what Phazite reads of an audio file without playing it is a length, a rate and loop data it can use")
{
    TemporaryFolder temporary;
    const auto folder = temporary.folder;
    std::vector<juce::MemoryBlock> seeds;

    // A WAV file with an acid chunk (a loop of 8 beats in A), an AIFF file and a FLAC file, each short.
    const auto write = [&] (juce::AudioFormat& format, const juce::String& name, const std::unordered_map<juce::String, juce::String>& data)
    {
        const auto file = folder.getChildFile (name);
        juce::AudioBuffer<float> sound (2, 2205);

        for (int i = 0; i < sound.getNumSamples(); ++i)
            for (int c = 0; c < 2; ++c)
                sound.setSample (c, i, 0.25f * (float) std::sin (0.05 * i));

        {
            std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
            const auto writer = format.createWriterFor (
                stream,
                juce::AudioFormatWriterOptions {}.withSampleRate (44100.0).withNumChannels (2).withBitsPerSample (16).withMetadataValues (
                    data));
            REQUIRE (writer != nullptr);
            writer->writeFromAudioSampleBuffer (sound, 0, sound.getNumSamples());
        }

        seeds.push_back (readBytes (file));
    };

    juce::WavAudioFormat wav;
    juce::AiffAudioFormat aiff;
    juce::FlacAudioFormat flac;
    write (wav, "Loop.wav",
           { { juce::WavAudioFormat::acidBeats, "8" },
             { juce::WavAudioFormat::acidOneShot, "0" },
             { juce::WavAudioFormat::acidRootSet, "1" },
             { juce::WavAudioFormat::acidRootNote, "57" } });
    write (aiff, "Sound.aif", {});
    write (flac, "Sound.flac", {});
    seeds.push_back (makeMp3 (folder.getChildFile ("Sound.mp3"), 44100.0, 128));

    // And WAV files whose headers say a rate no sound has: 10 MHz, and none.
    for (const auto rate : { 10000000u, 0u })
    {
        const auto file = folder.getChildFile ("Rate " + juce::String (rate) + ".wav");
        REQUIRE (folder.getChildFile ("Loop.wav").copyFileTo (file));
        phazite::test::writeWavRate (file, rate);
        seeds.push_back (readBytes (file));
    }

    fuzz::run ("audio file headers", seeds, fuzz::Shape::bytes, 400,
               [&] (const juce::MemoryBlock& input) -> std::string
               {
                   const auto* data = static_cast<const char*> (input.getData());
                   const auto starts = [&] (const std::string& magic)
                   { return input.getSize() >= magic.size() && std::memcmp (data, magic.data(), magic.size()) == 0; };
                   const auto* suffix = starts ("FORM") ? "aif" : starts ("fLaC") ? "flac" : starts ("\xff\xfb") ? "mp3" : "wav";
                   const auto file = folder.getChildFile ("Fuzzed").withFileExtension (suffix);
                   file.replaceWithData (input.getData(), input.getSize());
                   const auto info = phazite::getAudioFileInfo (file);
                   auto reader = phazite::makeAudioReader (file);
                   const auto readerRate = reader != nullptr ? reader->sampleRate : 44100.0;
                   const auto readerIsSound = reader == nullptr
                                              || (std::isfinite (readerRate) && readerRate > 0.0 && readerRate <= phazite::highestSampleRate
                                                  && reader->numChannels > 0 && reader->lengthInSamples >= 0);
                   reader = nullptr; // the file closed before it goes
                   file.deleteFile();

                   if (! readerIsSound)
                       return "a reader of what isn't sound: " + std::to_string (readerRate) + " Hz";

                   if (info.lengthInSamples < 0 || ! std::isfinite (info.sampleRate) || info.sampleRate < 0.0
                       || info.sampleRate > phazite::highestSampleRate || info.numChannels < 0 || ! std::isfinite (info.loopBeats)
                       || info.loopBeats < 0.0 || ! std::isfinite (info.getSeconds()))
                       return "a length, a rate or loop data that can't be: " + std::to_string (info.lengthInSamples) + " samples at "
                              + std::to_string (info.sampleRate) + ", " + std::to_string (info.loopBeats) + " beats";

                   if (info.key.has_value() && ! juce::isPositiveAndBelow (info.key->root, 12))
                       return "a key that isn't one";

                   return {};
               });

    // What Normalize and Quantize Audio read of the whole of one, in the background (known bug 123): a file that says it is
    // longer, or has more channels or a higher rate, than it can hold is read as far as it holds, to a peak and hits they
    // can use.
    fuzz::run ("audio files read whole", seeds, fuzz::Shape::bytes, 200,
               [&] (const juce::MemoryBlock& input) -> std::string
               {
                   const auto* data = static_cast<const char*> (input.getData());
                   const auto starts = [&] (const char* magic) { return input.getSize() >= 4 && std::memcmp (data, magic, 4) == 0; };
                   const auto file = folder.getChildFile (starts ("FORM") ? "Whole.aif" : starts ("fLaC") ? "Whole.flac" : "Whole.wav");
                   file.replaceWithData (input.getData(), input.getSize());
                   const auto peak = phazite::readPeak (file, { 0.0, 30.0 }, nullptr, nullptr).peak;
                   const auto hits = phazite::Transients::analyse (file);
                   file.deleteFile();

                   if (peak.has_value() && (! std::isfinite (*peak) || *peak < 0.0f))
                       return "a peak that can't be: " + std::to_string (*peak);

                   if (! hits.has_value())
                       return "hits that stopped without being asked to";

                   for (size_t i = 0; i < hits->size(); ++i)
                       if (! std::isfinite ((*hits)[i]) || (*hits)[i] < 0.0 || (i > 0 && (*hits)[i] < (*hits)[i - 1]))
                           return "hits out of time or order";

                   return {};
               });
}

TEST_CASE ("Fuzz: what a take wrote down before a crash, and its sound files, come back as a song that holds together, or not at all")
{
    // A take of a track's notes and of an input, round a looped range from before it, as a crash leaves it: its journal and its
    // sound file, whose header says less than it holds.
    using phazite::test::EnginePlayback;
    phazite::test::TestSong song;
    const auto voice = song.addTrack ("Voice");
    song.setTempo (120.0);
    song.setSwitch ("transport.metronome", true);
    song.setSwitch ("transport.countIn", false);
    song.setInstrument (song.firstTrack, phazite::devices::Synth::typeID);
    phazite::setTrackInput (song.context, voice, "1");
    phazite::setArmed (song.context, voice, true);
    phazite::loopBeatRange (*phazite::findSong (song.context), 0.5, 1.0);
    song.context.getSongHistory()->clear();

    const auto& project = song.getProject();
    const auto audio = project.getAudioFolder();
    auto& session = *phazite::getSession (song.context);
    juce::MemoryBlock journal, sound;
    juce::File journalFile, soundFile;

    {
        EnginePlayback playback { EnginePlayback::Input::loopback };
        auto& host = phazite::getPlaybackHost (phazite::test::getEngineContext());
        const auto send = [&] (const juce::MidiMessage& message)
        { host.getEngine().playLive ((std::int64_t) song.firstTrack.getRaw(), *phazite::engine::toNoteEvent (message, 0)); };
        phazite::routeLiveMidiInput (*phazite::findSong (song.context)); // onto the track with an instrument
        playback.play (0.01);
        phazite::startRecording (*phazite::findSong (song.context));

        for (const auto pitch : { 60, 64 })
        {
            playback.play (0.1);
            send (juce::MidiMessage::noteOn (1, pitch, 0.8f));
            send (juce::MidiMessage::controllerEvent (1, 64, 127));
            playback.play (0.1);
            send (juce::MidiMessage::noteOff (1, pitch));
            send (juce::MidiMessage::pitchWheel (1, 9000 + pitch));
        }

        REQUIRE (phazite::isRecording (song.context));
        session.writeJournalNow();
        const auto journals = phazite::Project::findTakeJournals (project.getFile());
        const auto sounds = audio.findChildFiles (juce::File::findFiles, false);
        REQUIRE (journals.size() == 1);
        REQUIRE (sounds.size() == 1);
        journalFile = journals.front();
        soundFile = sounds.getFirst();
        REQUIRE (phazite::test::dispatchMessagesUntil (
            [&] { return soundFile.getSize() >= 104 + 3 * host.getEngine().getRecording()->getLength(); }));
        journal = readBytes (journalFile);
        sound = readBytes (soundFile);
        phazite::stopPlaying (*phazite::findSong (song.context));
        phazite::undo (*phazite::findSong (song.context));
    }

    // Its files as they are given, and what comes back of them; then all of it gone again.
    const auto recover = [&] (const juce::MemoryBlock& journalBytes, const juce::MemoryBlock& soundBytes)
    {
        const auto written = journalFile.replaceWithData (journalBytes.getData(), journalBytes.getSize())
                             && soundFile.replaceWithData (soundBytes.getData(), soundBytes.getSize());
        auto& opened = *phazite::findSong (song.context);
        const auto back = phazite::recoverTakes (session, opened.getIDCount());
        auto problems = fuzz::joinProblems (findSongProblems (opened));

        // Whatever the journal says, a sound file that holds any stays: this one, whose journal may name another.
        if (problems.empty() && written && (! soundFile.existsAsFile() || soundFile.getSize() < (juce::int64) soundBytes.getSize()))
            problems = "the sound file gone, or shorter";

        if (problems.empty() && back.tracks.isEmpty() == song.context.getSongHistory()->canUndo())
            problems = "tracks named without a step, or a step without them";

        while (song.context.getSongHistory()->canUndo())
            phazite::undo (opened);

        song.context.getSongHistory()->clear();
        soundFile.deleteFile();

        for (const auto& left : phazite::Project::findTakeJournals (project.getFile()))
            left.deleteFile();

        return std::pair (written ? back.tracks.size() : -1, problems);
    };

    const auto [tracks, problems] = recover (journal, sound);
    CHECK (tracks == 2);
    CHECK (problems == std::string());

    fuzz::runRounds ("takes cut off", 300,
                     [&] (fuzz::Mutator& mutator, juce::MemoryBlock& fed) -> std::string
                     {
                         // Mostly the journal: as its lines say other things, or as bytes. Else the sound's first ones.
                         const auto what = mutator.random.nextInt (8);

                         if (what > 0)
                         {
                             fed = mutator.mutate (journal, what > 2 ? fuzz::Shape::json : fuzz::Shape::bytes);
                             return recover (fed, sound).second;
                         }

                         juce::MemoryBlock header (sound.getData(), 200);
                         fed = mutator.mutateBytes (header);
                         auto whole = fed;
                         whole.append (juce::addBytesToPointer (sound.getData(), 200), sound.getSize() - 200);
                         return recover (journal, whole).second;
                     });

    // The header alone: what is put right is its two lengths and a byte at the end, once.
    TemporaryFolder temporary;
    const auto file = temporary.folder.getChildFile ("Fuzzed.wav");
    fuzz::run ("takes' sound files", { juce::MemoryBlock (sound.getData(), 1001) }, fuzz::Shape::bytes, 400,
               [&] (const juce::MemoryBlock& input) -> std::string
               {
                   if (! file.replaceWithData (input.getData(), input.getSize()))
                       return {};

                   const auto told = phazite::mendWavFile (file);
                   const auto mended = readBytes (file);
                   const auto same = std::min (input.getSize(), mended.getSize());
                   auto changed = 0;

                   for (std::size_t i = 0; i < same; ++i)
                       changed += input[i] != mended[i] ? 1 : 0;

                   if (mended.getSize() < input.getSize() || mended.getSize() > input.getSize() + 1 || changed > 16)
                       return "more changed than its lengths: " + std::to_string (changed) + " bytes";

                   if (told.state != phazite::TakeSound::State::plays && (told.frames != 0 || ! (mended == input)))
                       return "a file that isn't a take's changed, or plays";

                   if (told.frames < 0 || told.frames * 3 > (std::int64_t) input.getSize())
                       return "frames it can't hold: " + std::to_string (told.frames);

                   if (phazite::mendWavFile (file) != told || ! (readBytes (file) == mended))
                       return "mended twice, it changed again";

                   return {};
               });
}

TEST_CASE ("Fuzz: a model's file is read into Basic Pitch's network, or refused")
{
    // The stand-in's file, and one with a single number in each of its tables, where nearly every byte damaged is one that says
    // what is where.
    const auto tables = makeStandInTables();
    auto small = tables;
    size_t numbers = 0;

    for (auto& table : small)
    {
        numbers += table.values.size();
        table.sizes = { 1 };
        table.values.resize (1);
    }

    fuzz::run ("model files", { makeModelFile (tables), makeModelFile (small) }, fuzz::Shape::bytes, 600,
               [numbers] (const juce::MemoryBlock& input) -> std::string
               {
                   if (phazite::basicPitch::Network::read (input) != nullptr && input.getSize() < numbers * sizeof (float))
                       return "a network with more numbers than the file holds";

                   return {};
               });
}

TEST_CASE ("Fuzz: the catalogue of free plug-ins is read into entries Phazite can offer, each whole, or left out")
{
    std::vector<juce::MemoryBlock> seeds { readBytes (getRepository().getChildFile ("resources/catalogue/catalogue.json")) };
    REQUIRE (seeds.front().getSize() > 0);

    fuzz::run ("catalogue", seeds, fuzz::Shape::json, 300,
               [] (const juce::MemoryBlock& input) -> std::string
               {
                   // A file of bytes, as the app reads it beside itself: text that isn't UTF-8 holds no catalogue.
                   if (! juce::CharPointer_UTF8::isValidString (static_cast<const char*> (input.getData()), (int) input.getSize()))
                       return {};

                   const auto catalogue = phazite::readCatalogue (input.toString());

                   if ((int) catalogue.entries.size() > phazite::maxCatalogueEntries)
                       return "no more entries than the limit";

                   if (catalogue.leftOut < 0 || (catalogue.leftOut > 0 && catalogue.problems.isEmpty()))
                       return "what is left out is said";

                   std::set<juce::String> ids;

                   for (const auto& entry : catalogue.entries)
                   {
                       if (! phazite::isCatalogueId (entry.id) || ! ids.insert (entry.id).second)
                           return "each entry has an id of its own";

                       for (const auto* text : { &entry.name, &entry.maker, &entry.what, &entry.licence, &entry.version, &entry.note })
                           if (! phazite::isCatalogueText (*text, false))
                               return "every text keeps the rules";

                       if (entry.name.isEmpty() || entry.homepage.isEmpty() || entry.licenceUrl.isEmpty())
                           return "every entry has a name, a page and its licence's page";

                       const auto installs = entry.kind == phazite::CatalogueEntry::Kind::plugin;

                       if ((entry.kind == phazite::CatalogueEntry::Kind::link) != entry.archives.empty())
                           return "a link has no archive, and what Phazite installs has one";

                       for (const auto& archive : entry.archives)
                       {
                           if (! phazite::isArchiveAddress (archive.url.toString (true)) || ! phazite::isSha256 (archive.sha256))
                               return "an archive is downloaded from where the rules allow, and checked by its SHA-256";

                           if (archive.size <= 0 || archive.size > phazite::maxCatalogueArchive)
                               return "an archive's size is within the limit";

                           if (archive.plugins.isEmpty() == installs || archive.plugins.size() > phazite::maxCatalogueArchivePlugins)
                               return "a plug-in's archive holds a plug-in or more, within the limit, and a sound pack's none";

                           for (const auto& path : archive.plugins)
                               if (phazite::readArchivePath (path) != std::optional<juce::String> (path))
                                   return "every path inside an archive keeps the rules";
                       }
                   }

                   return {};
               });
}

TEST_CASE ("Fuzz: an installed entry's record (installed.json) is read as what is installed, each plug-in a name in its folder, "
           "or as nothing")
{
    TemporaryFolder temp;
    const auto folder = temp.folder.getChildFile ("test-plugin");
    REQUIRE (folder.createDirectory().wasOk());

    // As an install writes it.
    const juce::String written = "{\"id\": \"test-plugin\", \"version\": \"1.0\", \"sha256\": \"" + juce::String::repeatedString ("0f", 32)
                                 + "\", \"plugins\": [\"Test Plugin.vst3\", \"Other.vst3\"]}";
    std::vector<juce::MemoryBlock> seeds { juce::MemoryBlock (written.toRawUTF8(), written.getNumBytesAsUTF8()) };
    REQUIRE (folder.getChildFile ("installed.json").replaceWithText (written));
    REQUIRE (phazite::PluginInstalls::readInstalled (folder).has_value());

    fuzz::run ("installed record", seeds, fuzz::Shape::json, 300,
               [&folder] (const juce::MemoryBlock& input) -> std::string
               {
                   if (! folder.getChildFile ("installed.json").replaceWithData (input.getData(), input.getSize()))
                       return "the record is written";

                   const auto read = phazite::PluginInstalls::readInstalled (folder);

                   if (! read.has_value())
                       return {};

                   if (read->id != "test-plugin" || ! phazite::isSha256 (read->sha256) || ! phazite::isCatalogueText (read->version, true))
                       return "a record read is of its folder's entry, with a version and an archive's SHA-256";

                   if (read->plugins.isEmpty() || read->plugins.size() > phazite::maxCatalogueArchivePlugins)
                       return "a record names a plug-in or more, within the limit";

                   for (const auto& plugin : read->plugins)
                       if (plugin.containsAnyOf ("/\\:") || ! plugin.endsWithIgnoreCase (".vst3")
                           || folder.getChildFile (plugin).getParentDirectory() != folder)
                           return "each plug-in is a name in its folder, never a path out of it";

                   return {};
               });
}

TEST_CASE ("Fuzz: a plug-in's archive is unpacked into the folder it is given, or refused, and nothing lands outside it")
{
    TemporaryFolder temp;
    const auto zipFile = temp.folder.getChildFile ("Release.zip");
    const auto into = temp.folder.getChildFile ("Into");
    const phazite::CatalogueArchive archive { .platform = phazite::getThisPlatform(),
                                              .url = juce::URL (zipFile),
                                              .size = 0,
                                              .sha256 = {},
                                              .plugins = { "Test/VST3/Test Plugin.vst3", "Test/VST3/Other.vst3" },
                                              .licenceFile = "Test/LICENSE" };
    const phazite::UnpackLimits limits { .maxEntries = 100, .maxBytes = 1 << 20 };

    // The release, and the release with what the unpacker's tests refuse in it, so that rounds start near each refusal: a
    // name that climbs out, a link, two files of one name, an entry that holds more than it says (stored and deflated).
    const auto withItem = [] (ZipItem item)
    {
        auto items = makeReleaseItems();
        items.push_back (std::move (item));
        return makeZip (items);
    };

    const auto holdingMore = [] (bool deflated)
    {
        auto items = makeReleaseItems();

        for (auto& item : items)
        {
            if (item.name == "Test/LICENSE")
            {
                item.data = textBytes (juce::String::repeatedString ("more than it says ", 50));
                item.deflated = deflated;
                item.declaredSize = 10;
            }
        }

        return makeZip (items);
    };

    std::vector<juce::MemoryBlock> seeds { makeZip (makeReleaseItems()),
                                           withItem ({ .name = "Test/../../Evil.txt", .data = textBytes ("x") }),
                                           withItem ({ .name = "Test/Link", .data = textBytes ("../../Evil"), .link = true }),
                                           withItem ({ .name = "test/license", .data = textBytes ("again") }),
                                           holdingMore (false),
                                           holdingMore (true) };

    fuzz::run ("plug-in archive", seeds, fuzz::Shape::bytes, 300,
               [&] (const juce::MemoryBlock& input) -> std::string
               {
                   // An empty input is no file: replaceWithData() deletes it.
                   if (! into.deleteRecursively() || ! into.createDirectory().wasOk()
                       || ! zipFile.replaceWithData (input.getData(), input.getSize()))
                       return "the round's folder and zip are written";

                   {
                       // A damaged zip names dates that are none, which JUCE asserts against as its ZipFile reads them (in
                       // Debug builds; the unpacker never uses a date): expected here, while the zip is read, as in the
                       // DAWproject case. JUCE workaround T8 (docs/juce-workarounds.md).
                       const phazite::test::ExpectedAssertion ofZipDates ("juce_Time.cpp:170-175");
                       juce::ZipFile zip (zipFile);
                       const auto checked = phazite::checkArchive (zip, archive, limits);
                       const auto unpacked = phazite::unpackArchive (zip, archive, into, {}, limits);

                       if (checked.failed() && unpacked.wasOk())
                           return "what the check of its list refuses, the unpacking refuses too";
                   }

                   // Nothing beside the folder, and inside it only files and folders, none of them a link, within the limit.
                   for (const auto& beside : temp.folder.findChildFiles (juce::File::findFilesAndDirectories, false))
                       if (beside != zipFile && beside != into)
                           return "nothing lands beside the folder it unpacks into";

                   juce::int64 written = 0;

                   for (const auto& each : juce::RangedDirectoryIterator (into, true, "*", juce::File::findFilesAndDirectories))
                   {
                       const auto file = each.getFile();

                       if (! file.isAChildOf (into) || file.isSymbolicLink())
                           return "everything it writes is a file or a folder inside the folder";

                       if (! each.isDirectory())
                           written += file.getSize();
                   }

                   if (written > limits.maxBytes)
                       return "no more is written than the limit";

                   return {};
               });
}

//==============================================================================
namespace
{
// A server of the protocol as AI Control's, for the fuzzer: a tool of each kind of parameter, calls that give back what they
// were given, at the port and with the token below, and a session begun.
struct FuzzedMcp
{
    FuzzedMcp()
    {
        using Kind = phazite::CommandValue::Kind;
        registry.add ({ .id = "track.setMute",
                        .name = "Mute Track",
                        .description = "Mutes a track.",
                        .perform = [] {},
                        .parameters = { { .name = "track", .kind = Kind::integer, .required = true, .minimum = 1.0 },
                                        { .name = "on", .kind = Kind::boolean },
                                        { .name = "notes", .kind = Kind::list, .parts = { { .name = "note", .kind = Kind::number } } } },
                        .assistant = phazite::AssistantTools::small });
        server.setPort (port);
        server.setToken (token);
        beginSession();
    }

    void beginSession()
    {
        phazite::HttpRequest begin;
        begin.method = "POST";
        begin.target = "/mcp";
        begin.headers = getHeaders();
        begin.body =
            R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25","clientInfo":{"name":"Fuzz"}}})";
        session = server.handle (begin).getHeader ("Mcp-Session-Id").value_or (juce::String());
    }

    std::vector<std::pair<juce::String, juce::String>> getHeaders() const
    {
        return { { "host", "127.0.0.1:" + juce::String (port) }, { "authorization", "Bearer " + token } };
    }

    // What an answer must be: a status the server gives, and JSON where it has a body.
    static std::string check (const phazite::HttpResponse& response)
    {
        static const std::set<int> statuses { 200, 202, 400, 401, 403, 404, 405 };

        if (statuses.count (response.status) == 0)
            return "an answer's status is one the server gives";

        // A refusal for where it comes from says, as text, where Phazite answers; every other body is JSON.
        if (response.status == 403)
            return response.getHeader ("Content-Type").value_or (juce::String()).startsWith ("text/plain") && response.close
                       ? std::string()
                       : "a 403 says where Phazite answers, as text, and closes";

        if (! response.body.empty() && ! phazite::readJson (response.body).value.has_value())
            return "an answer's body is JSON";

        if ((response.status == 401 || response.status == 404) && ! response.close)
            return "a refusal for the token or the path closes its connection";

        return {};
    }

    static constexpr int port = 4830;
    const juce::String token = juce::String::repeatedString ("0123456789abcdef", 4); // a token of the right form, for the fuzzer
    phazite::CommandRegistry registry;
    phazite::McpServer server {
        [this]
        { return std::make_shared<const std::vector<phazite::AiTool>> (phazite::makeAiTools (registry, phazite::AiToolSet::small)); },
        [] (const phazite::AiClient&, const phazite::AiTool&, const phazite::CommandValue& arguments)
        { return phazite::CommandResult::success (arguments); }
    };
    juce::String session;
};
} // namespace

TEST_CASE ("Fuzz: AI Control's reader of HTTP requests reads a request within its limits, or refuses it with its status, and "
           "the protocol's server answers what it reads")
{
    FuzzedMcp mcp;
    REQUIRE (mcp.session.isNotEmpty());

    const auto head = "Host: 127.0.0.1:4830\r\nAuthorization: Bearer " + mcp.token.toStdString()
                      + "\r\nMcp-Session-Id: " + mcp.session.toStdString() + "\r\nMCP-Protocol-Version: 2025-11-25\r\n";
    const std::string call =
        R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"track_set_mute","arguments":{"track":3,"notes":[1.5]}}})";
    const std::string initialize =
        R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"LM Studio","version":"0.4"}}})";

    std::vector<juce::MemoryBlock> seeds;

    for (const auto& request :
         { "POST /mcp HTTP/1.1\r\n" + head + "Content-Type: application/json\r\nContent-Length: " + std::to_string (initialize.size())
               + "\r\n\r\n" + initialize,
           "POST /mcp HTTP/1.1\r\n" + head + "Transfer-Encoding: chunked\r\n\r\n10\r\n" + call.substr (0, 16) + "\r\n"
               + juce::String::toHexString ((int) call.size() - 16).toStdString() + ";x=y\r\n" + call.substr (16) + "\r\n0\r\nT: 1\r\n\r\n",
           "GET /mcp HTTP/1.1\r\n" + head + "Connection: close\r\n\r\n", "DELETE /mcp?x HTTP/1.0\r\n" + head + "\r\n" })
        seeds.push_back (fuzz::toBlock (juce::String (request)));

    const phazite::HttpLimits limits;
    const std::set<int> refusals { 400, 411, 413, 414, 431, 501, 505 };

    fuzz::run ("HTTP requests", seeds, fuzz::Shape::bytes, 600,
               [&] (const juce::MemoryBlock& input) -> std::string
               {
                   const std::string_view bytes (static_cast<const char*> (input.getData()), input.getSize());
                   const auto parsed = phazite::parseHttpRequest (bytes, limits);

                   // Read in pieces as a connection reads them (a cut every few bytes, by the input's size), the reader
                   // going on from where it stopped: the same outcome, and the same request.
                   {
                       phazite::HttpReader reader (limits);
                       std::string buffer;
                       std::size_t wanted = 0;
                       phazite::HttpParse pieces;
                       const auto step = 1 + bytes.size() % 13;

                       for (std::size_t at = 0; at < bytes.size();)
                       {
                           const auto take = std::min (step, bytes.size() - at);
                           buffer.append (bytes.substr (at, take));
                           at += take;

                           if (buffer.size() < wanted && at < bytes.size())
                               continue;

                           pieces = reader.read (buffer);

                           if (pieces.outcome != phazite::HttpParse::Outcome::needMore)
                               break;

                           wanted = pieces.wanted;
                       }

                       if (! bytes.empty() && pieces.outcome != parsed.outcome)
                           return "read in pieces, a request is read as it is whole";

                       if (parsed.outcome == phazite::HttpParse::Outcome::request
                           && (pieces.used != parsed.used || pieces.request.body != parsed.request.body
                               || pieces.request.headers != parsed.request.headers || pieces.request.target != parsed.request.target))
                           return "read in pieces, a request is the one read whole";
                   }

                   switch (parsed.outcome)
                   {
                       case phazite::HttpParse::Outcome::refused:
                           return refusals.count (parsed.status) == 1 ? std::string() : "a refusal's status is one HTTP has for it";

                       case phazite::HttpParse::Outcome::needMore:
                           return parsed.wanted <= limits.maxHeadBytes * 3 + limits.maxBodyBytes
                                      ? std::string()
                                      : "it wants no more than a request may hold";

                       case phazite::HttpParse::Outcome::request:
                           break;
                   }

                   const auto& request = parsed.request;

                   if (parsed.used == 0 || parsed.used > bytes.size())
                       return "a request takes bytes it has";

                   if (request.body.size() > limits.maxBodyBytes || (int) request.headers.size() > limits.maxHeaders)
                       return "a request is within its limits";

                   for (const auto& [name, value] : request.headers)
                       if (name != name.toLowerCase() || name.isEmpty() || value.startsWithChar (' ') || value.endsWithChar (' ')
                           || value.startsWithChar ('\t') || value.endsWithChar ('\t'))
                           return "a header's name is in small letters and its value trimmed";

                   return FuzzedMcp::check (mcp.server.handle (request));
               });
}

TEST_CASE ("Fuzz: AI Control's server of the protocol answers any message, damaged as JSON, with a status it gives and a body "
           "of JSON")
{
    FuzzedMcp mcp;
    REQUIRE (mcp.session.isNotEmpty());

    std::vector<juce::MemoryBlock> seeds;

    for (
        const auto* message :
        { R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{"roots":{}},"clientInfo":{"name":"LM Studio","title":"LM Studio","version":"0.4"}}})",
          R"({"jsonrpc":"2.0","id":"call-7","method":"tools/call","params":{"name":"track_set_mute","arguments":{"track":3,"on":true,"notes":[1,2.5]}}})",
          R"({"jsonrpc":"2.0","id":2,"method":"tools/list","params":{"cursor":"x"}})",
          R"({"jsonrpc":"2.0","method":"notifications/initialized"})", R"({"jsonrpc":"2.0","id":4,"result":{}})" })
        seeds.push_back (fuzz::toBlock (message));

    fuzz::run ("MCP messages", seeds, fuzz::Shape::json, 600,
               [&] (const juce::MemoryBlock& input) -> std::string
               {
                   phazite::HttpRequest request;
                   request.method = "POST";
                   request.target = "/mcp";
                   request.headers = mcp.getHeaders();
                   request.headers.emplace_back ("mcp-session-id", mcp.session);
                   request.body.assign (static_cast<const char*> (input.getData()), input.getSize());
                   const auto problem = FuzzedMcp::check (mcp.server.handle (request));

                   // Damaged initializes begin sessions of their own, which would push the fuzzer's out: before they do, it
                   // begins again, so that the rounds after reach the methods.
                   if (mcp.server.countSessions() >= phazite::McpServer::maxSessions - 1)
                   {
                       mcp.server.endSessions();
                       mcp.beginSession();
                   }

                   return problem;
               });
}

TEST_CASE ("Fuzz: a server's answer over HTTP is read to the same end wherever its bytes are cut, its body never more than came")
{
    std::vector<juce::MemoryBlock> seeds;

    for (const auto* answer :
         { "HTTP/1.1 200 OK\r\nContent-Type: application/x-ndjson\r\nTransfer-Encoding: chunked\r\n\r\n10\r\n{\"done\":false}\r\n\r\n"
           "2;a=b\r\nhi\r\n0\r\nT: 1\r\n\r\n",
           "HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 429 Too Many Requests\r\nRetry-After: 7\r\nContent-Length: 9\r\n\r\nslow down",
           "HTTP/1.0 200 OK\r\nServer: a\r\n\r\n{\"models\":[]}\n" })
        seeds.push_back (fuzz::toBlock (answer));

    struct Outcome
    {
        int status = 0;
        std::string body {};
        juce::String retryAfter {};
        bool isOver = false;

        bool operator== (const Outcome&) const = default;
    };

    const auto readBySteps = [] (std::string_view bytes, std::size_t step)
    {
        phazite::HttpAnswerReader reader;
        Outcome outcome;

        for (; ! bytes.empty() && ! outcome.isOver; bytes.remove_prefix (std::min (step, bytes.size())))
            outcome.isOver = ! reader.read (bytes.substr (0, step),
                                            [&outcome] (std::string_view body)
                                            {
                                                outcome.body += body;
                                                return true;
                                            });

        outcome.status = reader.getStatus();
        outcome.retryAfter = reader.getHeader ("retry-after");
        return outcome;
    };

    fuzz::run ("HTTP answers", seeds, fuzz::Shape::bytes, 600,
               [&] (const juce::MemoryBlock& input) -> std::string
               {
                   const std::string_view bytes (static_cast<const char*> (input.getData()), input.getSize());
                   const auto whole = readBySteps (bytes, bytes.size());

                   if (whole != readBySteps (bytes, 1 + bytes.size() % 13))
                       return "an answer read otherwise where its bytes were cut";

                   if (whole.body.size() > bytes.size())
                       return "a body of more bytes than came";

                   if (whole.status != 0 && whole.status != 101 && whole.status < 200)
                       return "a status that says an answer is still to come";

                   return {};
               });
}

TEST_CASE ("Fuzz: a model's answer in each server's stream is read to the same end wherever it is cut, its calls each with "
           "arguments or why they can't run, and its server's words never show the key")
{
    using phazite::ChatProvider;
    using phazite::test::readAnswer;
    const juce::String key ("test-key-0123");

    for (const auto& [format, bytes] : phazite::test::chatStreams)
    {
        INFO ((int) format);
        const auto seed = fuzz::toBlock (juce::String::fromUTF8 (bytes->data(), (int) bytes->size()));

        const auto check = [format, &key] (const juce::MemoryBlock& input) -> std::string
        {
            const std::string_view stream { static_cast<const char*> (input.getData()), input.getSize() };
            const auto whole = readAnswer (format, stream);
            const auto cut = readAnswer (format, stream, { stream.size() / 3, stream.size() / 2 });

            if (whole.answer.end != cut.answer.end || whole.answer.text != cut.answer.text || whole.told != cut.told
                || whole.answer.calls.size() != cut.answer.calls.size() || whole.answer.error != cut.answer.error)
                return "an answer read otherwise where its bytes were cut";

            if (! whole.told.startsWith (whole.answer.text) && ! whole.answer.text.startsWith (whole.told))
                return "a text other than the one told as it came";

            for (const auto& call : whole.answer.calls)
                if (call.problem.isEmpty() && ! call.arguments.isRecord())
                    return "a call without arguments that says nothing of it";

            // The same bytes as a refusal's body, with the key in them.
            const phazite::ChatConnection asked { ChatProvider::other, "https://ai.example.com/v1", key, "a-model" };
            const auto said = phazite::describeChatFailure (asked, 400, std::string (stream) + key.toStdString(), {});

            if (said.isEmpty() || said.contains (key) || said.containsAnyOf ("\r\n"))
                return "a failure without words, on several lines or with the key: " + said.toStdString();

            return {};
        };

        fuzz::run ("a model's answer, its bytes", { seed }, fuzz::Shape::bytes, 300, check);
        fuzz::run ("a model's answer, its JSON", { seed }, fuzz::Shape::json, 300, check);
    }

    // What a server lists as its models: each with an ID and a name, or left out.
    const std::vector lists {
        fuzz::toBlock (
            R"({"models":[{"name":"qwen3:8b","model":"qwen3:8b","size":5},{"name":"big:cloud","remote_host":"https://ollama.com"}]})"),
        fuzz::toBlock (R"({"data":[{"id":"models/gemini-9","display_name":"Gemini 9","created":3},{"id":"gpt-9","created":2.5}]})")
    };

    fuzz::run ("a server's list of its models", lists, fuzz::Shape::json, 300,
               [] (const juce::MemoryBlock& input) -> std::string
               {
                   const auto read = phazite::readJson ({ static_cast<const char*> (input.getData()), input.getSize() });

                   if (read.value.has_value())
                       for (const auto provider : { ChatProvider::ollama, ChatProvider::lmStudio, ChatProvider::claude,
                                                    ChatProvider::openAi, ChatProvider::gemini, ChatProvider::other })
                           for (const auto& model : phazite::readChatModels (provider, *read.value))
                               if (model.id.isEmpty() || model.name.isEmpty())
                                   return "a model listed without an ID or a name";

                   return {};
               });
}

TEST_CASE ("Fuzz: the sharing server's answer is read as songs whose links are its own and whose words can be shown, or refused")
{
    const juce::String address ("https://share.example.com");
    const std::vector seeds {
        fuzz::toBlock (juce::String::fromUTF8 (
            R"({"most":25,"mostMixes":5,"links":[)"
            R"({"id":"Zk3-_xY7pQ2mN8bV5cT1wA","page":"https://share.example.com/s/Zk3-_xY7pQ2mN8bV5cT1wA","ends":1801092000000,)"
            R"("notes":4,"openNotes":1,"mixes":[{"number":3,"title":"Night Drive","version":"Louder drums","bytes":4021447,)"
            R"("made":1798500000000,"ends":1801092000000,"stems":8,"isReady":true},{"number":1,"title":"Night Drive",)"
            R"("version":"Mix","made":1798400000000,"ends":1800992000000,"stems":0,"isReady":true,"missing":[]}]},)"
            R"({"id":"a","page":"https://share.example.com/s/a","ends":2,"mixes":[{"number":1,"title":")"
            "\xc5\xbdlu\xc5\xa5 \xf0\x9f\x8e\xb9"
            R"(","version":"Mix","bytes":9,"made":1,"ends":2}]}]})")),
        fuzz::toBlock (R"({"id":"b","page":"https://share.example.com/s/b","ends":1801092000000,"mix":2,)"
                       R"("mixes":[{"number":2,"ends":3,"stems":2,"isReady":false,"missing":["sound","stems"]}],)"
                       R"("upload":{"method":"PUT","url":"https://share.example.com/api/v1/links/b/mixes/2/sound"},)"
                       R"("stemsUpload":{"method":"PUT","url":"https://share.example.com/api/v1/links/b/mixes/2/stems"}})"),
        fuzz::toBlock (R"({"most":25,"links":[]})")
    };

    fuzz::run ("the sharing server's answer", seeds, fuzz::Shape::json, 400,
               [&address] (const juce::MemoryBlock& input) -> std::string
               {
                   const std::string_view json { static_cast<const char*> (input.getData()), input.getSize() };
                   auto read = phazite::SharingServer::readLinks (json, address);

                   if (read.has_value() && (read->most < 0 || read->most > 1'000'000))
                       return "a count of songs that is none";

                   auto links = read.has_value() ? std::move (read->links) : std::vector<phazite::SharedLink>();

                   if (auto link = phazite::SharingServer::readLink (json, address))
                       links.push_back (*std::move (link));

                   // As this computer keeps a song's.
                   const auto kept = phazite::writeJson (phazite::SharingServer::writeLinks ({ .links = links }));
                   const auto written = phazite::SharingServer::readLinks (kept, address);

                   if (! written.has_value() || written->links != links)
                       return "links that aren't the same once they were written and read again";

                   const auto now = juce::Time::getCurrentTime();

                   for (const auto& link : links)
                   {
                       if (link.id.isEmpty() || link.id.containsAnyOf ("/.?#%:& ") || ! link.page.startsWith (address + "/"))
                           return "a link that leads elsewhere";

                       for (const auto& count : { link.notes, link.openNotes })
                           if (count.has_value() && (*count < 0 || *count > 1'000'000))
                               return "a count of notes that is none";

                       // The days, as the windows say them: none that Windows has no day for.
                       if (phazite::ui::describeEnd (link.ends, now).isEmpty() || link.ends.getYear() > 3000)
                           return "a day that no calendar has";

                       if (link.mixes.empty())
                           return "a link without a mix";

                       for (const auto& mix : link.mixes)
                       {
                           if (mix.number < 1)
                               return "a mix without its number";

                           if (mix.stems < 0 || mix.stems > phazite::maxSharedStems)
                               return "a mix with a number of stems that none has";

                           if (mix.title != phazite::toSharedText (mix.title, phazite::maxSharedTitle)
                               || mix.version != phazite::toSharedText (mix.version, phazite::maxSharedName))
                               return "a title or a version's name that isn't one line, or too long";

                           if (mix.made.getYear() < 1969 || mix.ends.getYear() > 3000)
                               return "a day of a mix's that no calendar has";
                       }
                   }

                   // Where a mix's sound goes, with the key to all the songs shared.
                   if (const auto made = phazite::SharingServer::readMade (json, address); made.has_value())
                   {
                       for (const auto& place : { made->soundAddress, made->stemsAddress })
                           if (place.isNotEmpty() && ! place.startsWith (address + "/"))
                               return "a sound sent elsewhere";

                       if (made->link.id.isEmpty() || made->link.mixes.size() != 1 || made->link.mixes[0].number < 1)
                           return "a mix made that nobody could take down";
                   }

                   return {};
               });
}

TEST_CASE ("Fuzz: what listeners wrote, as the sharing server tells it, is read as words to show at a place a song has, or refused")
{
    const std::vector seeds {
        fuzz::toBlock (juce::String::fromUTF8 (
            R"({"notes":[{"id":"6f1b7c1e-9d04-4e57-8c53-2f0a4a1f7b10","mix":2,"version":"Louder drums","at":34.5,"bar":17.25,)"
            R"("text":"Too loud here\r\n\r\n\r\nand the hats","name":"Mia","made":1798500000000,"isDone":true,"isMine":false,)"
            R"("stem":"Drums",)"
            R"("replies":[{"id":"8c1f","text":"Which drum?","name":"August","made":1798500100000,"isMine":true,"isFromOwner":true},)"
            R"({"id":"reply-2","text":"The snare\r\n\u202ein the verse","name":"","made":1798500200000,"isFromOwner":false}]},)"
            R"({"id":"note-2","mix":1,"version":"Mix","at":0,"bar":1,"text":")"
            "\xc5\xbdlu\xc5\xa5 \xe2\x80\xae\xf0\x9f\x8e\xb9 \xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x8e\xa4"
            R"(\u0007\u202e","name":"","made":1798400000000,"isDone":false,"isMine":true,"replies":[]}],)"
            R"("mixes":[{"number":2,"title":"Night Drive","version":"Louder drums","made":1798500000000,"ends":1801092000000}]})")),
        fuzz::toBlock (R"({"notes":[],"mixes":[]})")
    };

    fuzz::run ("a link's notes", seeds, fuzz::Shape::json, 400,
               [] (const juce::MemoryBlock& input) -> std::string
               {
                   const auto record = phazite::readJson ({ static_cast<const char*> (input.getData()), input.getSize() }).value;
                   const auto notes = record.has_value() ? phazite::SharingServer::readNotes (*record) : std::nullopt;

                   for (const auto& note : notes.value_or (std::vector<phazite::ListenerNote>()))
                   {
                       // As this computer keeps it.
                       const auto kept = phazite::readJson (phazite::writeJson (phazite::SharingServer::writeNote (note))).value;

                       if (! kept.has_value() || phazite::SharingServer::readNote (*kept) != note)
                           return "a note that isn't the same once it was written and read again";

                       if (note.id.isEmpty() || note.id.containsAnyOf ("/.?#%:& "))
                           return "a note whose name leads elsewhere";

                       if (note.mix < 1)
                           return "a note about no mix";

                       if (! (note.seconds >= 0.0 && note.seconds <= phazite::maxSharedSeconds)
                           || ! (note.bar >= 1.0 && note.bar <= phazite::maxSharedBars + 1.0))
                           return "a note where no song is";

                       // But for what joins two letters, or parts them.
                       const auto withoutJoiners = [] (const juce::String& text)
                       { return text.removeCharacters (juce::String::charToString (0x200c) + juce::String::charToString (0x200d)); };

                       for (const auto& line : juce::StringArray::fromLines (withoutJoiners (note.text)))
                           if (line != phazite::toOneLineName (line, 2000))
                               return "a line of a note that can't be shown as it is";

                       if (withoutJoiners (note.name) != phazite::toSharedText (withoutJoiners (note.name), 60))
                           return "a name that isn't one line to show";

                       if (note.text != phazite::SharingServer::toNoteText (note.text)
                           || note.name != phazite::SharingServer::toNoteName (note.name))
                           return "a note's words that the server wouldn't keep as they are";

                       if (note.text.length() > 2000 || note.name.length() > 60
                           || note.version != phazite::toSharedText (note.version, phazite::maxSharedName)
                           || note.stem != phazite::toSharedText (note.stem, phazite::maxSharedName))
                           return "words longer than there can be, or a name that isn't one line";

                       if (note.made.getYear() < 1969 || note.made.getYear() > 3000)
                           return "a day that no calendar has";

                       if (phazite::ui::describeListenerNoteWithTime (note).containsAnyOf ("\r\n"))
                           return "a line about a note that is several";

                       for (const auto& reply : note.replies)
                       {
                           if (reply.id.isEmpty() || reply.id.containsAnyOf ("/.?#%:& "))
                               return "a reply whose name leads elsewhere";

                           if (reply.text != phazite::SharingServer::toNoteText (reply.text)
                               || reply.name != phazite::SharingServer::toNoteName (reply.name))
                               return "a reply's words that the server wouldn't keep as they are";

                           if (reply.made.getYear() < 1969 || reply.made.getYear() > 3000)
                               return "a day of a reply's that no calendar has";

                           if (phazite::ui::describeWriter (reply).isEmpty() || phazite::ui::describeWriter (reply).containsAnyOf ("\r\n"))
                               return "a reply that doesn't say on one line who wrote it";
                       }
                   }

                   return {};
               });
}

TEST_CASE ("Fuzz: a line of what comes to one who listens to links names a link and how often it has changed, or is none")
{
    const std::vector seeds { fuzz::toBlock (R"(data: {"id":"Zk3-_xY7pQ2mN8bV5cT1wA","changes":17})"
                                             "\n"),
                              fuzz::toBlock (R"(data: {"id":"a"})"
                                             "\n"),
                              fuzz::toBlock ("retry: 2000\n"), fuzz::toBlock ("\n") };

    fuzz::run ("a line of the sharing server's", seeds, fuzz::Shape::json, 400,
               [] (const juce::MemoryBlock& input) -> std::string
               {
                   const auto heard = phazite::SharingServer::readHeard ({ static_cast<const char*> (input.getData()), input.getSize() });

                   if (! heard.has_value())
                       return {};

                   if (heard->link.isEmpty() || heard->link.containsAnyOf ("/.?#%:& "))
                       return "a link whose name leads elsewhere";

                   return heard->changes.value_or (0) >= 0 ? "" : "fewer changes than none";
               });
}

TEST_CASE ("Fuzz: a day's usage numbers, from the file this computer keeps them in, are read as numbers a day can have, or not at all")
{
    phazite::UsageNumbers::Day day { .date = "2026-12-29", .version = "0.1.0", .system = "Windows 11", .crashed = true };
    day.seconds[0] = 5025.5;
    day.seconds.back() = 59.0;
    day.commands = { { "transport.playStop", 128 }, { "edit.undo", 64 }, { "view.mixer", 1 } };

    const std::vector seeds {
        fuzz::toBlock (phazite::toString (phazite::UsageNumbers::writeDay (day))),
        fuzz::toBlock (R"({"version":"0.1.0","system":"Linux","crashed":false,"seconds":{},"commands":{}})"),
        fuzz::toBlock (
            R"({"version":"","system":7,"crashed":"yes","seconds":{"playlist":1e308,"mixer":-4},"commands":{"":3,"edit.undo":0,"a":1e18}})")
    };

    fuzz::run ("a day's usage numbers", seeds, fuzz::Shape::json, 400,
               [] (const juce::MemoryBlock& input) -> std::string
               {
                   using Numbers = phazite::UsageNumbers;
                   const auto read = Numbers::readDay ({ static_cast<const char*> (input.getData()), input.getSize() }, "2026-12-29");

                   if (! read.has_value())
                       return {};

                   for (const auto seconds : read->seconds)
                       if (! (seconds >= 0.0 && seconds <= 24.0 * 60.0 * 60.0))
                           return "a part that was used for longer than a day has";

                   if (read->commands.size() > 500)
                       return "more commands than the server takes";

                   for (const auto& [id, times] : read->commands)
                       if (times < 1 || times > 100'000)
                           return "a command that ran less than once, or more often than the server takes";

                   // As it is kept again, and as it is sent.
                   const auto kept = Numbers::readDay (Numbers::writeDay (*read), "2026-12-29");

                   if (! kept.has_value() || Numbers::writeDay (*kept) != Numbers::writeDay (*read))
                       return "a day that isn't the same once it was written and read again";

                   const auto sent = phazite::readJson (Numbers::writeRecord (*read).toStdString()).value;

                   if (! sent.has_value() || ! sent->isRecord() || sent->size() != 6)
                       return "a text to send that isn't a day's";

                   return {};
               });
}

TEST_CASE ("Fuzz: a crash's report is as many plain letters and lines as the server takes, whatever its file holds")
{
    const std::string report = "Phazite crash report\n\nVersion: 0.2.0 (9173cdc1d0)\nSystem: Linux\nDay: 2026-12-30\nOpen for: 12 minutes\n"
                               "What happened: access violation reading 0x18\nThread: message thread\n\nWhere:\n  Phazite+0x209e9\n"
                               "  libc.so.6+0x2a1ca\n  (in no file)\n";
    const std::vector seeds { fuzz::toBlock (report), fuzz::toBlock (report + std::string (4000, 'x')), fuzz::toBlock ("\n") };

    fuzz::run ("crash reports", seeds, fuzz::Shape::bytes, 400,
               [] (const juce::MemoryBlock& input) -> std::string
               {
                   const auto text = phazite::CrashReports::read ({ input.begin(), input.getSize() });

                   if (text.length() > 4000)
                       return "longer than the server takes";

                   if (text != text.trim())
                       return "with nothing at one of its ends";

                   for (auto letters = text.getCharPointer(); ! letters.isEmpty();)
                       if (const auto letter = letters.getAndAdvance(); letter != '\n' && (letter < 32 || letter > 126))
                           return "a letter that no report has";

                   return {};
               });
}
