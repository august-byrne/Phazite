// SPDX-License-Identifier: AGPL-3.0-or-later
// What the catalogue's tests share (CatalogueTests.cpp, CatalogueInstallTests.cpp): the catalogue in the source tree, a
// catalogue's entry as JSON to change one field of, and zips made byte by byte, which can say anything of themselves (a
// name that climbs, a link, a size that lies), as an archive from the network can.
#pragma once

#include "TestHelpers.h"
#include "services/Catalogue.h"

#include <juce_cryptography/juce_cryptography.h>

#include <vector>

namespace phazite::test
{
// resources/catalogue/catalogue.json in the source tree, above the test program, as getFactoryPresetsFolder() finds the
// presets (the app finds it next to itself).
inline juce::File getSourceCatalogueFile()
{
    return getFactoryPresetsFolder().getParentDirectory().getChildFile ("catalogue").getChildFile ("catalogue.json");
}

// A plug-in's entry that the reader takes whole, with an archive for each platform.
inline juce::var makeEntryJson (const juce::String& id = "test-plugin")
{
    const auto archive = [] (const juce::String& file)
    {
        auto object = std::make_unique<juce::DynamicObject>();
        object->setProperty ("url", "https://github.com/maker/test-plugin/releases/download/v1.0/" + file);
        object->setProperty ("size", 1000);
        object->setProperty ("sha256", juce::String::repeatedString ("ab", 32));
        object->setProperty ("plugins", juce::Array<juce::var> { "Test/VST3/Test Plugin.vst3" });
        object->setProperty ("licenceFile", "Test/LICENSE");
        return juce::var (object.release());
    };

    auto archives = std::make_unique<juce::DynamicObject>();
    archives->setProperty (windowsPlatform, archive ("test-win.zip"));
    archives->setProperty (linuxPlatform, archive ("test-linux.zip"));

    auto entry = std::make_unique<juce::DynamicObject>();
    entry->setProperty ("id", id);
    entry->setProperty ("name", "Test Plugin");
    entry->setProperty ("maker", "A Maker");
    entry->setProperty ("kind", "plugin");
    entry->setProperty ("category", "effect");
    entry->setProperty ("what", "Makes a sound of its own.");
    entry->setProperty ("licence", "GPL-3.0-or-later");
    entry->setProperty ("licenceUrl", "https://github.com/maker/test-plugin/blob/main/LICENSE");
    entry->setProperty ("homepage", "https://github.com/maker/test-plugin");
    entry->setProperty ("version", "1.0");
    entry->setProperty ("note", "Something to know.");
    entry->setProperty ("archives", juce::var (archives.release()));
    return juce::var (entry.release());
}

// The text of a catalogue of these entries.
inline juce::String makeCatalogueText (const juce::Array<juce::var>& entries)
{
    auto root = std::make_unique<juce::DynamicObject>();
    root->setProperty ("entries", entries);
    return juce::JSON::toString (juce::var (root.release()));
}

//==============================================================================
// One entry of a zip made by hand: its name as it is written (any bytes of text), its bytes, stored (or deflated), the size
// its directory says it unpacks to (by default its bytes'), and whether its attributes say it is a symbolic link.
struct ZipItem
{
    juce::String name {};
    juce::MemoryBlock data {};
    bool deflated = false;
    juce::int64 declaredSize = -1;
    bool link = false;
};

inline juce::MemoryBlock textBytes (const juce::String& text)
{
    return { text.toRawUTF8(), text.getNumBytesAsUTF8() };
}

inline juce::MemoryBlock makeZip (const std::vector<ZipItem>& items)
{
    constexpr int dosDate = ((2026 - 1980) << 25) | (1 << 21) | (1 << 16); // 1 January 2026, at midnight
    juce::MemoryOutputStream zip, central;

    for (const auto& item : items)
    {
        juce::MemoryBlock stored = item.data;

        if (item.deflated)
        {
            juce::MemoryOutputStream deflated;

            {
                juce::GZIPCompressorOutputStream compressor (deflated, 9, juce::GZIPCompressorOutputStream::windowBitsRaw);
                compressor.write (item.data.getData(), item.data.getSize());
            }

            stored = deflated.getMemoryBlock();
        }

        const auto method = item.deflated ? 8 : 0;
        const auto declared = item.declaredSize >= 0 ? item.declaredSize : (juce::int64) item.data.getSize();
        const auto nameBytes = (int) item.name.getNumBytesAsUTF8();
        const auto offset = (int) zip.getPosition();

        zip.writeInt (0x04034b50);
        zip.writeShort (20);
        zip.writeShort (0);
        zip.writeShort ((short) method);
        zip.writeInt (dosDate);
        zip.writeInt (0); // the checksum, which no reader here checks
        zip.writeInt ((int) stored.getSize());
        zip.writeInt ((int) declared);
        zip.writeShort ((short) nameBytes);
        zip.writeShort (0);
        zip.write (item.name.toRawUTF8(), (size_t) nameBytes);
        zip.write (stored.getData(), stored.getSize());

        central.writeInt (0x02014b50);
        central.writeShort ((short) (item.link ? (3 << 8) | 20 : 20)); // made on Unix, where a link's attributes are written
        central.writeShort (20);
        central.writeShort (0);
        central.writeShort ((short) method);
        central.writeInt (dosDate);
        central.writeInt (0);
        central.writeInt ((int) stored.getSize());
        central.writeInt ((int) declared);
        central.writeShort ((short) nameBytes);
        central.writeShort (0);
        central.writeShort (0);
        central.writeShort (0);
        central.writeShort (0);
        central.writeInt (item.link ? (int) 0xa1ff0000u : 0); // S_IFLNK | 0777, in the upper half
        central.writeInt (offset);
        central.write (item.name.toRawUTF8(), (size_t) nameBytes);
    }

    const auto centralStart = (int) zip.getPosition();
    zip.write (central.getData(), central.getDataSize());
    zip.writeInt (0x06054b50);
    zip.writeShort (0);
    zip.writeShort (0);
    zip.writeShort ((short) items.size());
    zip.writeShort ((short) items.size());
    zip.writeInt ((int) central.getDataSize());
    zip.writeInt (centralStart);
    zip.writeShort (0);
    return zip.getMemoryBlock();
}

inline juce::File writeZip (const juce::File& file, const std::vector<ZipItem>& items)
{
    const auto bytes = makeZip (items);
    file.getParentDirectory().createDirectory();
    REQUIRE (file.replaceWithData (bytes.getData(), bytes.getSize()));
    return file;
}

// An archive of a plug-in as a maker's release zips it: a bundle with a binary and a resource, a single-file plug-in beside
// it, a program and an installer that are never written, the licence, and a folder entry.
inline std::vector<ZipItem> makeReleaseItems()
{
    return {
        { .name = "Test/", .data = {} },
        { .name = "Test/VST3/Test Plugin.vst3/Contents/x86_64-win/Test Plugin.vst3", .data = textBytes ("the binary"), .deflated = true },
        { .name = "Test/VST3/Test Plugin.vst3/Contents/Resources/moduleinfo.json", .data = textBytes ("{}") },
        { .name = "Test/VST3/Other.vst3", .data = textBytes ("a single file"), .deflated = true },
        { .name = "Test/Test Plugin.exe", .data = textBytes ("a program") },
        { .name = "Test/Setup.exe", .data = textBytes ("an installer") },
        { .name = "Test/LICENSE", .data = textBytes ("the licence's text") }
    };
}

// The archive such a zip is, pinned by its size and SHA-256 at a local file's address, as tests give downloads.
inline CatalogueArchive makeArchive (const juce::File& zip,
                                     juce::StringArray plugins = { "Test/VST3/Test Plugin.vst3", "Test/VST3/Other.vst3" },
                                     const juce::String& licenceFile = "Test/LICENSE")
{
    return { .platform = getThisPlatform(),
             .url = juce::URL (zip),
             .size = zip.getSize(),
             .sha256 = juce::SHA256 (zip).toHexString(),
             .plugins = std::move (plugins),
             .licenceFile = licenceFile };
}

inline CatalogueEntry makeEntry (const juce::String& id, std::vector<CatalogueArchive> archives, const juce::String& version = "1.0")
{
    return { .id = id,
             .name = "Test Plugin",
             .maker = "A Maker",
             .kind = CatalogueEntry::Kind::plugin,
             .category = CatalogueEntry::Category::effect,
             .what = "Makes a sound of its own.",
             .licence = "GPL-3.0-or-later",
             .licenceUrl = juce::URL ("https://github.com/maker/test-plugin/blob/main/LICENSE"),
             .homepage = juce::URL ("https://github.com/maker/test-plugin"),
             .version = version,
             .note = {},
             .archives = std::move (archives) };
}

// What a folder holds, its files' paths from it with "/", sorted.
inline juce::StringArray listFiles (const juce::File& folder)
{
    juce::StringArray files;

    for (const auto& each : juce::RangedDirectoryIterator (folder, true, "*", juce::File::findFiles))
        files.add (each.getFile().getRelativePathFrom (folder).replaceCharacter ('\\', '/'));

    files.sort (false);
    return files;
}
} // namespace phazite::test
