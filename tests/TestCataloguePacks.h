// SPDX-License-Identifier: AGPL-3.0-or-later
// A sound pack as the catalogue lists one, for tests: a stand-in pack's files (two programs at its top, an SFZ that is no
// program, recordings in an instrument's folder, its licence's text), zipped as a maker's release zips them (under a top
// folder or none, the licence at the top or in a folder of its own), the catalogue's entry that pins the zip, and the release
// the catalogue's entry makes (SoundPack::Release::fromCatalogue()).
#pragma once

#include "CatalogueTestHelpers.h"
#include "InstrumentFiles.h"
#include "SoundPackTestHelpers.h"

namespace phazite::test
{
inline const juce::String standInPackName = "Stand-In Strings";
inline const juce::String standInPackId = "stand-in-strings";

// The pack's own files, in its folder: Bowed.sfz and Plucked.sfz, its programs, playing Samples/; Extras/Map.sfz, which no
// list names; a README; and the licence's text where it is put ("LICENSE", or "Docs/LICENSE").
inline juce::File writeStandInPack (const juce::File& folder, const juce::String& licenceFile = "LICENSE")
{
    writeTone (folder.getChildFile ("Samples/C3.wav"), 130.81, 0.3);
    writeTone (folder.getChildFile ("Samples/C4.wav"), 261.63, 0.3);
    writeText (folder.getChildFile ("Bowed.sfz"), "<control>\ndefault_path=Samples/\n"
                                                  "<region> sample=C3.wav lokey=0 hikey=54 pitch_keycenter=48\n"
                                                  "<region> sample=C4.wav lokey=55 hikey=127 pitch_keycenter=60\n");
    writeText (folder.getChildFile ("Plucked.sfz"), "<control>\ndefault_path=Samples/\n"
                                                    "<region> sample=C4.wav lokey=0 hikey=127 pitch_keycenter=60\n");
    writeText (folder.getChildFile ("Extras/Map.sfz"), "<region> sample=../Samples/C3.wav\n");
    writeText (folder.getChildFile ("README.txt"), "A stand-in for a maker's pack.\n");
    writeText (folder.getChildFile (licenceFile), "Creative Commons Legal Code\n\nCC0 1.0 Universal\n");
    return folder;
}

// The stand-in zipped as a maker's release zips it, the catalogue's entry that pins the zip at a local file's address (which
// a download reads at once), and the same at a web address that only a PackServer given the zip answers (never the web).
struct StandInPackRelease
{
    explicit StandInPackRelease (juce::String top = standInPackName, juce::String licence = "LICENSE")
        : topFolder (std::move (top)),
          licenceFile (std::move (licence))
    {
    }

    TemporaryFolder temp;
    const juce::String topFolder, licenceFile;
    const juce::File folder = writeStandInPack (temp.folder.getChildFile ("pack"), licenceFile);
    const juce::File zip =
        zipFolder (folder, temp.folder.getChildFile ("Stand-In-Strings-1.0.zip"), topFolder.isEmpty() ? juce::String() : topFolder + "/");

    // A path in the zip of a path in the pack.
    juce::String inZip (const juce::String& path) const { return topFolder.isEmpty() ? path : topFolder + "/" + path; }

    CatalogueArchive makeArchive (const juce::URL& address) const
    {
        return { .platform = anyPlatform,
                 .url = address,
                 .size = zip.getSize(),
                 .sha256 = juce::SHA256 (zip).toHexString(),
                 .plugins = {},
                 .licenceFile = inZip (licenceFile),
                 .topFolder = topFolder,
                 .programs = { inZip ("Bowed.sfz"), inZip ("Plucked.sfz") },
                 .instrumentFolders = { inZip ("Samples") } };
    }

    CatalogueEntry makeEntry (const juce::URL& address, const juce::String& version = "1.0") const
    {
        return { .id = standInPackId,
                 .name = standInPackName,
                 .maker = "A Maker",
                 .kind = CatalogueEntry::Kind::sounds,
                 .category = CatalogueEntry::Category::instrument,
                 .what = "Bowed and plucked strings, recorded at two notes.",
                 .licence = "CC0-1.0",
                 .licenceUrl = juce::URL ("https://github.com/maker/stand-in-strings/blob/main/LICENSE"),
                 .homepage = juce::URL ("https://github.com/maker/stand-in-strings"),
                 .version = version,
                 .note = {},
                 .archives = { makeArchive (address) } };
    }

    const CatalogueEntry local = makeEntry (juce::URL (zip));
    const CatalogueEntry served =
        makeEntry (juce::URL ("https://github.com/maker/stand-in-strings/releases/download/v1.0/Stand-In-Strings-1.0.zip"));
    const SoundPack::Release release = *SoundPack::Release::fromCatalogue (local);
    const SoundPack::Release servedRelease = *SoundPack::Release::fromCatalogue (served);
};
} // namespace phazite::test
