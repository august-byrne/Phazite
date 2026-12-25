// SPDX-License-Identifier: AGPL-3.0-or-later
// The format of the index kept from one start to the next (Library::KeptIndex says what it holds): an index written in it, and
// one read from it, trusted in nothing.
#include "Library.h"
#include "LibraryParts.h"
#include "model/base/Utf8.h"
#include "model/devices/SamplerInstrumentModel.h"
#include "model/engine/AudioFiles.h"
#include "model/presets/PresetModel.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace phazite
{
using namespace libraryInternal;

namespace
{
    //==============================================================================
    // The kept index's file (Library::writeKeptIndex()): what it starts with, the longest text it holds, and its checksum,
    // 64-bit FNV-1a.
    constexpr char keptTag[] = { 'P', 'h', 'a', 'z', 'I', 'n', 'd', 'x' };
    constexpr size_t maxKeptText = 32 * 1024;

    constexpr int maxKeptTags = 64; // a file's: it has a dozen at most

    std::uint64_t hashKept (const void* data, size_t numBytes)
    {
        auto hash = (std::uint64_t) 14695981039346656037ull;

        for (size_t i = 0; i < numBytes; ++i)
            hash = (hash ^ static_cast<const std::uint8_t*> (data)[i]) * (std::uint64_t) 1099511628211ull;

        return hash;
    }

    // What a kept index's bytes are read with: each read within the bytes left, or the whole read failed from then on.
    class KeptReader
    {
    public:
        KeptReader (const void* data, size_t numBytes)
            : start (static_cast<const char*> (data)),
              size (numBytes)
        {
        }

        bool isOk() const noexcept { return ok; }
        size_t getLeft() const noexcept { return ok ? size - at : 0; }

        bool skip (const void* expected, size_t numBytes)
        {
            if (getLeft() < numBytes || std::memcmp (start + at, expected, numBytes) != 0)
                return fail();

            at += numBytes;
            return true;
        }

        std::uint32_t readNumber32()
        {
            if (getLeft() < 4)
            {
                fail();
                return 0;
            }

            const auto value = juce::ByteOrder::littleEndianInt (start + at);
            at += 4;
            return value;
        }

        juce::int64 readNumber64()
        {
            if (getLeft() < 8)
            {
                fail();
                return 0;
            }

            const auto value = (juce::int64) juce::ByteOrder::littleEndianInt64 (start + at);
            at += 8;
            return value;
        }

        // A byte of 0 to most.
        int readByte (int most)
        {
            const auto value = getLeft() >= 1 ? (int) (std::uint8_t) start[at++] : most + 1;

            if (value > most)
            {
                fail();
                return 0;
            }

            return value;
        }

        // A count of what follows, each at least so many bytes: none more than the bytes left hold, nor than most.
        size_t readCount (size_t leastBytesEach, size_t most)
        {
            const auto count = (size_t) readNumber32();

            if (count > most || count > getLeft() / leastBytesEach)
            {
                fail();
                return 0;
            }

            return count;
        }

        juce::String readText()
        {
            const auto length = readTextLength();
            const auto text = isOk() ? juce::String::fromUTF8 (start + at, (int) length) : juce::String();
            at += length;
            return text;
        }

        // The same as its UTF-8.
        std::string readUtf8()
        {
            const auto length = readTextLength();
            std::string text (start + at, length);
            at += length;
            return text;
        }

        // A text's length, once its bytes are known to be there and to be UTF-8 without a zero; none if not.
        size_t readTextLength()
        {
            const auto length = (size_t) readNumber32();

            if (! isOk() || length > maxKeptText || length > getLeft() || std::memchr (start + at, 0, length) != nullptr
                || ! juce::CharPointer_UTF8::isValidString (start + at, (int) length))
            {
                fail();
                return 0;
            }

            return length;
        }

        bool fail() noexcept
        {
            ok = false;
            return false;
        }

    private:
        const char* const start;
        const size_t size;
        size_t at = 0;
        bool ok = true;
    };

    // A file's or a folder's name within its folder: not empty, not "." or "..", and no slash (on Windows no backslash or
    // colon either), so that it names something within the folder.
    bool isNameInFolder (const juce::String& name)
    {
#if JUCE_WINDOWS
        if (name.containsAnyOf ("\\:"))
            return false;
#endif

        return name.isNotEmpty() && name != "." && name != ".." && ! name.containsChar ('/');
    }

    // A path below a root as the kept index has it: steps between slashes, each a name within its folder, so that the file
    // it names is within the root.
    bool isPathBelowRoot (const juce::String& path)
    {
        if (path.isEmpty() || path.startsWithChar ('/') || path.endsWithChar ('/') || path.contains ("//"))
            return false;

        for (const auto& step : juce::StringArray::fromTokens (path, "/", ""))
            if (! isNameInFolder (step))
                return false;

        return true;
    }
} // namespace

Library::KeptIndex Library::writeKeptIndex (const LibraryIndex& index)
{
    juce::MemoryOutputStream out;
    const auto writeCount = [&out] (size_t count) { out.writeInt ((int) (std::uint32_t) count); };

    const auto writeBytes = [&out, &writeCount] (const char* bytes, size_t count)
    {
        writeCount (count);
        out.write (bytes, count);
    };

    const auto writeText = [&writeBytes] (const juce::String& text)
    {
        const auto bytes = getBytes (text);
        writeBytes (bytes.data(), bytes.size());
    };
    const auto placeOf = [&index] (const juce::File& root) { return (size_t) index.rootsGiven.indexOf (root); };

    out.write (keptTag, sizeof (keptTag));
    writeCount ((size_t) index.rootsGiven.size());

    for (const auto& root : index.rootsGiven)
        writeText (root.getFullPathName());

    out.writeByte ((char) (index.full ? 1 : 0));

    // The roots walked, each by its place among those given, and the start of the paths within each.
    juce::Array<juce::File> walked;
    juce::StringArray starts;

    for (const auto& root : index.walkedRoots)
    {
        if (root != juce::File() && index.rootsGiven.contains (root) && ! walked.contains (root))
        {
            walked.add (root);
            starts.add (root.getFullPathName().endsWithChar (juce::File::getSeparatorChar())
                            ? root.getFullPathName()
                            : root.getFullPathName() + juce::File::getSeparatorString());
        }
    }

    writeCount ((size_t) walked.size());

    for (const auto& root : walked)
        writeCount (placeOf (root));

    juce::Array<juce::File> whole;

    for (const auto& root : index.wholeRoots)
        if (walked.contains (root))
            whole.addIfNotAlreadyThere (root);

    writeCount ((size_t) whole.size());

    for (const auto& root : whole)
        writeCount (placeOf (root));

    // A path by the root walked it is in and its steps below it, with slashes; none for a path within no root walked.
    const auto findPlace = [&starts] (const juce::String& path) -> std::optional<std::pair<size_t, juce::String>>
    {
        for (int i = 0; i < starts.size(); ++i)
        {
            if (path.startsWith (starts[i]) && path.length() > starts[i].length())
            {
#if JUCE_WINDOWS
                return std::pair { (size_t) i, path.substring (starts[i].length()).replaceCharacter ('\\', '/') };
#else
                return std::pair { (size_t) i, path.substring (starts[i].length()) };
#endif
            }
        }

        return std::nullopt;
    };

    // The folders met inside themselves.
    std::vector<std::pair<size_t, juce::String>> loops;

    for (const auto& loop : index.loops)
        if (auto place = findPlace (loop); place.has_value() && place->second.getNumBytesAsUTF8() <= maxKeptText)
            loops.push_back (std::move (*place));

    writeCount (loops.size());

    for (const auto& [root, below] : loops)
    {
        writeCount (root);
        writeText (below);
    }

    // The folders the files to keep are in (those within a root walked): first the roots walked (by their places among
    // them), then the index's own folders (which search finds), then any other a file is in.
    struct Folder
    {
        size_t root;
        juce::String path, below;
        bool listed;
    };

    std::vector<Folder> folders;
    std::unordered_map<juce::String, size_t, TextHash> folderAt;

    for (int i = 0; i < walked.size(); ++i)
        folderAt.emplace (walked[i].getFullPathName(), (size_t) i);

    const auto addFolder = [&] (const juce::String& path, bool listed)
    {
        if (folderAt.count (path) == 0)
        {
            if (auto place = findPlace (path); place.has_value() && place->second.getNumBytesAsUTF8() <= maxKeptText)
            {
                folderAt.emplace (path, (size_t) walked.size() + folders.size());
                folders.push_back ({ place->first, path, std::move (place->second), listed });
            }
        }
    };

    for (const auto& folder : index.folders)
        addFolder (folder.file.getFullPathName(), true);

    for (const auto& file : index.files)
        addFolder (file.file.getParentDirectory().getFullPathName(), false);

    // Each file in the index's order, once (its place in byPath), with what it holds within what the reader takes.
    const auto fits = [] (const juce::String& text) { return text.getNumBytesAsUTF8() <= maxKeptText; };
    std::vector<std::pair<size_t, size_t>> kept; // each file's folder and place in the index

    for (size_t i = 0; i < index.files.size(); ++i)
    {
        const auto& item = index.files[i];
        const auto path = item.file.getFullPathName();
        const auto held = index.byPath.find (path);
        const auto folder = folderAt.find (item.file.getParentDirectory().getFullPathName());

        if (held == index.byPath.end() || held->second != std::pair { false, i } || folder == folderAt.end()
            || (item.kind == LibraryItem::Kind::preset && ! item.preset.has_value()) || ! fits (item.file.getFileName())
            || (item.preset.has_value() && ! fits (item.preset->device)) || index.fileKeys[i].words.size() > maxKeptText
            || ! std::all_of (item.tags.begin(), item.tags.end(), fits))
            continue;

        kept.emplace_back (folder->second, i);
    }

    // The texts their tags and presets' devices name, each once.
    juce::StringArray texts;
    std::unordered_map<juce::String, size_t, TextHash> textAt;

    const auto placeOfText = [&texts, &textAt] (const juce::String& text)
    {
        const auto [at, added] = textAt.emplace (text, (size_t) texts.size());

        if (added)
            texts.add (text);

        return at->second;
    };

    for (const auto& [folder, i] : kept)
    {
        for (const auto& tag : index.files[i].tags)
            placeOfText (tag);

        if (index.files[i].preset.has_value())
        {
            placeOfText (index.files[i].preset->device);
            placeOfText (index.files[i].preset->pack);
        }
    }

    writeCount ((size_t) texts.size());

    for (const auto& text : texts)
        writeText (text);

    writeCount (folders.size());

    for (const auto& folder : folders)
    {
        writeCount (folder.root);
        writeText (folder.below);
        out.writeByte ((char) (folder.listed ? 1 : 0));
    }

    // Each file in its finished form: its name, size and time of change, its kind, what its header says (a preset), its tags,
    // its key and the words of its name as search has them.
    writeCount (kept.size());

    for (const auto& [folder, i] : kept)
    {
        const auto& item = index.files[i];
        writeCount (folder);
        writeText (item.file.getFileName());
        out.writeInt64 (item.size);
        out.writeInt64 (item.modified);
        out.writeByte ((char) (item.kind == LibraryItem::Kind::instrumentFile ? 3
                               : item.kind == LibraryItem::Kind::preset       ? 2
                               : item.kind == LibraryItem::Kind::midi         ? 1
                                                                              : 0));

        if (item.preset.has_value())
        {
            out.writeByte ((char) item.preset->kind);
            writeCount (placeOfText (item.preset->device));
            out.writeByte ((char) (item.preset->isInstrument ? 1 : 0));
            writeCount (placeOfText (item.preset->pack));
        }

        const auto tags = juce::jmin (item.tags.size(), maxKeptTags);
        out.writeByte ((char) tags);

        for (int t = 0; t < tags; ++t)
            writeCount (placeOfText (item.tags[t]));

        out.writeByte ((char) (item.key.has_value() ? 1 + item.key->root * 3 + (int) item.key->mode : 0));
        writeBytes (index.fileKeys[i].words.data(), index.fileKeys[i].words.size());
    }

    KeptIndex result;
    result.checksum = hashKept (out.getData(), out.getDataSize());
    out.writeInt64 ((juce::int64) result.checksum);
    result.bytes = out.getMemoryBlock();
    return result;
}

std::shared_ptr<LibraryIndex> Library::readKeptIndex (const void* data, size_t numBytes, const juce::Array<juce::File>& roots,
                                                      const juce::StringArray& audioExtensions)
{
    // Its checksum first: bytes damaged anywhere are none.
    if (numBytes < sizeof (keptTag) + 8
        || hashKept (data, numBytes - 8) != juce::ByteOrder::littleEndianInt64 (static_cast<const char*> (data) + numBytes - 8))
        return nullptr;

    KeptReader in (data, numBytes - 8);
    constexpr auto most = (size_t) maxIndexed * 2;

    // For the roots the library has now, in their order.
    if (! in.skip (keptTag, sizeof (keptTag)) || in.readCount (4, 1024) != (size_t) roots.size())
        return nullptr;

    for (const auto& root : roots)
        if (in.readText() != root.getFullPathName())
            return nullptr;

    auto made = std::make_shared<LibraryIndex>();
    made->rootsGiven = roots;
    made->kept = true;
    made->full = in.readByte (1) == 1;

    const auto readRoot = [&in, &roots]
    {
        const auto place = (int) in.readNumber32();

        if (! juce::isPositiveAndBelow (place, roots.size()) || roots[place] == juce::File())
            in.fail();

        return in.isOk() ? roots[place] : juce::File();
    };

    // The roots walked, each once (the places below refer to them in this order); those walked whole among them.
    for (auto i = in.readCount (4, (size_t) roots.size()); i > 0 && in.isOk(); --i)
        if (const auto root = readRoot(); ! made->walkedRoots.addIfNotAlreadyThere (root))
            in.fail();

    for (auto i = in.readCount (4, (size_t) roots.size()); i > 0 && in.isOk(); --i)
        if (const auto root = readRoot(); ! made->walkedRoots.contains (root) || ! made->wholeRoots.addIfNotAlreadyThere (root))
            in.fail();

    // A place: a root walked and the path below it, which isPathBelowRoot() keeps within it, joined to the root's path.
    juce::StringArray starts;

    for (const auto& root : made->walkedRoots)
        starts.add (root.getFullPathName().endsWithChar (juce::File::getSeparatorChar())
                        ? root.getFullPathName()
                        : root.getFullPathName() + juce::File::getSeparatorString());

    const auto readPlace = [&in, &made, &starts] (juce::String& below) -> std::pair<size_t, juce::String>
    {
        const auto place = (int) in.readNumber32();
        below = in.readText();

        if (! juce::isPositiveAndBelow (place, made->walkedRoots.size()) || ! isPathBelowRoot (below))
        {
            in.fail();
            return {};
        }

#if JUCE_WINDOWS
        return { (size_t) place, starts[place] + below.replaceCharacter ('/', '\\') };
#else
        return { (size_t) place, starts[place] + below };
#endif
    };

    for (auto i = in.readCount (9, most); i > 0 && in.isOk(); --i)
    {
        juce::String below;
        made->loops.insert (readPlace (below).second);
    }

    // The texts the files' tags and presets' devices name, and each in lowercase, as search has tags.
    juce::StringArray texts;
    std::vector<std::string> lowercase;

    for (auto i = in.readCount (4, most); i > 0 && in.isOk(); --i)
    {
        texts.add (in.readText());
        lowercase.push_back (toLowerText (texts[texts.size() - 1]));
    }

    // The folders the files are in: the roots walked, then the others, each with its path, the start of its files' paths,
    // its names as search finds them ("pack 1 drums kicks") and its rows (LibraryIndex::children). The index's map of paths
    // and its folders' rows are made here, as LibraryIndex::makeChildren() makes them, from each file's folder as it comes.
    struct Folder
    {
        juce::String path, start;
        std::string searched;
        LibraryIndex::Children* rows = nullptr;
    };

    std::vector<Folder> folders;
    const auto rowsOf = [&made] (const juce::String& path) { return &made->children[path]; };

    for (int i = 0; i < made->walkedRoots.size(); ++i)
        folders.push_back ({ made->walkedRoots[i].getFullPathName(), starts[i], {}, rowsOf (made->walkedRoots[i].getFullPathName()) });

    for (auto i = in.readCount (10, most); i > 0 && in.isOk(); --i)
    {
        juce::String below;
        const auto [root, path] = readPlace (below);
        const auto listed = in.readByte (1) == 1;

        if (! in.isOk())
            break;

        folders.push_back (
            { path, path + juce::File::getSeparatorString(), toLowerText (below.replaceCharacter ('/', ' ')), rowsOf (path) });

        if (listed && made->byPath.emplace (path, std::pair { true, made->folders.size() }).second)
        {
            const juce::File folder (path);
            LibraryItem item;
            item.kind = LibraryItem::Kind::folder;
            item.name = folder.getFileName();
            item.file = folder;
            rowsOf (folder.getParentDirectory().getFullPathName())->folders.push_back (made->folders.size());
            made->addFolder (std::move (item), made->walkedRoots[(int) root]);
        }
    }

    // The files, in the index's order.
    std::vector<int> tagCounts (lowercase.size(), 0);

    for (auto i = in.readCount (32, most); i > 0 && in.isOk(); --i)
    {
        const auto folder = (size_t) in.readNumber32();
        const auto name = in.readText();
        const auto size = in.readNumber64();
        const auto modified = in.readNumber64();
        const auto kind = in.readByte (3);
        std::optional<PresetInfo> preset;

        if (kind == 2)
        {
            PresetInfo info;
            info.kind = (PresetKind) in.readByte ((int) PresetKind::track);
            const auto device = (int) in.readNumber32();
            info.device = texts[device];
            info.isInstrument = in.readByte (1) == 1;
            const auto pack = (int) in.readNumber32();
            info.pack = texts[pack];
            preset = std::move (info);

            if (! juce::isPositiveAndBelow (device, texts.size()) || ! juce::isPositiveAndBelow (pack, texts.size()))
                in.fail();
        }

        std::vector<int> tags;

        for (auto t = in.readByte (maxKeptTags); t > 0 && in.isOk(); --t)
        {
            tags.push_back ((int) in.readNumber32());

            if (! juce::isPositiveAndBelow (tags.back(), texts.size()))
                in.fail();
        }

        const auto key = in.readByte (12 * 3);
        auto words = in.readUtf8();

        // A name within its folder (no step out of it), and a file the walk would have indexed, of the kind its extension
        // says: a sound, a MIDI file or a preset.
        if (! in.isOk() || folder >= folders.size() || size < 0 || ! isNameInFolder (name))
            return nullptr;

        const auto dot = name.lastIndexOfChar ('.'); // as juce::File has a name's extension
        const auto extension = dot >= 0 ? name.substring (dot).toLowerCase() : juce::String();
        const auto isPreset = extension == presetExtension;
        const auto isMidi = extension == ".mid" || extension == ".midi";
        const auto isInstrument = endsAsInstrument (extension);
        const auto isSound = ! isPreset && ! isMidi && ! isInstrument && audioExtensions.contains (extension);

        if (kind != (isInstrument ? 3 : isPreset ? 2 : isMidi ? 1 : isSound ? 0 : -1))
            return nullptr;

        // The path made of parts already checked: a root's, folders' names and its own. Once only.
        const auto path = folders[folder].start + name;

        if (! made->byPath.emplace (path, std::pair { false, made->files.size() }).second)
            continue;

        LibraryItem item;
        item.kind = kind == 3   ? LibraryItem::Kind::instrumentFile
                    : kind == 2 ? LibraryItem::Kind::preset
                    : kind == 1 ? LibraryItem::Kind::midi
                                : LibraryItem::Kind::sound;
        item.name = dot > 0 ? name.substring (0, dot) : name;
        item.file = juce::File::createFileWithoutCheckingPath (path);
        item.preset = std::move (preset);
        item.size = size;
        item.modified = modified;

        if (key > 0)
            item.key = SoundKey { (key - 1) / 3, (SoundKey::Mode) ((key - 1) % 3) };

        // Its search key as makeSearchKey() makes it: its name, its words, its name with its tags, its folders' names.
        SearchKey searchKey;
        searchKey.name = toLowerText (item.name);
        searchKey.words = std::move (words);
        searchKey.text = searchKey.name;
        searchKey.text += ' ';
        item.tags.ensureStorageAllocated ((int) tags.size());

        for (size_t t = 0; t < tags.size(); ++t)
        {
            item.tags.add (texts[tags[t]]);
            searchKey.text += (t > 0 ? " " : "") + lowercase[(size_t) tags[t]];

            if (item.kind == LibraryItem::Kind::sound || item.kind == LibraryItem::Kind::midi)
                ++tagCounts[(size_t) tags[t]]; // as LibraryIndex::countTags() counts a sound's and a MIDI file's
        }

        searchKey.folders = folders[folder].searched;
        folders[folder].rows->files.push_back (made->files.size());
        made->files.push_back (std::move (item));
        made->fileKeys.push_back (std::move (searchKey));
    }

    if (! in.isOk() || in.getLeft() != 0)
        return nullptr;

    // Each tag's count, and each folder's rows in the order they are listed (the files come in the index's).
    for (size_t t = 0; t < tagCounts.size(); ++t)
        if (tagCounts[t] > 0)
            made->soundTags[texts[(int) t]] += tagCounts[t];

    const auto inOrder = [] (const std::vector<LibraryItem>& items)
    { return [&items] (size_t a, size_t b) { return isListedBefore (items[a], items[b]); }; };

    for (auto& [path, rows] : made->children)
    {
        std::sort (rows.folders.begin(), rows.folders.end(), inOrder (made->folders));
        std::sort (rows.files.begin(), rows.files.end(), inOrder (made->files));
    }

    return made;
}
} // namespace phazite
