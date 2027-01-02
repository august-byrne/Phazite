// SPDX-License-Identifier: AGPL-3.0-or-later
// The catalogue's reader (services/Catalogue.h): the list that ships read whole, and a file anyone could have written read
// entry by entry, every field judged, an entry that breaks a rule left out and counted, and limits on what it takes.
#include "CatalogueTestHelpers.h"
#include "song/base/WholeFile.h"

#include <functional>
#include <set>

using phazite::Catalogue;
using phazite::CatalogueEntry;

namespace
{
Catalogue readWith (const std::function<void (juce::DynamicObject&)>& change)
{
    auto entry = phazite::test::makeEntryJson ("b");
    change (*entry.getDynamicObject());
    return phazite::readCatalogue (
        phazite::test::makeCatalogueText ({ phazite::test::makeEntryJson ("a"), entry, phazite::test::makeEntryJson ("c") }));
}

juce::DynamicObject& getArchive (juce::DynamicObject& entry, const char* platform = phazite::windowsPlatform)
{
    auto* archive = entry.getProperty ("archives").getDynamicObject()->getProperty (platform).getDynamicObject();
    REQUIRE (archive != nullptr);
    return *archive;
}

// Whether the entry so changed is left out, counted, and said why, and the two beside it read.
void checkLeftOut (const std::function<void (juce::DynamicObject&)>& change)
{
    const auto catalogue = readWith (change);
    REQUIRE (catalogue.entries.size() == 2);
    CHECK (catalogue.entries[0].id == "a");
    CHECK (catalogue.entries[1].id == "c");
    CHECK (catalogue.leftOut == 1);
    REQUIRE (catalogue.problems.size() == 1);
    CHECK (catalogue.problems[0].startsWith ("Entry 2"));
}

void checkRead (const std::function<void (juce::DynamicObject&)>& change)
{
    const auto catalogue = readWith (change);
    CHECK (catalogue.entries.size() == 3);
    CHECK (catalogue.leftOut == 0);
    CHECK (catalogue.problems.isEmpty());
}

juce::var list (const juce::StringArray& items)
{
    juce::Array<juce::var> values;

    for (const auto& item : items)
        values.add (item);

    return values;
}

// An entry made a sound pack's: one archive for every platform, its pack in a top folder with its licence's text, two
// programs and an instruments' folder.
void makePack (juce::DynamicObject& entry)
{
    entry.setProperty ("kind", "sounds");
    entry.removeProperty ("category");
    entry.setProperty ("licence", "CC0-1.0");
    auto archive = getArchive (entry).clone();
    archive->removeProperty ("plugins");
    archive->setProperty ("topFolder", "Pack");
    archive->setProperty ("licenceFile", "Pack/LICENSE");
    archive->setProperty ("programs", list ({ "Pack/One.sfz", "Pack/Programs/Two.sfz" }));
    archive->setProperty ("instrumentFolders", list ({ "Pack/Samples" }));
    auto* archives = new juce::DynamicObject();
    archives->setProperty (phazite::anyPlatform, juce::var (archive.release()));
    entry.setProperty ("archives", juce::var (archives));
}

juce::DynamicObject& getPackArchive (juce::DynamicObject& entry)
{
    return getArchive (entry, phazite::anyPlatform);
}

// Whether the entry made a sound pack's, then so changed, is left out, or read.
void checkPackLeftOut (const std::function<void (juce::DynamicObject&)>& change)
{
    checkLeftOut (
        [&change] (auto& e)
        {
            makePack (e);
            change (e);
        });
}

void checkPackRead (const std::function<void (juce::DynamicObject&)>& change)
{
    checkRead (
        [&change] (auto& e)
        {
            makePack (e);
            change (e);
        });
}
} // namespace

TEST_CASE (
    "The catalogue that ships is read whole: every entry, each plug-in with a download for Windows, under a licence Phazite's may sit beside")
{
    const auto catalogue = phazite::readCatalogueFile (phazite::test::getSourceCatalogueFile());
    CHECK (catalogue.problems.joinIntoString ("\n") == "");
    CHECK (catalogue.leftOut == 0);

    // The licence's name as the maker's repository states it (docs/design/catalogue.md): the plain forms, and "-or-later" only
    // where the maker's own words say so.
    const juce::StringArray allowed { "GPL-3.0", "GPL-2.0",      "AGPL-3.0",     "GPL-3.0-or-later", "AGPL-3.0-or-later",
                                      "MIT",     "BSD-2-Clause", "BSD-3-Clause", "Apache-2.0",       "ISC",
                                      "Zlib",    "BSL-1.0",      "CC0-1.0" };

    std::set<juce::String> ids;

    for (const auto& entry : catalogue.entries)
    {
        CAPTURE (entry.id);
        CHECK (ids.insert (entry.id).second);
        CHECK (allowed.contains (entry.licence));

        if (entry.kind == CatalogueEntry::Kind::plugin)
            CHECK (entry.findArchive (phazite::windowsPlatform) != nullptr);

        if (entry.kind == CatalogueEntry::Kind::link)
            CHECK (entry.archives.empty());

        // A sound pack is in the public domain, in one zip for every platform.
        CHECK ((entry.kind == CatalogueEntry::Kind::sounds) == (entry.licence == "CC0-1.0"));

        if (entry.kind == CatalogueEntry::Kind::sounds)
        {
            REQUIRE (entry.archives.size() == 1);
            CHECK (entry.archives.front().platform == phazite::anyPlatform);
            CHECK (entry.archives.front().licenceFile.isNotEmpty());
        }

        // Its page and its licence's text are its maker's repository's, where anyone can check them.
        const auto page = entry.homepage.toString (false);
        CHECK (page.startsWith ("https://github.com/"));
        CHECK (entry.licenceUrl.toString (false).startsWith (page + "/blob/"));
    }

    // The first list (docs/design/catalogue.md): the plug-ins Phazite installs, those it installs on Linux too, and those
    // whose pages it opens.
    const juce::StringArray plugins { "dexed",       "six-sines", "js80p",       "ripplerx",    "jc303",  "intersect", "dragonfly-reverb",
                                      "cloudreverb", "reev-r",    "master-me",   "zam-plugins", "gate12", "time12",    "filtr",
                                      "fire",        "peakeater", "wolf-shaper", "aida-x" };
    CHECK (plugins.size() == 18);
    const juce::StringArray onLinux { "dexed",       "six-sines", "js80p",  "ripplerx", "jc303",      "intersect",
                                      "cloudreverb", "reev-r",    "gate12", "fire",     "wolf-shaper" };
    const juce::StringArray links { "sfizz",           "zl-equalizer-2",     "surge-xt",   "geonkick", "odin-2",  "wavetable",
                                    "chow-tape-model", "neural-amp-modeler", "neuralnote", "plugdata", "cardinal" };

    for (const auto& id : plugins)
    {
        CAPTURE (id);
        const auto* entry = catalogue.find (id);
        REQUIRE (entry != nullptr);
        CHECK (entry->kind == CatalogueEntry::Kind::plugin);
        CHECK ((entry->findArchive (phazite::linuxPlatform) != nullptr) == onLinux.contains (id));
    }

    for (const auto& id : links)
    {
        CAPTURE (id);
        const auto* entry = catalogue.find (id);
        REQUIRE (entry != nullptr);
        CHECK (entry->kind == CatalogueEntry::Kind::link);
    }

    // The sound packs (docs/design/catalogue.md, "The sound packs"): those of instruments, each program measured as the
    // Sampler loads it, and those of sounds and loops, which name none.
    const juce::StringArray instruments {
        "phazite-basses", "phazite-drum-kits", "phazite-guitars",       "upright-piano-kw", "spanish-classical-guitar",
        "emilyguitar",    "growlybass",        "d-smolken-double-bass", "string-cyborgs",   "ganjo"
    };
    const juce::StringArray sounds { "phazite-cinematic", "phazite-dnb",   "phazite-dubstep",        "phazite-future",
                                     "phazite-hip-hop",   "phazite-house", "phazite-latin-and-afro", "phazite-live-band",
                                     "phazite-retrowave", "phazite-rnb",   "phazite-techno",         "phazite-textures",
                                     "phazite-trance",    "phazite-trap" };

    for (const auto* packs : { &instruments, &sounds })
    {
        for (const auto& id : *packs)
        {
            CAPTURE (id);
            const auto* entry = catalogue.find (id);
            REQUIRE (entry != nullptr);
            REQUIRE (entry->kind == CatalogueEntry::Kind::sounds);
            const auto* archive = entry->findArchive (phazite::windowsPlatform);
            CHECK (archive == entry->findArchive (phazite::linuxPlatform));
            CHECK (archive->programs.isEmpty() == (packs == &sounds));
            CHECK (archive->instrumentFolders.isEmpty() == (packs == &sounds));

            // Phazite's own: a release of their one repository, its zip named after the pack and its version, everything in
            // it in a folder of the pack's name.
            const auto own = id.startsWith ("phazite-");
            CHECK (own == (entry->maker == "Phazite"));

            if (own)
            {
                CHECK (entry->homepage.toString (false) == "https://github.com/august-byrne/phazite-sounds");
                CHECK (archive->url.getFileName() == entry->name.replaceCharacter (' ', '-') + "-" + entry->version + ".zip");
                CHECK (archive->topFolder == entry->name);
                CHECK (archive->licenceFile == entry->name + "/LICENSE.txt");
            }
        }
    }

    CHECK (catalogue.entries.size() == (size_t) (plugins.size() + links.size() + instruments.size() + sounds.size()));

    // JS80P's build needs AVX, and the page says so.
    CHECK (catalogue.find ("js80p")->note.contains ("AVX"));

    // Licences as the makers state them: the GPL's "-or-later" only where AIDA-X's own words say so; JC303's note tells of
    // its parts under the AGPL.
    CHECK (catalogue.find ("aida-x")->licence == "GPL-3.0-or-later");
    CHECK (catalogue.find ("zam-plugins")->licence == "GPL-2.0");
    CHECK (catalogue.find ("jc303")->licence == "GPL-3.0");
    CHECK (catalogue.find ("jc303")->note.contains ("AGPL-3.0"));

    // Stochas sends notes to the instrument after it, which Phazite doesn't take from a plug-in yet.
    CHECK (catalogue.find ("stochas") == nullptr);
}

TEST_CASE ("A catalogue's entry is read as it is written, every field")
{
    const auto catalogue = phazite::readCatalogue (phazite::test::makeCatalogueText ({ phazite::test::makeEntryJson() }));
    REQUIRE (catalogue.entries.size() == 1);
    CHECK (catalogue.leftOut == 0);
    const auto& entry = catalogue.entries.front();
    CHECK (entry.id == "test-plugin");
    CHECK (entry.name == "Test Plugin");
    CHECK (entry.maker == "A Maker");
    CHECK (entry.kind == CatalogueEntry::Kind::plugin);
    CHECK (entry.category == CatalogueEntry::Category::effect);
    CHECK (entry.what == "Makes a sound of its own.");
    CHECK (entry.licence == "GPL-3.0-or-later");
    CHECK (entry.licenceUrl.toString (false) == "https://github.com/maker/test-plugin/blob/main/LICENSE");
    CHECK (entry.homepage.toString (false) == "https://github.com/maker/test-plugin");
    CHECK (entry.version == "1.0");
    CHECK (entry.note == "Something to know.");
    REQUIRE (entry.archives.size() == 2);

    const auto* windows = entry.findArchive (phazite::windowsPlatform);
    REQUIRE (windows != nullptr);
    CHECK (windows->url.toString (false) == "https://github.com/maker/test-plugin/releases/download/v1.0/test-win.zip");
    CHECK (windows->size == 1000);
    CHECK (windows->sha256 == juce::String::repeatedString ("ab", 32));
    CHECK (windows->plugins == juce::StringArray { "Test/VST3/Test Plugin.vst3" });
    CHECK (windows->licenceFile == "Test/LICENSE");
    CHECK (entry.findArchive (phazite::linuxPlatform) != nullptr);
    CHECK (entry.findArchive ("macos-arm64") == nullptr);
}

TEST_CASE ("A catalogue's entry that breaks a rule is left out and counted, and the entries beside it are read")
{
    SUBCASE ("its id")
    {
        checkLeftOut ([] (auto& e) { e.setProperty ("id", "B"); });
        checkLeftOut ([] (auto& e) { e.setProperty ("id", "-b"); });
        checkLeftOut ([] (auto& e) { e.setProperty ("id", "b c"); });
        checkLeftOut ([] (auto& e) { e.setProperty ("id", "b/c"); });
        checkLeftOut ([] (auto& e) { e.setProperty ("id", juce::String::repeatedString ("b", 65)); });
        checkLeftOut ([] (auto& e) { e.setProperty ("id", 5); });
        checkLeftOut ([] (auto& e) { e.removeProperty ("id"); });
        checkLeftOut ([] (auto& e) { e.setProperty ("id", "a"); }); // the entry before it has it
        checkRead ([] (auto& e) { e.setProperty ("id", juce::String::repeatedString ("b", 64)); });
    }

    SUBCASE ("a field Phazite doesn't know")
    {
        checkLeftOut ([] (auto& e) { e.setProperty ("installer", "run.exe"); });
        checkLeftOut ([] (auto& e) { getArchive (e).setProperty ("run", "Setup.exe"); });
        checkLeftOut (
            [] (auto& e)
            { e.getProperty ("archives").getDynamicObject()->setProperty ("macos-arm64", juce::var (getArchive (e).clone().release())); });
    }

    SUBCASE ("its texts")
    {
        checkLeftOut ([] (auto& e) { e.removeProperty ("name"); });
        checkLeftOut ([] (auto& e) { e.setProperty ("name", ""); });
        checkLeftOut ([] (auto& e) { e.setProperty ("maker", 7); });
        checkLeftOut ([] (auto& e) { e.setProperty ("what", "two\nlines"); });
        checkLeftOut ([] (auto& e) { e.setProperty ("what", juce::String::repeatedString ("w", 2001)); });
        checkLeftOut ([] (auto& e) { e.setProperty ("note", 5); });
        checkLeftOut ([] (auto& e) { e.removeProperty ("version"); });
        checkLeftOut ([] (auto& e) { e.setProperty ("licence", "GPL 3"); });
        checkLeftOut ([] (auto& e) { e.removeProperty ("licence"); });
        checkRead ([] (auto& e) { e.setProperty ("what", juce::String::repeatedString ("w", 2000)); });
        checkRead ([] (auto& e) { e.removeProperty ("note"); });
    }

    SUBCASE ("its words")
    {
        checkLeftOut ([] (auto& e) { e.setProperty ("kind", "installer"); });
        checkLeftOut ([] (auto& e) { e.setProperty ("category", "synth"); });
        checkLeftOut ([] (auto& e) { e.removeProperty ("category"); });
    }

    SUBCASE ("its pages")
    {
        checkLeftOut ([] (auto& e) { e.setProperty ("homepage", "http://github.com/maker/test-plugin"); });
        checkLeftOut ([] (auto& e) { e.setProperty ("homepage", "javascript:alert(1)"); });
        checkLeftOut ([] (auto& e) { e.setProperty ("homepage", "https://github.com/a page"); });
        checkLeftOut ([] (auto& e) { e.setProperty ("homepage", "https://user@github.com/"); });
        checkLeftOut ([] (auto& e) { e.setProperty ("homepage", "https:///path"); });
        checkLeftOut ([] (auto& e) { e.setProperty ("licenceUrl", "file:///C:/LICENSE"); });
        checkLeftOut ([] (auto& e) { e.removeProperty ("licenceUrl"); });
    }

    SUBCASE ("its archives")
    {
        checkLeftOut ([] (auto& e) { e.removeProperty ("archives"); });
        checkLeftOut ([] (auto& e) { e.setProperty ("archives", juce::var (new juce::DynamicObject())); });
        checkLeftOut ([] (auto& e) { e.setProperty ("archives", list ({ "a" })); });
        checkLeftOut ([] (auto& e) { e.getProperty ("archives").getDynamicObject()->setProperty (phazite::windowsPlatform, 5); });
    }

    SUBCASE ("an archive's address: a release's file on GitHub, over HTTPS")
    {
        const juce::StringArray bad { "http://github.com/maker/test-plugin/releases/download/v1.0/test.zip",
                                      "https://gitlab.com/maker/test-plugin/releases/download/v1.0/test.zip",
                                      "https://github.com.example.com/maker/test-plugin/releases/download/v1.0/test.zip",
                                      "https://github.com/maker/test-plugin/archive/v1.0/test.zip",
                                      "https://github.com/maker/test-plugin/releases/download/v1.0/test.zip?x=1",
                                      "https://github.com/maker/test-plugin/releases/download/v1.0/test.zip#x",
                                      "https://github.com/maker/test-plugin/releases/download/v1.0/../test.zip",
                                      "https://github.com/maker/test-plugin/releases/download/v1.0/more/test.zip",
                                      "https://github.com/maker//releases/download/v1.0/test.zip",
                                      "https://github.com/maker/test-plugin/releases/download/v1.0/te st.zip",
                                      "https://user@github.com/maker/test-plugin/releases/download/v1.0/test.zip" };

        for (const auto& url : bad)
        {
            CAPTURE (url);
            CHECK_FALSE (phazite::isArchiveAddress (url));
            checkLeftOut ([&url] (auto& e) { getArchive (e).setProperty ("url", url); });
        }

        CHECK (phazite::isArchiveAddress ("https://github.com/maker/test-plugin/releases/download/v1.0/test.zip"));
    }

    SUBCASE ("an archive's size and SHA-256")
    {
        checkLeftOut ([] (auto& e) { getArchive (e).setProperty ("size", 0); });
        checkLeftOut ([] (auto& e) { getArchive (e).setProperty ("size", -5); });
        checkLeftOut ([] (auto& e) { getArchive (e).setProperty ("size", (juce::int64) phazite::maxCatalogueArchive + 1); });
        checkLeftOut ([] (auto& e) { getArchive (e).setProperty ("size", "1000"); });
        checkLeftOut ([] (auto& e) { getArchive (e).setProperty ("size", 1000.5); });
        checkLeftOut ([] (auto& e) { getArchive (e).setProperty ("sha256", juce::String::repeatedString ("AB", 32)); });
        checkLeftOut ([] (auto& e) { getArchive (e).setProperty ("sha256", juce::String::repeatedString ("a", 63)); });
        checkLeftOut ([] (auto& e) { getArchive (e).setProperty ("sha256", juce::String::repeatedString ("g", 64)); });
        checkLeftOut ([] (auto& e) { getArchive (e).removeProperty ("sha256"); });
        checkRead ([] (auto& e) { getArchive (e).setProperty ("size", (juce::int64) phazite::maxCatalogueArchive); });
    }

    SUBCASE ("an archive's plug-ins and licence: paths inside it")
    {
        const juce::StringArray bad { "../Test.vst3",     "Test/../../Test.vst3",
                                      "/Test.vst3",       "C:/Test.vst3",
                                      "Test\\Test.vst3",  "Test//Test.vst3",
                                      "Test/./Test.vst3", "Test/Test.vst3/",
                                      "Test/Test.dll",    "Test/CON.vst3",
                                      "Test /Test.vst3",  "Test./Test.vst3",
                                      "Test/Te\tst.vst3", "" };

        for (const auto& path : bad)
        {
            CAPTURE (path);
            const auto taken = phazite::readArchivePath (path).has_value() && path.endsWithIgnoreCase (".vst3");
            CHECK_FALSE (taken);
            checkLeftOut ([&path] (auto& e) { getArchive (e).setProperty ("plugins", list ({ path })); });
        }

        checkLeftOut ([] (auto& e) { getArchive (e).setProperty ("plugins", list ({})); });
        checkLeftOut ([] (auto& e) { getArchive (e).setProperty ("plugins", "Test/VST3/Test Plugin.vst3"); });
        checkLeftOut ([] (auto& e) { getArchive (e).setProperty ("plugins", list ({ "a/Same.vst3", "b/same.VST3" })); });
        checkLeftOut ([] (auto& e) { getArchive (e).removeProperty ("plugins"); });

        juce::StringArray many;

        for (int i = 0; i <= phazite::maxCatalogueArchivePlugins; ++i)
            many.add ("P" + juce::String (i) + ".vst3");

        checkLeftOut ([&many] (auto& e) { getArchive (e).setProperty ("plugins", list (many)); });
        many.remove (0);
        checkRead ([&many] (auto& e) { getArchive (e).setProperty ("plugins", list (many)); });

        checkLeftOut ([] (auto& e) { getArchive (e).setProperty ("licenceFile", "../LICENSE"); });
        checkLeftOut ([] (auto& e) { getArchive (e).setProperty ("licenceFile", "Test/VST3/Test Plugin.vst3/LICENSE"); });
        checkLeftOut ([] (auto& e) { getArchive (e).setProperty ("licenceFile", "Other/Test Plugin.vst3"); });
        checkLeftOut ([] (auto& e) { getArchive (e).setProperty ("licenceFile", 5); });
        checkRead ([] (auto& e) { getArchive (e).removeProperty ("licenceFile"); });
        checkRead ([] (auto& e) { getArchive (e).setProperty ("plugins", list ({ "Single.vst3", "Folder/Bundle.vst3" })); });
    }

    SUBCASE ("what each kind has")
    {
        // A link downloads nothing: no archive, and maybe no version.
        checkLeftOut ([] (auto& e) { e.setProperty ("kind", "link"); });
        checkRead (
            [] (auto& e)
            {
                e.setProperty ("kind", "link");
                e.removeProperty ("archives");
                e.removeProperty ("version");
            });

        // A sound pack's archive names no plug-in, and says what the pack is; a plug-in's says nothing of a pack.
        checkLeftOut ([] (auto& e) { e.setProperty ("kind", "sounds"); });
        checkRead ([] (auto& e) { makePack (e); });
        checkPackLeftOut ([] (auto& e) { getPackArchive (e).setProperty ("plugins", list ({ "Pack/Test.vst3" })); });
        checkPackLeftOut ([] (auto& e) { e.setProperty ("category", "instrument"); }); // a plug-in's or a link's alone
        checkLeftOut ([] (auto& e) { getArchive (e).setProperty ("topFolder", "Test"); });
        checkLeftOut ([] (auto& e) { getArchive (e).setProperty ("programs", list ({ "Test/A.sfz" })); });
        checkLeftOut ([] (auto& e) { getArchive (e).setProperty ("instrumentFolders", list ({ "Test/Samples" })); });
    }

    SUBCASE ("a sound pack's archive: one for every platform, its folder, licence, programs and instruments' folders")
    {
        // One archive, for every platform.
        checkPackLeftOut (
            [] (auto& e)
            {
                e.getProperty ("archives")
                    .getDynamicObject()
                    ->setProperty (phazite::windowsPlatform, juce::var (getPackArchive (e).clone().release()));
            });
        checkPackLeftOut (
            [] (auto& e)
            {
                auto* archives = new juce::DynamicObject();
                archives->setProperty (phazite::windowsPlatform, juce::var (getPackArchive (e).clone().release()));
                e.setProperty ("archives", juce::var (archives));
            });
        checkPackLeftOut ([] (auto& e) { e.getProperty ("archives").getDynamicObject()->setProperty (phazite::anyPlatform, 5); });

        // Its name is a folder's: one part of a path.
        checkPackLeftOut ([] (auto& e) { e.setProperty ("name", "Some/Pack"); });
        checkPackLeftOut ([] (auto& e) { e.setProperty ("name", ".."); });
        checkPackLeftOut ([] (auto& e) { e.setProperty ("name", "CON"); });

        // A name of its own, in any case (a folder in Packs, which Windows tells apart by no case): not one of the two packs'
        // that Phazite pins itself, nor a pack's before it.
        checkPackLeftOut ([] (auto& e) { e.setProperty ("name", "Phazite Sounds"); });
        checkPackLeftOut ([] (auto& e) { e.setProperty ("name", "phazite grand PIANO"); });
        {
            auto first = phazite::test::makeEntryJson ("a"), second = phazite::test::makeEntryJson ("b");
            auto plugin = phazite::test::makeEntryJson ("c");
            makePack (*first.getDynamicObject());
            makePack (*second.getDynamicObject());
            first.getDynamicObject()->setProperty ("name", "Stand-In Strings");
            second.getDynamicObject()->setProperty ("name", "STAND-IN strings");
            plugin.getDynamicObject()->setProperty ("name", "Stand-In Strings"); // a plug-in's: no folder in Packs
            const auto catalogue = phazite::readCatalogue (phazite::test::makeCatalogueText ({ first, second, plugin }));
            REQUIRE (catalogue.entries.size() == 2);
            CHECK (catalogue.entries[0].id == "a");
            CHECK (catalogue.entries[1].id == "c");
            REQUIRE (catalogue.problems.size() == 1);
            CHECK (catalogue.problems[0]
                   == juce::String ("Entry 2 (b): its name is that of a sound pack before it, or of one that Phazite pins itself, in any "
                                    "case."));
        }

        // Up to 700 MiB.
        checkPackRead ([] (auto& e) { getPackArchive (e).setProperty ("size", (juce::int64) phazite::maxCataloguePackArchive); });
        checkPackLeftOut ([] (auto& e) { getPackArchive (e).setProperty ("size", (juce::int64) phazite::maxCataloguePackArchive + 1); });

        // Its top folder: a path inside the zip, or none (the zip's top).
        for (const juce::String top : { "../Pack", "/Pack", "Pack/", "" })
        {
            CAPTURE (top);
            checkPackLeftOut ([&top] (auto& e) { getPackArchive (e).setProperty ("topFolder", top); });
        }

        checkPackLeftOut ([] (auto& e) { getPackArchive (e).setProperty ("topFolder", 5); });
        checkPackRead ([] (auto& e) { getPackArchive (e).removeProperty ("topFolder"); });

        // Its licence's text: there, within the top folder.
        checkPackLeftOut ([] (auto& e) { getPackArchive (e).removeProperty ("licenceFile"); });
        checkPackLeftOut ([] (auto& e) { getPackArchive (e).setProperty ("licenceFile", "Other/LICENSE"); });
        checkPackLeftOut ([] (auto& e) { getPackArchive (e).setProperty ("licenceFile", "PackLICENSE"); });

        // Its programs: up to 12 SFZ files within the top folder, none twice (any case). A pack of sounds names none, and then
        // no instruments' folder either: the browser would hide sounds that nothing plays.
        checkPackLeftOut ([] (auto& e) { getPackArchive (e).removeProperty ("programs"); });
        checkPackLeftOut ([] (auto& e) { getPackArchive (e).setProperty ("programs", list ({})); });
        checkPackLeftOut ([] (auto& e) { getPackArchive (e).setProperty ("programs", "Pack/One.sfz"); });
        checkPackRead (
            [] (auto& e)
            {
                getPackArchive (e).removeProperty ("programs");
                getPackArchive (e).removeProperty ("instrumentFolders");
            });
        checkPackRead (
            [] (auto& e)
            {
                getPackArchive (e).setProperty ("programs", list ({}));
                getPackArchive (e).setProperty ("instrumentFolders", list ({}));
            });

        for (const juce::String program : { "Other/One.sfz", "Pack/One.wav", "Pack/../One.sfz", "Pack\\One.sfz", "One.sfz" })
        {
            CAPTURE (program);
            checkPackLeftOut ([&program] (auto& e) { getPackArchive (e).setProperty ("programs", list ({ program })); });
        }

        checkPackLeftOut ([] (auto& e) { getPackArchive (e).setProperty ("programs", list ({ "Pack/One.sfz", "Pack/one.SFZ" })); });

        juce::StringArray programs;

        for (int i = 0; i <= phazite::maxCataloguePrograms; ++i)
            programs.add ("Pack/P" + juce::String (i) + ".sfz");

        checkPackLeftOut ([&programs] (auto& e) { getPackArchive (e).setProperty ("programs", list (programs)); });
        programs.remove (0);
        checkPackRead ([&programs] (auto& e) { getPackArchive (e).setProperty ("programs", list (programs)); });

        // Its instruments' folders: up to 64, within the top folder, none holding a program.
        checkPackRead ([] (auto& e) { getPackArchive (e).removeProperty ("instrumentFolders"); });
        checkPackLeftOut ([] (auto& e) { getPackArchive (e).setProperty ("instrumentFolders", list ({ "Other/Samples" })); });
        checkPackLeftOut ([] (auto& e) { getPackArchive (e).setProperty ("instrumentFolders", "Pack/Samples"); });
        checkPackLeftOut ([] (auto& e) { getPackArchive (e).setProperty ("instrumentFolders", list ({ "Pack/Programs" })); });
        checkPackRead ([] (auto& e) { getPackArchive (e).setProperty ("instrumentFolders", list ({ "Pack/Program" })); });

        juce::StringArray folders;

        for (int i = 0; i <= phazite::maxCatalogueInstrumentFolders; ++i)
            folders.add ("Pack/F" + juce::String (i));

        checkPackLeftOut ([&folders] (auto& e) { getPackArchive (e).setProperty ("instrumentFolders", list (folders)); });
        folders.remove (0);
        checkPackRead ([&folders] (auto& e) { getPackArchive (e).setProperty ("instrumentFolders", list (folders)); });
    }

    SUBCASE ("a sound pack's entry is read as it is written")
    {
        auto entry = phazite::test::makeEntryJson ("b");
        makePack (*entry.getDynamicObject());
        const auto catalogue = phazite::readCatalogue (phazite::test::makeCatalogueText ({ entry }));
        CHECK (catalogue.problems.isEmpty());
        REQUIRE (catalogue.entries.size() == 1);
        const auto& pack = catalogue.entries.front();
        CHECK (pack.kind == CatalogueEntry::Kind::sounds);
        REQUIRE (pack.archives.size() == 1);
        const auto& archive = pack.archives.front();
        CHECK (archive.platform == phazite::anyPlatform);
        CHECK (archive.topFolder == "Pack");
        CHECK (archive.licenceFile == "Pack/LICENSE");
        CHECK (archive.programs == juce::StringArray { "Pack/One.sfz", "Pack/Programs/Two.sfz" });
        CHECK (archive.instrumentFolders == juce::StringArray { "Pack/Samples" });
        CHECK (pack.findArchive (phazite::windowsPlatform) == &archive);
        CHECK (pack.findArchive (phazite::linuxPlatform) == &archive);
    }

    SUBCASE ("an entry that is no object")
    {
        const auto catalogue =
            phazite::readCatalogue (phazite::test::makeCatalogueText ({ phazite::test::makeEntryJson ("a"), "b", 5, juce::var() }));
        CHECK (catalogue.entries.size() == 1);
        CHECK (catalogue.leftOut == 3);
        CHECK (catalogue.problems.size() == 3);
    }
}

TEST_CASE ("The catalogue's reader takes a file of 1 MiB, 1,000 entries and texts of 2,000 bytes at most")
{
    SUBCASE ("1,000 entries: those after are left out, counted, and said so once")
    {
        juce::Array<juce::var> entries;

        for (int i = 0; i < phazite::maxCatalogueEntries + 2; ++i)
        {
            auto entry = phazite::test::makeEntryJson ("e" + juce::String (i));
            auto* object = entry.getDynamicObject();
            object->setProperty ("kind", "link");
            object->removeProperty ("archives");
            object->removeProperty ("note");
            entries.add (entry);
        }

        const auto text = phazite::test::makeCatalogueText (entries);
        REQUIRE (text.getNumBytesAsUTF8() < (size_t) phazite::maxCatalogueBytes);
        const auto catalogue = phazite::readCatalogue (text);
        CHECK (catalogue.entries.size() == (size_t) phazite::maxCatalogueEntries);
        CHECK (catalogue.leftOut == 2);
        CHECK (catalogue.problems.size() == 1);
    }

    SUBCASE ("1 MiB: a larger one is read not at all")
    {
        auto entry = phazite::test::makeEntryJson();
        entry.getDynamicObject()->setProperty ("padding", juce::String::repeatedString ("x", (int) phazite::maxCatalogueBytes));
        const auto catalogue = phazite::readCatalogue (phazite::test::makeCatalogueText ({ phazite::test::makeEntryJson ("a"), entry }));
        CHECK (catalogue.entries.empty());
        CHECK (catalogue.problems.size() == 1);

        phazite::test::TemporaryFolder temp;
        const auto file = temp.folder.getChildFile ("catalogue.json");
        REQUIRE (file.replaceWithText (phazite::test::makeCatalogueText ({ phazite::test::makeEntryJson ("a"), entry })));
        const auto fromFile = phazite::readCatalogueFile (file);
        CHECK (fromFile.entries.empty());
        CHECK (fromFile.problems == catalogue.problems);
    }
}

TEST_CASE ("What isn't a catalogue is read as none, and said so")
{
    for (const auto* text : { "", "nonsense", "{}", "[]", "{ \"entries\": 5 }", "{ \"entries\": [ ] " })
    {
        CAPTURE (text);
        const auto catalogue = phazite::readCatalogue (text);
        CHECK (catalogue.entries.empty());
        CHECK (catalogue.problems.size() == 1);
    }

    CHECK (phazite::readCatalogue ("{ \"entries\": [] }").problems.isEmpty());

    phazite::test::TemporaryFolder temp;
    CHECK (phazite::readCatalogueFile (temp.folder.getChildFile ("none.json")).problems.size() == 1);

    // Bytes that aren't UTF-8.
    const auto file = temp.folder.getChildFile ("catalogue.json");
    const unsigned char bytes[] = { '{', '"', 'e', 0xff, 0xfe, '"', ':', '1', '}' };
    REQUIRE (file.replaceWithData (bytes, sizeof (bytes)));
    const auto catalogue = phazite::readCatalogueFile (file);
    CHECK (catalogue.entries.empty());
    CHECK (catalogue.problems.size() == 1);
}

TEST_CASE ("The catalogue's rules: its ids, its hashes, its paths inside an archive and its pages' addresses")
{
    CHECK (phazite::isCatalogueId ("dexed"));
    CHECK (phazite::isCatalogueId ("zl-equalizer-2"));
    CHECK (phazite::isCatalogueId ("2"));
    CHECK_FALSE (phazite::isCatalogueId (""));
    CHECK_FALSE (phazite::isCatalogueId ("Dexed"));
    CHECK_FALSE (phazite::isCatalogueId ("a_b"));
    CHECK_FALSE (phazite::isCatalogueId ("a.b"));
    CHECK_FALSE (phazite::isCatalogueId ("-a"));
    CHECK_FALSE (phazite::isCatalogueId ("..")); // a folder is named so: never a step

    CHECK (phazite::isSha256 (juce::String::repeatedString ("0f", 32)));
    CHECK_FALSE (phazite::isSha256 (juce::String::repeatedString ("0F", 32)));

    CHECK (phazite::readArchivePath ("a/b c/d.vst3") == juce::String ("a/b c/d.vst3"));
    CHECK (phazite::readArchivePath ("d.vst3") == juce::String ("d.vst3"));
    CHECK_FALSE (phazite::readArchivePath ("a/../b").has_value());
    CHECK_FALSE (phazite::readArchivePath ("a/b:stream").has_value());
    CHECK_FALSE (phazite::readArchivePath ("aux/b").has_value());
    CHECK_FALSE (phazite::readArchivePath ("a/...").has_value());
    CHECK_FALSE (phazite::readArchivePath ("a/CONIN$").has_value());
    CHECK_FALSE (phazite::readArchivePath ("conout$.txt/b").has_value());
    CHECK (phazite::isReservedFileName ("CONIN$"));
    CHECK (phazite::isReservedFileName ("conout$"));
    CHECK (phazite::isReservedFileName ("CONOUT$.log"));
    CHECK_FALSE (phazite::isReservedFileName ("CONIN"));

    CHECK (phazite::isPageAddress ("https://sfz.tools/sfizz/"));
    CHECK (phazite::isPageAddress ("https://plugdata.org"));
    CHECK_FALSE (phazite::isPageAddress ("https://"));
    CHECK_FALSE (phazite::isPageAddress (juce::String::fromUTF8 ("https://ex\xc3\xa4mple.com"))); // "exämple"
    CHECK_FALSE (phazite::isPageAddress ("ftp://example.com"));
}
