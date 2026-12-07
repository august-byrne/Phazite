// SPDX-License-Identifier: AGPL-3.0-or-later
// The catalogue's archives on the internet, which ctest skips (--test-suite=catalogue-online --no-skip): each entry's
// archive for each platform downloaded as an install downloads it, into a folder of its own in the test's temporary folder,
// one at a time; its size and SHA-256 checked against the list; its names judged as the unpacker judges them, and its listed
// plug-ins and licence found in it (checkArchive() and the zip's list of names: nothing is unpacked, run, loaded or opened);
// then deleted. And each page the list links to (homepages, licences' texts) asked for. Run it after changing
// resources/catalogue/catalogue.json. Each archive and each page is one line, printed, and added to the file that
// PHAZITE_CATALOGUE_REPORT names, if it names one.
#include "CatalogueTestHelpers.h"
#include "services/CatalogueInstalls.h"
#include "services/Download.h"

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
