// SPDX-License-Identifier: AGPL-3.0-or-later
// The catalogue's archives on the internet, which ctest skips (--test-suite=catalogue-online --no-skip): each entry's
// archive for each platform downloaded as an install downloads it, into a folder of its own in the test's temporary folder,
// one at a time; its size and SHA-256 checked against the list; its names judged as the unpacker judges them, and its listed
// plug-ins and licence found in it (checkArchive() and the zip's list of names: nothing is unpacked, run, loaded or opened);
// then deleted. Each sound pack installed as the user's install installs it (services/SoundPack.h), its licence's text
// checked as CC0's and each program it lists loaded and measured as the Sampler plays it, then deleted (the catalogue's packs
// alone: never Phazite's own): it fails where a program doesn't play whole, leaves unread an opcode that changes which
// recording plays or its pitch (changesWhatPlays), plays other keys than it was listed for (listedKeys), or plays a
// recording outside the instruments' folders its entry names. And each page the list links to (homepages, licences'
// texts) asked for. Run it after changing resources/catalogue/catalogue.json. Each archive and each page is one line,
// printed, and added to the file that PHAZITE_CATALOGUE_REPORT names, if it names one.
#include "CatalogueTestHelpers.h"
#include "TestSong.h"
#include "model/devices/SamplerInstrumentModel.h"
#include "model/devices/Sfz.h"
#include "model/project/internal/ProjectContext.h"
#include "player/devices/InstrumentLoads.h"
#include "player/devices/internal/SamplerInstruments.h"
#include "services/CatalogueInstalls.h"
#include "services/Download.h"
#include "services/SoundPack.h"

#include <algorithm>
#include <array>

namespace
{
juce::String describe (phazite::Download::Problem problem, int status)
{
    using Problem = phazite::Download::Problem;

    switch (problem)
    {
        case Problem::none:
            return "arrived";
        case Problem::cancelled:
            return "cancelled";
        case Problem::noFile:
            return "no file";
        case Problem::notHttps:
            return "not HTTPS";
        case Problem::noConnection:
            return "no connection";
        case Problem::refusedRedirect:
            return "a redirect refused";
        case Problem::badStatus:
            return "status " + juce::String (status);
        case Problem::tooLarge:
            return "larger than its size";
        case Problem::cannotWrite:
            return "couldn't write";
    }

    return {};
}

// A line of the report: printed, and added to the file PHAZITE_CATALOGUE_REPORT names.
void report (const juce::String& line)
{
    MESSAGE (line);

    if (const auto path = juce::SystemStats::getEnvironmentVariable ("PHAZITE_CATALOGUE_REPORT", {}); path.isNotEmpty())
        CHECK (juce::File (path).appendText (line + "\n", false, false, "\n"));
}

// Whether the zip holds the path: the file, or a folder's files under it, by names as the unpacker reads them.
bool holds (juce::ZipFile& zip, const juce::String& path)
{
    for (int i = 0; i < zip.getNumEntries(); ++i)
        if (const auto* entry = zip.getEntry (i))
            if (const auto name = entry->filename.replaceCharacter ('\\', '/'); name == path || name.startsWith (path + "/"))
                return true;

    return false;
}

// What Phazite makes of an SFZ file, loaded on a sampler as a user's pick loads it: one line of its measures (its regions
// and recordings, what it didn't read or read at a controller's start, what it left out and why, the keys that play at
// every velocity), whether it plays right (loaded, every region in, every file found), and the folders its recordings are
// in, from the pack's folder, to two levels.
struct Measured
{
    phazite::InstrumentInfo info {};
    juce::String line {};
    bool playsRight = false;
    juce::StringArray sampleFolders {};
    juce::StringArray samples {}; // each recording's path from the pack's folder, '/' between its parts
    int lowest = 128, highest = -1, everyVelocity = 0;
};

// The opcodes that, left unread, would change which recording a key plays, or its pitch: a program that leaves one of them
// unread isn't listed, however else it plays. Each with why; a name that ends in '*' stands for all that begin so (their
// numbered and controllers' forms). What a listed program may leave unread changes its tone or its feel alone: amp_velcurve_N
// and amp_random (loudness), bend_up and bend_down (the pitch wheel's range: a note's own pitch is unchanged), offset_random
// (where a recording starts), cutoff, fil_type and width (its tone and width). One the list leaves out of its count of names
// (unreadOthers) can't be judged, so a program with any is judged as one that leaves such an opcode unread.
struct ChangesWhatPlays
{
    const char* name;
    const char* why;
};

constexpr ChangesWhatPlays changesWhatPlays[] {
    { "pitch*", "the pitch: pitch, pitch_keycenter, pitch_keytrack, pitch_veltrack, pitch_random, pitcheg_ and pitchlfo_" },
    { "transpose*", "the pitch, by semitones" },
    { "tune*", "the pitch, by cents" },
    { "note_offset*", "the note a key plays" },
    { "octave_offset*", "the note a key plays" },
    { "key", "the one key a region plays" },
    { "lokey", "the keys a region plays" },
    { "hikey", "the keys a region plays" },
    { "lovel", "the velocities a region plays at" },
    { "hivel", "the velocities a region plays at" },
    { "sw_*", "a key switch: which regions a key plays" },
    { "trigger", "when a region plays: as a key goes up, on the first note, legato" },
    { "seq_*", "a round robin: which of a key's recordings plays" },
    { "lorand", "a random choice of a key's recordings" },
    { "hirand", "a random choice of a key's recordings" },
    { "lochan", "the MIDI channels a region plays on" },
    { "hichan", "the MIDI channels a region plays on" },
    { "loprog", "the programs a region plays in" },
    { "hiprog", "the programs a region plays in" },
    { "locc*", "a controller's range a region plays in" },
    { "hicc*", "a controller's range a region plays in" },
    { "lohdcc*", "a controller's range a region plays in" },
    { "hihdcc*", "a controller's range a region plays in" },
    { "lobend", "the pitch wheel's range a region plays in" },
    { "hibend", "the pitch wheel's range a region plays in" },
    { "lochanaft", "the pressure a region plays at" },
    { "hichanaft", "the pressure a region plays at" },
    { "lopolyaft", "the pressure a region plays at" },
    { "hipolyaft", "the pressure a region plays at" },
    { "lobpm", "the tempo a region plays at" },
    { "hibpm", "the tempo a region plays at" },
    { "lotimer", "the time since the last note a region plays after" },
    { "hitimer", "the time since the last note a region plays after" },
    { "on_locc*", "a region a controller plays" },
    { "on_hicc*", "a region a controller plays" },
    { "start_locc*", "a region a controller plays as the program starts" },
    { "start_hicc*", "a region a controller plays as the program starts" },
    { "group", "the recordings a note cuts off" },
    { "off_by", "the recordings a note cuts off" },
    { "polyphony", "the recordings a note cuts off" },
    { "note_polyphony", "the recordings a note cuts off" },
    { "sample", "the recording itself" },
    { "default_path", "where the recordings are" },
    { "#define", "a name for a value, which would be read as its name" },
    { "#include", "another file's regions" },
};

// The opcodes a load left unread that change what plays (above), each with why; and any the load couldn't name.
juce::StringArray findUnreadChangingWhatPlays (const phazite::InstrumentInfo& info)
{
    juce::StringArray found;

    for (const auto& each : info.unread)
    {
        const auto name = juce::String (each.name);

        for (const auto& changing : changesWhatPlays)
        {
            const auto pattern = juce::String (changing.name);
            const auto matches = pattern.endsWithChar ('*') ? name.startsWith (pattern.dropLastCharacters (1)) : name == pattern;

            if (matches)
            {
                found.add (name + " (" + changing.why + ")");
                break;
            }
        }
    }

    if (info.unreadOthers > 0)
        found.add (juce::String (info.unreadOthers) + " unread, unnamed (they can't be judged)");

    return found;
}

// The keys each listed program plays, as it was measured when it was listed and as its maker describes the instrument: its
// lowest and highest, and how many of those play at every velocity. By the entry's id and the program's path in its pack.
struct ListedKeys
{
    const char* program;
    int lowest, highest, everyVelocity;
};

constexpr ListedKeys listedKeys[] {
    { "upright-piano-kw/UprightPianoKW-20220221.sfz", 21, 108, 88 }, // a piano's 88 keys, A0 to C8
    { "spanish-classical-guitar/SpanishClassicalGuitar-20190618.sfz", 29, 88, 60 },
    { "emilyguitar/emily_basic.sfz", 33, 96, 64 }, // a guitar's range, its low E string also tuned down to D flat
    { "emilyguitar/emily_clean.sfz", 33, 96, 64 },
    { "emilyguitar/emily_three_voice.sfz", 33, 96, 64 },
    { "emilyguitar/emily_five_voice.sfz", 33, 72, 40 }, // its voices shifted down from higher recordings
    { "growlybass/growlybass_clean.sfz", 33, 84, 51 },  // a bass's range, its low E also tuned down to C sharp
    { "growlybass/growlybass_dirty.sfz", 33, 84, 51 },
    { "growlybass/growlybass_angry.sfz", 33, 84, 51 },
    { "growlybass/growlybass_vicious.sfz", 33, 84, 51 },
    { "growlybass/growlybass_strange.sfz", 33, 84, 51 },
    { "growlybass/growlybass_excessive.sfz", 33, 79, 47 },
    { "growlybass/growlybass_shifty.sfz", 33, 72, 40 },
    { "d-smolken-double-bass/d_smolken_rubner_bass_arco.sfz", 12, 107, 85 }, // the notes, then its noises on keys of their own
    { "d-smolken-double-bass/d_smolken_rubner_bass_pizz.sfz", 12, 120, 92 },
    { "string-cyborgs/Programs/blackheart_one.sfz", 24, 96, 73 },
    { "string-cyborgs/Programs/zinc_one_voice.sfz", 21, 84, 64 },
    { "ganjo/ganjo.sfz", 38, 72, 35 },
};

const ListedKeys* findListedKeys (const juce::String& id, const juce::String& program)
{
    for (const auto& each : listedKeys)
        if (juce::String (each.program) == id + "/" + program)
            return &each;

    return nullptr;
}

juce::String describeCounted (const std::vector<phazite::sfz::Counted>& counted, int others)
{
    juce::StringArray names;

    for (const auto& each : counted)
        names.add (juce::String (each.name) + " x" + juce::String (each.count));

    if (others > 0)
        names.add (juce::String (others) + " others");

    return names.isEmpty() ? juce::String ("none") : names.joinIntoString (", ");
}

Measured measureInstrument (const juce::File& sfz, const juce::File& packFolder)
{
    Measured measured;
    phazite::test::TestSong song;
    const auto sampler = phazite::addInstrumentTrack (song.context, sfz, {});
    REQUIRE (sampler.isValid());
    auto& info = measured.info;
    REQUIRE (phazite::test::runTimersUntil (
        [&song, &info, sampler]
        {
            info = phazite::getInstrumentInfo (*phazite::findSong (song.context), sampler);
            return info.state == phazite::InstrumentInfo::State::loaded || info.state == phazite::InstrumentInfo::State::failed;
        }));

    // The keys from its lowest to its highest that a key going down plays at every velocity, and at some.
    using Trigger = phazite::devices::SamplerInstrument::Trigger;
    using Pedal = phazite::devices::SamplerInstrument::Pedal;
    auto& lowest = measured.lowest;
    auto& highest = measured.highest;
    auto& everyVelocity = measured.everyVelocity;
    int someVelocity = 0;

    for (const auto& region : info.regions)
    {
        lowest = std::min (lowest, region.lowKey);
        highest = std::max (highest, region.highKey);
    }

    for (int key = lowest; key <= highest; ++key)
    {
        std::array<bool, 128> plays {};

        for (const auto& region : info.regions)
            if (region.trigger == Trigger::keyDown && region.pedal != Pedal::down && region.lowKey <= key && key <= region.highKey)
                for (int velocity = std::max (1, region.lowVelocity); velocity <= std::min (127, region.highVelocity); ++velocity)
                    plays[(size_t) velocity] = true;

        const auto count = std::count (plays.begin() + 1, plays.end(), true);
        everyVelocity += count == 127 ? 1 : 0;
        someVelocity += count > 0 ? 1 : 0;
    }

    const auto read = phazite::sfz::readFile (sfz);

    for (const auto& sample : read.samples)
    {
        const auto file = sfz.getParentDirectory().getChildFile (
            juce::String::fromUTF8 (sample.data(), (int) sample.size()).replaceCharacter ('\\', '/'));
        measured.samples.addIfNotAlreadyThere (file.getRelativePathFrom (packFolder).replaceCharacter ('\\', '/'));
        const auto relative = file.getParentDirectory().getRelativePathFrom (packFolder).replaceCharacter ('\\', '/');
        const auto parts = juce::StringArray::fromTokens (relative, "/", {});
        measured.sampleFolders.addIfNotAlreadyThere (parts.size() > 2 ? parts[0] + "/" + parts[1] : relative);
    }

    measured.playsRight = info.state == phazite::InstrumentInfo::State::loaded && info.leftOut.total() == 0
                          && info.leftOutLoading.total() == 0 && info.notFoundCount == 0;

    auto& line = measured.line;
    line << (info.state == phazite::InstrumentInfo::State::loaded ? "loaded" : "FAILED") << "; regions " << (int) info.regions.size()
         << ", recordings " << info.recordings << "; keys " << lowest << " to " << highest << ": " << everyVelocity
         << " play at every velocity, " << someVelocity << " at some; left out " << info.leftOut.total() << " (no sample "
         << info.leftOut.noSample << ", generated " << info.leftOut.generated << ", path " << info.leftOut.pathRefused << ", trigger "
         << info.leftOut.trigger << ", empty " << info.leftOut.emptyRange << ", keyswitch " << info.leftOut.keyswitch << ", controller "
         << info.leftOut.controller << ", limits " << info.leftOut.beyondLimits << "), loading " << info.leftOutLoading.total()
         << ", not found " << info.notFoundCount << "; unread: " << describeCounted (info.unread, info.unreadOthers)
         << "; read at start: " << describeCounted (info.readAtStart, info.readAtStartOthers)
         << (measured.playsRight ? "; PLAYS RIGHT" : "; NOT RIGHT");
    return measured;
}
} // namespace

TEST_CASE ("Each archive the catalogue lists is on GitHub, of its size and SHA-256, and holds what the list says, as the "
           "unpacker judges it"
           * doctest::test_suite ("catalogue-online") * doctest::skip())
{
    const auto catalogue = phazite::readCatalogueFile (phazite::test::getSourceCatalogueFile());
    REQUIRE (catalogue.leftOut == 0);
    phazite::test::TemporaryFolder temp;
    int checked = 0, archives = 0;

    for (const auto& entry : catalogue.entries)
    {
        for (const auto& archive : entry.archives)
        {
            const auto what = entry.id + " " + archive.platform;
            CAPTURE (what);
            ++archives;

            // A folder of its own for each download, which nothing else is in.
            const auto folder = temp.folder.getChildFile (entry.id + "-" + archive.platform);
            REQUIRE (folder.createDirectory().wasOk());

            phazite::Download download;
            auto got = download.fetch (archive.url, folder.getChildFile ("archive.zip"),
                                       { .maxSize = archive.size, .expectedSize = archive.size });
            CHECK_MESSAGE (got.arrived(), describe (got.problem, got.status));
            auto line = "archive " + what + ": ";

            if (! got.arrived())
                line << describe (got.problem, got.status);
            else
            {
                CHECK (got.size == archive.size);
                CHECK (got.sha256 == archive.sha256);
                line << got.size << " bytes (" << (got.size == archive.size ? "the list's" : "NOT the list's") << "), SHA-256 "
                     << (got.sha256 == archive.sha256 ? "matched" : "NOT matched");

                if (got.size == archive.size && got.sha256 == archive.sha256)
                {
                    juce::ZipFile zip (got.file->getFile());

                    for (const auto& plugin : archive.plugins)
                    {
                        CHECK_MESSAGE (holds (zip, plugin), plugin);
                        line << "; plug-in " << plugin << (holds (zip, plugin) ? " found" : " NOT found");
                    }

                    if (archive.licenceFile.isNotEmpty())
                        line << "; licence " << archive.licenceFile << (holds (zip, archive.licenceFile) ? " found" : " NOT found");
                    else
                        line << "; no licence file listed";

                    const auto judged = phazite::checkArchive (zip, archive);
                    CHECK_MESSAGE (judged.wasOk(), judged.getErrorMessage());
                    line << "; " << zip.getNumEntries() << " entries, judged "
                         << (judged.wasOk() ? juce::String ("fit to unpack") : judged.getErrorMessage());

                    if (judged.wasOk())
                        ++checked;
                }
            }

            report (line);
            got.file = nullptr; // deleted, before the next
            folder.deleteRecursively();
        }
    }

    report (juce::String (checked) + " of " + juce::String (archives) + " archives arrived as listed and hold what the list says");
}

TEST_CASE ("Each sound pack the catalogue lists installs as the user's install does, holds the CC0's text, and each program it "
           "lists loads and plays right"
           * doctest::test_suite ("catalogue-online") * doctest::skip())
{
    // The catalogue's packs alone: Phazite's own are pinned elsewhere, and none of their addresses is asked for here.
    const auto catalogue = phazite::readCatalogueFile (phazite::test::getSourceCatalogueFile());
    REQUIRE (catalogue.leftOut == 0);
    phazite::test::TemporaryFolder temp;
    const auto packs = temp.folder.getChildFile ("Packs");
    int installed = 0, total = 0;

    for (const auto& entry : catalogue.entries)
    {
        if (entry.kind != phazite::CatalogueEntry::Kind::sounds)
            continue;

        CAPTURE (entry.id);
        ++total;
        const auto release = phazite::SoundPack::Release::fromCatalogue (entry);
        REQUIRE (release.has_value());
        phazite::SoundPack pack (packs, *release, {}, phazite::PluginInstalls::deleteInstead);
        pack.download();
        REQUIRE (phazite::test::runTimersUntil (
            [&pack]
            {
                const auto state = pack.getState();
                return state != phazite::SoundPack::State::downloading && state != phazite::SoundPack::State::installing;
            },
            30 * 60 * 1000));

        auto line = "pack " + entry.id + ": ";

        if (! pack.isInstalled())
        {
            FAIL_CHECK (pack.getError());
            line << "NOT installed: " << pack.getError();
            report (line);
            continue;
        }

        const auto record = phazite::SoundPack::readRecord (pack.getFolder());
        REQUIRE (record.has_value());
        const auto licence = pack.getFolder().getChildFile (record->licenceFile).loadFileAsString();
        CHECK (licence.contains ("CC0 1.0 Universal"));
        line << "installed; licence " << (licence.contains ("CC0 1.0 Universal") ? "CC0 1.0" : "NOT CC0 1.0");
        auto allRight = licence.contains ("CC0 1.0 Universal");

        for (const auto& program : record->programs)
        {
            const auto file = pack.getFolder().getChildFile (program);
            CAPTURE (program);
            REQUIRE (file.existsAsFile());
            const auto measured = measureInstrument (file, pack.getFolder());
            CHECK_MESSAGE (measured.playsRight, measured.line);

            // Nothing left unread that changes which recording plays or its pitch.
            const auto unread = findUnreadChangingWhatPlays (measured.info);
            CHECK_MESSAGE (unread.isEmpty(), unread.joinIntoString (", "));

            // The keys it was listed for.
            const auto* keys = findListedKeys (entry.id, program);
            const auto keysRight = keys != nullptr && keys->lowest == measured.lowest && keys->highest == measured.highest
                                   && keys->everyVelocity == measured.everyVelocity;
            CHECK_MESSAGE (keysRight, "keys " << measured.lowest << " to " << measured.highest << ", " << measured.everyVelocity
                                              << " at every velocity");

            // Every recording it plays in the pack's instruments' folders, which the browser never lists.
            juce::StringArray outside;

            for (const auto& sample : measured.samples)
                if (std::none_of (record->instrumentFolders.begin(), record->instrumentFolders.end(),
                                  [&sample] (const juce::String& folder) { return sample.startsWith (folder + "/"); }))
                    outside.add (sample);

            CHECK_MESSAGE (outside.isEmpty(), "outside its instruments' folders: " << outside.joinIntoString (", "));

            const auto right = measured.playsRight && unread.isEmpty() && keysRight && outside.isEmpty();
            allRight = allRight && right;
            line << "; " << program << ": ";

            if (right)
                line << "plays right, keys " << measured.lowest << " to " << measured.highest;
            else
                line << measured.line << (unread.isEmpty() ? juce::String() : "; changes what plays: " + unread.joinIntoString (", "))
                     << (keysRight ? juce::String() : juce::String ("; keys not as listed"))
                     << (outside.isEmpty() ? juce::String() : "; " + juce::String (outside.size()) + " recordings outside its folders");
        }

        installed += allRight ? 1 : 0;
        report (line);
        CHECK (pack.getFolder().deleteRecursively());
    }

    report (juce::String (installed) + " of " + juce::String (total) + " packs installed, CC0 1.0, every program playing right");
}

TEST_CASE ("Every SFZ instrument in a folder, measured as Phazite loads it" * doctest::test_suite ("catalogue-online") * doctest::skip())
{
    const auto path = juce::SystemStats::getEnvironmentVariable ("PHAZITE_PACK_MEASURE", {});
    INFO ("PHAZITE_PACK_MEASURE names a pack's folder, unpacked; PHAZITE_PACK_MEASURE_MATCH a wildcard for its SFZ files");
    REQUIRE (path.isNotEmpty());
    const juce::File folder (path);
    REQUIRE (folder.isDirectory());
    const auto match = juce::SystemStats::getEnvironmentVariable ("PHAZITE_PACK_MEASURE_MATCH", "*.sfz");
    auto files = folder.findChildFiles (juce::File::findFiles, true, match);
    files.sort();
    juce::StringArray folders;

    for (const auto& sfz : files)
    {
        const auto measured = measureInstrument (sfz, folder);
        report (sfz.getRelativePathFrom (folder) + ": " + measured.line);
        folders.addArray (measured.sampleFolders);
    }

    folders.removeDuplicates (true);
    folders.sort (true);
    report ("recordings' folders: " + folders.joinIntoString (", "));
}

TEST_CASE ("Each page the catalogue links to answers" * doctest::test_suite ("catalogue-online") * doctest::skip())
{
    const auto catalogue = phazite::readCatalogueFile (phazite::test::getSourceCatalogueFile());

    for (const auto& entry : catalogue.entries)
    {
        for (const auto& page : { entry.homepage, entry.licenceUrl })
        {
            const auto address = page.toString (false);
            CAPTURE (address);
            phazite::Download download;
            const auto got = download.fetchToMemory (page, { .maxSize = 256 * 1024 });

            // A page larger than what is read here answered all the same.
            const auto answered = got.arrived() || got.problem == phazite::Download::Problem::tooLarge;
            CHECK_MESSAGE (answered, describe (got.problem, got.status));
            report ("page " + entry.id + ": " + address + ": status " + juce::String (got.status) + ", "
                    + describe (got.problem, got.status));
        }
    }
}
