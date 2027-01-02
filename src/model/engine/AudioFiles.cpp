// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AudioFiles.h"
#include "M4aFile.h"
#include "Mp3File.h"
#include "devices/core/Clock.h"
#include "devices/core/Processor.h"
#include "model/base/Json.h"

#include <PhaziteText/model-engine.h>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace phazite
{
namespace soundKeys = ::phazite::text::model::engine::keys;
namespace words = ::phazite::text::model::engine::sounds;

namespace
{
    // A name's words and numbers, in lower case: "LoopBreak_120BPM" is "loop", "break", "120" and "bpm".
    juce::StringArray getWords (const juce::String& name)
    {
        juce::StringArray words;
        juce::String word;
        juce::juce_wchar previous = 0;

        for (const auto c : name)
        {
            const auto isPart = juce::CharacterFunctions::isLetterOrDigit (c);
            const auto startsWord = isPart && previous != 0
                                    && (juce::CharacterFunctions::isDigit (c) != juce::CharacterFunctions::isDigit (previous)
                                        || (juce::CharacterFunctions::isUpperCase (c) && juce::CharacterFunctions::isLowerCase (previous)));

            if ((! isPart || startsWord) && word.isNotEmpty())
            {
                words.add (word.toLowerCase());
                word.clear();
            }

            if (isPart)
                word << juce::String::charToString (c);

            previous = isPart ? c : 0;
        }

        if (word.isNotEmpty())
            words.add (word.toLowerCase());

        return words;
    }

    // A tempo in a name's words, in small letters: "bpm", and a number from 50 to 250 just before or after it; and where the
    // two are among the words.
    struct FoundTempo
    {
        int tempo = 0;
        int bpm = 0, number = 0;
    };

    std::optional<FoundTempo> findTempo (const juce::StringArray& words)
    {
        for (int i = 0; i < words.size(); ++i)
        {
            if (words[i] != "bpm")
                continue;

            for (const auto next : { i - 1, i + 1 })
                if (juce::isPositiveAndBelow (next, words.size()) && words[next].containsOnly ("0123456789"))
                    if (const auto tempo = words[next].getIntValue(); tempo >= 50 && tempo <= 250)
                        return FoundTempo { tempo, i, next };
        }

        return std::nullopt;
    }

    // What was read of a file, as it was then.
    struct Read
    {
        juce::int64 size = 0;
        juce::Time modified;
        AudioFileInfo info;
    };

    //==============================================================================
    // Keys in names.
    constexpr juce::juce_wchar sharpSign = 0x266F, flatSign = 0x266D; // ♯ and ♭

    bool isAccidentalSign (juce::juce_wchar c)
    {
        return c == '#' || c == sharpSign || c == flatSign;
    }

    // A word of a name as written, its sharps and flats kept with it, and whether it is all that is between brackets.
    struct KeyWord
    {
        juce::String text;
        bool bracketed = false;
    };

    // The words of a name, as written: runs of letters and digits, with a sharp or a flat kept on the letter before it
    // ("F#m"); a word also ends between letters and digits ("Cmaj7", "120Am") and before a capital after small letters
    // ("PadAm").
    std::vector<KeyWord> getKeyWords (const juce::String& name)
    {
        const auto length = name.length();
        std::vector<KeyWord> words;
        int start = -1;
        juce::juce_wchar previous = 0;

        // Whether the nearest character before the word, and after it, past spaces, is an opening and a closing bracket.
        const auto isBracketed = [&name, length] (int from, int to)
        {
            auto before = from - 1, after = to;

            while (before >= 0 && name[before] == ' ')
                --before;

            while (after < length && name[after] == ' ')
                ++after;

            return before >= 0 && after < length && (name[before] == '(' || name[before] == '[')
                   && (name[after] == ')' || name[after] == ']');
        };

        const auto end = [&] (int at)
        {
            if (start >= 0)
                words.push_back ({ name.substring (start, at), isBracketed (start, at) });

            start = -1;
        };

        for (int i = 0; i < length; ++i)
        {
            const auto c = name[i];
            const auto isPart = juce::CharacterFunctions::isLetterOrDigit (c)
                                || (isAccidentalSign (c) && start >= 0 && ! juce::CharacterFunctions::isDigit (previous));

            if (! isPart)
            {
                end (i);
                previous = 0;
                continue;
            }

            // A capital after small letters starts a word ("PadAm"), but after a single one ("dB", decibels, never D and B).
            const auto isDigit = juce::CharacterFunctions::isDigit (c);
            const auto startsWord =
                start >= 0
                && (isDigit != juce::CharacterFunctions::isDigit (previous)
                    || (juce::CharacterFunctions::isUpperCase (c) && juce::CharacterFunctions::isLowerCase (previous) && i - start >= 2));

            if (startsWord)
                end (i);

            if (start < 0)
                start = i;

            previous = c;
        }

        end (length);
        return words;
    }

    // How a name is written: in small letters only, in capitals only, or both.
    enum class Letters
    {
        mixed,
        small,
        capitals
    };

    Letters getLetters (const juce::String& name)
    {
        auto small = false, capitals = false;

        for (const auto c : name)
        {
            small = small || juce::CharacterFunctions::isLowerCase (c);
            capitals = capitals || juce::CharacterFunctions::isUpperCase (c);
        }

        return small && capitals ? Letters::mixed : small ? Letters::small : Letters::capitals;
    }

    // A word that is a key on its own: a note, a sharp or a flat, and minor or major. Nothing for one that merely starts
    // with a note ("Bass", "Ambient"), for "FM" (a capital M is no minor, but after a sharp or a flat in a name in capitals),
    // or for a note with a flat and nothing after it in a name in small letters ("db" is more often decibels).
    struct KeyInWord
    {
        SoundKey key;
        bool hasAccidental = false;
    };

    std::optional<KeyInWord> readKeyWord (const juce::String& word, Letters letters)
    {
        static const juce::String notes ("CDEFGAB"); // not user text: the letters a file's name gives its key in
        static constexpr int roots[] = { 0, 2, 4, 5, 7, 9, 11 };

        if (word.isEmpty())
            return {};

        const auto first = word[0];
        const auto noteIndex = notes.indexOfChar (juce::CharacterFunctions::toUpperCase (first));

        if (noteIndex < 0 || (juce::CharacterFunctions::isLowerCase (first) && letters != Letters::small))
            return {};

        KeyInWord found;
        auto root = roots[noteIndex];
        auto rest = word.substring (1);
        auto accidental = 0;

        if (rest.isNotEmpty())
        {
            const auto sign = rest[0];

            if (sign == '#' || sign == sharpSign)
                accidental = 1;
            else if (sign == flatSign || (sign == 'b' && letters != Letters::capitals))
                accidental = -1;
            else if (sign == 'B' && letters == Letters::capitals && rest.length() > 1) // "EBMIN", never "EB" alone
                accidental = -1;

            if (accidental != 0)
                rest = rest.substring (1);
        }

        const auto suffix = rest.toLowerCase();

        if (rest.isEmpty())
            found.key.mode = SoundKey::Mode::note;
        else if (rest == "m" || (rest == "M" && accidental != 0 && letters == Letters::capitals) || suffix == "min" || suffix == "minor")
            found.key.mode = SoundKey::Mode::minor;
        else if (suffix == "maj" || suffix == "major")
            found.key.mode = SoundKey::Mode::major;
        else
            return {};

        // A flat note alone, in small letters: "db" is more often decibels than D flat.
        if (letters == Letters::small && accidental < 0 && found.key.mode == SoundKey::Mode::note)
            return {};

        found.key.root = (root + accidental + 12) % 12;
        found.hasAccidental = accidental != 0;
        return found;
    }

    std::optional<SoundKey::Mode> readModeWord (const juce::String& word)
    {
        const auto lower = word.toLowerCase();

        if (lower == "minor" || lower == "min" || word == "m")
            return SoundKey::Mode::minor;

        if (lower == "major" || lower == "maj")
            return SoundKey::Mode::major;

        return std::nullopt;
    }

    // The key a name's words give, as getKeyFromName() reads it (the first key with minor or major, else the first note alone
    // where the name sets it apart), and the words that say it: from first to the one before end.
    struct FoundKey
    {
        SoundKey key;
        size_t first = 0, end = 0;
    };

    std::optional<FoundKey> findKey (const std::vector<KeyWord>& words, Letters letters, bool notesAlone)
    {
        std::optional<FoundKey> firstNote;

        // "Key of G", "Root C": a note after either, within two words.
        const auto followsKeyWord = [&words] (size_t i)
        {
            for (size_t back = 1; back <= 2 && back <= i; ++back)
                if (const auto word = words[i - back].text.toLowerCase(); word == "key" || word == "root")
                    return true;

            return false;
        };

        for (size_t i = 0; i < words.size(); ++i)
        {
            auto found = readKeyWord (words[i].text, letters);

            if (! found.has_value())
                continue;

            auto& key = found->key;
            auto next = i + 1;

            // "F Sharp Minor": a sharp or a flat, then minor or major, as the words after a note alone.
            if (key.mode == SoundKey::Mode::note && ! found->hasAccidental && next < words.size())
            {
                if (const auto word = words[next].text.toLowerCase(); word == "sharp" || word == "flat")
                {
                    key.root = (key.root + (word == "sharp" ? 1 : 11)) % 12;
                    found->hasAccidental = true;
                    ++next;
                }
            }

            if (key.mode == SoundKey::Mode::note && next < words.size())
            {
                if (const auto mode = readModeWord (words[next].text))
                {
                    key.mode = *mode;
                    ++next;
                }
            }

            if (key.mode != SoundKey::Mode::note)
                return FoundKey { key, i, next };

            // A note alone, where the name sets it apart.
            const auto setApart = found->hasAccidental || words[i].bracketed || next == words.size() || followsKeyWord (i);

            if (notesAlone && setApart && ! firstNote.has_value())
                firstNote = FoundKey { key, i, next };
        }

        return firstNote;
    }

    //==============================================================================
    // What a name says of a sound, as areNamesAlike() compares names: all its words in small letters, the rest of them
    // besides those that give its tempo and its key, and the tempo and the key.
    struct NameWords
    {
        juce::StringArray all, rest;
        std::optional<int> tempo;
        std::optional<SoundKey> key;
    };

    NameWords readNameWords (const juce::String& name)
    {
        const auto words = getKeyWords (name);
        NameWords read;

        for (const auto& word : words)
            read.all.add (word.text.toLowerCase());

        std::vector<bool> given (words.size()); // the words that give its tempo or its key

        if (const auto tempo = findTempo (read.all))
        {
            read.tempo = tempo->tempo;
            given[(size_t) tempo->bpm] = true;
            given[(size_t) tempo->number] = true;
        }

        if (const auto key = findKey (words, getLetters (name), true))
        {
            read.key = key->key;

            for (auto i = key->first; i < key->end; ++i)
                given[i] = true;
        }

        for (size_t i = 0; i < words.size(); ++i)
            if (! given[i])
                read.rest.add (read.all[(int) i]);

        return read;
    }
} // namespace

//==============================================================================
juce::String SoundKey::describe() const
{
    const auto note = juce::MidiMessage::getMidiNoteName (root, true, false, 0);

    switch (mode)
    {
        case Mode::major:
            return soundKeys::inMajor (note);
        case Mode::minor:
            return soundKeys::inMinor (note);
        case Mode::note:
            break;
    }

    return note;
}

juce::String SoundKey::getShortName() const
{
    const auto note = juce::MidiMessage::getMidiNoteName (root, true, false, 0);
    return mode == Mode::minor ? note + "m" : mode == Mode::major ? note + "maj" : note;
}

std::optional<double> getTempoFromName (const juce::String& name)
{
    if (const auto found = findTempo (getWords (name)))
        return (double) found->tempo;

    return std::nullopt;
}

std::optional<SoundKey> getKeyFromName (const juce::String& name, bool notesAlone)
{
    if (const auto found = findKey (getKeyWords (name), getLetters (name), notesAlone))
        return found->key;

    return std::nullopt;
}

bool areNamesAlike (const juce::String& name, const juce::String& other)
{
    if (name == other)
        return true;

    const auto one = readNameWords (name), two = readNameWords (other);
    const auto alike = [] (const auto& a, const auto& b) { return ! a.has_value() || ! b.has_value() || *a == *b; };

    return one.all == two.all || (! one.rest.isEmpty() && one.rest == two.rest && alike (one.tempo, two.tempo) && alike (one.key, two.key));
}

AudioFileInfo readAudioFileInfo (const juce::AudioFormatReader& reader, const juce::String& name)
{
    AudioFileInfo info { reader.lengthInSamples, reader.sampleRate, (int) reader.numChannels };
    const auto& data = reader.metadataValues;

    // Its loop data, which say how many beats it lasts, or that it plays once; and the root note they name, if they do,
    // with Apple loop data's minor or major.
    struct LoopKeys
    {
        const char *beats, *once, *rootSet, *rootNote, *scale;
    };

    for (const auto& keys :
         { LoopKeys { juce::WavAudioFormat::acidBeats, juce::WavAudioFormat::acidOneShot, juce::WavAudioFormat::acidRootSet,
                      juce::WavAudioFormat::acidRootNote, nullptr },
           LoopKeys { juce::AiffAudioFormat::appleBeats, juce::AiffAudioFormat::appleOneShot, juce::AiffAudioFormat::appleRootSet,
                      juce::AiffAudioFormat::appleRootNote, juce::AiffAudioFormat::appleKey } })
    {
        if (! data.containsKey (keys.beats))
            continue;

        if (data[keys.once] == "1")
        {
            info.loopData = AudioFileInfo::LoopData::oneShot;
        }
        else if (const auto beats = readDouble (data[keys.beats]); beats > 0.0)
        {
            info.loopData = AudioFileInfo::LoopData::loop;
            info.loopBeats = beats;
        }

        if (data[keys.rootSet] == "1" && data.containsKey (keys.rootNote))
        {
            SoundKey key;
            key.root = ((data[keys.rootNote].getIntValue() % 12) + 12) % 12;

            if (keys.scale != nullptr)
                key.mode = data[keys.scale] == "minor"   ? SoundKey::Mode::minor
                           : data[keys.scale] == "major" ? SoundKey::Mode::major
                                                         : SoundKey::Mode::note;

            info.key = key;
        }

        return info;
    }

    // Or a tempo in its name, at which it lasts whole bars of four beats, within a tenth of a beat.
    if (const auto seconds = info.getSeconds(); seconds >= 1.0 && seconds <= 60.0)
    {
        if (const auto tempo = getTempoFromName (name))
        {
            const auto beats = *tempo / 60.0 * seconds;
            const auto bars = std::round (beats / 4.0);

            if (bars >= 1.0 && std::abs (beats - bars * 4.0) <= 0.1)
                info.loopBeats = beats;
        }
    }

    return info;
}

juce::AudioFormatManager& getAudioFormats()
{
    // Registered once, on whichever thread asks first (renders read files on threads of their own).
    struct Formats
    {
        Formats() { registerAudioFormats (manager); }
        juce::AudioFormatManager manager;
    };

    static Formats formats;
    return formats.manager;
}

void registerAudioFormats (juce::AudioFormatManager& formats)
{
    // The M4A files first: a Mac's own reader takes them too, and a file plays the same on every system.
    formats.registerFormat (new M4aFormat(), false);
    formats.registerBasicFormats();
}

juce::String getSoundFilePattern()
{
    return getAudioFormats().getWildcardForAllFormats();
}

namespace
{
    // Whether a file could be as long as it says. What shows a sound takes memory by that, for each of its channels (64 MB for a day
    // in stereo), so that a file of a few hundred bytes could take all there is. A day in stereo at 48 kHz is believed of any: some say
    // more than they have, such as one that was cut short. Of more, each byte is believed to hold up to 256 samples, many times as
    // many as in any sound a coder makes small: what has more in a byte is silence.
    bool canBeSoLong (const juce::AudioFormatReader& reader)
    {
        constexpr auto mostInByte = 256.0, aDay = (double) (1LL << 33); // each channel's samples counted
        const auto numBytes = reader.input != nullptr ? reader.input->getTotalLength() : -1;
        const auto numSamples = (double) reader.lengthInSamples * (double) reader.numChannels;
        return numSamples <= aDay || numBytes < 0 || numSamples <= mostInByte * (double) numBytes;
    }

    std::unique_ptr<juce::AudioFormatReader> keepIfSound (juce::AudioFormatReader* made)
    {
        auto reader = readMp3InPlace (std::unique_ptr<juce::AudioFormatReader> (made));

        if (reader == nullptr || ! std::isfinite (reader->sampleRate) || reader->sampleRate <= 0.0 || reader->sampleRate > highestSampleRate
            || reader->numChannels == 0 || reader->lengthInSamples < 0 || ! canBeSoLong (*reader))
            return {};

        return reader;
    }
} // namespace

std::unique_ptr<juce::AudioFormatReader> makeAudioReader (const juce::File& file)
{
    return makeAudioReader (getAudioFormats(), file);
}

std::unique_ptr<juce::AudioFormatReader> makeAudioReader (juce::AudioFormatManager& formats, const juce::File& file)
{
    return keepIfSound (formats.createReaderFor (file));
}

std::unique_ptr<juce::AudioFormatReader> makeAudioReader (juce::AudioFormat& format, std::unique_ptr<juce::InputStream> stream)
{
    return keepIfSound (format.createReaderFor (stream.release(), true));
}

juce::String findWhyNoSound (const juce::File& file, const juce::String& name)
{
    if (file.createInputStream() == nullptr)
        return words::unopened (name);

    if (const auto reader = makeAudioReader (file))
    {
        if (reader->lengthInSamples > 0)
            return {};

        // What is empty is hardly more than its header. A larger file that a reader finds nothing in has a header that it can't
        // follow, such as a WAV file's from a program that didn't know how long it would be.
        constexpr juce::int64 mostInEmpty = 65536;

        if (file.getSize() <= mostInEmpty)
            return words::empty (name);
    }

    if (M4aFormat m4a; m4a.canHandleFile (file))
        if (const auto why = m4a.describeProblem (file, name); why.isNotEmpty())
            return why;

    return words::unknown (name);
}

int clearWhatIsNotSound (juce::AudioBuffer<float>& audio) noexcept
{
    auto cleared = 0;

    for (int channel = 0; channel < audio.getNumChannels(); ++channel)
    {
        auto* samples = audio.getWritePointer (channel);

        for (int i = 0; i < audio.getNumSamples(); ++i)
        {
            if (const auto sound = devices::soundOf (samples[i]); ! juce::exactlyEqual (sound, samples[i]))
            {
                samples[i] = sound;
                ++cleared;
            }
        }
    }

    return cleared;
}

namespace
{
    // What getAudioFileInfo() read of each file, by its path (forgetKnownFiles() empties it).
    std::map<juce::String, Read>& getFilesRead()
    {
        static std::map<juce::String, Read> read;
        return read;
    }
} // namespace

AudioFileInfo getAudioFileInfo (const juce::File& file)
{
    auto& read = getFilesRead();
    const auto size = file.getSize();
    const auto modified = file.getLastModificationTime();
    auto& entry = read[file.getFullPathName()];

    if (entry.size != size || entry.modified != modified || ! entry.info.isValid())
    {
        entry = { size, modified, {} };

        if (const auto reader = makeAudioReader (file); reader != nullptr)
            entry.info = readAudioFileInfo (*reader, file.getFileNameWithoutExtension());
    }

    return entry.info;
}

//==============================================================================
namespace
{
    std::atomic<std::uint64_t> filesWritten { 0 }; // noteFilesWritten()'s count
    std::uint64_t identitiesAsked = 0;             // countFileIdentityAsks()'s count

    // What is known of each file's identity, by its path, and when the disk was asked (none: ask at the next
    // getFileIdentity()), and the count of asks at the last, if it found the file not there; with the count of
    // noteFilesWritten() as it was last seen, and those who hear of a change.
    struct KnownIdentity
    {
        juce::String identity;
        std::optional<juce::uint32> askedAt;
        std::optional<std::uint64_t> foundGoneAt;
    };

    struct Identities
    {
        std::map<juce::String, KnownIdentity> known;
        std::uint64_t writtenSeen = 0;
        juce::ListenerList<FileIdentityListener> listeners;
        int held = 0; // HeldFileIdentities alive
    };

    Identities& getIdentities()
    {
        static Identities identities;
        return identities;
    }
} // namespace

namespace
{
    // From when what a read found may be trusted as the disk is now: from when the read began, where the file was there and
    // Phazite has written no sound file since it began (one that isn't there is asked about every time: a render not made yet
    // is looked for again).
    std::optional<juce::uint32> getTrustedFrom (const FoundIdentity& found)
    {
        return found.there && found.start.filesWritten == filesWritten.load() ? std::optional (found.start.at) : std::nullopt;
    }

    // What a read of the disk found of a file, known from now on, and counted; the listeners told where it differs from what
    // was known.
    void keepFound (const juce::File& file, const FoundIdentity& found)
    {
        ++identitiesAsked;
        auto& identities = getIdentities();
        auto& known = identities.known[file.getFullPathName()];
        const auto changed = known.identity.isNotEmpty() && known.identity != found.identity;
        known.identity = found.identity;
        known.askedAt = getTrustedFrom (found);
        known.foundGoneAt = found.there ? std::nullopt : std::optional (identitiesAsked);

        if (changed)
            identities.listeners.call ([&file] (FileIdentityListener& l) { l.fileIdentityChanged (file); });
    }
} // namespace

FileReadStart startFileRead() noexcept
{
    return { devices::Clock::getMillisecondCounter(), filesWritten.load() };
}

FoundIdentity makeFoundIdentity (const juce::File& file, juce::int64 size, juce::int64 modifiedMilliseconds, FileReadStart start)
{
    // By its path, when it was written and how long it is: a file written again at the same path (a track frozen again) is
    // another.
    return { file.getFullPathName() + "|" + juce::String (modifiedMilliseconds) + "|" + juce::String (size),
             modifiedMilliseconds != 0 || size != 0, start };
}

FoundIdentity findFileIdentity (const juce::File& file)
{
    const auto start = startFileRead();
    const auto modified = file.getLastModificationTime().toMilliseconds();
    return makeFoundIdentity (file, file.getSize(), modified, start);
}

juce::String readFileIdentity (const juce::File& file)
{
    return findFileIdentity (file).identity;
}

juce::String askFileIdentity (const juce::File& file)
{
    // Held for a test's check (HeldFileIdentities): what is known of it, where anything is.
    if (const auto& identities = getIdentities(); identities.held > 0)
        if (const auto known = identities.known.find (file.getFullPathName());
            known != identities.known.end() && known->second.identity.isNotEmpty())
            return known->second.identity;

    const auto found = findFileIdentity (file);
    keepFound (file, found);
    return found.identity;
}

void takeFileIdentity (const juce::File& file, const FoundIdentity& found)
{
    auto& identities = getIdentities();

    // The same as what is known: trusted from the read, so that a plan made after it asks the disk nothing more.
    if (const auto known = identities.known.find (file.getFullPathName());
        known != identities.known.end() && known->second.identity.isNotEmpty() && known->second.identity == found.identity)
    {
        if (const auto from = getTrustedFrom (found))
            known->second.askedAt = from;

        return;
    }

    keepFound (file, found);
}

void forgetKnownFiles()
{
    getIdentities().known.clear();
    getFilesRead().clear();
}

std::size_t countKnownFiles()
{
    return getIdentities().known.size() + getFilesRead().size();
}

HeldFileIdentities::HeldFileIdentities()
{
    ++getIdentities().held;
}

HeldFileIdentities::~HeldFileIdentities()
{
    --getIdentities().held;
}

juce::String getFileIdentity (const juce::File& file, bool* asked)
{
    auto& identities = getIdentities();

    if (const auto written = filesWritten.load(); written != identities.writtenSeen)
    {
        identities.writtenSeen = written;

        for (auto& entry : identities.known)
            entry.second.askedAt.reset();
    }

    const auto now = devices::Clock::getMillisecondCounter();

    if (const auto known = identities.known.find (file.getFullPathName());
        known != identities.known.end() && known->second.askedAt.has_value() && now - *known->second.askedAt < trustFilesMilliseconds)
    {
        if (asked != nullptr)
            *asked = false;

        return known->second.identity;
    }

    if (asked != nullptr)
        *asked = true;

    return askFileIdentity (file);
}

juce::String findKnownFileIdentity (const juce::File& file)
{
    const auto& known = getIdentities().known;
    const auto found = known.find (file.getFullPathName());
    return found != known.end() ? found->second.identity : juce::String();
}

std::optional<std::uint64_t> findWhenFoundGone (const juce::File& file)
{
    const auto& known = getIdentities().known;
    const auto found = known.find (file.getFullPathName());
    return found != known.end() ? found->second.foundGoneAt : std::nullopt;
}

void keepFileIdentity (const juce::File& file, const juce::String& identity)
{
    // Not trusted as asked now (askedAt): it may be older than a second, and the next getFileIdentity() asks the disk.
    if (auto& known = getIdentities().known[file.getFullPathName()]; known.identity.isEmpty())
        known.identity = identity;
}

std::uint64_t countFileIdentityAsks() noexcept
{
    return identitiesAsked;
}

void noteFilesWritten() noexcept
{
    ++filesWritten;
}

void addFileIdentityListener (FileIdentityListener& listener)
{
    getIdentities().listeners.add (&listener);
}

void removeFileIdentityListener (FileIdentityListener& listener)
{
    getIdentities().listeners.remove (&listener);
}
} // namespace phazite
