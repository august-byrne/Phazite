// SPDX-License-Identifier: AGPL-3.0-or-later
// The catalogue of free plug-ins and sound packs Phazite offers to install (docs/design/catalogue.md): a list that ships
// with the app (resources/catalogue/catalogue.json, beside the app as catalogue/catalogue.json), read as anyone's file is
// read, every field judged. Showing it asks nothing of the network: Phazite downloads an entry's archive only when the user
// presses Install (services/CatalogueInstalls.h), from the address the entry pins with its size and SHA-256.
#pragma once

#include <juce_core/juce_core.h>

#include <optional>
#include <vector>

namespace phazite
{
// What the reader takes at most: a file of 1 MiB, 1,000 entries, a text of 2,000 bytes; a plug-in's archive of 256 MiB and a
// sound pack's of 700 MiB; and a sound pack's 12 programs and 64 instruments' folders.
inline constexpr juce::int64 maxCatalogueBytes = 1 << 20;
inline constexpr int maxCatalogueEntries = 1000;
inline constexpr int maxCatalogueText = 2000;
inline constexpr juce::int64 maxCatalogueArchive = juce::int64 { 256 } << 20;
inline constexpr juce::int64 maxCataloguePackArchive = juce::int64 { 700 } << 20;
inline constexpr int maxCatalogueArchivePlugins = 64;
inline constexpr int maxCataloguePrograms = 12;
inline constexpr int maxCatalogueInstrumentFolders = 64;

// The platforms an archive is for, as the file names them; and this one's ("" where there is none: macOS for now). A sound
// pack's one archive is for every platform ("any"), and for that alone.
inline constexpr const char* windowsPlatform = "windows-x64";
inline constexpr const char* linuxPlatform = "linux-x64";
inline constexpr const char* anyPlatform = "any";
juce::String getThisPlatform();

// The names of the two packs Phazite pins itself (services/SoundPack.h), each its folder in Packs: no catalogue's pack has
// one of them, in any case, nor the name of a pack before it.
// not user text: the packs' folders and names, which the catalogue compares
inline constexpr const char* phazitePackNames[] { "Phazite Sounds", "Phazite Grand Piano" };

// An entry's archive for one platform: a zip at a GitHub release's address, its size and SHA-256, and what to take from it,
// each path inside it with "/" between its parts. A plug-in's: the paths of each VST3 (a bundle's folder or a single .vst3
// file) and of its licence's text, if it holds one. A sound pack's (one that names no plug-in): everything under its top
// folder (none: the zip's top), its licence's text (which it must hold), its programs (the SFZ files the browser lists, each
// a file in the top folder or below; none for a pack of sounds to pick one by one) and the folders of its instruments'
// recordings, which the browser never lists.
struct CatalogueArchive
{
    juce::String platform {};
    juce::URL url {};
    juce::int64 size = 0;
    juce::String sha256 {}; // lowercase hexadecimal
    juce::StringArray plugins {};
    juce::String licenceFile {}; // none: empty
    juce::String topFolder {};   // a sound pack's: none, the zip's top
    juce::StringArray programs {}, instrumentFolders {};

    bool isPack() const noexcept { return plugins.isEmpty(); }
};

struct CatalogueEntry
{
    enum class Kind
    {
        plugin, // VST3s, unpacked from an archive into a folder of Phazite's own
        sounds, // a sound pack, one archive for every platform, installed as every pack is (services/SoundPack.h)
        link    // installed only by its maker's installer: its page opens in the browser, and Phazite downloads nothing
    };

    enum class Category
    {
        instrument,
        effect,
        tool
    };

    juce::String id {}; // lower case letters, digits and '-', never changed: the folder it is installed into is named so
    juce::String name {}, maker {};
    Kind kind = Kind::plugin;
    Category category = Category::effect; // a plug-in's or a link's: a sound pack has none
    juce::String what {};                 // one plain sentence
    juce::String licence {};              // its SPDX short name, as the maker's repository states it (docs/design/catalogue.md)
    juce::URL licenceUrl {}, homepage {};
    juce::String version {}; // a link's may be empty
    juce::String note {};    // what the user should know, or empty
    std::vector<CatalogueArchive> archives {};

    // Its archive for the platform, or the one for every platform; none for none.
    const CatalogueArchive* findArchive (const juce::String& platform) const;
};

// The entries read, in the file's order, and those left out, each with why, never half read.
struct Catalogue
{
    std::vector<CatalogueEntry> entries {};
    int leftOut = 0;
    juce::StringArray problems {}; // one line for each entry left out, and for what is wrong with the file as a whole

    const CatalogueEntry* find (const juce::String& id) const;
};

// The catalogue a text holds, or a file of 1 MiB at most (a larger one, or one that can't be read, holds none). Any thread.
Catalogue readCatalogue (const juce::String& text);
Catalogue readCatalogueFile (const juce::File& file);

// The catalogue beside the app: catalogue/catalogue.json.
juce::File getShippedCatalogueFile();

// The rules the reader judges by, which what is installed is read by too (CatalogueInstalls.h).
// - An entry's id: 1 to 64 of lower case letters, digits and '-', starting with a letter or a digit.
// - A SHA-256: 64 lowercase hexadecimal digits.
// - A text: 2,000 bytes at most, without control characters; and, for one required, not empty.
// - A path inside an archive as the catalogue writes it: relative, "/" between its parts, each part a name (no "." or "..",
//   no empty part, none of a name Windows keeps for a device, none ending in a dot or a space), no '\' and no ':'. Its parts
//   as they are, or none.
// - An archive's address: HTTPS on github.com, a release's asset (/<owner>/<repo>/releases/download/<tag>/<file>), the one
//   host for now: a list to extend, as isArchiveHost() says.
// - A page's address (a homepage, a licence's text): HTTPS, a host, and printable ASCII alone.
bool isCatalogueId (const juce::String&);
bool isSha256 (const juce::String&);
bool isCatalogueText (const juce::String&, bool required);
std::optional<juce::String> readArchivePath (const juce::String&);
bool isArchiveHost (const juce::String& host);
bool isArchiveAddress (const juce::String&);
bool isPageAddress (const juce::String&);
} // namespace phazite
