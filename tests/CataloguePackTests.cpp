// SPDX-License-Identifier: AGPL-3.0-or-later
// The catalogue's sound packs installed from inside Phazite (docs/design/catalogue.md, "Sound packs"): each a SoundPack made
// from its entry (services/SoundPack.h: Release::fromCatalogue()), downloaded through a stand-in for the web, checked against
// its pin, unpacked from under its top folder by the unpacker that trusts nothing (services/CatalogueInstalls.h) into
// Packs/<its name>, beside Phazite's own record of it; cancelled while it downloads or unpacks, refused whole, removed,
// updated, two at once, and the library's list of packs as one is added later.
#include "CatalogueTestHelpers.h"
#include "SoundPackTestHelpers.h"
#include "TestCataloguePacks.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "services/CatalogueInstalls.h"
#include "services/Library.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <optional>
#include <vector>

using phazite::SoundPack;
using phazite::test::StandInPackRelease;
using phazite::test::TemporaryFolder;
using phazite::test::waitForSoundPack;
using phazite::test::ZipItem;

namespace
{
// The packs' folder for a test, and the work folder beside it, which a pack's work leaves as it found it.
struct PacksFolder
{
    TemporaryFolder temp;
    const juce::File folder = temp.folder.getChildFile ("Packs");

    juce::File getWork() const { return SoundPack::getWorkFolderOf (folder); }

    // What the test's folder holds at its top: the packs' folder alone, once no download, unpacking or copy set aside is left.
    juce::StringArray listTop() const
    {
        juce::StringArray left;

        for (const auto& each : temp.folder.findChildFiles (juce::File::findFilesAndDirectories, false))
            left.add (each.getFileName());

        left.sort (true);
        return left;
    }
};

// A pack's install, by its own release: a SoundPack in the folder that throws away by deleting.
std::unique_ptr<SoundPack> makePack (const PacksFolder& packs, SoundPack::Release release, phazite::Download::Opener open = {})
{
    return std::make_unique<SoundPack> (packs.folder, std::move (release), std::move (open), phazite::PluginInstalls::deleteInstead);
}

// A release of a zip made of these items, as the stand-in's entry pins one: its top folder, its licence and its programs.
SoundPack::Release makeReleaseOf (const juce::File& zip, const StandInPackRelease& like)
{
    auto release = like.release;
    release.zip = juce::URL (zip);
    release.size = zip.getSize();
    release.sha256 = juce::SHA256 (zip).toHexString();
    return release;
}

// The stand-in's files as zip items under its top folder, a program and the licence among them, and one more.
std::vector<ZipItem> makeStandInItems (ZipItem more)
{
    std::vector<ZipItem> items { { .name = "Stand-In Strings/Bowed.sfz", .data = phazite::test::textBytes ("<region> sample=a.wav") },
                                 { .name = "Stand-In Strings/Plucked.sfz", .data = phazite::test::textBytes ("<region> sample=a.wav") },
                                 { .name = "Stand-In Strings/LICENSE", .data = phazite::test::textBytes ("CC0 1.0 Universal") } };
    items.push_back (std::move (more));
    return items;
}
} // namespace

//==============================================================================
TEST_CASE ("A catalogue's sound pack installs into Packs under its name, from under its top folder, with Phazite's record of it")
{
    struct Layout
    {
        juce::String top, licence;
    };

    for (const auto& layout :
         { Layout { "Stand-In Strings", "LICENSE" }, Layout { "", "LICENSE" }, Layout { "Stand-In Strings v1.0", "Docs/LICENSE" } })
    {
        CAPTURE (layout.top);
        CAPTURE (layout.licence);
        const StandInPackRelease source (layout.top, layout.licence);
        PacksFolder packs;
        auto pack = makePack (packs, source.release);
        CHECK (pack->getState() == SoundPack::State::notInstalled);
        CHECK_FALSE (pack->isInstalled());
        CHECK (pack->getRelease().catalogued);
        CHECK (pack->getRelease().licence == juce::String ("CC0-1.0"));

        pack->download();
        REQUIRE (waitForSoundPack (*pack));
        CHECK (pack->getError() == juce::String());
        REQUIRE (pack->getState() == SoundPack::State::installed);
        CHECK (pack->isInstalled());
        CHECK_FALSE (pack->hasUpdate());

        // Everything under the top folder, as it was there; nothing above it.
        const auto folder = packs.folder.getChildFile ("Stand-In Strings");
        CHECK (pack->getFolder() == folder);

        for (const auto& path :
             { juce::String ("Bowed.sfz"), juce::String ("Plucked.sfz"), juce::String ("Extras/Map.sfz"), juce::String ("Samples/C3.wav"),
               juce::String ("Samples/C4.wav"), juce::String ("README.txt"), layout.licence, juce::String ("installed.json") })
            CHECK_MESSAGE (folder.getChildFile (path).existsAsFile(), path);

        CHECK (phazite::test::listFiles (folder).size() == 8);

        // Phazite's own record: what the entry says of the pack, by paths in its folder.
        const auto record = SoundPack::readRecord (folder);
        REQUIRE (record.has_value());
        CHECK (record->id == juce::String ("stand-in-strings"));
        CHECK (record->version == juce::String ("1.0"));
        CHECK (record->sha256 == source.release.sha256);
        CHECK (record->programs == juce::StringArray { "Bowed.sfz", "Plucked.sfz" });
        CHECK (record->instrumentFolders == juce::StringArray { "Samples" });
        CHECK (record->licenceFile == layout.licence);

        // Nothing else is left: neither the download nor what it was unpacked into, nor the work folder.
        CHECK (packs.listTop() == juce::StringArray { "Packs" });
        CHECK (packs.folder.findChildFiles (juce::File::findFilesAndDirectories, false).size() == 1);
        CHECK_FALSE (packs.getWork().exists());

        // The next time Phazite opens, it is installed.
        const auto again = makePack (packs, source.release);
        CHECK (again->getState() == SoundPack::State::installed);
    }
}

TEST_CASE ("A pack's archive that the unpacker refuses installs nothing and leaves nothing behind")
{
    const StandInPackRelease like;
    PacksFolder packs;

    struct Refused
    {
        const char* what;
        ZipItem item;
        const char* said;
    };

    const Refused refusals[] {
        { "a name that climbs", { .name = "Stand-In Strings/../../outside.txt", .data = phazite::test::textBytes ("x") }, "leads outside" },
        { "a link", { .name = "Stand-In Strings/Link", .data = phazite::test::textBytes ("C:/Windows"), .link = true }, "is a link" },
        { "a device's name", { .name = "Stand-In Strings/Samples/CON.wav", .data = phazite::test::textBytes ("x") }, "keeps for a device" },
        { "names alike in case", { .name = "Stand-In Strings/bowed.SFZ", .data = phazite::test::textBytes ("x") }, "two files named" },
        { "more bytes than the packs' limit",
          { .name = "Stand-In Strings/Samples/Huge.wav",
            .data = phazite::test::textBytes ("x"),
            .declaredSize = (juce::int64 { 3 } << 30) },
          "larger than" },
        { "Phazite's record of its own",
          { .name = "Stand-In Strings/installed.json", .data = phazite::test::textBytes ("{}") },
          "what is installed" },
    };

    for (const auto& refused : refusals)
    {
        CAPTURE (refused.what);
        const auto zip = phazite::test::writeZip (packs.temp.folder.getChildFile ("zips").getNonexistentChildFile ("Refused", ".zip"),
                                                  makeStandInItems (refused.item));
        auto pack = makePack (packs, makeReleaseOf (zip, like));
        pack->installFromFile (zip);
        REQUIRE (waitForSoundPack (*pack));
        CHECK (pack->getState() == SoundPack::State::failed);
        CHECK_MESSAGE (pack->getError().contains (refused.said), pack->getError());
        CHECK_FALSE (pack->getFolder().exists());
        CHECK_FALSE (pack->isInstalled());
        CHECK_FALSE (packs.temp.folder.getChildFile ("outside.txt").exists());
        CHECK_FALSE (packs.getWork().exists());
    }

    // More files than the packs' limit: refused before anything is written.
    {
        std::vector<ZipItem> items = makeStandInItems ({ .name = "Stand-In Strings/README.txt", .data = {} });

        for (int i = 0; i < phazite::UnpackLimits::forPacks().maxEntries; ++i)
            items.push_back ({ .name = "Stand-In Strings/Samples/" + juce::String (i) + ".wav", .data = {} });

        const auto zip = phazite::test::writeZip (packs.temp.folder.getChildFile ("zips/Many.zip"), items);
        auto pack = makePack (packs, makeReleaseOf (zip, like));
        pack->installFromFile (zip);
        REQUIRE (waitForSoundPack (*pack));
        CHECK (pack->getState() == SoundPack::State::failed);
        CHECK_MESSAGE (pack->getError().contains ("more than"), pack->getError());
        CHECK_FALSE (pack->getFolder().exists());
        CHECK_FALSE (packs.getWork().exists());
    }

    // A zip without a program its entry lists, or without its licence's text.
    for (const auto* missing : { "Stand-In Strings/Plucked.sfz", "Stand-In Strings/LICENSE" })
    {
        CAPTURE (missing);
        auto items = makeStandInItems ({ .name = "Stand-In Strings/README.txt", .data = {} });
        std::erase_if (items, [missing] (const ZipItem& item) { return item.name == missing; });
        const auto zip =
            phazite::test::writeZip (packs.temp.folder.getChildFile ("zips").getNonexistentChildFile ("Lacking", ".zip"), items);
        auto pack = makePack (packs, makeReleaseOf (zip, like));
        pack->installFromFile (zip);
        REQUIRE (waitForSoundPack (*pack));
        CHECK (pack->getState() == SoundPack::State::failed);
        CHECK_MESSAGE (pack->getError().contains ("doesn't hold"), pack->getError());
        CHECK_FALSE (pack->getFolder().exists());
    }

    // The download: of another size, another SHA-256, or an address that answers 404.
    phazite::test::PackServer server;
    server.answer (like.servedRelease.zip, like.zip);

    for (const auto* what : { "size", "sha256", "404" })
    {
        CAPTURE (what);
        auto release = like.servedRelease;

        if (juce::String (what) == "size")
            release.size += 1;
        else if (juce::String (what) == "sha256")
            release.sha256 = juce::String::repeatedString ("0", 64);
        else
            release.zip = juce::URL ("https://github.com/maker/stand-in-strings/releases/download/v1.0/Missing.zip");

        auto pack = makePack (packs, release, server.getOpener());
        pack->download();
        REQUIRE (waitForSoundPack (*pack));
        CHECK (pack->getState() == SoundPack::State::failed);
        CHECK (pack->getError().isNotEmpty());
        CHECK_FALSE (pack->getFolder().exists());
        CHECK_FALSE (packs.getWork().exists());
    }

    CHECK_FALSE (packs.folder.getChildFile ("Stand-In Strings").exists());
}

TEST_CASE ("A pack cancelled while it downloads, or while it unpacks, leaves nothing behind and nothing wrong")
{
    const StandInPackRelease source;
    PacksFolder packs;
    phazite::test::PackServer server;

    SUBCASE ("while it downloads")
    {
        server.hold (source.servedRelease.zip);
        auto pack = makePack (packs, source.servedRelease, server.getOpener());
        pack->download();
        REQUIRE (phazite::test::runTimersUntil ([&pack] { return pack->getProgress() > 0.0; }));
        pack->cancel();
        REQUIRE (waitForSoundPack (*pack));
        CHECK (pack->getState() == SoundPack::State::notInstalled);
        CHECK (pack->getError().isEmpty());
        CHECK_FALSE (pack->getFolder().exists());
        CHECK_FALSE (packs.getWork().exists());
    }

    SUBCASE ("while it unpacks")
    {
        // Held as it begins to unpack, its first file open, until it is told to stop.
        std::atomic<bool> unpacking { false };
        auto pack = makePack (packs, source.release);
        pack->setBeforeUnpacking (
            [&unpacking] (const std::function<bool()>& shouldStop)
            {
                unpacking = true;
                const auto until = juce::Time::getMillisecondCounter() + (juce::uint32) phazite::test::hangTimeout;

                while (! shouldStop() && juce::Time::getMillisecondCounter() < until)
                    juce::Thread::sleep (1);
            });
        pack->download();
        REQUIRE (phazite::test::runTimersUntil ([&unpacking] { return unpacking.load(); }));
        CHECK (pack->getState() == SoundPack::State::installing);
        pack->cancel();
        REQUIRE (waitForSoundPack (*pack));
        CHECK (pack->getState() == SoundPack::State::notInstalled);
        CHECK (pack->getError().isEmpty());
        CHECK_FALSE (pack->getFolder().exists());
        CHECK_FALSE (packs.getWork().exists());
    }
}

TEST_CASE ("The packs destroyed while one unpacks (Phazite quitting) return at once and leave nothing half unpacked")
{
    const StandInPackRelease source;
    PacksFolder packs;
    std::atomic<bool> unpacking { false };
    auto list = std::make_unique<phazite::SoundPacks> (packs.folder, std::vector<SoundPack::Release> { source.release },
                                                       phazite::Download::Opener(), phazite::PluginInstalls::deleteInstead);
    (*list)[0].setBeforeUnpacking (
        [&unpacking] (const std::function<bool()>& shouldStop)
        {
            unpacking = true;
            const auto until = juce::Time::getMillisecondCounter() + (juce::uint32) phazite::test::hangTimeout;

            while (! shouldStop() && juce::Time::getMillisecondCounter() < until)
                juce::Thread::sleep (1);
        });
    (*list)[0].download();
    REQUIRE (phazite::test::runTimersUntil ([&unpacking] { return unpacking.load(); }));

    const auto before = juce::Time::getMillisecondCounterHiRes();
    list = nullptr;
    const auto took = juce::Time::getMillisecondCounterHiRes() - before;
    MESSAGE ("destroyed in " << took << " ms");
    CHECK (took < phazite::test::hangTimeout); // it returned, without waiting for the hook's limit
    CHECK_FALSE (packs.folder.getChildFile ("Stand-In Strings").exists());
    CHECK_FALSE (packs.getWork().exists());
}

TEST_CASE ("The packs destroyed while one checks a zip installed from a file (Phazite quitting) return at once, and install nothing")
{
    const StandInPackRelease source;
    PacksFolder packs;
    std::atomic<bool> checking { false };
    auto list = std::make_unique<phazite::SoundPacks> (packs.folder, std::vector<SoundPack::Release> { source.release },
                                                       phazite::Download::Opener(), phazite::PluginInstalls::deleteInstead);
    (*list)[0].setBeforeChecking (
        [&checking] (const std::function<bool()>& shouldStop)
        {
            checking = true;
            const auto until = juce::Time::getMillisecondCounter() + (juce::uint32) phazite::test::hangTimeout;

            while (! shouldStop() && juce::Time::getMillisecondCounter() < until)
                juce::Thread::sleep (1);
        });
    (*list)[0].installFromFile (source.zip);
    REQUIRE (phazite::test::runTimersUntil ([&checking] { return checking.load(); }));
    CHECK ((*list)[0].getState() == SoundPack::State::installing);

    const auto before = juce::Time::getMillisecondCounterHiRes();
    list = nullptr;
    const auto took = juce::Time::getMillisecondCounterHiRes() - before;
    MESSAGE ("destroyed in " << took << " ms");
    CHECK (took < phazite::test::hangTimeout); // it returned, without waiting for the hook's limit
    CHECK_FALSE (packs.folder.getChildFile ("Stand-In Strings").exists());
    CHECK_FALSE (packs.getWork().exists());
}

TEST_CASE ("Remove sends a pack away (to the recycle bin, deleted in tests), and it installs again")
{
    const StandInPackRelease source;
    PacksFolder packs;
    auto pack = makePack (packs, source.release);
    pack->download();
    REQUIRE (waitForSoundPack (*pack));
    REQUIRE (pack->isInstalled());

    // Beside it, in the packs' folder: a file, a folder, and a folder named as it is but longer. They stay.
    REQUIRE (packs.folder.getChildFile ("Notes.txt").create());
    REQUIRE (packs.folder.getChildFile ("Other Pack/Bowed.sfz").create());
    REQUIRE (packs.folder.getChildFile ("Stand-In Strings 2/Bowed.sfz").create());

    pack->remove();
    REQUIRE (waitForSoundPack (*pack));
    CHECK (pack->getError() == juce::String());
    CHECK (pack->getState() == SoundPack::State::notInstalled);
    CHECK_FALSE (pack->isInstalled());
    CHECK_FALSE (pack->getFolder().exists());
    CHECK_FALSE (packs.getWork().exists());
    CHECK (packs.folder.getChildFile ("Notes.txt").existsAsFile());
    CHECK (packs.folder.getChildFile ("Other Pack/Bowed.sfz").existsAsFile());
    CHECK (packs.folder.getChildFile ("Stand-In Strings 2/Bowed.sfz").existsAsFile());
    CHECK (packs.listTop() == juce::StringArray { "Packs" });

    pack->download();
    REQUIRE (waitForSoundPack (*pack));
    CHECK (pack->getState() == SoundPack::State::installed);
    CHECK (pack->getFolder().getChildFile ("Bowed.sfz").existsAsFile());
}

TEST_CASE ("A pack whose catalogue pins another zip offers an update, which replaces what is installed")
{
    const StandInPackRelease first;
    PacksFolder packs;
    auto pack = makePack (packs, first.release);
    pack->download();
    REQUIRE (waitForSoundPack (*pack));
    REQUIRE (pack->isInstalled());

    // The next version: one more file, its own zip and pin.
    const StandInPackRelease second;
    phazite::test::writeText (second.folder.getChildFile ("Plucked Soft.sfz"), "<region> sample=Samples/C3.wav\n");
    const auto zip =
        phazite::test::zipFolder (second.folder, second.temp.folder.getChildFile ("Stand-In-Strings-2.0.zip"), "Stand-In Strings/");
    auto release = makeReleaseOf (zip, second);
    release.version = "2.0";

    pack = makePack (packs, release);
    CHECK (pack->getState() == SoundPack::State::installed);
    CHECK (pack->isInstalled());
    CHECK (pack->hasUpdate());

    pack->download();
    REQUIRE (waitForSoundPack (*pack));
    CHECK (pack->getState() == SoundPack::State::installed);
    CHECK_FALSE (pack->hasUpdate());
    CHECK (pack->getFolder().getChildFile ("Plucked Soft.sfz").existsAsFile());
    CHECK (SoundPack::readRecord (pack->getFolder())->version == juce::String ("2.0"));
    CHECK_FALSE (packs.getWork().exists());
}

TEST_CASE ("Two of the catalogue's packs install at once, each into its own folder, with Phazite's own")
{
    const StandInPackRelease strings;
    phazite::test::PackRelease sounds;
    PacksFolder packs;
    auto other = strings.release;
    other.name = "Other Strings";
    other.id = "other-strings";

    phazite::SoundPacks list (packs.folder, { sounds.release, strings.release }, {}, phazite::PluginInstalls::deleteInstead);
    list.add (other);
    REQUIRE (list.size() == 3);
    CHECK_FALSE (list[0].getRelease().catalogued);

    for (int i = 0; i < 3; ++i)
        list[i].download();

    for (int i = 0; i < 3; ++i)
    {
        REQUIRE (waitForSoundPack (list[i]));
        CHECK (list[i].getState() == SoundPack::State::installed);
    }

    CHECK (packs.folder.getChildFile ("Phazite Sounds/Drums/Kick.wav").existsAsFile());
    CHECK (packs.folder.getChildFile ("Stand-In Strings/Bowed.sfz").existsAsFile());
    CHECK (packs.folder.getChildFile ("Other Strings/Bowed.sfz").existsAsFile());
    CHECK (SoundPack::readRecord (packs.folder.getChildFile ("Phazite Sounds")).has_value()); // Phazite's own have one too
    CHECK_FALSE (packs.getWork().exists());
}

TEST_CASE ("A pack added after the library was made is a root of the library's, its programs found and its recordings not")
{
    const StandInPackRelease source;
    PacksFolder packs;
    phazite::SoundPacks list (packs.folder, { phazite::test::PackRelease().release }, {}, phazite::PluginInstalls::deleteInstead);
    phazite::Settings settings;
    phazite::Library library (phazite::test::getEngineContext(), settings, {}, {}, {}, {}, nullptr, list.getOtherFolders());
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    CHECK (library.getPacks().isEmpty());

    // As the app does when the list grows (AppServices.cpp): the library takes the packs' folders.
    struct Follow final : phazite::SoundPacks::Listener
    {
        explicit Follow (phazite::SoundPacks& p, phazite::Library& l)
            : packs (p),
              library (l)
        {
            packs.addListener (this);
        }

        ~Follow() override { packs.removeListener (this); }
        void soundPackAdded (SoundPack&) override { library.setPacks (packs.getOtherFolders()); }

        phazite::SoundPacks& packs;
        phazite::Library& library;
    } follow (list, library);

    auto& added = list.add (source.release);
    CHECK (library.getPacks().contains (added.getFolder()));

    added.download();
    REQUIRE (waitForSoundPack (added));
    library.refresh();
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));

    juce::StringArray found;

    for (const auto& item : *library.getIndex())
        found.add (item.file.getRelativePathFrom (packs.folder).replaceCharacter ('\\', '/'));

    CHECK (found.contains ("Stand-In Strings/Bowed.sfz"));
    CHECK (found.contains ("Stand-In Strings/Plucked.sfz"));
    CHECK_FALSE (found.contains ("Stand-In Strings/Extras/Map.sfz")); // an SFZ no list names
    CHECK_FALSE (found.contains ("Stand-In Strings/Samples/C3.wav")); // an instrument's recording

    // Its folder lists that SFZ, as a file, and the index stays without it once listed (a listing patches the index).
    auto listsMap = false;
    const auto listing = library.startListing (added.getFolder().getChildFile ("Extras"),
                                               [&listsMap] (std::optional<std::vector<phazite::LibraryItem>> rows)
                                               {
                                                   if (rows.has_value())
                                                       listsMap =
                                                           std::any_of (rows->begin(), rows->end(), [] (const phazite::LibraryItem& row)
                                                                        { return row.file.getFileName() == "Map.sfz"; });
                                               });
    REQUIRE (phazite::test::dispatchMessagesUntil ([&listsMap] { return listsMap; }));
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));

    for (const auto& item : *library.getIndex())
        CHECK_FALSE (item.file.getFileName() == "Map.sfz");
}

TEST_CASE ("A pack of sounds, whose entry names no program, installs from the catalogue, and the browser lists every sound and MIDI file "
           "of it")
{
    // A pack as the maker zips it: sounds and loops, a loop's notes beside it, and no instrument.
    PacksFolder packs;
    const auto folder = packs.temp.folder.getChildFile ("made/Stand-In Loops");
    phazite::test::writeSound (folder.getChildFile ("Drums/Kick.wav"), 0.3);
    phazite::test::writeSound (folder.getChildFile ("Loops/Bass 120 BPM Am.wav"), 2.0);
    phazite::test::writeText (folder.getChildFile ("LICENSE.txt"), "Creative Commons Legal Code\n\nCC0 1.0 Universal\n");
    juce::MidiMessageSequence notes;
    notes.addEvent (juce::MidiMessage::noteOn (1, 45, 0.8f), 0.0);
    notes.addEvent (juce::MidiMessage::noteOff (1, 45), 480.0);
    juce::MidiFile midi;
    midi.setTicksPerQuarterNote (480);
    midi.addTrack (notes);
    juce::MemoryOutputStream bytes;
    REQUIRE (midi.writeTo (bytes));
    REQUIRE (folder.getChildFile ("Loops/Bass 120 BPM Am.mid").replaceWithData (bytes.getData(), bytes.getDataSize()));
    const auto zip = phazite::test::zipFolder (folder, folder.getSiblingFile ("Stand-In-Loops-1.zip"), "Stand-In Loops/");

    // The catalogue's entry for it, as its file says it.
    const juce::String address = "https://github.com/maker/loops/releases/download/v1/Stand-In-Loops-1.zip";
    const auto catalogue = phazite::readCatalogue (
        juce::String (R"({ "entries": [ { "id": "stand-in-loops", "name": "Stand-In Loops", "maker": "A Maker", "kind": "sounds",
                           "what": "2 sounds and loops.", "licence": "CC0-1.0", "version": "1",
                           "licenceUrl": "https://github.com/maker/loops/blob/main/LICENSE.txt", "homepage": "https://github.com/maker/loops",
                           "archives": { "any": { "url": "ADDRESS", "size": SIZE, "sha256": "SHA256", "topFolder": "Stand-In Loops",
                                                  "licenceFile": "Stand-In Loops/LICENSE.txt" } } } ] })")
            .replace ("ADDRESS", address)
            .replace ("SIZE", juce::String (zip.getSize()))
            .replace ("SHA256", juce::SHA256 (zip).toHexString()));
    REQUIRE (catalogue.problems == juce::StringArray());
    const auto releases = phazite::SoundPacks::getCatalogueReleases (catalogue);
    REQUIRE (releases.size() == 1);
    CHECK_FALSE (releases.front().holdsInstruments());

    phazite::test::PackServer server;
    server.answer (juce::URL (address), zip);
    phazite::SoundPacks list (packs.folder, { phazite::test::PackRelease().release, releases.front() }, server.getOpener(),
                              phazite::PluginInstalls::deleteInstead);
    auto& pack = *list.find ("Stand-In Loops");
    pack.download();
    REQUIRE (waitForSoundPack (pack));
    CHECK (pack.getError() == juce::String());
    REQUIRE (pack.isInstalled());
    const auto record = SoundPack::readRecord (pack.getFolder());
    REQUIRE (record.has_value());
    CHECK (record->programs.isEmpty());
    CHECK (record->instrumentFolders.isEmpty());

    phazite::Settings settings;
    phazite::Library library (phazite::test::getEngineContext(), settings, {}, {}, {}, {}, nullptr, list.getOtherFolders());
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    juce::StringArray found;

    for (const auto& item : *library.getIndex())
        found.add (item.file.getRelativePathFrom (packs.folder).replaceCharacter ('\\', '/'));

    found.sort (true);
    CHECK (found
           == juce::StringArray { "Stand-In Loops/Drums/Kick.wav", "Stand-In Loops/Loops/Bass 120 BPM Am.mid",
                                  "Stand-In Loops/Loops/Bass 120 BPM Am.wav" });
}

TEST_CASE ("The library's walk of an installed pack lists no folder of its instruments, however many recordings they hold")
{
    PacksFolder packs;
    const auto pack = phazite::test::writeStandInPack (packs.folder.getChildFile ("Stand-In Strings"));
    phazite::test::markInstalled (pack, "Stand-In Strings", 1, { "Bowed.sfz", "Plucked.sfz" }, { "Samples" });

    // 5,000 recordings in 10 folders inside the instruments' folder, as a large pack holds them.
    for (int folder = 0; folder < 10; ++folder)
        for (int file = 0; file < 500; ++file)
            REQUIRE (pack.getChildFile ("Samples/Layer " + juce::String (folder) + "/Note " + juce::String (file) + ".wav").create());

    std::mutex guard;
    juce::Array<juce::File> listed; // the folders the walk listed

    phazite::Settings settings;
    phazite::Library library (phazite::test::getEngineContext(), settings, {}, {}, {}, {},
                              [&] (const juce::File& folder)
                              {
                                  const std::scoped_lock lock (guard);
                                  listed.add (folder);
                              },
                              { pack });
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));

    const std::scoped_lock lock (guard);
    const auto samples = pack.getChildFile ("Samples");
    CHECK (listed.contains (pack));                         // the pack's own folder
    CHECK (listed.contains (pack.getChildFile ("Extras"))); // a folder of its that isn't an instrument's

    for (const auto& folder : listed)
    {
        CAPTURE (folder.getFullPathName());
        CHECK_FALSE ((folder == samples || folder.isAChildOf (samples)));
    }

    for (const auto& item : *library.getIndex())
        CHECK_FALSE (item.file.isAChildOf (pack.getChildFile ("Samples")));
}

TEST_CASE ("The packs' work folder (half-unpacked installs, a version an update kept) is never listed, indexed or found, whichever "
           "library folder reaches it")
{
    PacksFolder packs;
    const auto pack = phazite::test::writeStandInPack (packs.folder.getChildFile ("Stand-In Strings"));
    phazite::test::markInstalled (pack, "Stand-In Strings", 1, { "Bowed.sfz", "Plucked.sfz" }, { "Samples" });
    const auto work = packs.getWork();
    REQUIRE (work.getChildFile ("Stand-In Strings (installing)/Unfinished.sfz").create());
    REQUIRE (work.getChildFile ("Stand-In Strings (removing)/Samples/Kept Note.wav").create());
    REQUIRE (work.getChildFile ("Half Sent.wav").create());

    // A user's folder that holds the packs' folder and its work folder beside it.
    phazite::Settings settings;
    phazite::Library library (phazite::test::getEngineContext(), settings, {}, {}, {}, {}, nullptr, { pack });
    library.addUserFolder (packs.temp.folder);
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));

    const auto isInWork = [&work] (const juce::File& file) { return file == work || file.isAChildOf (work); };
    juce::StringArray found;

    for (const auto& item : *library.getIndex())
    {
        found.add (item.file.getFileName());
        CHECK_FALSE (isInWork (item.file));
    }

    CHECK (found.contains ("Bowed.sfz")); // the walk went through the user's folder

    for (const auto* query : { "Unfinished", "Kept Note", "Half Sent", "installing", "work" })
    {
        CAPTURE (query);
        CHECK (library.search (query).empty());
    }

    // The user's folder lists the packs' folder, not the work folder; the work folder, asked for, lists nothing.
    const auto listedThere = [&library] (const juce::File& folder)
    {
        std::optional<std::vector<phazite::LibraryItem>> rows;
        const auto listing = library.startListing (folder,
                                                   [&rows] (std::optional<std::vector<phazite::LibraryItem>> given)
                                                   {
                                                       if (given.has_value())
                                                           rows = std::move (given);
                                                   });
        REQUIRE (phazite::test::dispatchMessagesUntil ([&rows] { return rows.has_value(); }));
        REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
        juce::StringArray names;

        for (const auto& row : *rows)
            names.add (row.file.getFileName());

        return names;
    };

    const auto top = listedThere (packs.temp.folder);
    CHECK (top.contains (packs.folder.getFileName()));
    CHECK_FALSE (top.contains (work.getFileName()));
    CHECK (listedThere (work).isEmpty());

    for (const auto& item : *library.getIndex())
        CHECK_FALSE (isInWork (item.file));
}

//==============================================================================
namespace
{
// A recycle bin for a test: what it takes moves into its folder, whole, and is counted; or, refusing, it takes nothing.
struct TestBin
{
    explicit TestBin (const juce::File& f)
        : folder (f)
    {
    }

    SoundPack::Discard getDiscard()
    {
        return [this] (const juce::File& thrown)
        {
            if (refusing || ! folder.createDirectory())
                return false;

            const auto into = folder.getNonexistentChildFile (thrown.getFileName(), {}, true);

            if (! thrown.moveFileTo (into))
                return false;

            taken.add (into);
            return true;
        };
    }

    const juce::File folder;
    bool refusing = false;
    juce::Array<juce::File> taken;
};

// A pack's install, by its own release, that throws away into the test's bin.
std::unique_ptr<SoundPack> makePackWithBin (const PacksFolder& packs, SoundPack::Release release, TestBin& bin)
{
    return std::make_unique<SoundPack> (packs.folder, std::move (release), phazite::Download::Opener(), bin.getDiscard());
}

// The stand-in's next version: one more file, its own zip and pin.
struct SecondVersion
{
    SecondVersion()
    {
        phazite::test::writeText (source.folder.getChildFile ("Plucked Soft.sfz"), "<region> sample=Samples/C3.wav\n");
        const auto zip =
            phazite::test::zipFolder (source.folder, source.temp.folder.getChildFile ("Stand-In-Strings-2.0.zip"), "Stand-In Strings/");
        release = makeReleaseOf (zip, source);
        release.version = "2.0";
    }

    const StandInPackRelease source;
    SoundPack::Release release;
};
} // namespace

TEST_CASE ("An update whose version before the recycle bin won't take keeps it whole in the work folder, and says where")
{
    const StandInPackRelease first;
    PacksFolder packs;
    TestBin bin (packs.temp.folder.getChildFile ("Bin"));
    auto pack = makePackWithBin (packs, first.release, bin);
    pack->download();
    REQUIRE (waitForSoundPack (*pack));
    REQUIRE (pack->isInstalled());

    const SecondVersion second;
    bin.refusing = true;
    pack = makePackWithBin (packs, second.release, bin);
    pack->download();
    REQUIRE (waitForSoundPack (*pack));

    // The new version is in; the one before, whole, in the work folder, which the row's words name.
    CHECK (pack->isInstalled());
    CHECK_FALSE (pack->hasUpdate());
    CHECK (pack->getFolder().getChildFile ("Plucked Soft.sfz").existsAsFile());
    const auto left = packs.getWork().findChildFiles (juce::File::findDirectories, false);
    REQUIRE (left.size() == 1);
    CHECK (left[0].getChildFile ("Bowed.sfz").existsAsFile());
    CHECK_FALSE (left[0].getChildFile ("Plucked Soft.sfz").exists());
    CHECK (SoundPack::readRecord (left[0])->version == juce::String ("1.0"));
    CHECK (pack->getState() == SoundPack::State::failed);
    CHECK (pack->getError()
           == "Stand-In Strings is installed, but the files of the version before couldn't go to the recycle bin: they are in "
                  + left[0].getFullPathName() + ".");
    CHECK (bin.taken.isEmpty());

    // The next start throws it away, once the bin takes it.
    bin.refusing = false;
    {
        const phazite::SoundPacks list (packs.folder, std::vector<SoundPack::Release> { second.release }, phazite::Download::Opener(),
                                        bin.getDiscard());
        REQUIRE (phazite::test::runTimersUntil ([&packs] { return ! packs.getWork().exists(); }));
    }
    REQUIRE (bin.taken.size() == 1);
    CHECK (bin.taken[0].getChildFile ("Bowed.sfz").existsAsFile());
    CHECK (pack->isInstalled());
}

TEST_CASE ("The packs' work folder is cleared of what a run stopped by force left, as Phazite starts: unpackings and downloads "
           "deleted, packs set aside thrown away")
{
    PacksFolder packs;
    TestBin bin (packs.temp.folder.getChildFile ("Bin"));
    const auto work = packs.getWork();
    REQUIRE (work.getChildFile ("Stand-In Strings (installing)/Bowed.sfz").create());
    REQUIRE (work.getChildFile ("Stand-In Strings.zip").create());
    REQUIRE (work.getChildFile ("Stand-In Strings.zip.part").create());
    REQUIRE (work.getChildFile ("Other Strings (removing)/Bowed.sfz").create());
    REQUIRE (work.getChildFile ("Other Strings (removing) (2)/Bowed.sfz").create());
    REQUIRE (packs.folder.getChildFile ("Stand-In Strings/Bowed.sfz").create()); // a pack's own: never touched

    SUBCASE ("the bin takes them")
    {
        {
            const phazite::SoundPacks list (packs.folder, std::vector<SoundPack::Release> { StandInPackRelease().release },
                                            phazite::Download::Opener(), bin.getDiscard());
            REQUIRE (phazite::test::runTimersUntil ([&work] { return ! work.exists(); }));
        }

        // The tidy's thread, which fills the bin, ended with the list.
        CHECK (bin.taken.size() == 2);
        CHECK (packs.folder.getChildFile ("Stand-In Strings/Bowed.sfz").existsAsFile());
    }

    SUBCASE ("the bin refuses: what was set aside stays whole, the rest goes")
    {
        bin.refusing = true;
        const phazite::SoundPacks list (packs.folder, std::vector<SoundPack::Release> { StandInPackRelease().release },
                                        phazite::Download::Opener(), bin.getDiscard());
        REQUIRE (phazite::test::runTimersUntil ([&work] { return ! work.getChildFile ("Stand-In Strings.zip").exists(); }));
        REQUIRE (phazite::test::runTimersUntil ([&work]
                                                { return work.findChildFiles (juce::File::findFilesAndDirectories, false).size() == 2; }));
        CHECK (work.getChildFile ("Other Strings (removing)/Bowed.sfz").existsAsFile());
        CHECK (work.getChildFile ("Other Strings (removing) (2)/Bowed.sfz").existsAsFile());
        CHECK_FALSE (work.getChildFile ("Stand-In Strings (installing)").exists());
    }
}

TEST_CASE ("A pack's folder without Phazite's record of it (an earlier build's, or copied in) isn't installed, and Install puts the "
           "pack in its place, the folder there to the recycle bin")
{
    const StandInPackRelease source;
    PacksFolder packs;
    TestBin bin (packs.temp.folder.getChildFile ("Bin"));
    const auto there = packs.folder.getChildFile ("Stand-In Strings");
    REQUIRE (there.getChildFile ("Mine.sfz").create());
    REQUIRE (there.getChildFile ("Samples/Mine.wav").create());

    auto pack = makePackWithBin (packs, source.release, bin);
    CHECK (pack->getState() == SoundPack::State::notInstalled);
    CHECK_FALSE (pack->isInstalled());

    pack->download();
    REQUIRE (waitForSoundPack (*pack));
    CHECK (pack->getState() == SoundPack::State::installed);
    CHECK (there.getChildFile ("Bowed.sfz").existsAsFile());
    CHECK_FALSE (there.getChildFile ("Mine.sfz").exists());
    REQUIRE (bin.taken.size() == 1);
    CHECK (bin.taken[0].getChildFile ("Mine.sfz").existsAsFile());
    CHECK (bin.taken[0].getChildFile ("Samples/Mine.wav").existsAsFile());
    CHECK_FALSE (packs.getWork().exists());
}

TEST_CASE ("A pack's record that is too large, names a path outside its folder or another pack is no record: nothing is installed, "
           "listed or removed by it")
{
    PacksFolder packs;
    const auto folder = phazite::test::writeStandInPack (packs.folder.getChildFile ("Stand-In Strings"));
    REQUIRE (packs.folder.getChildFile ("Elsewhere/Bowed.sfz").create());
    const auto release = StandInPackRelease().release;
    const auto recordFile = folder.getChildFile (SoundPack::recordFileName);

    const auto writeRecordOf = [&] (const juce::String& id, const juce::StringArray& programs, const juce::StringArray& folders)
    {
        SoundPack::writeRecord (folder, { .id = id,
                                          .version = "1.0",
                                          .sha256 = release.sha256,
                                          .programs = programs,
                                          .instrumentFolders = folders,
                                          .licenceFile = {} });
    };

    // Its own, as Phazite writes it, is one.
    writeRecordOf (release.id, { "Bowed.sfz" }, { "Samples" });
    REQUIRE (SoundPack::readRecord (folder).has_value());
    REQUIRE (makePack (packs, release)->isInstalled());

    struct Bad
    {
        const char* what;
        std::function<void()> write;
    };

    const Bad bad[] {
        { "a path that climbs", [&] { writeRecordOf (release.id, { "../Elsewhere/Bowed.sfz" }, { "Samples" }); } },
        { "a folder that climbs", [&] { writeRecordOf (release.id, { "Bowed.sfz" }, { "../Elsewhere" }); } },
        { "an absolute path",
          [&] { writeRecordOf (release.id, { packs.folder.getChildFile ("Elsewhere/Bowed.sfz").getFullPathName() }, {}); } },
        { "a path from the root", [&] { writeRecordOf (release.id, { "/Elsewhere/Bowed.sfz" }, {}); } },
        { "over 64 KiB",
          [&]
          {
              // Its own record, as it would be read, but for the white space after it.
              writeRecordOf (release.id, { "Bowed.sfz" }, { "Samples" });
              recordFile.appendText (juce::String::repeatedString (" ", (int) SoundPack::maxRecordBytes));
              REQUIRE (recordFile.getSize() > SoundPack::maxRecordBytes);
          } },
    };

    for (const auto& each : bad)
    {
        CAPTURE (each.what);
        each.write();
        CHECK_FALSE (SoundPack::readRecord (folder).has_value());
        CHECK_FALSE (phazite::Library::readPackContents (folder).has_value());
        CHECK_FALSE (makePack (packs, release)->isInstalled());
    }

    // Another pack's record: read, but not this pack's, which isn't installed; its Remove goes only for its own folder.
    writeRecordOf ("other-strings", { "Bowed.sfz" }, { "Samples" });
    CHECK (SoundPack::readRecord (folder).has_value());
    auto pack = makePack (packs, release);
    CHECK_FALSE (pack->isInstalled());
    pack->remove();
    REQUIRE (waitForSoundPack (*pack));
    CHECK_FALSE (folder.exists());
    CHECK (packs.folder.getChildFile ("Elsewhere/Bowed.sfz").existsAsFile());
}
