// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Library.h"
#include "devices/core/Clock.h"
#include "model/base/Json.h"
#include "model/base/RealPath.h"
#include "model/base/Utf8.h"
#include "model/base/WholeFile.h"
#include "model/devices/SamplerInstrumentModel.h"
#include "model/engine/AppInfo.h"
#include "model/engine/AudioFiles.h"
#include "player/engine/EngineContext.h"
#include "services/SoundPack.h"

#include <juce_cryptography/juce_cryptography.h>

#include <PhaziteText/services.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <unordered_map>
#include <utility>

#if ! JUCE_WINDOWS
    #include <sys/stat.h> // a folder's device (the library's walk, JUCE workaround W67)
#endif

namespace phazite
{
namespace soundTypes = ::phazite::text::services::soundTypes;

namespace
{
    constexpr const char* devicePrefix = "device:"; // not user text: the start of a device's key in favorites and collections

    // Tags (LibraryItem::tags) besides a sound's type and Library::loopTag: what search matches, the filters compare and the
    // kept index saves, never shown as they are.
    constexpr const char* oneShotTag = "One-shot";      // not user text: a tag
    constexpr const char* presetTag = "Preset";         // not user text: a tag
    constexpr const char* instrumentTag = "Instrument"; // not user text: a tag
    constexpr const char* effectTag = "Effect";         // not user text: a tag

    // A preset's tag after presetTag: what it holds, a track or a container, or else its device's name.
    juce::String getPresetTag (const PresetInfo& preset)
    {
        switch (preset.kind)
        {
            case PresetKind::track:
                return "Track"; // not user text: a tag
            case PresetKind::container:
                return "Container"; // not user text: a tag
            case PresetKind::device:
                break;
        }

        return preset.device;
    }

    constexpr int startBytes = 64 * 1024; // what a set knows a file by, besides its size
    constexpr int mostCandidates = 32;    // files of a member's size looked into in its folder, and in the index, to find it again

    // The words in a name, lowercase: split at anything but letters and digits, between letters and digits
    // ("Kick01", "808Bass") and before a capital that follows a small letter ("DeepKick").
    juce::StringArray getTokens (const juce::String& name)
    {
        // Each word cut out of the name whole, from where it starts to where it ends.
        juce::StringArray tokens;
        auto at = name.getCharPointer(), start = at;
        auto inToken = false;
        juce::juce_wchar previous = 0;

        const auto flush = [&tokens, &start, &inToken] (juce::String::CharPointerType end)
        {
            if (inToken)
                tokens.add (juce::String (start, end).toLowerCase());

            inToken = false;
        };

        while (! at.isEmpty())
        {
            const auto here = at;
            const auto c = at.getAndAdvance();

            if (! juce::CharacterFunctions::isLetterOrDigit (c))
            {
                flush (here);
            }
            else
            {
                const auto boundary = (juce::CharacterFunctions::isDigit (c) != juce::CharacterFunctions::isDigit (previous))
                                      || (juce::CharacterFunctions::isUpperCase (c) && juce::CharacterFunctions::isLowerCase (previous));

                if (boundary && previous != 0)
                    flush (here);

                if (! inToken)
                {
                    start = here;
                    inToken = true;
                }
            }

            previous = juce::CharacterFunctions::isLetterOrDigit (c) ? c : 0;
        }

        flush (at);
        return tokens;
    }

    // A type's tag, which search matches, the filters compare and the kept index saves; beside it, its name as the browser
    // shows it; and the words that make a sound one.
    struct TagWords
    {
        const char* tag;
        text::Text shown;
        juce::StringArray words;
    };

    // What a sound is, by the words in its name and folders. A word matches a word of the name that is the same, or
    // its plural, or (for words of four letters or more) starts with it, unless that is a tag word itself.
    const std::vector<TagWords>& getTagWords()
    {
        static const std::vector<TagWords> tagWords {
            { "Kick", text::services::soundTypes::kick, { "kick", "kik", "bd", "bassdrum" } },
            { "Snare", text::services::soundTypes::snare, { "snare", "snr", "sd" } },
            { "Clap", text::services::soundTypes::clap, { "clap", "handclap" } },
            { "Hat", text::services::soundTypes::hat, { "hat", "hihat", "hh", "hho", "hhc" } },
            { "Cymbal", text::services::soundTypes::cymbal, { "cymbal", "crash", "ride", "china", "splash" } },
            { "Tom", text::services::soundTypes::tom, { "tom", "floortom" } },
            // not user text: a tag, beside its shown name
            { "Percussion",
              text::services::soundTypes::percussion,
              { "perc",    "percussion", "shaker", "shake",     "tamb",     "tambourine", "conga",  "bongo",   "cowbell", "rim",
                "rimshot", "snap",       "clave",  "woodblock", "triangle", "guiro",      "cabasa", "timbale", "agogo",   "tabla" } },
            { "Bass", text::services::soundTypes::bass, { "bass", "sub", "reese" } }, // and "808" alone (getSoundTags())
            // not user text: a tag, beside its shown name
            { "FX",
              text::services::soundTypes::fx,
              { "fx", "sfx", "riser", "uplifter", "downlifter", "impact", "sweep", "whoosh", "swoosh", "noise", "transition" } },
            { "Foley", text::services::soundTypes::foley, { "foley", "footstep", "paper", "cloth", "glass", "metal", "wood", "door" } },
            { "Vocal", text::services::soundTypes::vocal, { "vocal", "vox", "voice", "choir", "acapella", "adlib", "chant" } },
            // not user text: a tag, beside its shown name
            { "Synth",
              text::services::soundTypes::synth,
              { "synth", "lead", "pad", "chord", "keys", "piano", "pluck", "arp", "bell", "organ", "stab" } },
        };

        return tagWords;
    }

    bool isPluralOf (const juce::String& token, const juce::String& word)
    {
        return token.length() == word.length() + 1 && token.endsWithChar ('s') && token.startsWith (word);
    }

    // Whether a word is one of the tag words, or the plural of one.
    bool isTagWord (const juce::String& token)
    {
        static const auto all = []
        {
            std::set<juce::String> words;

            for (const auto& family : getTagWords())
            {
                for (const auto& word : family.words)
                {
                    words.insert (word);
                    words.insert (word + "s");
                }
            }

            return words;
        }();

        return all.count (token) > 0;
    }

    bool matchesWord (const juce::String& token, const juce::String& word)
    {
        if (token == word || isPluralOf (token, word))
            return true;

        // A longer word that starts with it, unless that one is a tag word too: "bassdrum" is a kick, not a bass.
        return word.length() >= 4 && token.startsWith (word) && ! isTagWord (token);
    }

    // Two words that make a tag word together, joined: "Bass Drum" and "BassDrum" are a kick, "Hi Hat" a hat.
    juce::StringArray joinTagWords (const juce::StringArray& tokens)
    {
        juce::StringArray joined;

        for (int i = 0; i < tokens.size(); ++i)
        {
            if (i + 1 < tokens.size() && isTagWord (tokens[i] + tokens[i + 1]))
            {
                joined.add (tokens[i] + tokens[i + 1]);
                ++i;
            }
            else
            {
                joined.add (tokens[i]);
            }
        }

        return joined;
    }

    bool hasWord (const juce::StringArray& tokens, const juce::StringArray& words)
    {
        return std::any_of (
            tokens.begin(), tokens.end(), [&words] (const juce::String& token)
            { return std::any_of (words.begin(), words.end(), [&token] (const juce::String& w) { return matchesWord (token, w); }); });
    }

    // What a word of a name or a folder's name matches, as hasWord() would find it: a bit for each of getTagWords() in its
    // order, and getLoopWords(). Kept for each word met on the thread (a library's names repeat their words), and forgotten all
    // at once past a number of them.
    constexpr std::uint16_t loopBit = 1u << 15;

    const juce::StringArray& getLoopWords()
    {
        static const juce::StringArray words { "loop", "break", "breakbeat", "groove" };
        return words;
    }

    std::uint16_t getWordMatches (const juce::String& token)
    {
        // A word of digits alone (getTokens() splits digits from letters) is none of them: they are letters.
        if (juce::CharacterFunctions::isDigit (token[0]))
            return 0;

        thread_local std::unordered_map<juce::String, std::uint16_t, TextHash> known;

        if (const auto found = known.find (token); found != known.end())
            return found->second;

        if (known.size() > 100000)
            known.clear();

        std::uint16_t matches = 0;
        const auto& families = getTagWords();
        jassert (families.size() < 15);

        for (size_t i = 0; i < families.size(); ++i)
            if (hasWord (juce::StringArray (token), families[i].words))
                matches = (std::uint16_t) (matches | (1u << i));

        if (hasWord (juce::StringArray (token), getLoopWords()))
            matches = (std::uint16_t) (matches | loopBit);

        known.emplace (token, matches);
        return matches;
    }

    juce::StringArray getQueryWords (const juce::String& query)
    {
        auto words = juce::StringArray::fromTokens (query.toLowerCase(), " \t", "");
        words.removeEmptyStrings();
        return words;
    }

    std::string toLowerText (const juce::String& text)
    {
        return text.toLowerCase().toStdString();
    }

    // A search, and how well an item matches it, by its search key: 0 if the item's name starts with the query, 1 if a word
    // of its name starts with the query's first word, 2 if its name and tags merely hold every word, 3 if some of the words
    // are only in the names of its folders; -1 if any word is in none of them.
    struct Query
    {
        explicit Query (const juce::String& text)
        {
            const auto typed = getQueryWords (text);

            for (const auto& word : typed)
                words.push_back (word.toStdString());

            phrase = typed.joinIntoString (" ").toStdString();

            if (! words.empty())
                firstWord = " " + words.front();
        }

        bool isEmpty() const noexcept { return words.empty(); }

        int getScore (const SearchKey& key) const
        {
            auto onlyInFolders = false;

            for (const auto& word : words)
            {
                if (key.text.find (word) != std::string::npos)
                    continue;

                if (key.folders.find (word) == std::string::npos)
                    return -1;

                onlyInFolders = true;
            }

            if (onlyInFolders)
                return 3;

            if (key.name.compare (0, phrase.size(), phrase) == 0)
                return 0;

            return key.words.find (firstWord) != std::string::npos ? 1 : 2;
        }

        std::vector<std::string> words;
        std::string phrase, firstWord;
    };

    // Whether a search should stop, asked so often as it goes through the items.
    constexpr size_t itemsBetweenStops = 4096;

    // Where the walks and the kept index's reads spent their time (Library::getTimeSpent()), in the high-resolution clock's
    // ticks: each step's added once it is over.
    enum class Step
    {
        listing,
        items,
        headers,
        publishing,
        kept
    };

    std::array<std::atomic<juce::int64>, 5> timeSpent {};

    juce::int64 now() noexcept
    {
        return juce::Time::getHighResolutionTicks();
    }

    void addTimeSpent (Step step, juce::int64 ticks) noexcept
    {
        timeSpent[(size_t) step] += ticks;
    }

    // A step timed from here to the end of the scope.
    struct TimedStep
    {
        explicit TimedStep (Step s) noexcept
            : step (s)
        {
        }

        ~TimedStep() { addTimeSpent (step, now() - started); }

        const Step step;
        const juce::int64 started = now();

        TimedStep (const TimedStep&) = delete;
        TimedStep& operator= (const TimedStep&) = delete;
    };
} // namespace

Library::TimeSpent Library::getTimeSpent()
{
    const auto milliseconds = [] (Step step)
    { return juce::Time::highResolutionTicksToSeconds (timeSpent[(size_t) step].load()) * 1000.0; };

    return { milliseconds (Step::listing), milliseconds (Step::items), milliseconds (Step::headers), milliseconds (Step::publishing),
             milliseconds (Step::kept) };
}

void Library::resetTimeSpent()
{
    for (auto& each : timeSpent)
        each = 0;
}

//==============================================================================
void LibraryIndex::countTags (const LibraryItem& item)
{
    if (item.kind == LibraryItem::Kind::sound || item.kind == LibraryItem::Kind::midi)
        for (const auto& tag : item.tags)
            ++soundTags[tag];
}

void LibraryIndex::uncountTags (const LibraryItem& item)
{
    if (item.kind == LibraryItem::Kind::sound || item.kind == LibraryItem::Kind::midi)
        for (const auto& tag : item.tags)
            if (const auto found = soundTags.find (tag); found != soundTags.end() && --found->second <= 0)
                soundTags.erase (found);
}

void LibraryIndex::addFile (LibraryItem item, const juce::File& root)
{
    countTags (item);
    fileKeys.push_back (makeSearchKey (item, root));
    files.push_back (std::move (item));
}

void LibraryIndex::addFileWithKey (LibraryItem item, SearchKey key)
{
    countTags (item);
    fileKeys.push_back (std::move (key));
    files.push_back (std::move (item));
}

void LibraryIndex::addFolderWithKey (LibraryItem item, SearchKey key)
{
    folderKeys.push_back (std::move (key));
    folders.push_back (std::move (item));
}

bool isListedBefore (const LibraryItem& a, const LibraryItem& b)
{
    if (const auto byName = a.name.compareNatural (b.name); byName != 0)
        return byName < 0;

    return a.file.getFullPathName() < b.file.getFullPathName();
}

void LibraryIndex::makeChildren()
{
    children.clear();
    byPath.clear();
    byPath.reserve (folders.size() + files.size());
    children.reserve (folders.size() + 1);

    for (size_t i = 0; i < folders.size(); ++i)
        if (byPath.emplace (folders[i].file.getFullPathName(), std::pair { true, i }).second)
            children[folders[i].file.getParentDirectory().getFullPathName()].folders.push_back (i);

    for (size_t i = 0; i < files.size(); ++i)
        if (byPath.emplace (files[i].file.getFullPathName(), std::pair { false, i }).second)
            children[files[i].file.getParentDirectory().getFullPathName()].files.push_back (i);

    const auto inOrder = [] (const std::vector<LibraryItem>& items)
    { return [&items] (size_t a, size_t b) { return isListedBefore (items[a], items[b]); }; };

    for (auto& [path, each] : children)
    {
        std::sort (each.folders.begin(), each.folders.end(), inOrder (folders));
        std::sort (each.files.begin(), each.files.end(), inOrder (files));
    }
}

bool LibraryIndex::holdsWhole (const juce::File& folder) const
{
    // Within a root walked whole, and not under a folder the walk met inside itself: elsewhere, what isn't in the index may
    // be on the disk.
    if (std::none_of (wholeRoots.begin(), wholeRoots.end(),
                      [&folder] (const juce::File& root) { return folder == root || folder.isAChildOf (root); }))
        return false;

    for (auto parent = folder; parent != juce::File(); parent = parent.getParentDirectory())
    {
        if (loops.count (parent.getFullPathName()))
            return false;

        if (parent.getParentDirectory() == parent)
            break;
    }

    return true;
}

std::int64_t LibraryIndex::getListedAt (const juce::File& folder) const
{
    for (auto at = folder;; at = at.getParentDirectory())
    {
        if (const auto found = listedAt.find (at.getFullPathName()); found != listedAt.end())
            return found->second;

        if (at.getParentDirectory() == at)
            return 0;
    }
}

std::optional<LibraryItem> LibraryIndex::find (const juce::String& path) const
{
    const auto found = byPath.find (path);

    if (found == byPath.end())
        return std::nullopt;

    return found->second.first ? folders[found->second.second] : files[found->second.second];
}

std::shared_ptr<const LibraryIndex> LibraryIndex::withListing (const juce::File& folder, const std::vector<LibraryItem>& listed,
                                                               const juce::File& root, bool& hasNewFolders) const
{
    // What the folder holds now, by path; and its folders that went, with all within them.
    std::set<juce::String> listedPaths;

    for (const auto& item : listed)
        listedPaths.insert (item.file.getFullPathName());

    const auto isReplaced = [&] (const juce::File& file)
    {
        if (file.getParentDirectory() == folder)
            return true; // the listing's

        for (auto parent = file.getParentDirectory(); parent.isAChildOf (folder); parent = parent.getParentDirectory())
            if (parent.getParentDirectory() == folder && ! listedPaths.count (parent.getFullPathName()))
                return true; // within a folder of it that went

        return false;
    };

    auto made = std::make_shared<LibraryIndex>();
    made->full = full;
    made->wholeRoots = wholeRoots;
    made->walkedRoots = walkedRoots;
    made->rootsGiven = rootsGiven;
    made->kept = kept;
    made->loops = loops;
    made->listedAt = listedAt;
    hasNewFolders = false;

    for (size_t i = 0; i < folders.size(); ++i)
        if (! isReplaced (folders[i].file))
            made->addFolderWithKey (folders[i], folderKeys[i]);

    for (size_t i = 0; i < files.size(); ++i)
        if (! isReplaced (files[i].file))
            made->addFileWithKey (files[i], fileKeys[i]);

    for (const auto& item : listed)
    {
        if (item.kind != LibraryItem::Kind::folder)
        {
            made->addFile (item, root);
            continue;
        }

        if (! byPath.count (item.file.getFullPathName()))
            hasNewFolders = true; // what it holds is unknown here: a walk finds it

        made->addFolder (item, root);
    }

    // Past what the index holds, no root is whole any more: what isn't in it may be on the disk.
    if ((int) made->files.size() > Library::maxIndexed)
    {
        made->full = true;
        made->wholeRoots.clear();
    }

    made->makeChildren();
    return made;
}

std::shared_ptr<const LibraryIndex> LibraryIndex::withFiles (const std::vector<FileChange>& changes) const
{
    // The changes the index hasn't yet, by path, the newest of each path's.
    std::map<juce::String, const FileChange*> needed;

    for (const auto& change : changes)
    {
        const auto path = change.file.getFullPathName();
        const auto held = byPath.find (path);
        const auto* heldFile = held != byPath.end() && ! held->second.first ? &files[held->second.second] : nullptr;

        if (change.item.has_value()
                ? heldFile == nullptr || heldFile->size != change.item->size || heldFile->modified != change.item->modified
                : heldFile != nullptr)
            needed[path] = &change;
        else
            needed.erase (path);
    }

    if (needed.empty())
        return nullptr;

    auto made = std::make_shared<LibraryIndex>();
    made->full = full;
    made->wholeRoots = wholeRoots;
    made->walkedRoots = walkedRoots;
    made->rootsGiven = rootsGiven;
    made->kept = kept;
    made->loops = loops;
    made->listedAt = listedAt;
    made->soundTags = soundTags;
    made->folders = folders;
    made->folderKeys = folderKeys;

    // The folders between the root and each file added that the index hasn't, from the root down; and its place among the
    // files: before the first of its folder's that comes after it, else after the last of them, else at the end.
    std::set<juce::String> foldersAdded;
    std::multimap<size_t, const FileChange*> addedAt;

    for (const auto& [path, change] : needed)
    {
        if (! change->item.has_value())
            continue;

        juce::Array<juce::File> missing;

        for (auto folder = change->file.getParentDirectory(); folder.isAChildOf (change->root); folder = folder.getParentDirectory())
            if (! byPath.count (folder.getFullPathName()) && ! foldersAdded.count (folder.getFullPathName()))
                missing.insert (0, folder);

        for (const auto& folder : missing)
        {
            LibraryItem item;
            item.kind = LibraryItem::Kind::folder;
            item.name = folder.getFileName();
            item.file = folder;
            made->addFolder (std::move (item), change->root);
            foldersAdded.insert (folder.getFullPathName());
        }

        if (const auto held = byPath.find (path); held != byPath.end() && ! held->second.first)
            continue; // replaced in its place

        auto place = files.size();

        if (const auto siblings = children.find (change->file.getParentDirectory().getFullPathName()); siblings != children.end())
        {
            const auto& inOrder = siblings->second.files;
            const auto after = std::find_if (inOrder.begin(), inOrder.end(),
                                             [this, &change] (size_t i) { return isListedBefore (*change->item, files[i]); });

            if (after != inOrder.end())
                place = *after;
            else if (! inOrder.empty())
                place = *std::max_element (inOrder.begin(), inOrder.end()) + 1;
        }

        addedAt.emplace (place, change);
    }

    const auto addNew = [&made] (const FileChange& change) { made->addFile (*change.item, change.root); };

    made->files.reserve (files.size() + addedAt.size());
    made->fileKeys.reserve (files.size() + addedAt.size());

    for (size_t i = 0; i <= files.size(); ++i)
    {
        for (auto [from, to] = addedAt.equal_range (i); from != to; ++from)
            addNew (*from->second);

        if (i == files.size())
            break;

        if (const auto change = needed.find (files[i].file.getFullPathName()); change != needed.end())
        {
            made->uncountTags (files[i]);

            if (change->second->item.has_value())
                addNew (*change->second);

            continue;
        }

        made->files.push_back (files[i]);
        made->fileKeys.push_back (fileKeys[i]);
    }

    if ((int) made->files.size() > Library::maxIndexed)
    {
        made->full = true;
        made->wholeRoots.clear();
    }

    made->makeChildren();
    return made;
}

std::optional<std::vector<LibraryItem>> LibraryIndex::listChildren (const juce::File& folder) const
{
    if (! holdsWhole (folder))
        return std::nullopt;

    std::vector<LibraryItem> listed;
    const auto found = children.find (folder.getFullPathName());

    if (found == children.end())
        return listed; // nothing in it

    listed.reserve (found->second.folders.size() + found->second.files.size());

    for (const auto i : found->second.folders)
        listed.push_back (folders[i]);

    for (const auto i : found->second.files)
        listed.push_back (files[i]);

    return listed;
}

void LibraryIndex::addFolder (LibraryItem item, const juce::File& root)
{
    folderKeys.push_back (makeSearchKey (item, root));
    folders.push_back (std::move (item));
}

namespace
{

    //==============================================================================
    // A sound's tags and key: what it is, from the words of its name and folders; a loop or a one-shot, its tempo and its
    // key, from them or from its loop data.
    struct SoundDescription
    {
        juce::StringArray tags;
        std::optional<SoundKey> key;
    };

    // What the words of a set of names match together (getWordMatches()), and whether one of them is "808".
    struct WordMatches
    {
        std::uint16_t matches = 0;
        bool has808 = false;

        void add (const juce::StringArray& tokens)
        {
            for (const auto& token : tokens)
            {
                matches = (std::uint16_t) (matches | getWordMatches (token));
                has808 = has808 || token == "808";
            }
        }
    };

    // What the folders between a root and a folder in it give the sounds in it: their words' matches, the key of the nearest
    // of them whose name has one with minor or major, and their names as search finds them ("pack 1 drums kicks"). The same
    // for every sound of the folder: kept for each folder met on the thread, and forgotten all at once past a number of them.
    struct FolderWords
    {
        WordMatches words;
        std::optional<SoundKey> key;
        std::string searched;
    };

    struct FolderInRoot
    {
        juce::String folder, root;
        bool operator== (const FolderInRoot&) const = default;
    };

    struct FolderInRootHash
    {
        size_t operator() (const FolderInRoot& each) const noexcept { return each.folder.hash() * 31u + each.root.hash(); }
    };

    const FolderWords& getFolderWords (const juce::File& folder, const juce::File& root)
    {
        thread_local std::unordered_map<FolderInRoot, FolderWords, FolderInRootHash> known;
        FolderInRoot place { folder.getFullPathName(), root.getFullPathName() };

        if (const auto found = known.find (place); found != known.end())
            return found->second;

        if (known.size() > 20000)
            known.clear();

        FolderWords made;

        for (auto each = folder; each.isAChildOf (root); each = each.getParentDirectory())
        {
            made.words.add (joinTagWords (getTokens (each.getFileName())));

            if (! made.key.has_value())
                made.key = getKeyFromName (each.getFileName(), false);
        }

        if (root != juce::File() && folder.isAChildOf (root))
            made.searched = toLowerText (folder.getRelativePathFrom (root).replaceCharacters ("\\/", "  "));

        return known.emplace (std::move (place), std::move (made)).first->second;
    }

    SoundDescription describeSound (const juce::File& file, const juce::File& root, const SoundFacts* facts)
    {
        // The words of the name, and of the folders' names between the root and the file.
        const auto name = file.getFileNameWithoutExtension();
        const auto parent = file.getParentDirectory();
        const auto& folder = getFolderWords (parent, root);
        auto words = folder.words;
        words.add (joinTagWords (getTokens (name)));

        SoundDescription description;
        auto& tags = description.tags;
        const auto& families = getTagWords();

        for (size_t i = 0; i < families.size(); ++i)
        {
            // "808" alone is the 808's bass drum, played as a bass; "808 Clap" is a clap.
            const auto is808Bass = juce::String (families[i].tag) == "Bass" && tags.isEmpty() && words.has808;

            if (is808Bass || (words.matches & (1u << i)) != 0)
                tags.add (families[i].tag);
        }

        // A riser made for 4 bars at 128 BPM is still a one-shot. Loop data say what the sound is, and its tempo where its
        // name doesn't.
        auto tempo = getTempoFromName (name);
        auto isLoop = (words.matches & loopBit) != 0 || (tempo.has_value() && ! tags.contains ("FX"));

        if (facts != nullptr && facts->loopData == AudioFileInfo::LoopData::loop)
        {
            isLoop = true;

            if (const auto beatsPerMinute = facts->seconds > 0.0 ? facts->loopBeats * 60.0 / facts->seconds : 0.0;
                ! tempo.has_value() && beatsPerMinute >= 40.0 && beatsPerMinute <= 300.0)
                tempo = std::round (beatsPerMinute);
        }
        else if (facts != nullptr && facts->loopData == AudioFileInfo::LoopData::oneShot)
        {
            isLoop = false;
        }

        tags.add (isLoop ? Library::loopTag : oneShotTag);

        if (tempo.has_value())
            tags.add (juce::String (juce::roundToInt (*tempo)) + " BPM"); // not user text: a tag (getTempo() reads it back)

        // Its key: its name's, a folder's with minor or major, or its loop data's.
        description.key = getKeyFromName (name);

        if (! description.key.has_value())
            description.key = folder.key;

        if (! description.key.has_value() && facts != nullptr)
            description.key = facts->key;

        if (description.key.has_value())
            tags.add (description.key->describe());

        return description;
    }

    //==============================================================================
    // The files whose loop data the index reads: WAV and AIFF, which keep them in a chunk of their own.
    bool mayHaveLoopData (const juce::File& file)
    {
        return file.hasFileExtension ("wav;wave;aif;aiff;aifc");
    }

    SoundFacts readFacts (juce::AudioFormatManager& formats, const juce::File& file, juce::int64 size, juce::int64 modified)
    {
        SoundFacts facts { size, modified };

        if (const auto reader = makeAudioReader (formats, file); reader != nullptr)
        {
            const auto info = readAudioFileInfo (*reader, {}); // its loop data alone, not its name's tempo
            facts.loopData = info.loopData;
            facts.loopBeats = info.loopData == AudioFileInfo::LoopData::loop ? info.loopBeats : 0.0;
            facts.seconds = info.getSeconds();
            facts.key = info.key;
        }

        return facts;
    }

    // The facts file: a line for each file, its size, when it was changed, its loop data, beats, seconds, key and path.
    juce::String toLine (const juce::String& path, const SoundFacts& facts)
    {
        juce::StringArray fields { juce::String (facts.size),
                                   juce::String (facts.modified),
                                   juce::String ((int) facts.loopData),
                                   juce::String (facts.loopBeats),
                                   juce::String (facts.seconds),
                                   juce::String (facts.key.has_value() ? facts.key->root : -1),
                                   juce::String (facts.key.has_value() ? (int) facts.key->mode : 0),
                                   path };
        return fields.joinIntoString ("\t");
    }

    std::map<juce::String, SoundFacts> readFactsFile (const juce::File& file)
    {
        std::map<juce::String, SoundFacts> read;
        juce::StringArray lines;
        file.readLines (lines);

        for (const auto& line : lines)
        {
            const auto fields = juce::StringArray::fromTokens (line, "\t", "");

            if (fields.size() != 8 || ! juce::File::isAbsolutePath (fields[7]))
                continue;

            SoundFacts facts { fields[0].getLargeIntValue(), fields[1].getLargeIntValue() };
            facts.loopData = (AudioFileInfo::LoopData) juce::jlimit (0, 2, fields[2].getIntValue());
            facts.loopBeats = readDouble (fields[3]);
            facts.seconds = readDouble (fields[4]);

            if (const auto root = fields[5].getIntValue(); juce::isPositiveAndBelow (root, 12))
                facts.key = SoundKey { root, (SoundKey::Mode) juce::jlimit (0, 2, fields[6].getIntValue()) };

            read[fields[7]] = facts;
        }

        return read;
    }

    void writeFactsFile (const juce::File& file, const std::map<juce::String, SoundFacts>& facts)
    {
        juce::MemoryOutputStream text;

        for (const auto& [path, each] : facts)
            text << toLine (path, each) << "\n";

        // Whole or not at all: one that couldn't be written is read again from the sounds at the next start.
        file.getParentDirectory().createDirectory();

        if (const auto written = writeWholeFile (file, text.getData(), text.getDataSize()); written.failed())
            juce::Logger::writeToLog ("Phazite couldn't keep what the library read of its sounds: " + written.getErrorMessage());
    }

    //==============================================================================
    // The kept index's file (Library::writeKeptIndex()): what it starts with, the longest text it holds, the most a start reads
    // of it, and its checksum, 64-bit FNV-1a.
    constexpr char keptTag[] = { 'P', 'h', 'a', 'z', 'I', 'n', 'd', 'x' };
    constexpr size_t maxKeptText = 32 * 1024;
    // A kibibyte for each sound the index may hold (195 MiB): a sound takes about 80 bytes there with the names sample packs
    // give (15.5 MB for 200,000), and about 600 with a name as long as a file's can be. The file is read whole before its
    // checksum is, so this is what a damaged one can cost; a larger one is no index, and the start walks the folders.
    constexpr juce::int64 maxKeptBytes = (juce::int64) Library::maxIndexed * 1024;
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

    //==============================================================================
    // A preset's item from what was read of it, as makeItemOf() makes it.
    LibraryItem makePresetItem (const juce::File& file, PresetInfo info)
    {
        LibraryItem item;
        item.kind = LibraryItem::Kind::preset;
        item.file = file;
        item.name = file.getFileNameWithoutExtension();
        item.preset = std::move (info);
        item.tags.add (presetTag);
        item.tags.add (getPresetTag (*item.preset));
        return item;
    }

    // Whether a file is there under its name as it is spelled: on a system whose names ignore case, a file renamed in its
    // case alone is there as the other spelling, which its folder's listing gives (the index holds files by their paths
    // as spelled).
    bool isThereAsSpelled (const juce::File& file)
    {
        if (! file.existsAsFile())
            return false;

        for (const auto& entry :
             juce::RangedDirectoryIterator (file.getParentDirectory(), false, file.getFileName(), juce::File::findFiles))
            if (entry.getFile().getFileName() == file.getFileName())
                return true;

        return false;
    }

    //==============================================================================
    // The SHA-256 of a file's first 64 KiB: with its size, what a set knows it by.
    juce::String readStart (const juce::File& file)
    {
        juce::FileInputStream stream (file);

        if (! stream.openedOk())
            return {};

        juce::MemoryBlock block;
        stream.readIntoMemoryBlock (block, startBytes);
        return juce::SHA256 (block).toHexString();
    }
} // namespace

//==============================================================================
SearchKey makeSearchKey (const LibraryItem& item, const juce::File& root)
{
    SearchKey key;
    key.name = toLowerText (item.name);

    for (const auto& token : getTokens (item.name))
        key.words += " " + token.toStdString(); // lowercase already

    key.text = key.name + " " + toLowerText (item.tags.joinIntoString (" "));

    // The folders between the root and it, by their names: "Pack 1/Drums/Kicks" as "pack 1 drums kicks".
    if (root != juce::File() && item.file != juce::File())
        key.folders = getFolderWords (item.file.getParentDirectory(), root).searched;

    return key;
}

juce::StringArray getSoundTags (const juce::File& file, const juce::File& root, const SoundFacts* facts)
{
    return describeSound (file, root, facts).tags;
}

std::optional<SoundKey> getSoundKey (const juce::File& file, const juce::File& root, const SoundFacts* facts)
{
    return describeSound (file, root, facts).key;
}

juce::StringArray getSoundTypesIn (const juce::String& name)
{
    const auto tokens = joinTagWords (getTokens (name));
    juce::StringArray types;

    for (const auto& tagWords : getTagWords())
        if ((juce::String (tagWords.tag) == "Bass" && types.isEmpty() && tokens.contains ("808")) || hasWord (tokens, tagWords.words))
            types.add (tagWords.tag);

    return types;
}

juce::String LibraryItem::getKey() const
{
    // A device's: its format and its name, then its identifier and its format's number for it, short.
    if (device.has_value())
    {
        const auto& identity = device->identity;
        return devicePrefix + identity.format + "-" + identity.name + "-" + juce::String::toHexString (identity.identifier.hashCode()) + "-"
               + juce::String::toHexString (identity.uid);
    }

    return file.getFullPathName();
}

//==============================================================================
bool leadsBackInside (const WalkedFolder& folder, const std::vector<WalkedFolder>& inside)
{
    return std::any_of (inside.begin(), inside.end(),
                        [&folder] (const WalkedFolder& outer)
                        {
                            if (folder.path != juce::File() && folder.path == outer.path)
                                return true;

                            if (folder.id == 0 || folder.id != outer.id)
                                return false;

                            return ! folder.volume.has_value() || ! outer.volume.has_value() || *folder.volume == *outer.volume;
                        });
}

namespace
{
    // A folder the walk meets, by the pair the file system knows it by (WalkedFolder), given the folder it is in (none for a
    // root). JUCE gives a file's identifier with links followed, but no volume to go with it on any system but Windows
    // (File::getVolumeSerialNumber() is 0 on POSIX systems), and on Windows the volume of the path's drive, not of where a
    // link leads: on Windows a link takes the volume of its target, and a folder that isn't one its parent's; elsewhere every
    // folder takes the device stat() gives, which follows links as the identifier does. JUCE workaround W67
    // (docs/juce-workarounds.md). A root and a link are known by their real path (getRealPath(): the folder itself where the
    // file system can't answer, as for a folder that can't be opened just then), never by File::getLinkedTarget(), which reads
    // such a folder on Windows as a shortcut file through COM, which the walk's thread hasn't started.
    WalkedFolder describeWalkedFolder (const juce::File& folder, const WalkedFolder* parent)
    {
        WalkedFolder walked;
        walked.id = folder.getFileIdentifier();
        const auto isLink = parent == nullptr || folder.isSymbolicLink();
        walked.path = isLink ? getRealPath (folder) : parent->path.getChildFile (folder.getFileName());

#if JUCE_WINDOWS
        if (! isLink)
            walked.volume = parent->volume;
        else if (const auto serial = walked.path.getVolumeSerialNumber(); serial != 0 && (parent == nullptr || walked.path != folder))
            walked.volume = static_cast<juce::uint64> (static_cast<juce::uint32> (serial)); // else unknown, as where a link isn't resolved
#else
        struct stat info {};

        if (::stat (folder.getFullPathName().toRawUTF8(), &info) == 0)
            walked.volume = static_cast<juce::uint64> (info.st_dev);
#endif

        return walked;
    }
} // namespace

//==============================================================================
// A walk of the library's roots, on a thread of its own: one replaced by the next, or whose library went, stops at its next
// look at shouldStop() (between a folder's entries, between files), which may be tens of seconds away where it is inside the
// system's call on a drive that doesn't answer. Nothing waits for it but the library's going, and that only until it is
// stuck (~Library()); then it is left to end by itself, never ended by force. It owns what it uses: the roots, the members,
// the audio file extensions and the facts file's path, copied as it starts; the walks' state and the listings' (the tests'
// hook, the listings' order, the audio formats it reads headers with), shared. It reaches the library only under the walks'
// lock while the library is still there and the walk is still the current one (Walks), so that what a walk that isn't
// current any more found changes nothing. It leaves out the roots that a walk left behind is stuck in (skip), which would
// hold it too.
struct Library::Indexer
{
    Indexer (const Library& library, std::shared_ptr<WalkState> walkState, std::set<juce::File> rootsToSkip)
        : walks (library.walks),
          listings (library.listingsShared),
          state (std::move (walkState)),
          number (state->number),
          rootsGiven (library.getRoots()),
          packFolders (library.getPacks()),
          skip (std::move (rootsToSkip)),
          members (library.getAllMembers()),
          audioExtensions (library.audioExtensions),
          factsFile (library.factsFile),
          keptFile (library.keptFile)
    {
    }

    // Whether another walk has started since, or the library went. Asked at each step, which it marks as the walk's last
    // (a walk whose last step is long past is inside the system's call: WalkState).
    bool shouldStop() const
    {
        state->lastStep = devices::Clock::getMilliseconds();
        return walks->current.load() != number;
    }

    // The root it is in now, which the walks after it leave out while it is stuck there.
    void enter (const juce::File& root) const
    {
        const std::scoped_lock held (walks->lock);
        state->root = root;
    }

    bool isSoundFile (const juce::File& file) const { return audioExtensions.contains (file.getFileExtension().toLowerCase()); }

    // A file found, with its root, its size and when it was last changed (in milliseconds).
    struct Found
    {
        juce::File file, root;
        juce::int64 size = 0, modified = 0;
    };

    // A folder's files, and those of its folders where the listing meets them, but for what the record of the pack the folder
    // is in leaves out (`packAbove`: Library::PackContents), whichever root reaches it: the folders its instruments take their
    // recordings from, never entered, and its SFZ files that aren't its programs (which the pack's folder still lists, as
    // files). A pack's folder is known by its path, one of the library's packs or beside them in the packs' folder
    // (Library::isPackFolder()): no other folder is asked for a record. The packs' work folder beside them
    // (Library::isPacksWork()) is never entered. A folder that links to one the walk is already inside (a loop, which would
    // be followed to the path's limit) is left out. One that links elsewhere, as a folder of samples on another drive, is
    // followed. Each folder is known by the volume it is on and what the file
    // system knows it by there, links followed (describeWalkedFolder()), so a loop is found however its links are written,
    // through a link or a mount; and by the path its links lead to, as a second way (leadsBackInside()).
    void walk (const juce::File& folder, const juce::File& root, const std::optional<PackContents>& packAbove,
               std::vector<WalkedFolder>& inside, std::vector<Found>& files)
    {
        if (Library::isPacksWork (folder, packFolders))
            return; // a root inside the packs' work folder: nothing of it is indexed

        const auto here = describeWalkedFolder (folder, inside.empty() ? nullptr : &inside.back());

        if (! inside.empty() && leadsBackInside (here, inside))
        {
            loops.insert (folder.getFullPathName()); // nothing under it in the index: it is never held whole
            return;
        }

        inside.push_back (here);

        // When it lists the folder, among the library's listings (a patch newer than this is kept on what it publishes).
        std::function<void (const juce::File&)> before;

        {
            const std::scoped_lock held (listings->lock);
            before = listings->beforeWalk;
        }

        if (before != nullptr)
            before (folder);

        if (shouldStop())
        {
            inside.pop_back();
            return;
        }

        {
            const std::scoped_lock held (listings->lock);
            listedAt[folder.getFullPathName()] = ++listings->sequence;
            state->listed.insert (folder.getFullPathName());
        }

        // A pack folder's own record for what is in it, else the one of the pack it is in.
        const auto pack = Library::isPackFolder (folder, packFolders) ? Library::readPackContents (folder) : packAbove;

        for (const auto& entry :
             juce::RangedDirectoryIterator (folder, false, "*", juce::File::findFilesAndDirectories | juce::File::ignoreHiddenFiles))
        {
            if (shouldStop() || (int) files.size() >= maxIndexed)
                break;

            if (const auto& file = entry.getFile();
                pack.has_value() && (entry.isDirectory() ? pack->hidesFolder (file) : pack->hidesInstrument (file)))
                continue; // a pack's instrument's recordings, or an SFZ file that isn't one of its programs

            if (const auto& file = entry.getFile(); entry.isDirectory())
            {
                if (Library::isPacksWork (file, packFolders))
                    continue; // the packs' work folder, beside the packs' folder in a folder of the user's

                // Search finds a folder by its name too, as Ableton Live's and FL Studio's browsers do.
                if ((int) folders.size() < maxIndexed)
                    folders.push_back ({ file, root });

                walk (file, root, pack, inside, files);
            }
            else if (isSoundFile (file) || isMidiFile (file) || isPresetFile (file) || isInstrumentFile (file)) // a preset's header later
                files.push_back ({ file, root, entry.getFileSize(), entry.getModificationTime().toMilliseconds() });
        }

        inside.pop_back();
    }

    void run()
    {
        // The roots that are there; a root inside another (a user's folder that holds the presets' folder, a folder and one of
        // its own both added) is walked once, with the root it is in: its files would be in the index twice. Here rather than
        // on the message thread: a root on a drive that doesn't answer holds this walk alone.
        juce::Array<juce::File> there;

        for (const auto& root : rootsGiven)
        {
            const auto stuckThere = std::any_of (skip.begin(), skip.end(), [&root] (const juce::File& stuck)
                                                 { return root == stuck || root.isAChildOf (stuck) || stuck.isAChildOf (root); });

            if (root == juce::File() || stuckThere || shouldStop())
                continue;

            enter (root);

            if (root.isDirectory())
                there.add (root);
        }

        for (const auto& root : there)
            if (std::none_of (there.begin(), there.end(), [&root] (const juce::File& other) { return root.isAChildOf (other); }))
                roots.addIfNotAlreadyThere (root);

        std::vector<Found> files;

        {
            const TimedStep timed (Step::listing);

            for (const auto& root : roots)
            {
                if (shouldStop())
                    break; // each root its own call to the disk before it looks

                enter (root);
                std::vector<WalkedFolder> inside;
                walk (root, root, Library::findPackHolding (root.getParentDirectory(), packFolders), inside, files);
            }
        }

        if (shouldStop())
            return;

        // What was read of the files before, by the last index (or the one kept from the last start) and the facts, or, at
        // first, from the facts kept from one start to the next.
        std::map<juce::String, SoundFacts> known;
        std::shared_ptr<const LibraryIndex> held;

        {
            const std::scoped_lock lock (walks->lock);

            if (walks->library == nullptr || shouldStop())
                return;

            const juce::ScopedLock indexHeld (walks->library->indexLock);
            known = *walks->library->facts;
            held = walks->library->index;
        }

        if (known.empty() && factsFile.existsAsFile())
            known = readFactsFile (factsFile);

        // First from their names, with what was read of them before, as it was read; a preset with what its header says, read
        // where the index hasn't it as it is (a file that isn't a preset Phazite reads is left out). A file the index held has
        // as it is now (its size and time of change, and the roots it was made in) keeps its item and search key: its tags
        // come from its path below its root and the loop data known of it, which are the same. Not one a kept index holds,
        // which another build made: the first walk of a run makes every item by this build's rules.
        std::map<juce::String, SoundFacts> read;
        std::vector<size_t> unread;
        std::vector<LibraryItem> items;
        std::vector<SearchKey> keys;
        std::vector<Found> indexed;
        items.reserve (files.size());
        keys.reserve (files.size());
        indexed.reserve (files.size());
        full = (int) files.size() >= maxIndexed;
        const auto sameRoots =
            held->rootsGiven == rootsGiven && held->walkedRoots.size() == roots.size()
            && std::all_of (roots.begin(), roots.end(), [&held] (const juce::File& root) { return held->walkedRoots.contains (root); });

        const auto itemsStarted = now();

        for (const auto& found : files)
        {
            if (shouldStop())
                return; // soon, as the library's going waits for it

            const auto path = found.file.getFullPathName();
            const auto before = held->byPath.find (path);
            const auto heldAt =
                before != held->byPath.end() && ! before->second.first ? std::optional<size_t> (before->second.second) : std::nullopt;
            const auto isHeld = ! held->kept && heldAt.has_value() && held->files[*heldAt].size == found.size
                                && held->files[*heldAt].modified == found.modified;

            if (isPresetFile (found.file))
            {
                auto preset = isHeld ? held->files[*heldAt].preset : std::nullopt;

                if (! preset.has_value())
                    preset = readPresetInfo (found.file);

                if (! preset.has_value())
                    continue;

                items.push_back (makePresetItem (found.file, std::move (*preset)));
                keys.push_back (makeSearchKey (items.back(), found.root));
            }
            else
            {
                const SoundFacts* fact = nullptr;
                auto factKnown = ! mayHaveLoopData (found.file);

                if (! factKnown)
                {
                    if (const auto k = known.find (path);
                        k != known.end() && k->second.size == found.size && k->second.modified == found.modified)
                    {
                        auto& kept = read[path];
                        kept = k->second;
                        fact = &kept;
                        factKnown = true;
                    }
                    else
                    {
                        unread.push_back (items.size());
                    }
                }

                if (isHeld && factKnown && sameRoots)
                {
                    items.push_back (held->files[*heldAt]);
                    keys.push_back (held->fileKeys[*heldAt]);
                }
                else
                {
                    items.push_back (makeItemOf (found.file, found.root, fact, true));
                    keys.push_back (makeSearchKey (items.back(), found.root));
                }
            }

            items.back().size = found.size;
            items.back().modified = found.modified;
            indexed.push_back (found);
        }

        files = std::move (indexed);

        // The folders, and the search keys of both, made here once rather than at each key typed (known bug 128).
        for (const auto& found : folders)
        {
            LibraryItem folder;
            folder.kind = LibraryItem::Kind::folder;
            folder.name = found.file.getFileName();
            folder.file = found.file;
            folderItems.push_back (std::move (folder));
            folderKeys.push_back (makeSearchKey (folderItems.back(), found.root));
        }

        addTimeSpent (Step::items, now() - itemsStarted);

        if (! publish (items, keys, read, unread.empty()))
            return;

        // The members of the sets that went since, looked for among the files found.
        findMovedMembers (files);

        // Then again with the loop data of the WAV and AIFF files not read before.
        if (! readHeaders (files, items, keys, read, unread))
            return;

        if (! unread.empty() && ! publish (items, keys, read, true))
            return;

        // Kept for the next start, when anything changed: by one walk at a time, and by none once its library has gone (whose
        // going waits for a write under way, so that none runs as the program ends).
        if (factsFile != juce::File() && (! unread.empty() || read.size() != known.size()))
        {
            const std::scoped_lock writing (walks->factsFileLock);

            if (! shouldStop())
                writeFactsFile (factsFile, read);
        }

        // And the index, unless a root was left out (one a walk left behind is stuck in): the next start's walk finds it.
        if (keptFile != juce::File() && skip.empty())
            keepIndex (*walks, keptFile, [this] { return shouldStop(); });
    }

    // The loop data of the WAV and AIFF files not read before (by their places among the files found), each one's item and
    // search key made again with them: first those in the folders listed for the browser (Listings::shown), the newest
    // first, looked at again between files, then the rest in the order the browser shows them. The facts read are handed to
    // the library, telling no one, once those folders' are in and now and then (handOverMilliseconds), and kept in the
    // facts file (keepFacts()): neither a walk after this one nor the next start reads them again. The index is published
    // between only once those folders' are in and their rows say something else: what the user looks at is made anew no
    // more often than that. False, once it is to stop.
    bool readHeaders (const std::vector<Found>& found, std::vector<LibraryItem>& items, std::vector<SearchKey>& keys,
                      std::map<juce::String, SoundFacts>& read, const std::vector<size_t>& unread)
    {
        if (unread.empty())
            return true;

        // Each file's place in the browser's order, by its folder.
        const auto order = inOrderShown (found, unread);
        std::unordered_map<juce::String, std::vector<size_t>, TextHash> byFolder;

        for (size_t place = 0; place < order.size(); ++place)
            byFolder[found[order[place]].file.getParentDirectory().getFullPathName()].push_back (place);

        std::vector<bool> done (order.size(), false);
        std::deque<size_t> first; // the places of the files in the folders listed for the browser, still to read
        auto shownSeen = -1;
        size_t next = 0;
        auto handedOverAt = devices::Clock::getMilliseconds();
        juce::int64 reading = 0;

        for (auto left = order.size(); left > 0; --left)
        {
            if (shouldStop())
                return false;

            if (const auto changes = listings->shownChanges.load(); changes != shownSeen)
            {
                std::vector<juce::String> shown;

                {
                    const std::scoped_lock held (listings->lock);
                    shown = listings->shown;
                }

                shownSeen = changes;
                first.clear();

                for (auto folder = shown.rbegin(); folder != shown.rend(); ++folder)
                    if (const auto inFolder = byFolder.find (*folder); inFolder != byFolder.end())
                        for (const auto place : inFolder->second)
                            if (! done[place])
                                first.push_back (place);
            }

            while (! first.empty() && done[first.front()])
                first.pop_front();

            const auto ofShown = ! first.empty();
            auto place = next;

            if (ofShown)
            {
                place = first.front();
                first.pop_front();
            }
            else
            {
                while (done[next])
                    ++next;

                place = next;
            }

            done[place] = true;
            const auto i = order[place];
            const auto& file = found[i];

            {
                std::function<void (const juce::File&)> before;

                {
                    const std::scoped_lock held (listings->lock);
                    before = listings->beforeHeader;
                }

                if (before != nullptr)
                    before (file.file);
            }

            const auto started = now();
            auto& fact = read[file.file.getFullPathName()];
            fact = readFacts (listings->formats, file.file, file.size, file.modified);
            auto made = makeItemOf (file.file, file.root, &fact, true);
            shownChanged = shownChanged || (ofShown && made.tags != items[i].tags);
            items[i] = std::move (made);
            items[i].size = file.size;
            items[i].modified = file.modified;
            keys[i] = makeSearchKey (items[i], file.root);
            reading += now() - started;

            // The facts handed over once the folders listed for the browser are read, and now and then; the index published
            // with them only where those folders' rows say something else now.
            const auto at = devices::Clock::getMilliseconds();
            const auto shownDone = ofShown && first.empty();

            if (left > 1 && (shownDone || at - handedOverAt >= handOverMilliseconds))
            {
                handedOverAt = at;

                if (shownDone && std::exchange (shownChanged, false) && ! publish (items, keys, read, false))
                    return false;

                if (! keepFacts (read))
                    return false;
            }
        }

        addTimeSpent (Step::headers, reading);
        return true;
    }

    static constexpr double handOverMilliseconds = 2000.0;
    bool shownChanged = false; // a row of the folders listed for the browser says something else since the last publish

    // The facts read so far handed to the library, telling no one (what a walk started again takes, and listings' rows), and
    // kept in the facts file, so that neither a walk after this one nor the next start reads them again.
    bool keepFacts (const std::map<juce::String, SoundFacts>& read)
    {
        {
            auto copied = std::make_shared<const Facts> (read); // made before the locks, which the message thread takes too
            const std::scoped_lock held (walks->lock);
            auto* owner = walks->library;

            if (owner == nullptr || shouldStop())
                return false;

            const juce::ScopedLock lock (owner->indexLock);
            owner->facts = std::move (copied);
        }

        if (factsFile != juce::File())
        {
            const std::scoped_lock writing (walks->factsFileLock);

            if (! shouldStop())
                writeFactsFile (factsFile, read);
        }

        return true;
    }

    // Files (by their places among those found) in the order the browser shows them: by root, as the walk has them, then as
    // a root's tree lists them, a folder's folders (each with what is in it) before its own files, each level by name as
    // people read it (isListedBefore()).
    std::vector<size_t> inOrderShown (const std::vector<Found>& found, const std::vector<size_t>& which) const
    {
        struct Placed
        {
            int root = 0;
            juce::StringArray names;
            size_t at = 0;
        };

        std::vector<Placed> placed;
        placed.reserve (which.size());

        for (const auto i : which)
            placed.push_back (
                { roots.indexOf (found[i].root),
                  juce::StringArray::fromTokens (found[i].file.getRelativePathFrom (found[i].root), juce::File::getSeparatorString(), ""),
                  i });

        std::stable_sort (
            placed.begin(), placed.end(),
            [] (const Placed& a, const Placed& b)
            {
                if (a.root != b.root)
                    return a.root < b.root;

                for (int level = 0; level < a.names.size() && level < b.names.size(); ++level)
                {
                    const auto aIsFile = level == a.names.size() - 1, bIsFile = level == b.names.size() - 1;

                    if (aIsFile != bIsFile)
                        return bIsFile; // a goes on into a folder, which shows before b's file

                    const auto& x = a.names.getReference (level);
                    const auto& y = b.names.getReference (level);
                    const auto byName =
                        aIsFile ? x.upToLastOccurrenceOf (".", false, false).compareNatural (y.upToLastOccurrenceOf (".", false, false))
                                : x.compareNatural (y);

                    if (byName != 0)
                        return byName < 0;

                    if (x != y)
                        return x < y;
                }

                return false;
            });

        std::vector<size_t> order;
        order.reserve (placed.size());

        for (const auto& each : placed)
            order.push_back (each.at);

        return order;
    }

    // The index kept from the last start, read on a thread of its own beside this walk, which doesn't wait for it, and taken
    // while no index is in yet (the walk hasn't published) and this walk is still the current one: for the roots the library
    // had as it started, or none. With the facts kept beside it, whose loop data its sounds' tags take, as the walk's will.
    // It touches only what doesn't change once the walk is made, and what the walks share under their locks. Each look at
    // whether it is replaced marks a step, on its own mark (lastStep, as a walk's shouldStop() marks the walk's).
    void takeKeptIndex (std::atomic<double>& lastStep) const
    {
        const auto isReplaced = [this, &lastStep]
        {
            lastStep = devices::Clock::getMilliseconds();
            return walks->current.load() != number;
        };

        if (keptFile == juce::File() || ! keptFile.existsAsFile() || keptFile.getSize() > maxKeptBytes)
            return;

        {
            const std::scoped_lock held (walks->lock);

            if (walks->library == nullptr || isReplaced() || walks->indexIn)
                return;
        }

        // The tests' hook, as before a walk's listing of a folder: here before the kept file's read.
        std::function<void (const juce::File&)> before;

        {
            const std::scoped_lock held (listings->lock);
            before = listings->beforeWalk;
        }

        if (before != nullptr)
            before (keptFile);

        juce::MemoryBlock bytes;
        std::map<juce::String, SoundFacts> known;
        std::shared_ptr<LibraryIndex> kept;

        {
            const TimedStep timed (Step::kept); // the facts file's read with it

            if (! keptFile.loadFileAsData (bytes) || isReplaced())
                return;

            if (factsFile.existsAsFile())
                known = readFactsFile (factsFile);

            if (isReplaced())
                return;

            kept = readKeptIndex (bytes.getData(), bytes.getSize(), rootsGiven, audioExtensions);
        }

        if (kept == nullptr || isReplaced())
            return; // written anew once the walk ends

        {
            // What the file holds, unless a preset put in since has written it again.
            const std::scoped_lock writing (walks->factsFileLock);

            if (walks->keptChecksum == 0)
                walks->keptChecksum = juce::ByteOrder::littleEndianInt64 (static_cast<const char*> (bytes.getData()) + bytes.getSize() - 8);
        }

        const std::scoped_lock held (walks->lock);
        auto* owner = walks->library;

        if (owner == nullptr || isReplaced() || walks->indexIn)
            return;

        walks->indexIn = true;
        const std::scoped_lock patching (owner->patchLock);
        auto built = owner->withFilePatches (owner->withPatches (std::move (kept)));

        {
            const juce::ScopedLock lock (owner->indexLock);
            owner->index = std::move (built);

            if (owner->facts->empty())
                owner->facts = std::make_shared<const Facts> (known);
        }

        owner->triggerAsyncUpdate();
    }

    // The index made of what the walk found takes the library's index's place; false, changing nothing, where the walk isn't
    // the current one any more or the library went.
    bool publish (const std::vector<LibraryItem>& items, const std::vector<SearchKey>& keys, const std::map<juce::String, SoundFacts>& read,
                  bool last)
    {
        if (shouldStop())
            return false;

        const TimedStep timed (Step::publishing);
        auto made = std::make_shared<LibraryIndex>();
        made->files = items;
        made->fileKeys = keys;

        for (const auto& item : items)
            made->countTags (item);

        made->folders = folderItems;
        made->folderKeys = folderKeys;
        made->full = full;

        // What each folder holds, for the browser to open it without the disk: every root's, while the walk went to its end.
        if (! full && (int) folders.size() < maxIndexed)
            made->wholeRoots = roots;

        made->walkedRoots = roots;
        made->rootsGiven = rootsGiven;
        made->loops = loops;
        made->listedAt = listedAt;
        made->makeChildren();

        // With each folder patched after this walk listed it (changed outside, read again since), and each file Phazite wrote
        // after it listed the file's folder, made again on it: one patch at a time, none between this and its taking the
        // index's place. Once the walk's last is in, the patches it took in (or listed after) are forgotten.
        const std::scoped_lock held (walks->lock);
        auto* owner = walks->library;

        if (owner == nullptr || shouldStop())
            return false;

        walks->indexIn = true;
        walks->leftOut = ! skip.empty();
        // Its sounds' loop data still to be read: said before the index is in, and no more only once its last is, so that one
        // who takes the index and then asks is never told it is done of an index before the last.
        if (! last)
            walks->readingHeaders = true;

        const std::scoped_lock patching (owner->patchLock);
        auto built = owner->withFilePatches (owner->withPatches (std::move (made)));

        if (last)
        {
            owner->patches.clear();
            owner->filePatches.clear();
        }

        {
            const juce::ScopedLock lock (owner->indexLock);
            owner->index = std::move (built);
            owner->facts = std::make_shared<const Facts> (read);
        }

        if (last)
            walks->readingHeaders = false;

        owner->triggerAsyncUpdate();
        return true;
    }

    std::set<juce::String> loops;                  // the folders the walk met inside themselves
    std::map<juce::String, std::int64_t> listedAt; // when it listed each folder, among the library's listings

    // Each member of the sets that isn't where it was found last, looked for where it moved: among the files of its size in
    // the folder it was in (renamed there), then among those of the index, anywhere in the library; the one that starts as
    // it does. Here, once for each index, rather than as the sets are listed on the message thread (known bug 114).
    void findMovedMembers (const std::vector<Found>& files)
    {
        std::multimap<juce::int64, juce::File> bySize;

        for (const auto& found : files)
            bySize.emplace (found.size, found.file);

        std::set<juce::String> looked;
        std::map<juce::String, juce::String> moved;

        for (const auto& member : members)
        {
            if (shouldStop())
                return;

            if (member.size < 0 || member.start.isEmpty() || isStillThere (member) || ! looked.insert (member.key).second)
                continue;

            std::vector<juce::File> candidates;

            for (const auto& entry :
                 juce::RangedDirectoryIterator (juce::File (member.key).getParentDirectory(), false, "*", juce::File::findFiles))
                if (entry.getFileSize() == member.size && (int) candidates.size() < mostCandidates)
                    candidates.push_back (entry.getFile());

            const auto [from, to] = bySize.equal_range (member.size);

            for (auto i = from; i != to && (int) candidates.size() < 2 * mostCandidates; ++i)
                candidates.push_back (i->second);

            for (const auto& file : candidates)
            {
                if (shouldStop())
                    return;

                if (file.getFullPathName() != member.key && file.existsAsFile() && readStart (file) == member.start)
                {
                    moved[member.key] = file.getFullPathName();
                    break;
                }
            }
        }

        const std::scoped_lock held (walks->lock);
        auto* owner = walks->library;

        if (owner == nullptr || shouldStop())
            return;

        {
            const juce::ScopedLock lock (owner->indexLock);
            owner->lookedFor = std::move (looked);
            owner->movedTo = std::move (moved);
        }

        owner->triggerAsyncUpdate();
    }

    // The walk ended: no longer under way. The walk the library wants next starts once the one it waited for (the live walk)
    // has ended; and one that ends after it was left behind, stuck in a root that the walks after it left out, wants a walk
    // again, which takes that root in now that it answers. The library hears it on the message thread (WalkStarter).
    void end()
    {
        const std::scoped_lock held (walks->lock);
        std::erase (walks->under, state);
        auto startNext = false;

        if (state->leftBehind)
        {
            if (walks->skipped)
            {
                walks->again = true; // as if the folders changed (reindex())
                walks->running = true;
                startNext = true;
            }
        }
        else if (walks->wanted)
        {
            startNext = true;
        }
        else
        {
            walks->running = false;
            walks->readingHeaders = false;
        }

        if (startNext && walks->library != nullptr)
            walks->library->walkStarter.triggerAsyncUpdate();
    }

    const std::shared_ptr<Walks> walks;
    const std::shared_ptr<Listings> listings;
    const std::shared_ptr<WalkState> state;
    const int number;                          // which walk this is (Walks::current)
    const juce::Array<juce::File> rootsGiven;  // the roots, as the library has them, there or not
    const juce::Array<juce::File> packFolders; // the sound packs', as the library has them
    const std::set<juce::File> skip;           // roots a walk left behind is stuck in, left out
    juce::Array<juce::File> roots;             // those walked
    const std::vector<Member> members;         // of the sets, as they were when the index started
    const juce::StringArray audioExtensions;   // of the formats the engine reads
    const juce::File factsFile, keptFile;
    std::vector<Found> folders; // as the walk found them
    std::vector<LibraryItem> folderItems;
    std::vector<SearchKey> folderKeys;
    bool full = false;
};

//==============================================================================
Library::Library (EngineContext& e, Settings& s, juce::File factory, juce::File presets, juce::File factoryPresets, juce::File factsToKeep,
                  std::function<void (const juce::File&)> beforeWalkListing, juce::Array<juce::File> packFolders)
    : engine (e),
      settings (s),
      factorySounds (std::move (factory)),
      presetsFolder (std::move (presets)),
      factoryPresetsFolder (std::move (factoryPresets)),
      factsFile (std::move (factsToKeep)),
      keptFile (factsFile != juce::File() ? factsFile.getSiblingFile ("Library index.bin") : juce::File()),
      packs (std::move (packFolders)),
      audioExtensions (engine.getAudioFileExtensions()), // which the index can check on its own thread
      index (std::make_shared<const LibraryIndex>())
{
    listingsShared->library = this;
    listingsShared->formats.registerBasicFormats(); // the listings' own: a read left behind needs nothing of the program's
    walks->library = this;
    readSets();

    listingsShared->beforeWalk = std::move (beforeWalkListing); // before the first walk can ask for it
    reindex();
}

Library::~Library()
{
    stuckCheck.stopTimer();
    fileNotes.removeAll (true); // a preset's header, read where it was just written

    // The walks under way (and the kept index's read): told to stop, nothing of the library's touched from now on, and each
    // waited for until it has let go of all it holds, which is soon, as it stops at its next step (between a folder's
    // entries, between files): none runs on as the program ends, when JUCE's objects that last as long as the program go,
    // which it reads with (a preset's names, pooled: JUCE's StringPool). One that is stuck (its last step stuckMilliseconds
    // past: inside the system's call on a drive that doesn't answer), or that becomes stuck while it is waited for, is left to
    // end by itself, never ended by force (known bug 284). And the facts file, if a walk left behind is writing it, written
    // to the end (a small file beside the settings), so that no write runs on as the program ends.
    {
        std::unique_lock held (walks->lock);
        walks->library = nullptr;
        ++walks->current;
        walks->running = false;
        walks->wanted = false;

        for (;;)
        {
            const auto now = devices::Clock::getMilliseconds();
            auto waitingFor = 0;
            auto firstStuck = now + stuckMilliseconds; // when the first waited for would be stuck, without a step more

            for (const auto& thread : walks->threads)
            {
                if (const auto last = thread->load(); now - last <= stuckMilliseconds)
                {
                    ++waitingFor;
                    firstStuck = std::min (firstStuck, last + stuckMilliseconds);
                }
            }

            walksWaitedFor = waitingFor;

            if (waitingFor == 0)
                break;

            walks->threadGone.wait_for (held, std::chrono::milliseconds (1 + (juce::int64) std::ceil (firstStuck - now)));
        }
    }

    {
        const std::scoped_lock written (walks->factsFileLock);
    }

    walkCheck.stopTimer();
    walkStarter.cancelPendingUpdate();

    // The folders' listings: nothing more of the library's from now on. What waits is dropped; each read taken by a thread
    // is waited for until it has let go of it, which is soon, as it stops at its next step (after its folder's listing, after
    // its pack's record, after a header: a preset's parse among them, with JUCE's StringPool again), as a walk is; but not
    // one stuck inside the system's call (stuckMilliseconds past), or that becomes stuck while it is waited for, which is
    // left behind (known bug 284).
    {
        const std::scoped_lock held (listingsShared->lock);
        listingsShared->library = nullptr;
    }

    listings->dropWaiting();
    spareListings->dropWaiting();
    auto noneStuck = false;

    {
        std::unique_lock held (listingsShared->lock);

        for (;;)
        {
            const auto now = devices::Clock::getMilliseconds();
            auto waitingFor = 0;
            auto firstStuck = now + stuckMilliseconds; // when the first waited for would be stuck, without a step more

            for (const auto& read : listingsShared->running)
            {
                if (! read->inCallSince.has_value())
                    ++waitingFor; // between its system's calls: memory work
                else if (now - *read->inCallSince <= stuckMilliseconds)
                {
                    ++waitingFor;
                    firstStuck = std::min (firstStuck, *read->inCallSince + stuckMilliseconds);
                }
            }

            listingReadsWaitedFor = waitingFor;

            if (waitingFor == 0 && listingsShared->working == 0)
                break;

            listingsShared->idle.wait_for (held, std::chrono::milliseconds (1 + (juce::int64) std::ceil (firstStuck - now)));
        }

        noneStuck = listingsShared->running.empty();
    }

    // None stuck: the listing threads' jobs waited for to their ends too, past the read each lets go of, to where it has let
    // go of the listings' state (BackgroundJobs: what a job holds goes before it counts as ended), so that the state goes
    // on the message thread, and no job is left behind (leaveBehind()). Soon: what is left of a job is memory work,
    // and none can be added, as a read is started only while the library is there and the stuck check has stopped. With one
    // stuck, the jobs are left behind with it, and the state with them (known bug 284).
    if (noneStuck)
    {
        listings->waitForAll();
        spareListings->waitForAll();
    }

    cancelSearch();
    searches.removeAll (true); // a search looks at whether it should stop between thousands of items
    searchDelivery.cancelPendingUpdate();

    leaveBehind (std::move (listings));
    leaveBehind (std::move (spareListings));
    cancelPendingUpdate();
}

namespace
{
    // What a pack's record says of it, as it was when read: its size and time, and the contents read.
    struct PackRecordRead
    {
        juce::int64 size = 0;
        juce::Time modified {};
        std::optional<Library::PackContents> contents {};
    };

    // The records of the packs asked about, read once each, and again only once the record's size or time changed (a walk
    // asks once for each pack's folder it lists, a listing once for its folder). Any thread.
    struct PackRecordsRead
    {
        std::mutex lock;
        std::map<juce::String, PackRecordRead> byFolder;
    };

    // Never destroyed, as a pack record's read (a walk's or a listing's) that hung as Phazite quits may end after the static
    // objects have gone.
    PackRecordsRead& getPackRecordsRead()
    {
        static auto& read = *new PackRecordsRead();
        return read;
    }

    juce::Array<juce::File> filesIn (const juce::File& folder, const juce::StringArray& paths)
    {
        juce::Array<juce::File> files;

        for (const auto& path : paths)
            if (const auto file = folder.getChildFile (path); file.isAChildOf (folder))
                files.addIfNotAlreadyThere (file);

        return files;
    }

    // The folder of the pack that holds the file or folder, or is it: one of these packs, or another folder beside them in
    // the packs' folder (a pack installed while the catalogue's list named it, which it no longer does), which is a pack
    // where Phazite's record of it is there. None where the file is in neither.
    juce::File findPackFolder (const juce::File& file, const juce::Array<juce::File>& packFolders)
    {
        for (const auto& pack : packFolders)
            if (pack != juce::File() && (file == pack || file.isAChildOf (pack)))
                return pack;

        for (const auto& pack : packFolders)
        {
            if (const auto packs = pack.getParentDirectory(); pack != juce::File() && file.isAChildOf (packs))
            {
                auto top = file;

                while (top.getParentDirectory() != packs)
                    top = top.getParentDirectory();

                return top;
            }
        }

        return {};
    }
} // namespace

bool Library::isPackFolder (const juce::File& folder, const juce::Array<juce::File>& packFolders)
{
    return folder != juce::File() && findPackFolder (folder, packFolders) == folder;
}

bool Library::isPacksWork (const juce::File& file, const juce::Array<juce::File>& packFolders)
{
    return std::any_of (packFolders.begin(), packFolders.end(),
                        [&file] (const juce::File& pack)
                        {
                            if (pack == juce::File())
                                return false;

                            const auto work = SoundPack::getWorkFolderOf (pack.getParentDirectory());
                            return file == work || file.isAChildOf (work);
                        });
}

bool Library::PackContents::hidesFolder (const juce::File& file) const
{
    return std::any_of (instrumentFolders.begin(), instrumentFolders.end(),
                        [&file] (const juce::File& each) { return file == each || file.isAChildOf (each); });
}

bool Library::PackContents::hidesInstrument (const juce::File& file) const
{
    // A record that names no program (Phazite Sounds') is of a folder of sounds, which hides none of its files.
    return ! programs.isEmpty() && isInstrumentFile (file) && file.isAChildOf (folder) && ! programs.contains (file);
}

std::optional<Library::PackContents> Library::readPackContents (const juce::File& packFolder)
{
    const auto recordFile = packFolder.getChildFile (SoundPack::recordFileName);

    if (! recordFile.existsAsFile())
        return std::nullopt;

    PackRecordRead read { .size = recordFile.getSize(), .modified = recordFile.getLastModificationTime(), .contents = {} };
    auto& all = getPackRecordsRead();

    {
        const std::scoped_lock held (all.lock);

        if (const auto found = all.byFolder.find (packFolder.getFullPathName());
            found != all.byFolder.end() && found->second.size == read.size && found->second.modified == read.modified)
            return found->second.contents;
    }

    if (const auto record = SoundPack::readRecord (packFolder))
        read.contents = PackContents { .folder = packFolder,
                                       .instrumentFolders = filesIn (packFolder, record->instrumentFolders),
                                       .programs = filesIn (packFolder, record->programs) };

    const std::scoped_lock held (all.lock);
    all.byFolder[packFolder.getFullPathName()] = read;
    return read.contents;
}

std::optional<Library::PackContents> Library::findPackHolding (const juce::File& file, const juce::Array<juce::File>& packFolders)
{
    if (const auto pack = findPackFolder (file, packFolders); pack != juce::File())
        return readPackContents (pack);

    return std::nullopt;
}

juce::Array<juce::File> Library::getPacks() const
{
    const std::scoped_lock held (packsLock);
    return packs;
}

void Library::setPacks (juce::Array<juce::File> folders)
{
    {
        const std::scoped_lock held (packsLock);

        if (folders == packs)
            return;

        packs = std::move (folders);
    }

    reindex();
}

void Library::leaveOutPacksOwn (std::vector<Entry>& entries, const juce::File& folder, const juce::Array<juce::File>& packFolders,
                                const std::optional<PackContents>& pack)
{
    if (isPacksWork (folder, packFolders))
    {
        entries.clear(); // the work folder asked for (a root of a user's inside it), or a folder in it: nothing shows
        return;
    }

    std::erase_if (entries, [&packFolders] (const Entry& entry) { return entry.isFolder && isPacksWork (entry.file, packFolders); });

    if (pack.has_value())
        std::erase_if (entries, [&pack] (const Entry& entry) { return entry.isFolder && pack->hidesFolder (entry.file); });
}

bool Library::isSoundFile (const juce::File& file) const
{
    return audioExtensions.contains (file.getFileExtension().toLowerCase());
}

bool Library::isMidiFile (const juce::File& file)
{
    return file.hasFileExtension (".mid;.midi");
}

bool Library::isPreset (const juce::File& file)
{
    if (! isPresetFile (file))
        return false;

    noteFileQuery();
    return readPresetInfo (file).has_value();
}

juce::File Library::getDefaultPresetsFolder()
{
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (appName).getChildFile ("Presets");
}

juce::File Library::getDefaultFactoryPresetsFolder()
{
    return juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile ("presets");
}

juce::Array<juce::File> Library::getUserFolders() const
{
    juce::Array<juce::File> folders;

    for (const auto& path : settings.get (Settings::browserFolders))
        if (juce::File::isAbsolutePath (path))
            folders.add (juce::File (path));

    return folders;
}

void Library::addUserFolder (const juce::File& folder)
{
    auto list = settings.get (Settings::browserFolders);

    if (list.contains (folder.getFullPathName()))
        return;

    list.add (folder.getFullPathName());
    settings.set (Settings::browserFolders, list);
    reindex();
}

void Library::removeUserFolder (const juce::File& folder)
{
    auto list = settings.get (Settings::browserFolders);
    list.removeString (folder.getFullPathName());
    settings.set (Settings::browserFolders, list);
    reindex();
}

juce::Array<juce::File> Library::getRoots() const
{
    juce::Array<juce::File> roots { factorySounds };
    roots.addArray (getPacks());
    roots.addArray (getUserFolders());
    roots.add (presetsFolder);
    roots.add (factoryPresetsFolder);
    return roots;
}

juce::File Library::findRoot (const juce::File& file) const
{
    return findRootByPath (file); // by paths alone: asking the disk whether each root is there, for each item, adds nothing
}

juce::File Library::findRootByPath (const juce::File& file) const
{
    juce::Array<juce::File> candidates { factorySounds };
    candidates.addArray (getPacks());
    candidates.addArray (getUserFolders());
    candidates.add (presetsFolder);
    candidates.add (factoryPresetsFolder);

    // The outermost root that holds the file, as reindex() keeps it: a root inside another is
    // walked as part of the outer one, so its sounds are the outer root's.
    juce::File found;

    for (const auto& root : candidates)
        if (root != juce::File() && (file == root || file.isAChildOf (root)))
            if (found == juce::File() || found.isAChildOf (root))
                found = root;

    return found != juce::File() ? found : file.getParentDirectory();
}

std::shared_ptr<const Library::Facts> Library::getFacts() const
{
    const juce::ScopedLock lock (indexLock);
    return facts;
}

LibraryItem Library::makeFileItem (const juce::File& file, const juce::File& root) const
{
    const SoundFacts* known = nullptr;
    const auto held = getFacts(); // shared, never changed

    if (mayHaveLoopData (file))
        if (const auto found = held->find (file.getFullPathName()); found != held->end())
            known = &found->second;

    return makeItemOf (file, root, known, false);
}

LibraryItem Library::makeFileItem (const juce::File& file, const juce::File& root, const SoundFacts* known, bool knownFile) const
{
    return makeItemOf (file, root, known, knownFile);
}

LibraryItem Library::makeItemOf (const juce::File& file, const juce::File& root, const SoundFacts* known, bool knownFile)
{
    LibraryItem item;
    item.file = file;

    if (! knownFile && (noteFileQuery(), file.isDirectory()))
    {
        item.kind = LibraryItem::Kind::folder;
        item.name = file.getFileName();
        return item;
    }

    // A preset, tagged with what it holds: "Track", "Container", or its device's name.
    if (isPresetFile (file))
    {
        item.kind = LibraryItem::Kind::preset;
        item.name = file.getFileNameWithoutExtension();
        noteFileQuery();
        item.preset = readPresetInfo (file);
        item.tags.add (presetTag);

        if (item.preset.has_value())
            item.tags.add (getPresetTag (*item.preset));

        return item;
    }

    // An SFZ instrument, which a Sampler plays: tagged as one, nothing read of it here.
    if (isInstrumentFile (file))
    {
        item.kind = LibraryItem::Kind::instrumentFile;
        item.name = file.getFileNameWithoutExtension();
        item.tags.add (instrumentTag);
        return item;
    }

    item.kind = file.hasFileExtension (".mid;.midi") ? LibraryItem::Kind::midi : LibraryItem::Kind::sound;
    item.name = file.getFileNameWithoutExtension();
    auto description = describeSound (file, root, known);
    item.tags = std::move (description.tags);
    item.key = description.key;
    return item;
}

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
        const auto isInstrument = extension == ".sfz";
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

void Library::noteFileQuery() noexcept
{
    if (juce::MessageManager::existsAndIsCurrentThread())
        ++fileQueriesOnMessageThread;
}

std::vector<LibraryItem> Library::listFolder (const juce::File& folder) const
{
    return readFolder (folder, findRootByPath (folder), audioExtensions, *getFacts(), getPacks()).value_or (std::vector<LibraryItem>());
}

std::optional<std::vector<Library::Entry>> Library::readEntries (const juce::File& folder)
{
    noteFileQuery();

    if (! folder.isDirectory())
        return std::nullopt;

    std::vector<Entry> entries;

    for (const auto& entry :
         juce::RangedDirectoryIterator (folder, false, "*", juce::File::findFilesAndDirectories | juce::File::ignoreHiddenFiles))
        entries.push_back ({ entry.getFile(), entry.isDirectory(), entry.getFileSize(), entry.getModificationTime().toMilliseconds() });

    return entries;
}

std::vector<LibraryItem> Library::makeItems (const std::vector<Entry>& entries, const juce::File& root,
                                             const juce::StringArray& audioExtensions, const Facts& facts)
{
    std::vector<LibraryItem> folders, files;

    for (const auto& entry : entries)
    {
        const auto& file = entry.file;

        if (entry.isFolder)
        {
            LibraryItem item;
            item.kind = LibraryItem::Kind::folder;
            item.name = file.getFileName();
            item.file = file;
            folders.push_back (std::move (item));
        }
        else if (audioExtensions.contains (file.getFileExtension().toLowerCase()) || file.hasFileExtension (".mid;.midi")
                 || isInstrumentFile (file) || isPreset (file))
        {
            // What was read of its loop data, while the file is as it was then.
            const SoundFacts* known = nullptr;

            if (mayHaveLoopData (file))
                if (const auto found = facts.find (file.getFullPathName());
                    found != facts.end() && found->second.size == entry.size && found->second.modified == entry.modified)
                    known = &found->second;

            auto item = makeItemOf (file, root, known, true);
            item.size = entry.size;
            item.modified = entry.modified;
            files.push_back (std::move (item));
        }
    }

    std::sort (folders.begin(), folders.end(), isListedBefore);
    std::sort (files.begin(), files.end(), isListedBefore);
    folders.insert (folders.end(), files.begin(), files.end());
    return folders;
}

std::optional<std::vector<LibraryItem>> Library::readFolder (const juce::File& folder, const juce::File& root,
                                                             const juce::StringArray& audioExtensions, const Facts& facts,
                                                             const juce::Array<juce::File>& packFolders)
{
    if (auto entries = readEntries (folder))
    {
        // Not what the record of the pack the folder is in leaves out, which the walk leaves out too, whichever root the
        // folder is listed under.
        leaveOutPacksOwn (*entries, folder, packFolders, findPackHolding (folder, packFolders));
        return makeItems (*entries, root, audioExtensions, facts);
    }

    return std::nullopt;
}

// A listing's: whether it was cancelled (any thread), and what it calls once read (message thread).
struct Library::FolderListing::State
{
    std::atomic<bool> cancelled { false };
    std::atomic<bool> late { false };    // its read inside the system, or waiting to start, for a few seconds (markLate())
    std::atomic<bool> partial { false }; // several folders': what it gave last lacks a late one's rows (listFoldersOf())
    Listed listed;
    std::function<void()> whenLate; // a folder's of several, opened: posted as it becomes late (message thread alone)
};

void Library::FolderListing::cancel()
{
    state->cancelled = true;
    state->listed = nullptr;

    for (auto& part : parts)
        part->cancel();
}

bool Library::FolderListing::isLate() const
{
    return state->late.load()
           || std::any_of (parts.begin(), parts.end(), [] (const std::unique_ptr<FolderListing>& part) { return part->isLate(); });
}

bool Library::FolderListing::isPartial() const
{
    return state->partial.load();
}

namespace
{
    // Whether two listings of a folder hold the same files and folders: the same paths, and each file of the same size and
    // time of change (one changed in place is read again).
    bool isSameListing (const std::vector<LibraryItem>& a, const std::vector<LibraryItem>& b)
    {
        if (a.size() != b.size())
            return false;

        std::map<juce::String, std::pair<juce::int64, juce::int64>> files;

        for (const auto& item : a)
            files[item.file.getFullPathName()] = { item.size, item.modified };

        return std::all_of (b.begin(), b.end(),
                            [&files] (const LibraryItem& item)
                            {
                                const auto found = files.find (item.file.getFullPathName());
                                return found != files.end() && found->second == std::pair { item.size, item.modified };
                            });
    }
} // namespace

std::unique_ptr<Library::FolderListing> Library::startListing (const juce::File& folder, Listed listed) const
{
    JUCE_ASSERT_MESSAGE_THREAD

    // What the index holds whole, at once: no disk.
    auto fromIndexAllowed = true;

    {
        const std::scoped_lock held (listingsShared->lock);
        fromIndexAllowed = listingsShared->fromIndex;
    }

    auto fromIndex = fromIndexAllowed ? getWholeIndex()->listChildren (folder) : std::nullopt;

    if (fromIndex.has_value())
        listed (*fromIndex);

    // And from the disk, on a listing thread, all the same, in case it changed: compared with what was given.
    return listFolderOf (folder, std::move (listed), std::move (fromIndex), false);
}

std::unique_ptr<Library::FolderListing> Library::checkListing (const juce::File& folder, Listed listed) const
{
    // Compared with the index as it is when it is read, not with anything an opening gave.
    JUCE_ASSERT_MESSAGE_THREAD
    return listFolderOf (folder, std::move (listed), std::nullopt, true);
}

std::unique_ptr<Library::FolderListing> Library::startListing (const juce::Array<juce::File>& folders, Listed listed,
                                                               Together together) const
{
    return listFoldersOf (folders, std::move (listed), false, together);
}

std::unique_ptr<Library::FolderListing> Library::checkListing (const juce::Array<juce::File>& folders, Listed listed,
                                                               Together together) const
{
    return listFoldersOf (folders, std::move (listed), true, together);
}

std::unique_ptr<Library::FolderListing> Library::listFoldersOf (const juce::Array<juce::File>& folders, Listed listed, bool check,
                                                                Together together) const
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (folders.size() == 1)
        return check ? checkListing (folders.getFirst(), std::move (listed)) : startListing (folders.getFirst(), std::move (listed));

    // Each folder's rows as its own listing gives them, the outer optional whether it has: what the index knows at once,
    // the disk's once read. Looked at again, a folder the index knows is as the index has it until its read differs (its
    // listing tells nothing else).
    using Rows = std::optional<std::vector<LibraryItem>>;

    struct Parts
    {
        std::vector<std::optional<Rows>> given; // each folder's
        std::vector<bool> late;                 // each folder's read late, its rows not in (message thread)
    };

    const auto parts = std::make_shared<Parts>();
    parts->given.resize ((size_t) folders.size());
    parts->late.resize ((size_t) folders.size(), false);
    const auto indexed = getWholeIndex();

    for (int i = 0; i < folders.size(); ++i)
        if (auto known = knowFromIndex (*indexed, folders[i]))
            parts->given[(size_t) i] = std::move (*known);

    auto state = std::make_shared<FolderListing::State>();
    state->listed = std::move (listed);
    auto whole = std::make_unique<FolderListing> (state);
    const std::weak_ptr<FolderListing::State> weakState = state;

    // What they hold together, given once every folder's rows are in; and opened, while one not in is late, what came (a
    // drive that doesn't answer hides nothing the others hold), then again with each folder's rows that come. Told of a
    // folder that became late, given only what it hadn't given.
    const auto give = [parts, weakState, together] (bool becameLate)
    {
        const auto held = weakState.lock();

        if (held == nullptr || held->cancelled.load())
            return;

        auto missing = (size_t) 0;
        auto waitsForLate = false;

        for (size_t i = 0; i < parts->given.size(); ++i)
        {
            if (! parts->given[i].has_value())
            {
                ++missing;
                waitsForLate = waitsForLate || parts->late[i];
            }
        }

        if (missing == parts->given.size() || (missing > 0 && ! waitsForLate) || (missing == 0 && becameLate))
            return;

        std::vector<Rows> all;

        for (const auto& each : parts->given)
            if (each.has_value())
                all.push_back (*each);

        held->partial = missing > 0;

        // A copy: what it calls may cancel the listing, which lets go of its own.
        if (auto then = held->listed)
            then (mergeListings (all, together));
    };

    for (int i = 0; i < folders.size(); ++i)
    {
        auto part = [parts, give, at = (size_t) i] (Rows rows)
        {
            auto& had = parts->given[at];

            // None and an empty list the same: a presets' folder that isn't there tells nothing new of one the index has empty.
            const auto same =
                had.has_value() && isSameListing (had->value_or (std::vector<LibraryItem>()), rows.value_or (std::vector<LibraryItem>()));
            had = std::move (rows);

            if (! same)
                give (false);
        };

        auto each = check ? checkListing (folders[i], std::move (part)) : startListing (folders[i], std::move (part));

        if (! check)
            each->state->whenLate = [parts, give, at = (size_t) i]
            {
                parts->late[at] = true;
                give (true);
            };

        whole->parts.push_back (std::move (each));
    }

    // What the index knows of every one, at once; or none to list: none there.
    if (folders.isEmpty())
    {
        if (auto then = state->listed)
            then (std::nullopt);
    }
    else if (! check)
    {
        give (false);
    }

    return whole;
}

std::optional<std::optional<std::vector<LibraryItem>>> Library::knowFromIndex (const LibraryIndex& indexed, const juce::File& folder) const
{
    if (isListedFromIndex (indexed, folder))
        return indexed.listChildren (folder);

    {
        const std::scoped_lock held (listingsShared->lock);

        if (! listingsShared->fromIndex)
            return std::nullopt;
    }

    // In a presets' folder that wasn't there as the index walked (none on a fresh install): not there, until a read finds it.
    const auto isIn = [&folder] (const juce::File& root) { return root != juce::File() && (folder == root || folder.isAChildOf (root)); };

    if ((isIn (presetsFolder) || isIn (factoryPresetsFolder)) && ! indexed.walkedRoots.isEmpty()
        && std::none_of (indexed.walkedRoots.begin(), indexed.walkedRoots.end(), isIn))
        return std::optional<std::vector<LibraryItem>>();

    return std::nullopt;
}

bool Library::isListedFromIndex (const LibraryIndex& indexed, const juce::File& folder) const
{
    {
        const std::scoped_lock held (listingsShared->lock);

        if (! listingsShared->fromIndex)
            return false;
    }

    return indexed.holdsWhole (folder);
}

std::optional<std::vector<LibraryItem>> Library::mergeListings (const std::vector<std::optional<std::vector<LibraryItem>>>& parts,
                                                                Together together)
{
    std::vector<LibraryItem> folders, files;
    auto any = false;

    for (const auto& part : parts)
    {
        if (! part.has_value())
            continue;

        any = true;

        for (const auto& item : *part)
        {
            if (item.kind != LibraryItem::Kind::folder)
                files.push_back (item);
            else if (together == Together::joined
                     || std::none_of (folders.begin(), folders.end(),
                                      [&item] (const LibraryItem& other) { return other.name.equalsIgnoreCase (item.name); }))
                folders.push_back (item);
        }
    }

    if (! any)
        return std::nullopt;

    // By name alone, so that those of one name keep the folders' order (each folder's are by name, then by path).
    const auto byName = [] (const LibraryItem& a, const LibraryItem& b) { return a.name.compareNatural (b.name) < 0; };
    std::stable_sort (folders.begin(), folders.end(), byName);
    std::stable_sort (files.begin(), files.end(), byName);
    folders.insert (folders.end(), std::make_move_iterator (files.begin()), std::make_move_iterator (files.end()));
    return folders;
}

std::optional<std::vector<LibraryItem>> Library::listFolders (const juce::Array<juce::File>& folders, Together together) const
{
    std::vector<std::optional<std::vector<LibraryItem>>> parts;

    for (const auto& folder : folders)
        parts.push_back (readFolder (folder, findRootByPath (folder), audioExtensions, *getFacts(), getPacks()));

    return mergeListings (parts, together);
}

std::optional<std::optional<std::vector<LibraryItem>>> Library::knowFolders (const juce::Array<juce::File>& folders,
                                                                             Together together) const
{
    const auto indexed = getWholeIndex(); // held while it is gone through: the index thread may replace it meanwhile
    std::vector<std::optional<std::vector<LibraryItem>>> parts;

    for (const auto& folder : folders)
    {
        if (! isListedFromIndex (*indexed, folder))
            return std::nullopt;

        parts.push_back (indexed->listChildren (folder));
    }

    return std::optional<std::optional<std::vector<LibraryItem>>> (std::in_place, mergeListings (parts, together));
}

juce::Array<juce::File> Library::getPresetFolders (const juce::String& folderName) const
{
    juce::Array<juce::File> folders;

    if (folderName.trim().isEmpty())
        return folders; // not the presets' folders themselves: a device without a name has none

    const auto indexed = getWholeIndex(); // held while it is gone through: the index thread may replace it meanwhile

    for (const auto& root : { presetsFolder, factoryPresetsFolder })
        if (root != juce::File())
            folders.add (findPresetFolder (*indexed, root, folderName));

    return folders;
}

juce::File Library::findPresetFolder (const LibraryIndex& indexed, const juce::File& root, const juce::String& path)
{
    // Each folder of the path as the index has it: the one of that name, else one whose name matches without regard to case.
    auto folder = root;

    for (const auto& name : juce::StringArray::fromTokens (path, "/\\", ""))
    {
        if (name.isEmpty())
            continue;

        auto next = folder.getChildFile (name);

        if (const auto found = indexed.children.find (folder.getFullPathName()); found != indexed.children.end())
        {
            const auto& within = found->second.folders;
            const auto named = [&indexed, &name, &within] (bool exactly)
            {
                return std::find_if (within.begin(), within.end(),
                                     [&indexed, &name, exactly] (size_t i)
                                     {
                                         const auto each = indexed.folders[i].file.getFileName();
                                         return exactly ? each == name : each.equalsIgnoreCase (name);
                                     });
            };

            if (const auto exact = named (true); exact != within.end())
                next = indexed.folders[*exact].file;
            else if (const auto alike = named (false); alike != within.end())
                next = indexed.folders[*alike].file;
        }

        folder = next;
    }

    return folder;
}

juce::Array<juce::File> Library::getPresetFoldersWith (const juce::File& folder) const
{
    // Within either presets' folder by its path, whatever root the index has it in (a user's folder that holds the presets'
    // folder is walked as one root with it).
    for (const auto& root : { presetsFolder, factoryPresetsFolder })
        if (root != juce::File() && folder.isAChildOf (root))
            return getPresetFolders (folder.getRelativePathFrom (root));

    return { folder };
}

std::unique_ptr<Library::FolderListing> Library::listFolderOf (const juce::File& folder, Listed listed,
                                                               std::optional<std::vector<LibraryItem>> shown, bool againstIndex) const
{
    auto state = std::make_shared<FolderListing::State>();
    state->listed = std::move (listed);

    const std::scoped_lock held (listingsShared->lock);
    joinRead (folder, { state, std::move (shown), againstIndex });
    return std::make_unique<FolderListing> (std::move (state));
}

void Library::joinRead (const juce::File& folder, Waiter waiter) const
{
    auto& read = listingsShared->reads[folder.getFullPathName()];

    // A read of it in flight or waiting: this joins it (those that left it let go of first, so that a read stuck in the
    // system gathers no more than the rows of those still waiting). Else one more, which waits while its root has one in
    // flight that answers.
    if (read == nullptr)
    {
        read = std::make_shared<Read>();
        read->folder = folder;
        read->root = findRootByPath (folder);
        read->createdAt = devices::Clock::getMilliseconds();
        queueRead (read);
    }

    std::erase_if (read->waiters,
                   [] (const Waiter& each)
                   {
                       const auto other = each.listing.lock();
                       return other == nullptr || other->cancelled.load();
                   });

    read->waiters.push_back (std::move (waiter));

    // A folder the browser shows: the walk reads its sounds' loop data first.
    auto& listedForBrowser = listingsShared->shown;
    std::erase (listedForBrowser, folder.getFullPathName());
    listedForBrowser.push_back (folder.getFullPathName());

    if (listedForBrowser.size() > Listings::mostShown)
        listedForBrowser.erase (listedForBrowser.begin());

    ++listingsShared->shownChanges;

    // A root whose read is stuck lets this one go on, as may a spare thread; while any read is out, looked at each second.
    moveOnFromStuck();
    offerSpare();

    if (! stuckCheck.isTimerRunning())
        stuckCheck.startTimer (1000);
}

void Library::StuckCheck::timerCallback()
{
    auto& all = *library.listingsShared;
    const std::scoped_lock held (all.lock);

    if (all.library != nullptr)
    {
        library.moveOnFromStuck();
        library.offerSpare();
        library.markLate();
    }

    if (all.library == nullptr || all.reads.empty())
        stopTimer();
}

void Library::queueRead (const std::shared_ptr<Read>& read) const
{
    auto& all = *listingsShared;
    const auto root = read->root.getFullPathName();

    if (all.turns.count (root))
    {
        all.waiting[root].push_back (read);
        return;
    }

    all.turns[root] = read;
    startRead (read);
}

void Library::startRead (const std::shared_ptr<Read>& read) const
{
    // Into the queue the listing threads take reads from: the next of the four free takes it, or, while every thread busy
    // is stuck in the system, a spare one (offerSpare()), whichever comes first. The thread is chosen as it takes the read,
    // not as the read is added: four dead drives opened at once don't keep a fifth root's read in the four's queue.
    auto& all = *listingsShared;
    all.inFlight.insert (read);
    all.ready.push_back (read);
    listings->add ([shared = listingsShared] (const BackgroundJobs::ShouldStop&) { takeRead (shared, false); });
    offerSpare();
}

void Library::offerSpare() const
{
    // While the reads taken are all inside a system call that hasn't answered for a while (four at least: the listing threads
    // all held), each read ready gets a spare thread: no more spare ones than the roots of the reads out, and one.
    auto& all = *listingsShared;
    const auto now = devices::Clock::getMilliseconds();
    std::set<juce::String> roots;
    auto stuck = 0;

    for (const auto& each : all.inFlight)
    {
        roots.insert (each->root.getFullPathName());

        if (each->inCallSince.has_value() && now - *each->inCallSince > stuckMilliseconds)
            ++stuck;
    }

    const auto taken = (int) all.inFlight.size() - (int) all.ready.size();

    while ((int) all.ready.size() > all.spareOffered && stuck >= 4 && stuck >= taken
           && all.spareRunning + all.spareOffered < (int) roots.size() + 1)
    {
        ++all.spareOffered;
        spareListings->add ([shared = listingsShared] (const BackgroundJobs::ShouldStop&) { takeRead (shared, true); });
    }
}

void Library::markLate() const
{
    // A read inside the system's call, or not yet taken, for a few seconds: its listings say the drive isn't answering.
    auto& all = *listingsShared;
    const auto now = devices::Clock::getMilliseconds();

    for (const auto& [path, read] : all.reads)
    {
        const auto late = read->inCallSince.has_value() ? now - *read->inCallSince > stuckMilliseconds
                                                        : ! read->started && now - read->createdAt > stuckMilliseconds;

        for (const auto& waiter : read->waiters)
        {
            const auto state = waiter.listing.lock();

            if (state == nullptr)
                continue;

            // A folder's of several, as it becomes late: later, outside this lock, what the others gave is given.
            if (const auto was = state->late.exchange (late); late && ! was && state->whenLate != nullptr && ! state->cancelled.load())
                juce::MessageManager::callAsync (state->whenLate);
        }
    }
}

void Library::takeRead (const std::shared_ptr<Listings>& shared, bool spare)
{
    // The next read ready, if another thread hasn't taken it (each read is offered to a listing thread, and maybe a spare one).
    std::shared_ptr<Read> read;

    {
        const std::scoped_lock held (shared->lock);

        if (spare)
            --shared->spareOffered;

        if (shared->ready.empty() || shared->library == nullptr)
            return;

        read = shared->ready.front();
        shared->ready.pop_front();
        shared->running.push_back (read); // until it has let go of it, which the library's going waits for

        if (spare)
            ++shared->spareRunning;
    }

    runRead (shared, read);

    const std::scoped_lock held (shared->lock);

    if (spare)
        --shared->spareRunning;

    if (const auto found = std::find (shared->running.begin(), shared->running.end(), read); found != shared->running.end())
        shared->running.erase (found);

    read = nullptr;
    shared->idle.notify_all();
}

void Library::moveOnFromStuck() const
{
    // A root whose read has been inside the system's call for a while (a link within it to a drive asleep): its turn goes to
    // the next read waiting for it; the stuck one keeps its read, which a later listing of that folder still joins.
    auto& all = *listingsShared;
    const auto now = devices::Clock::getMilliseconds();

    for (auto& [root, read] : all.turns)
    {
        if (! read->inCallSince.has_value() || now - *read->inCallSince <= stuckMilliseconds)
            continue;

        auto& queued = all.waiting[root];

        if (queued.empty())
            continue;

        read = queued.front();
        queued.pop_front();
        startRead (read);
    }
}

void Library::endRead (Listings& shared, const std::shared_ptr<Read>& read)
{
    // Its root's next read, if this one held the root's turn (one stuck may have given it on).
    shared.inFlight.erase (read);
    shared.reads.erase (read->folder.getFullPathName());

    const auto root = read->root.getFullPathName();
    const auto turn = shared.turns.find (root);

    if (turn == shared.turns.end() || turn->second != read)
        return;

    auto& queued = shared.waiting[root];

    if (queued.empty() || shared.library == nullptr)
    {
        shared.turns.erase (turn);
        shared.waiting.erase (root);
        return;
    }

    turn->second = queued.front();
    queued.pop_front();
    shared.library->startRead (turn->second);
}

namespace
{
    // Whether the index holds this file as it is now: never in a kept index, whose items another build made, so that a patch
    // made of them doesn't outlive the walk that makes them all again.
    std::optional<LibraryItem> findKnown (const LibraryIndex& index, const juce::File& file, juce::int64 size, juce::int64 modified)
    {
        if (index.kept)
            return std::nullopt;

        if (auto known = index.find (file.getFullPathName()); known.has_value() && known->size == size && known->modified == modified)
            return known;

        return std::nullopt;
    }
} // namespace

void Library::runRead (const std::shared_ptr<Listings>& shared, const std::shared_ptr<Read>& read)
{
    const auto isWaitedFor = [] (const Waiter& each)
    {
        const auto state = each.listing.lock();
        return state != nullptr && ! state->cancelled.load();
    };

    std::function<void (const juce::File&)> before, beforePackRecord;
    juce::Array<juce::File> packFolders;
    auto wanted = true;

    {
        // Nothing once the library has gone, nor for none still waiting for it.
        const std::scoped_lock held (shared->lock);

        if (shared->library == nullptr)
            return;

        before = shared->before;
        beforePackRecord = shared->beforePackRecord;
        packFolders = shared->library->getPacks(); // under its packs' lock, inside this one
        wanted = std::any_of (read->waiters.begin(), read->waiters.end(), isWaitedFor);
        read->started = true;
        read->sequence = ++shared->sequence; // listed from now: after what the walk listed before this
        read->inCallSince = devices::Clock::getMilliseconds();
    }

    // The system's call, which a drive that doesn't answer holds: then nothing more of the library's, once it has gone. Then,
    // a call of its own, the record of the pack the folder is in (a file in the packs' folder, which may be on the same
    // drive), only while the library is there, with a stuck mark of its own; and not what that leaves out, as the walk and
    // listFolder() leave it out: outside the calls, a read does memory work alone, which the library's going waits for to
    // its end (~Library()).
    if (wanted && before != nullptr)
        before (read->folder);

    auto entries = wanted ? readEntries (read->folder) : std::nullopt;
    std::optional<PackContents> pack;

    if (entries.has_value())
    {
        {
            const std::scoped_lock held (shared->lock);

            if (shared->library == nullptr)
            {
                read->inCallSince.reset();
                return;
            }

            read->inCallSince = devices::Clock::getMilliseconds();
        }

        if (beforePackRecord != nullptr)
            beforePackRecord (read->folder);

        pack = findPackHolding (read->folder, packFolders);
    }

    if (entries.has_value())
        leaveOutPacksOwn (*entries, read->folder, packFolders, pack);

    std::shared_ptr<const LibraryIndex> index;
    std::shared_ptr<const Facts> facts;
    juce::StringArray extensions;
    std::function<void (const juce::File&)> beforeHeader;

    {
        const std::scoped_lock held (shared->lock);
        read->inCallSince.reset();

        if (shared->library == nullptr)
            return;

        // Not read, as none waited: one that joined since is given a read of its own.
        if (! wanted)
        {
            auto waiters = std::move (read->waiters);
            endRead (*shared, read);
            std::erase_if (waiters, [&isWaitedFor] (const Waiter& each) { return ! isWaitedFor (each); });

            if (! waiters.empty())
            {
                auto again = std::make_shared<Read>();
                again->folder = read->folder;
                again->root = read->root;
                again->createdAt = devices::Clock::getMilliseconds();
                again->waiters = std::move (waiters);
                shared->reads[read->folder.getFullPathName()] = again;
                shared->library->queueRead (again);
            }

            return;
        }

        index = shared->library->getWholeIndex();
        facts = shared->library->getFacts();
        extensions = shared->library->audioExtensions;
        beforeHeader = shared->beforeHeader;
    }

    // A file's header read (a preset's kind, a WAV's loop data), outside `working`, which the library's going waits for
    // whatever holds it: each only while the library is there and someone waits (else the read ends here), and inside the
    // system's call as far as the root's turn, the late listings and the library's going go (a drive whose folders answer
    // from a cache while its files hang), which waits for it as for the whole read (running) until it is stuck.
    const auto readHeader = [&] (const juce::File& file, const std::function<void()>& readIt)
    {
        {
            const std::scoped_lock held (shared->lock);

            if (shared->library == nullptr)
                return false;

            if (! std::any_of (read->waiters.begin(), read->waiters.end(), isWaitedFor))
            {
                endRead (*shared, read); // none waits: the index is patched by whoever reads it next
                return false;
            }

            read->inCallSince = devices::Clock::getMilliseconds();
        }

        if (beforeHeader != nullptr)
            beforeHeader (file);

        ++headersReadByListings;
        readIt();

        const std::scoped_lock held (shared->lock);
        read->inCallSince.reset();
        return true;
    };

    // The presets the index hasn't as they are: their headers read for their rows (small files), so that each shows what it
    // is, and a file that isn't a preset Phazite reads is left out, as the walk leaves it out.
    std::map<juce::String, std::optional<PresetInfo>> presets;

    if (entries.has_value())
    {
        for (const auto& entry : *entries)
        {
            if (entry.isFolder || ! isPresetFile (entry.file) || findKnown (*index, entry.file, entry.size, entry.modified).has_value())
                continue;

            auto& info = presets[entry.file.getFullPathName()];

            if (! readHeader (entry.file, [&info, &entry] { info = readPresetInfo (entry.file); }))
                return;
        }
    }

    // The rows, from what is known of the files: the index's items, the loop data read before, their names. Under `working`,
    // which the library's going waits for: memory work alone.
    Library* library = nullptr;

    const auto beginWorking = [&shared, &library]
    {
        const std::scoped_lock held (shared->lock);
        library = shared->library;

        if (library != nullptr)
            ++shared->working;

        return library != nullptr;
    };

    const auto doneWorking = [&shared]
    {
        const std::scoped_lock held (shared->lock);
        --shared->working;
        shared->idle.notify_all();
    };

    if (! beginWorking())
        return;

    std::optional<std::vector<LibraryItem>> items, indexedBefore; // what it read, and what the index held of it before
    std::vector<LibraryItem> folders, files;
    std::set<juce::String> unread; // the WAV and AIFF files whose loop data aren't known
    auto patching = false;

    if (entries.has_value())
    {
        for (const auto& entry : *entries)
        {
            const auto& file = entry.file;

            if (entry.isFolder)
            {
                LibraryItem item;
                item.kind = LibraryItem::Kind::folder;
                item.name = file.getFileName();
                item.file = file;
                folders.push_back (std::move (item));
                continue;
            }

            const auto presetFile = isPresetFile (file);

            if (! presetFile && ! extensions.contains (file.getFileExtension().toLowerCase()) && ! file.hasFileExtension (".mid;.midi")
                && ! isInstrumentFile (file))
                continue;

            // The index's item, while the file is as it was then.
            if (auto known = findKnown (*index, file, entry.size, entry.modified))
            {
                files.push_back (std::move (*known));
                continue;
            }

            LibraryItem item;

            if (presetFile)
            {
                const auto& info = presets[file.getFullPathName()];

                if (! info.has_value())
                    continue; // not a preset Phazite reads

                item = makePresetItem (file, *info);
            }
            else
            {
                const SoundFacts* fact = nullptr;

                if (mayHaveLoopData (file))
                {
                    if (const auto found = facts->find (file.getFullPathName());
                        found != facts->end() && found->second.size == entry.size && found->second.modified == entry.modified)
                        fact = &found->second;
                    else
                        unread.insert (file.getFullPathName());
                }

                item = makeItemOf (file, read->root, fact, true);
            }

            item.size = entry.size;
            item.modified = entry.modified;
            files.push_back (std::move (item));
        }

        std::sort (folders.begin(), folders.end(), isListedBefore);
        std::sort (files.begin(), files.end(), isListedBefore);
        indexedBefore = index->listChildren (read->folder);

        auto listed = folders;
        listed.insert (listed.end(), files.begin(), files.end());
        patching = indexedBefore.has_value() && ! isSameListing (*indexedBefore, listed);
        items = std::move (listed);
    }

    doneWorking();

    // Given at once to those waiting, each told only what differs from what it was given, or from the index then (looked at
    // again); a folder the index doesn't hold whole is told every read (its rows keep what is the same). Again later only if
    // the headers read for the patch change a row, to those told now; and to any that joined meanwhile, as they would be now.
    // On the message thread, each is given them only if no file in the folder was told of (notePresetSaved()) since this read
    // began, as the one count of the listings' lock orders them: else what it read may be from before that file changed, and
    // would show over the index's rows, which have the change, with nothing to put them right; the folder is read again for
    // it. Read again by this read, while it is still patching, it is one that joined since: told when this read ends, its
    // rows dropped again, and by then read by another.
    const auto deliver = [&shared, folder = read->folder,
                          began = read->sequence] (const std::vector<Waiter>& to, const std::optional<std::vector<LibraryItem>>& rows,
                                                   const std::optional<std::vector<LibraryItem>>& indexed, bool always)
    {
        const auto told = std::make_shared<std::optional<std::vector<LibraryItem>>> (rows);

        for (const auto& waiter : to)
        {
            const auto state = waiter.listing.lock();

            if (state == nullptr || state->cancelled.load())
                continue;

            const auto* base =
                waiter.shown.has_value() ? &*waiter.shown : (waiter.againstIndex && indexed.has_value() ? &*indexed : nullptr);

            if (! always && base != nullptr && told->has_value() && isSameListing (*base, **told))
                continue;

            // Counted while on its way, as isReadingFolders() says: and not, if it can't be posted (the program quitting).
            ++shared->delivering;

            if (! juce::MessageManager::callAsync (
                    [state, told, shared, folder, began, timesReadAgain = waiter.timesReadAgain]
                    {
                        if (! state->cancelled.load())
                        {
                            auto dropped = false;

                            {
                                const std::scoped_lock held (shared->lock);
                                const auto toldAt = shared->toldAt.find (folder.getFullPathName());
                                dropped = toldAt != shared->toldAt.end() && toldAt->second > began;

                                // Given whatever the read finds: what it was given before is no base to compare with now.
                                if (dropped && shared->library != nullptr)
                                    shared->library->joinRead (folder, { state, std::nullopt, false, timesReadAgain + 1 });
                            }

                            // A copy: what it calls may cancel the listing, which lets go of its own.
                            if (! dropped)
                                if (auto listed = state->listed)
                                    listed (*told);
                        }

                        --shared->delivering;
                    }))
                --shared->delivering;
        }
    };

    // Counted as delivering from before the read ends (endRead()) until its rows are on their way, each counted by itself
    // then (deliver), so that isReadingFolders() never says no read is going on in between. A read that patches is still
    // among the reads as its first rows go, and is counted so as it ends after its patch.
    std::vector<Waiter> first;

    {
        const std::scoped_lock held (shared->lock);
        first = read->waiters;

        if (! patching)
        {
            ++shared->delivering;
            endRead (*shared, read); // nothing more of it: the root's next read goes on
        }
    }

    deliver (first, items, indexedBefore, false);

    if (! patching)
    {
        --shared->delivering;
        return;
    }

    // The patch: the new sounds' headers read (a WAV's loop data), their rows made again, and the index patched.
    Facts fresh;

    for (const auto& item : files)
    {
        if (! unread.count (item.file.getFullPathName()))
            continue;

        if (! readHeader (item.file, [&fresh, &shared, &item]
                          { fresh[item.file.getFullPathName()] = readFacts (shared->formats, item.file, item.size, item.modified); }))
            return;
    }

    if (! beginWorking())
        return;

    auto changed = false;

    for (auto& item : files)
    {
        const auto found = fresh.find (item.file.getFullPathName());

        if (found == fresh.end())
            continue;

        auto made = makeItemOf (item.file, read->root, &found->second, true);
        made.size = item.size;
        made.modified = item.modified;
        changed = changed || made.tags != item.tags;
        item = std::move (made);
    }

    auto listed = folders;
    listed.insert (listed.end(), files.begin(), files.end());
    library->patch ({ read->folder, read->root, listed, read->sequence, pack }, fresh);
    doneWorking();

    // Told again: those told before where a row changed; those that joined since, as they would have been.
    std::vector<Waiter> since, again;

    {
        const std::scoped_lock held (shared->lock);

        for (auto& waiter : read->waiters)
        {
            const auto wasTold = std::any_of (first.begin(), first.end(),
                                              [&waiter] (const Waiter& each)
                                              {
                                                  return each.timesReadAgain == waiter.timesReadAgain
                                                         && ! each.listing.owner_before (waiter.listing)
                                                         && ! waiter.listing.owner_before (each.listing);
                                              });
            (wasTold ? again : since).push_back (waiter);
        }

        ++shared->delivering; // as when a read ends without a patch: from before it ends until these are on their way
        endRead (*shared, read);
    }

    const std::optional<std::vector<LibraryItem>> remade (std::move (listed));
    deliver (since, remade, indexedBefore, false);

    if (changed)
        deliver (again, remade, indexedBefore, true);

    --shared->delivering;
}

void Library::patch (const Patch& listing, const Facts& fresh)
{
    // What the record of the pack the folder is in keeps out of the index (its SFZ files that aren't its programs, which
    // the listing shows as files) stays out of it, as the walk leaves it out: never among Instruments, nor found. The record
    // as the listing read it, in a call of its own: a patch asks no disk, as the library's going waits for it to its end.
    auto made = listing;

    if (made.pack.has_value())
        std::erase_if (made.listed, [&made] (const LibraryItem& item) { return made.pack->hidesInstrument (item.file); });

    // A folder the walk under way is still to come to: what a folder new in it holds, the walk finds.
    const auto walkComing = isWalkComingTo (made.folder, made.root);

    // One at a time, from the index as it is now: none lost to another. Only where it listed the folder after the walk did
    // (or a patch before it): an older listing would put back what was found gone since.
    const std::scoped_lock patching (patchLock);

    if (made.sequence <= getWholeIndex()->getListedAt (made.folder))
        return;

    auto& kept = patches[made.folder.getFullPathName()];

    if (made.sequence > kept.sequence)
        kept = made;

    auto hasNewFolders = false;
    auto patched = getWholeIndex()->withListing (made.folder, made.listed, made.root, hasNewFolders);
    std::const_pointer_cast<LibraryIndex> (patched)->listedAt[made.folder.getFullPathName()] = made.sequence;
    patched = withFilePatches (std::move (patched)); // a file Phazite wrote after this listing stays

    {
        const juce::ScopedLock lock (indexLock);
        auto withFresh = std::make_shared<Facts> (*facts);

        for (const auto& [path, fact] : fresh)
            (*withFresh)[path] = fact;

        index = std::move (patched);
        facts = std::move (withFresh);
    }

    if (hasNewFolders && ! walkComing)
        walkWanted = true; // what a folder that came holds: the walk lists it, a loop and all, as far as maxIndexed

    triggerAsyncUpdate();
}

std::shared_ptr<const LibraryIndex> Library::withPatches (std::shared_ptr<const LibraryIndex> made) const
{
    // Each patch newer than the walk's own listing of its folder (or of the nearest folder it listed above it).
    for (const auto& [path, each] : patches)
    {
        if (each.sequence <= made->getListedAt (each.folder))
            continue;

        auto ignored = false;
        auto patched = made->withListing (each.folder, each.listed, each.root, ignored);
        std::const_pointer_cast<LibraryIndex> (patched)->listedAt[path] = each.sequence;
        made = std::move (patched);
    }

    return made;
}

std::shared_ptr<const LibraryIndex> Library::withFilePatches (std::shared_ptr<const LibraryIndex> made) const
{
    // Each file told of after the index listed its folder (or the nearest folder it listed above it), in the order told.
    std::vector<const FilePatch*> newer;

    // None in a root that has gone since (a user's folder taken out of the browser): its walk left it out.
    for (const auto& [path, each] : filePatches)
        if (each.sequence > made->getListedAt (each.change.file.getParentDirectory())
            && (made->rootsGiven.isEmpty() || made->rootsGiven.contains (each.change.root)))
            newer.push_back (&each);

    std::sort (newer.begin(), newer.end(), [] (const FilePatch* a, const FilePatch* b) { return a->sequence < b->sequence; });
    std::vector<LibraryIndex::FileChange> changes;

    for (const auto* each : newer)
        changes.push_back (each->change);

    if (auto patched = made->withFiles (changes))
        return patched;

    return made;
}

void Library::patchFile (FilePatch made)
{
    // Kept, newer over older, so that a walk under way, or a listing of its folder older than this, doesn't lose it; and the
    // index made again with it, unless it listed the file's folder since.
    const std::scoped_lock patching (patchLock);
    const auto path = made.change.file.getFullPathName();

    if (auto& kept = filePatches[path]; made.sequence > kept.sequence)
        kept = std::move (made);

    const auto before = getWholeIndex();
    const auto patched = withFilePatches (before);

    if (patched == before)
        return;

    {
        const juce::ScopedLock lock (indexLock);
        index = patched;
    }

    triggerAsyncUpdate();
}

void Library::notePresetSaved (const juce::File& file)
{
    JUCE_ASSERT_MESSAGE_THREAD

    // In the library's folders only: the outermost root it is in, as the walk has it.
    const auto roots = getRoots();

    if (std::none_of (roots.begin(), roots.end(),
                      [&file] (const juce::File& root) { return root != juce::File() && file.isAChildOf (root); }))
        return;

    // Told after it was written: a listing of its folder after this has it, and one that began before gives nothing (runRead()).
    std::int64_t told = 0;

    {
        const std::scoped_lock held (listingsShared->lock);
        told = ++listingsShared->sequence;
        listingsShared->toldAt[file.getParentDirectory().getFullPathName()] = told;
    }

    FilePatch made { { file, findRootByPath (file), std::nullopt }, told };
    ++filesToPatch;

    fileNotes.add (
        [this, made] (const BackgroundJobs::ShouldStop& shouldStop) mutable
        {
            std::function<void (const juce::File&)> beforeHeader;

            {
                const std::scoped_lock held (listingsShared->lock);
                beforeHeader = listingsShared->beforeHeader;
            }

            if (beforeHeader != nullptr)
                beforeHeader (made.change.file);

            if (isThereAsSpelled (made.change.file))
            {
                if (auto info = readPresetInfo (made.change.file))
                {
                    auto item = makePresetItem (made.change.file, std::move (*info));
                    item.size = made.change.file.getSize();
                    item.modified = made.change.file.getLastModificationTime().toMilliseconds();
                    made.change.item = std::move (item);
                }
            }

            patchFile (std::move (made));

            // Kept once the last of the presets told of is in, unless a walk is under way or wanted (its end keeps the index
            // with this in it), or the walk whose index is in left a root out (which keeps none).
            const auto isLast = --filesToPatch == 0; // after its index's change was posted: what waits for isIndexing() hears of it
            auto keep = isLast && keptFile != juce::File();

            if (keep)
            {
                const std::scoped_lock held (walks->lock);
                keep = ! walks->running.load() && ! walks->wanted && ! walks->leftOut;
            }

            if (keep)
                keepIndex (*walks, keptFile, shouldStop);
        });
}

void Library::keepIndex (Walks& walks, const juce::File& file, const std::function<bool()>& shouldStop)
{
    const std::scoped_lock writing (walks.factsFileLock);
    std::shared_ptr<const LibraryIndex> current;

    {
        const std::scoped_lock held (walks.lock);

        if (walks.library == nullptr || shouldStop())
            return;

        current = walks.library->getWholeIndex();
    }

    if (current->rootsGiven.isEmpty())
        return; // none walked yet

    const auto kept = writeKeptIndex (*current);

    if (kept.checksum == walks.keptChecksum)
        return;

    // Whole or not at all, a part at a time, so that the library's going stops it: one not written is written by the next walk.
    file.getParentDirectory().createDirectory();
    const auto written = writeWholeFile (file,
                                         [&kept, &shouldStop] (juce::OutputStream& out)
                                         {
                                             constexpr size_t part = 256 * 1024;
                                             const auto* bytes = static_cast<const char*> (kept.bytes.getData());

                                             for (size_t at = 0; at < kept.bytes.getSize(); at += part)
                                                 if (shouldStop() || ! out.write (bytes + at, juce::jmin (part, kept.bytes.getSize() - at)))
                                                     return false;

                                             return true;
                                         });

    if (written.wasOk())
        walks.keptChecksum = kept.checksum;
    else if (! shouldStop())
        juce::Logger::writeToLog ("Phazite couldn't keep the library's index: " + written.getErrorMessage());
}

bool Library::isReadingFolders() const
{
    const std::scoped_lock held (listingsShared->lock);
    return ! listingsShared->reads.empty() || listingsShared->delivering.load() > 0;
}

void Library::setBeforeListing (std::function<void (const juce::File&)> before) const
{
    const std::scoped_lock held (listingsShared->lock);
    listingsShared->before = std::move (before);
}

void Library::setBeforeHeader (std::function<void (const juce::File&)> before) const
{
    const std::scoped_lock held (listingsShared->lock);
    listingsShared->beforeHeader = std::move (before);
}

void Library::setBeforePackRecord (std::function<void (const juce::File&)> before) const
{
    const std::scoped_lock held (listingsShared->lock);
    listingsShared->beforePackRecord = std::move (before);
}

void Library::setBeforeWalkListing (std::function<void (const juce::File&)> before) const
{
    const std::scoped_lock held (listingsShared->lock);
    listingsShared->beforeWalk = std::move (before);
}

void Library::setListsFromIndex (bool fromIndex) const
{
    const std::scoped_lock held (listingsShared->lock);
    listingsShared->fromIndex = fromIndex;
}

void Library::leaveBehind (std::unique_ptr<BackgroundJobs> jobs)
{
    // Never destroyed, so that nothing of it goes at the process's end under a thread still in it; each freed once its jobs
    // are done, as the next is left behind or endListingsLeftBehind() is asked (the tests' end). A read still stuck in the
    // system as the program ends holds the listings' shared state, its AudioFormatManager with it, to the end: JUCE's leak
    // detector says so once, in a Debug build. Nothing to do: the read can't be ended by force. Jobs are left behind only
    // beside a stuck read (~Library() waits for all of them while none is), and what of them runs on after the library has
    // gone is that read, which, its call ended, takes the step that call was for (a header's or a pack record's parse; after
    // a listing, none) and stops, touching nothing of the library (known bug 284), and the ends of the jobs beside it, each
    // letting go of the read it ran and of the listings' state, which the stuck read still holds (memory work).
    endListingsLeftBehind();

    if (jobs != nullptr && jobs->getNumJobs() > 0)
        getListingsLeftBehind().push_back (std::move (jobs));
}

std::vector<std::unique_ptr<BackgroundJobs>>& Library::getListingsLeftBehind()
{
    static auto& left = *new std::vector<std::unique_ptr<BackgroundJobs>>();
    return left;
}

int Library::endListingsLeftBehind()
{
    auto& left = getListingsLeftBehind();
    std::erase_if (left, [] (const std::unique_ptr<BackgroundJobs>& each) { return each->getNumJobs() == 0; });
    return (int) left.size();
}

std::vector<LibraryItem> Library::listDevices (LibraryItem::Kind kind) const
{
    std::vector<LibraryItem> items;

    for (const auto& type : engine.getDeviceTypes())
    {
        if (type.isInstrument != (kind == LibraryItem::Kind::instrument))
            continue;

        LibraryItem item;
        item.kind = kind;
        item.name = type.name;
        item.device = type;
        item.tags = { type.isInstrument ? instrumentTag : effectTag };

        if (type.identity.maker.isNotEmpty())
            item.tags.add (type.identity.maker);

        items.push_back (std::move (item));
    }

    return items;
}

std::vector<LibraryItem> Library::getAllDevices() const
{
    auto devices = listDevices (LibraryItem::Kind::instrument);
    auto effects = listDevices (LibraryItem::Kind::effect);
    devices.insert (devices.end(), std::make_move_iterator (effects.begin()), std::make_move_iterator (effects.end()));
    return devices;
}

std::vector<LibraryItem> Library::search (const juce::String& query, int maximum, const Accepts& accepts) const
{
    const auto indexed = getWholeIndex(); // held while it is gone through: the index thread may replace it meanwhile
    return searchIndex (*indexed, getAllDevices(), query, maximum, accepts).items;
}

SearchResults Library::searchIndex (const LibraryIndex& index, const std::vector<LibraryItem>& devices, const juce::String& query,
                                    int maximum, const Accepts& accepts, const std::function<bool()>& shouldStop)
{
    SearchResults results;
    const Query wanted (query);

    if (wanted.isEmpty())
        return results;

    // The matches by their scores and where they are; the items themselves copied only for the best.
    struct Match
    {
        int score;
        const LibraryItem* item;
        size_t place; // in the index: the last of the ties, so that equals keep their order from key to key
    };

    std::vector<Match> matches;
    size_t looked = 0;

    const auto consider = [&] (const LibraryItem& item, const SearchKey& key)
    {
        if (const auto score = wanted.getScore (key); score >= 0 && (accepts == nullptr || accepts (item)))
            matches.push_back ({ score, &item, looked });
    };

    const auto through = [&] (const std::vector<LibraryItem>& items, const std::vector<SearchKey>& keys)
    {
        for (size_t i = 0; i < items.size() && i < keys.size(); ++i, ++looked)
        {
            if (looked % itemsBetweenStops == 0 && shouldStop != nullptr && shouldStop())
                return false;

            consider (items[i], keys[i]);
        }

        return true;
    };

    std::vector<SearchKey> deviceKeys;

    for (const auto& device : devices)
        deviceKeys.push_back (makeSearchKey (device, {}));

    const auto finished =
        through (index.files, index.fileKeys) && through (index.folders, index.folderKeys) && through (devices, deviceKeys);

    if (juce::MessageManager::existsAndIsCurrentThread())
        searchedOnMessageThread += (juce::int64) looked;

    if (! finished)
    {
        results.stopped = true;
        return results;
    }

    // The best first: sounds, presets and devices before folders, which are a way to them; then by score, then shorter
    // names, then by name, then by their places in the index (std::partial_sort keeps no order of its own among equals).
    const auto better = [] (const Match& a, const Match& b)
    {
        if (const auto aFolder = a.item->kind == LibraryItem::Kind::folder; aFolder != (b.item->kind == LibraryItem::Kind::folder))
            return ! aFolder;

        if (a.score != b.score)
            return a.score < b.score;

        if (a.item->name.length() != b.item->name.length())
            return a.item->name.length() < b.item->name.length();

        if (const auto byName = a.item->name.compareNatural (b.item->name); byName != 0)
            return byName < 0;

        return a.place < b.place;
    };

    const auto kept = std::min (matches.size(), (size_t) std::max (0, maximum));
    std::partial_sort (matches.begin(), matches.begin() + (std::ptrdiff_t) kept, matches.end(), better);
    results.total = (int) matches.size();
    results.items.reserve (kept);

    for (size_t i = 0; i < kept; ++i)
        results.items.push_back (*matches[i].item);

    return results;
}

void Library::startSearch (const juce::String& query, int maximum, Accepts accepts, std::function<void (SearchResults)> found) const
{
    JUCE_ASSERT_MESSAGE_THREAD

    // What it looks through, taken here: the index as it is now (shared, never changed) and the devices.
    const auto number = ++searchNumber;
    searchFound = std::move (found);
    searches.add (
        [this, number, indexed = getWholeIndex(), devices = getAllDevices(), query, maximum, accepts = std::move (accepts),
         before = beforeSearch] (const BackgroundJobs::ShouldStop& shouldStop)
        {
            if (before != nullptr)
                before();

            const auto isOld = [this, number, &shouldStop] { return shouldStop() || searchNumber.load() != number; };

            if (isOld())
                return;

            auto results = searchIndex (*indexed, devices, query, maximum, accepts, isOld);

            if (results.stopped || isOld())
                return;

            {
                const std::scoped_lock held (deliveredLock);
                delivered.emplace (number, std::move (results));
            }

            searchDelivery.triggerAsyncUpdate();
        });
}

void Library::cancelSearch() const
{
    ++searchNumber;
    searchFound = nullptr;

    const std::scoped_lock held (deliveredLock);
    delivered.reset();
}

void Library::deliverSearch() const
{
    std::optional<std::pair<int, SearchResults>> taken;

    {
        const std::scoped_lock held (deliveredLock);
        taken.swap (delivered);
    }

    // The newest search's alone: one started since, or cancelled, has its own (or none).
    if (! taken.has_value() || taken->first != searchNumber.load() || searchFound == nullptr)
        return;

    const auto found = std::exchange (searchFound, nullptr);
    found (std::move (taken->second));
}

bool Library::forEachFileMatch (const LibraryIndex& index, const juce::String& query,
                                const std::function<void (const LibraryItem&)>& matched, const std::function<bool()>& shouldStop)
{
    // No text: every one. Text without words (punctuation alone): none, as search finds none.
    const Query wanted (query);
    const auto all = query.trim().isEmpty();

    if (! all && wanted.isEmpty())
        return true;

    size_t looked = 0;
    auto finished = true;

    for (; looked < index.files.size() && looked < index.fileKeys.size(); ++looked)
    {
        if (looked % itemsBetweenStops == 0 && shouldStop != nullptr && shouldStop())
        {
            finished = false;
            break;
        }

        if (all || wanted.getScore (index.fileKeys[looked]) >= 0)
            matched (index.files[looked]);
    }

    if (juce::MessageManager::existsAndIsCurrentThread())
        searchedOnMessageThread += (juce::int64) looked;

    return finished;
}

// What a lane's jobs share with it, which may go first: the newest's number, which a job that isn't it stops at, and what
// the newest calls once done (message thread).
struct Library::IndexWork::State
{
    std::atomic<int> number { 0 };
    std::function<void()> done;
};

Library::IndexWork::IndexWork (const Library& l)
    : library (l),
      state (std::make_shared<State>())
{
}

Library::IndexWork::~IndexWork()
{
    cancel();
}

void Library::IndexWork::start (Work work, std::function<void()> done)
{
    JUCE_ASSERT_MESSAGE_THREAD

    // What it goes through, taken here: the index as it is now (shared, never changed).
    const auto number = ++state->number;
    state->done = std::move (done);
    library.searches.add (
        [state = state, number, indexed = library.getWholeIndex(), work = std::move (work),
         before = library.beforeSearch] (const BackgroundJobs::ShouldStop& shouldStop)
        {
            if (before != nullptr)
                before();

            const auto isOld = [&state, number, &shouldStop] { return shouldStop() || state->number.load() != number; };

            if (isOld() || ! work (*indexed, isOld) || isOld())
                return;

            // The newest's alone, once on the message thread: one started since, or cancelled, has its own (or none).
            juce::MessageManager::callAsync (
                [state, number]
                {
                    if (state->number.load() == number && state->done != nullptr)
                        std::exchange (state->done, nullptr)();
                });
        });
}

void Library::IndexWork::cancel()
{
    ++state->number;
    state->done = nullptr;
}

bool Library::IndexWork::isPending() const
{
    return state->done != nullptr;
}

std::vector<LibraryItem> Library::searchDevices (const juce::String& query) const
{
    // Instruments, then effects, each with the built-in ones first, then by name.
    const auto byName = [] (const LibraryItem& a, const LibraryItem& b)
    {
        const auto isBuiltIn = [] (const LibraryItem& i) { return i.device.has_value() && i.device->isBuiltIn; };

        if (isBuiltIn (a) != isBuiltIn (b))
            return isBuiltIn (a);

        return a.name.compareNatural (b.name) < 0;
    };
    auto devices = listDevices (LibraryItem::Kind::instrument);
    auto effects = listDevices (LibraryItem::Kind::effect);
    std::stable_sort (devices.begin(), devices.end(), byName);
    std::stable_sort (effects.begin(), effects.end(), byName);
    devices.insert (devices.end(), effects.begin(), effects.end());

    if (Query (query).isEmpty())
        return devices;

    return searchIndex ({}, devices, query, (int) devices.size(), nullptr).items;
}

bool Library::isIndexing() const
{
    return walks->running.load() || filesToPatch.load() > 0; // a walk under way or wanted, or a file told of not in yet
}

std::shared_ptr<const LibraryIndex> Library::getWholeIndex() const
{
    const juce::ScopedLock lock (indexLock);
    return index;
}

std::shared_ptr<const std::vector<LibraryItem>> Library::getIndex() const
{
    const auto whole = getWholeIndex();
    return { whole, &whole->files }; // which keeps the whole index while it lives
}

bool Library::isIndexFull() const
{
    return getWholeIndex()->full;
}

juce::StringArray Library::getSoundTypes()
{
    juce::StringArray types;

    for (const auto& family : getTagWords())
        types.add (family.tag);

    types.add (loopTag);
    return types;
}

juce::String Library::describeSoundType (const juce::String& type)
{
    if (type == loopTag)
        return soundTypes::loop;

    for (const auto& family : getTagWords())
        if (type == family.tag)
            return family.shown;

    return type;
}

std::shared_ptr<Library::WalkState> Library::findLiveWalk() const
{
    for (const auto& each : walks->under)
        if (! each->leftBehind)
            return each;

    return nullptr;
}

bool Library::isWalkComingTo (const juce::File& folder, const juce::File& root) const
{
    std::shared_ptr<WalkState> live;

    {
        const std::scoped_lock held (walks->lock);
        live = findLiveWalk();

        if (live == nullptr || live->number != walks->current.load() || walks->library == nullptr)
            return false;
    }

    // A root it leaves out, as the walk tells them (Indexer::run()): one a walk left behind is stuck in, in it or around it.
    if (std::any_of (live->skip.begin(), live->skip.end(),
                     [&root] (const juce::File& stuck) { return root == stuck || root.isAChildOf (stuck) || stuck.isAChildOf (root); }))
        return false;

    const std::scoped_lock held (listingsShared->lock);
    return live->listed.count (folder.getFullPathName()) == 0;
}

void Library::reindex()
{
    // The walk under way stops at its next look, and what it finds from now on changes nothing; nothing waits for it (it may
    // be inside the system's call on a drive that doesn't answer, for tens of seconds). One walk at a time: the next starts
    // once that one has ended (soon, as it stops at its next step), or once it is known stuck (walkCheck), whichever is
    // first; however often the folders change meanwhile, one walk is wanted, the newest.
    {
        const std::scoped_lock held (walks->lock);

        if (findLiveWalk() != nullptr)
        {
            ++walks->current;
            walks->wanted = true;
            walks->running = true;
            walkCheck.startTimer (walkCheckMilliseconds);
            return;
        }
    }

    startWalk();
}

void Library::startWantedWalk()
{
    {
        const std::scoped_lock held (walks->lock);

        if (! walks->wanted || walks->library == nullptr)
            return;

        // The live walk, wanted to stop, is still under way: known stuck once its last step is long past (inside the system's
        // call on a drive that doesn't answer), it is left behind, and the next starts without the root it is stuck in.
        if (const auto live = findLiveWalk())
        {
            if (devices::Clock::getMilliseconds() - live->lastStep.load() <= stuckMilliseconds)
                return;

            live->leftBehind = true;
        }
    }

    startWalk();
}

void Library::walkEnded()
{
    auto again = false;

    {
        const std::scoped_lock held (walks->lock);
        again = std::exchange (walks->again, false);
    }

    if (again)
        reindex();
    else
        startWantedWalk();
}

void Library::WalkStarter::handleAsyncUpdate()
{
    library.walkEnded();
}

void Library::WalkCheck::timerCallback()
{
    // As the walk starter does, in case its message is late; and on while a walk is wanted, or one is left behind (whose end
    // wants a walk again).
    library.walkEnded();

    const std::scoped_lock held (library.walks->lock);
    const auto leftBehind =
        std::any_of (library.walks->under.begin(), library.walks->under.end(), [] (const auto& each) { return each->leftBehind; });

    if (! library.walks->wanted && ! library.walks->again && ! leftBehind)
        stopTimer();
}

void Library::startWalk()
{
    std::shared_ptr<WalkState> state;
    std::set<juce::File> skip;
    std::atomic<double>* walkStep = nullptr; // the walk's thread's mark: its WalkState's
    std::atomic<double>* keptStep = nullptr; // the kept index's read's, if it reads it

    {
        const std::scoped_lock held (walks->lock);
        walks->wanted = false;
        walks->running = true;

        for (const auto& each : walks->under)
            if (each->leftBehind && each->root != juce::File())
                skip.insert (each->root);

        walks->skipped = ! skip.empty();
        state = std::make_shared<WalkState>();
        state->number = ++walks->current;
        state->lastStep = devices::Clock::getMilliseconds();
        state->skip = skip;
        walks->under.push_back (state);

        // Its thread among those running from now on (Walks::threads), by the walk's own mark; and, while no index is in, the
        // thread of the read of the one kept from the last run, beside the walk, by a mark of its own.
        walks->threads.push_back (std::shared_ptr<std::atomic<double>> (state, &state->lastStep));
        walkStep = walks->threads.back().get();

        if (! walks->indexIn && keptFile != juce::File())
        {
            walks->threads.push_back (std::make_shared<std::atomic<double>> (state->lastStep.load()));
            keptStep = walks->threads.back().get();
        }
    }

    auto walk = std::make_shared<Indexer> (*this, state, std::move (skip));

    // Each thread lets go of the walk before it ends (Walks::endThread()), so that what the walk holds has gone once the
    // library's going stops waiting for it. The kept index's read is counted as a walk under way.
    if (keptStep != nullptr)
    {
        ++walksUnderWay;

        // not user text: a thread's name
        if (! runLeftBehind ("Phazite library kept index",
                             [walk, shared = walks, keptStep]() mutable
                             {
                                 walk->takeKeptIndex (*keptStep);
                                 walk = nullptr;
                                 --walksUnderWay;
                                 shared->endThread (keptStep);
                             }))
        {
            --walksUnderWay;
            walks->endThread (keptStep);
        }
    }

    ++walksUnderWay;

    // not user text: a thread's name
    const auto started = runLeftBehind ("Phazite library index",
                                        [walk, shared = walks, walkStep]() mutable
                                        {
                                            walk->run();
                                            walk->end();
                                            walk = nullptr;
                                            --walksUnderWay;
                                            shared->endThread (walkStep);
                                        });

    if (! started)
    {
        walk->end();
        --walksUnderWay;
        walks->endThread (walkStep);
    }
}

void Library::Walks::endThread (const std::atomic<double>* lastStep)
{
    const std::scoped_lock held (lock);
    std::erase_if (threads, [lastStep] (const auto& thread) { return thread.get() == lastStep; });
    threadGone.notify_all();
}

void Library::handleAsyncUpdate()
{
    // A folder that came from outside, which a patch put in without what it holds: a walk finds it.
    if (walkWanted.exchange (false))
        reindex();

    // Members of the sets renamed or moved since, found again, before the browser lists them.
    takeMovedMembers();

    if (onIndexChanged != nullptr)
        onIndexChanged();
}

//==============================================================================
void Library::readSets()
{
    // A member's line: its size, its start and its path, for a file known by them; else its key alone.
    const auto read = [] (const juce::String& line)
    {
        const auto fields = juce::StringArray::fromTokens (line, "\t", "");
        return fields.size() == 3 ? Member { fields[2], fields[0].getLargeIntValue(), fields[1] } : Member { line };
    };

    favorites.clear();

    for (const auto& line : settings.get (Settings::browserFavorites))
        favorites.push_back (read (line));

    collections.clear();

    const auto parsed = parseJson (settings.get (Settings::browserCollections)); // which the list points into

    if (const auto* list = parsed.getArray())
    {
        for (const auto& saved : *list)
        {
            Collection collection { saved["name"].toString().trim() };

            if (collection.name.isEmpty() || findCollection (collection.name) != nullptr)
                continue;

            if (const auto* members = saved["items"].getArray())
                for (const auto& line : *members)
                    collection.members.push_back (read (line.toString()));

            collections.push_back (std::move (collection));
        }
    }

    favoriteKeys.clear();

    for (const auto& member : favorites)
        favoriteKeys.insert (member.key);
}

namespace
{
    template <typename MemberType>
    juce::String toSavedLine (const MemberType& member)
    {
        return member.size >= 0 && member.start.isNotEmpty() ? juce::String (member.size) + "\t" + member.start + "\t" + member.key
                                                             : member.key;
    }
} // namespace

void Library::writeFavorites() const
{
    juce::StringArray lines;
    favoriteKeys.clear();

    for (const auto& member : favorites)
    {
        lines.add (toSavedLine (member));
        favoriteKeys.insert (member.key);
    }

    settings.set (Settings::browserFavorites, lines);
}

void Library::writeCollections() const
{
    juce::Array<juce::var> list;

    for (const auto& collection : collections)
    {
        juce::Array<juce::var> lines;

        for (const auto& member : collection.members)
            lines.add (toSavedLine (member));

        auto saved = juce::DynamicObject::Ptr (new juce::DynamicObject());
        saved->setProperty ("name", collection.name);
        saved->setProperty ("items", lines);
        list.add (juce::var (saved.get()));
    }

    settings.set (Settings::browserCollections, juce::JSON::toString (list, true));
}

Library::Member Library::makeMember (const LibraryItem& item) const
{
    Member member { item.getKey() };

    // A sound, MIDI file or preset is known by its size and its start too.
    if (item.isFile() && item.kind != LibraryItem::Kind::folder && item.file.existsAsFile())
    {
        member.size = item.file.getSize();
        member.start = readStart (item.file);
    }

    return member;
}

bool Library::isStillThere (const Member& member)
{
    if (member.key.startsWith (devicePrefix) || ! juce::File::isAbsolutePath (member.key))
        return true; // a device, found by findItem()

    noteFileQuery();
    const juce::File file (member.key);
    return member.size < 0 ? file.exists() : file.existsAsFile() && file.getSize() == member.size;
}

std::vector<Library::Member> Library::getAllMembers() const
{
    auto all = favorites;

    for (const auto& collection : collections)
        all.insert (all.end(), collection.members.begin(), collection.members.end());

    return all;
}

std::vector<LibraryItem> Library::getItems (const std::vector<Member>& members) const
{
    std::vector<LibraryItem> items;
    auto lookAgain = false;

    for (const auto& member : members)
    {
        if (auto item = findItem (member.key))
            items.push_back (std::move (*item));
        else if (member.size >= 0 && member.start.isNotEmpty() && searchedFor.insert (member.key).second)
            lookAgain = true; // gone since the index looked: looked for by the next
    }

    // A Library is never made const: what lists it is const, and asks for the index again. Not while one is built, which
    // looks for the members gone by then.
    if (lookAgain && ! isIndexing())
        const_cast<Library*> (this)->reindex();

    return items;
}

void Library::takeMovedMembers()
{
    std::map<juce::String, juce::String> moved;

    {
        const juce::ScopedLock lock (indexLock);
        moved = std::exchange (movedTo, {});
        searchedFor.insert (lookedFor.begin(), lookedFor.end());
    }

    const auto follow = [&moved] (std::vector<Member>& members)
    {
        auto any = false;

        for (auto& member : members)
        {
            if (const auto found = moved.find (member.key); found != moved.end())
            {
                member.key = found->second;
                any = true;
            }
        }

        return any;
    };

    if (follow (favorites))
        writeFavorites();

    auto collectionsMoved = false;

    for (auto& collection : collections)
        collectionsMoved = follow (collection.members) || collectionsMoved;

    if (collectionsMoved)
        writeCollections();
}

bool Library::isFavorite (const LibraryItem& item) const
{
    return favoriteKeys.count (item.getKey()) > 0;
}

void Library::setFavorite (const LibraryItem& item, bool favorite)
{
    const auto member = makeMember (item);

    // Once in favorites, under its key now or as it was before it moved.
    favorites.erase (
        std::remove_if (favorites.begin(), favorites.end(), [&] (const Member& m)
                        { return m.key == member.key || (member.size >= 0 && m.size == member.size && m.start == member.start); }),
        favorites.end());

    if (favorite)
        favorites.push_back (member);

    writeFavorites();
}

std::vector<LibraryItem> Library::getFavorites() const
{
    return getItems (favorites);
}

Library::Collection* Library::findCollection (const juce::String& name) const
{
    for (auto& collection : collections)
        if (collection.name == name)
            return &collection;

    return nullptr;
}

juce::StringArray Library::getCollections() const
{
    juce::StringArray names;

    for (const auto& collection : collections)
        names.add (collection.name);

    return names;
}

juce::String Library::addCollection (const juce::String& name)
{
    const auto wanted = name.trim();

    if (wanted.isEmpty())
        return {};

    // "Kicks", then "Kicks 2", "Kicks 3"...
    auto unique = wanted;

    for (int number = 2; findCollection (unique) != nullptr; ++number)
        unique = wanted + " " + juce::String (number);

    collections.push_back ({ unique });
    writeCollections();
    return unique;
}

bool Library::renameCollection (const juce::String& name, const juce::String& newName)
{
    const auto wanted = newName.trim();
    auto* collection = findCollection (name);

    if (collection == nullptr || wanted.isEmpty() || (wanted != name && findCollection (wanted) != nullptr))
        return false;

    collection->name = wanted;
    writeCollections();
    return true;
}

void Library::removeCollection (const juce::String& name)
{
    collections.erase (std::remove_if (collections.begin(), collections.end(), [&name] (const Collection& c) { return c.name == name; }),
                       collections.end());
    writeCollections();
}

bool Library::isInCollection (const LibraryItem& item, const juce::String& name) const
{
    const auto* collection = findCollection (name);
    const auto key = item.getKey();
    return collection != nullptr
           && std::any_of (collection->members.begin(), collection->members.end(), [&key] (const Member& m) { return m.key == key; });
}

void Library::setInCollection (const LibraryItem& item, const juce::String& name, bool in)
{
    auto* collection = findCollection (name);

    if (collection == nullptr)
        return;

    const auto member = makeMember (item);
    auto& members = collection->members;
    members.erase (
        std::remove_if (members.begin(), members.end(), [&] (const Member& m)
                        { return m.key == member.key || (member.size >= 0 && m.size == member.size && m.start == member.start); }),
        members.end());

    if (in)
        members.push_back (member);

    writeCollections();
}

std::vector<LibraryItem> Library::getCollection (const juce::String& name) const
{
    auto* collection = findCollection (name);

    if (collection == nullptr)
        return {};

    return getItems (collection->members);
}

void Library::noteFileMoved (const juce::File& from, const juce::File& to)
{
    JUCE_ASSERT_MESSAGE_THREAD

    const auto key = from.getFullPathName();
    const Member moved { to.getFullPathName(), to.existsAsFile() ? to.getSize() : -1, to.existsAsFile() ? readStart (to) : juce::String() };

    const auto follow = [&key, &moved] (std::vector<Member>& members)
    {
        auto any = false;

        for (auto& member : members)
        {
            if (member.key == key)
            {
                member = moved;
                any = true;
            }
        }

        return any;
    };

    if (follow (favorites))
        writeFavorites();

    auto collectionsMoved = false;

    for (auto& collection : collections)
        collectionsMoved = follow (collection.members) || collectionsMoved;

    if (collectionsMoved)
        writeCollections();
}

//==============================================================================
void Library::noteUsed (const LibraryItem& item)
{
    auto list = settings.get (Settings::browserRecent);
    list.removeString (item.getKey());
    list.insert (0, item.getKey());

    while (list.size() > maxRecent)
        list.remove (list.size() - 1);

    settings.set (Settings::browserRecent, list);
}

std::vector<LibraryItem> Library::getRecent() const
{
    return getItems (settings.get (Settings::browserRecent));
}

std::vector<LibraryItem> Library::getItems (const juce::StringArray& keys) const
{
    std::vector<LibraryItem> items;

    for (const auto& key : keys)
        if (auto item = findItem (key))
            items.push_back (std::move (*item));

    return items;
}

std::optional<LibraryItem> Library::findItem (const juce::String& key) const
{
    if (key.startsWith (devicePrefix))
    {
        for (const auto kind : { LibraryItem::Kind::instrument, LibraryItem::Kind::effect })
            for (auto& item : listDevices (kind))
                if (item.getKey() == key)
                    return item;

        return std::nullopt;
    }

    if (! juce::File::isAbsolutePath (key))
        return std::nullopt;

    const juce::File file (key);

    // Whether it is there, asked of the disk (a member of the user's own list: one check each, bounded by the list, which
    // sees a file moved or deleted outside at once); what it is, from the index where it holds it (no folder asked, no
    // preset's header read), else from the file.
    noteFileQuery();

    if (! file.exists())
        return std::nullopt;

    if (auto indexed = getWholeIndex()->find (key))
        return indexed;

    return makeFileItem (file, findRoot (file));
}
} // namespace phazite
