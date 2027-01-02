// SPDX-License-Identifier: AGPL-3.0-or-later
// What the words of a sound's name and of its folders' names say of it, with its loop data: its tags, its key and its types; and
// what search looks through for an item (SearchKey).
#include "Library.h"
#include "LibraryParts.h"
#include "song/engine/AudioFiles.h"
#include "text/Text.h"

#include <PhaziteText/services.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace phazite
{
using namespace libraryInternal;

namespace soundTypes = ::phazite::text::services::soundTypes;

namespace
{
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
            { "Cymbal", text::services::soundTypes::cymbal, { "cymbal", "crash", "ride", "ridebell", "china", "splash" } },
            { "Tom", text::services::soundTypes::tom, { "tom", "floortom" } },
            // not user text: a tag, beside its shown name
            { "Percussion",
              text::services::soundTypes::percussion,
              { "perc",    "percussion", "shaker",  "shake", "tamb",  "tambourine", "conga",     "bongo",
                "cowbell", "rim",        "rimshot", "snap",  "clave", "woodblock",  "triangle",  "guiro",
                "cabasa",  "timbale",    "agogo",   "tabla", "cajon", "cajonbass",  "sleighbell" } },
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

    // Two words that make a tag word together, joined: "Bass Drum" and "BassDrum" are a kick, "Hi Hat" a hat, and "Ride Bell"
    // a cymbal, not a synth's bell. Without the style whose name says nothing of the sound: "Drum and Bass", "Drum & Bass"
    // and "Drum n Bass" (a StringArray's word past its end is empty).
    juce::StringArray joinTagWords (const juce::StringArray& tokens)
    {
        juce::StringArray joined;

        for (int i = 0; i < tokens.size(); ++i)
        {
            const auto last = tokens[i + 1] == "and" || tokens[i + 1] == "n" ? i + 2 : i + 1;

            if (tokens[i] == "drum" && tokens[last] == "bass")
            {
                i = last;
            }
            else if (i + 1 < tokens.size() && isTagWord (tokens[i] + tokens[i + 1]))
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
} // namespace

namespace libraryInternal
{
    std::string toLowerText (const juce::String& text)
    {
        return text.toLowerCase().toStdString();
    }
} // namespace libraryInternal

namespace
{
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
} // namespace

namespace libraryInternal
{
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
} // namespace libraryInternal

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
} // namespace phazite
