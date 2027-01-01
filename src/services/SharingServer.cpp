// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SharingServer.h"

#include "model/base/Utf8.h"
#include "model/commands/CommandValue.h"
#include "model/engine/AppInfo.h"
#include "model/versions/VersionsModel.h"

#include <juce_cryptography/juce_cryptography.h>

#include <PhaziteText/player-project.h>
#include <PhaziteText/services.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <type_traits>
#include <utility>

// Last, so that their macros can't change the headers above.
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
 #include <wininet.h>
#endif

namespace phazite
{
namespace words = ::phazite::text::services;
namespace songWords = ::phazite::text::player::project::sharing;

namespace
{
    // The most of an answer that is read, a list's: about half a kilobyte for each mix of each song.
    constexpr size_t maxAnswerBytes = 1024 * 1024;

    // And of a link's notes, which the server takes 600 kB of: written as JSON writes it, with their names, places and days.
    constexpr size_t maxNotesBytes = 4 * 1024 * 1024;

    // The longest line that comes to one who listens: it holds a link's ID and a number.
    constexpr size_t maxLineBytes = 1000;

    // The most of a sound that the server takes, a song's or its stems'.
    constexpr size_t maxSoundBytes = (size_t) maxSharedStemsBytes;

    // How often a file is sent before Phazite gives up.
    constexpr int maxTries = 3;

    // The two letters that shape those beside them and don't show: they make one emoji of several, and part the letters of a
    // word in Persian.
    const juce::String& getJoiners()
    {
        static const auto joiners = juce::String::charToString (0x200c) + juce::String::charToString (0x200d);
        return joiners;
    }

    // As toOneLineName() makes it, which leaves out all that doesn't show: but with a joiner between two letters that do.
    juce::String toLine (const juce::String& written, int mostLetters)
    {
        const auto isSpace = [] (juce::juce_wchar letter) { return juce::CharacterFunctions::isWhitespace (letter); };
        const auto& joiners = getJoiners();
        juce::String line, joiner;
        auto isApart = false; // by a space from what shows before it

        for (auto rest = written.trimCharactersAtStart (joiners); rest.isNotEmpty(); rest = rest.trimCharactersAtStart (joiners))
        {
            const auto part = rest.initialSectionNotContaining (joiners);

            if (const auto shown = toOneLineName (part, mostLetters); shown.isNotEmpty())
            {
                if (line.isNotEmpty())
                    line << (isApart || isSpace (part[0]) ? juce::String (" ") : joiner);

                line << shown;
                isApart = false;
            }

            isApart = isApart || isSpace (part.getLastCharacter());
            rest = rest.substring (part.length());
            joiner = rest.substring (0, 1);
        }

        return line;
    }

    // Cut to as many letters as the server takes, where any of it shows.
    juce::String toShown (const juce::String& text, int mostLetters)
    {
        return toSharedText (text, mostLetters).isNotEmpty()
                   ? SharingServer::cutTo (text, mostLetters).trimCharactersAtEnd (getJoiners() + " \n")
                   : juce::String();
    }

    // not user text in the block below: the server's own words, and HTTP's
    std::optional<CommandValue> readRecord (std::string_view json, size_t maxBytes = maxAnswerBytes)
    {
        auto read = readJson (json, { .maxBytes = maxBytes, .maxDepth = 8, .maxMembers = 64, .maxItems = 100'000 }).value;
        return read.has_value() && read->isRecord() ? std::move (read) : std::nullopt;
    }

    juce::String readText (const CommandValue& record, const char* name)
    {
        const auto* found = record.find (name);
        return found != nullptr ? found->asText().value_or (juce::String()) : juce::String();
    }

    // The server's own word for why it doesn't do something, each of which is one its README lists.
    juce::String readRefusal (std::string_view json)
    {
        const auto record = readRecord (json);
        return record.has_value() ? readText (*record, "error") : juce::String();
    }

    bool readFlag (const CommandValue& record, const char* name, bool otherwise)
    {
        const auto* found = record.find (name);
        return found != nullptr ? found->asBoolean().value_or (otherwise) : otherwise;
    }

    std::optional<std::int64_t> readNumber (const CommandValue& record, const char* name)
    {
        const auto* found = record.find (name);
        return found != nullptr ? found->asInteger() : std::nullopt;
    }

    // A moment, in milliseconds since 1970, that can be shown as a day on every system: Windows' calendar ends with the year
    // 3000, and writing a later day would end Phazite there. JUCE workaround W103 (docs/juce-workarounds.md).
    std::optional<juce::Time> readTime (const CommandValue& record, const char* name)
    {
        constexpr std::int64_t endOf2999 = 32'503'679'999'000;
        const auto number = readNumber (record, name);
        return number.has_value() ? std::optional<juce::Time> (std::clamp<std::int64_t> (*number, 0, endOf2999)) : std::nullopt;
    }

    // not user text: the letters of IDs, which go into addresses
    constexpr const char* idLetters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

    bool isID (const juce::String& text)
    {
        return text.isNotEmpty() && text.length() <= 100 && text.containsOnly (idLetters);
    }

    // Whether an address is a plain one of this server's own: a page's goes to the system's browser, and where a song's sound
    // goes, the key goes too.
    bool isOwnAddress (const juce::String& text, const juce::String& server)
    {
        return text.length() <= 1000 && text.startsWith (server + "/")
               && text.substring (server.length()).containsOnly (juce::String (idLetters) + "/.~?=&%");
    }

    // A mix's number, which goes into addresses too.
    std::optional<int> readMixNumber (const CommandValue& record, const char* name)
    {
        const auto number = readNumber (record, name);
        return number.has_value() && *number >= 1 && *number <= 1'000'000 ? std::optional<int> ((int) *number) : std::nullopt;
    }

    std::optional<int> readCount (const CommandValue& record, const char* name)
    {
        const auto count = readNumber (record, name);
        return count.has_value() ? std::optional<int> ((int) std::clamp<std::int64_t> (*count, 0, 1'000'000)) : std::nullopt;
    }

    std::optional<SharedMix> readMix (const CommandValue& record)
    {
        const auto number = readMixNumber (record, "number");
        const auto ends = readTime (record, "ends");

        if (! number.has_value() || ! ends.has_value())
            return std::nullopt;

        return SharedMix { .number = *number,
                           .title = toSharedText (readText (record, "title"), maxSharedTitle),
                           .version = toSharedText (readText (record, "version"), maxSharedName),
                           .made = readTime (record, "made").value_or (juce::Time()),
                           .ends = *ends,
                           .stems = std::min (readCount (record, "stems").value_or (0), maxSharedStems),
                           .isReady = readFlag (record, "isReady", true) };
    }

    // Whether the server has a file of a mix, by its own name for it, as it says how the mix's link stands; or none where the
    // link has no such mix.
    std::optional<bool> hasFile (const CommandValue& link, int mix, const char* name)
    {
        const auto* mixes = link.find ("mixes");

        for (int i = 0; mixes != nullptr && mixes->isList() && i < mixes->size(); ++i)
        {
            const auto& each = (*mixes)[i];

            if (readMixNumber (each, "number") != mix)
                continue;

            if (readFlag (each, "isReady", true))
                return true;

            const auto* missing = each.find ("missing");

            for (int place = 0; missing != nullptr && missing->isList() && place < missing->size(); ++place)
                if ((*missing)[place].asText() == juce::String (name))
                    return false;

            return missing != nullptr && missing->isList();
        }

        return std::nullopt;
    }

    // A file of a song's sound, whole, where there is one that the server takes.
    juce::Result readSound (const juce::File& file, juce::MemoryBlock& bytes, const juce::String& tooLarge)
    {
        if (! file.loadFileAsData (bytes) || bytes.isEmpty())
            return juce::Result::fail (words::downloads::noFile (file.getFullPathName()));

        return bytes.getSize() > maxSoundBytes ? juce::Result::fail (tooLarge) : juce::Result::ok();
    }

    SentFile describeFile (const juce::MemoryBlock& bytes)
    {
        return { .bytes = (juce::int64) bytes.getSize(), .hash = juce::SHA256 (bytes).toHexString() };
    }

    // Where something is, kept within what there can be.
    std::optional<double> readPlace (const CommandValue& record, const char* name, double least, double most)
    {
        const auto* found = record.find (name);
        const auto number = found != nullptr ? found->asNumber() : std::nullopt;
        return number.has_value() && std::isfinite (*number) ? std::optional (std::clamp (*number, least, most)) : std::nullopt;
    }

    // What the server calls the notes as they are, which goes into a request's head as it came: a word, or none.
    juce::String toTag (const juce::String& text)
    {
        for (const auto c : text)
            if (c <= ' ' || c > '~')
                return {};

        return text.length() <= 200 ? text : juce::String();
    }

    // Each of a list, as `read` reads one, or none where there is no list, or one of them can't be read.
    template <typename Read>
    auto readEach (const CommandValue* list, Read&& read)
    {
        using Each = typename std::invoke_result_t<Read, const CommandValue&>::value_type;
        std::optional<std::vector<Each>> all;

        if (list == nullptr || ! list->isList())
            return all;

        all.emplace();

        for (int i = 0; i < list->size(); ++i)
        {
            auto one = read ((*list)[i]);

            if (! one.has_value())
                return std::optional<std::vector<Each>>();

            all->push_back (*std::move (one));
        }

        return all;
    }

    // The mixes a record has, the newest first, or none where one of them can't be read.
    std::vector<SharedMix> readMixes (const CommandValue& record)
    {
        auto mixes = readEach (record.find ("mixes"), readMix).value_or (std::vector<SharedMix>());
        std::ranges::stable_sort (mixes, std::ranges::greater(), &SharedMix::number);
        return mixes;
    }

    // A link without its mixes.
    std::optional<SharedLink> readLinkAlone (const CommandValue& record, const juce::String& address)
    {
        const auto ends = readTime (record, "ends");
        SharedLink link { .id = readText (record, "id"), .page = readText (record, "page"), .ends = ends.value_or (juce::Time()) };
        return isID (link.id) && isOwnAddress (link.page, address) && ends.has_value() ? std::optional (std::move (link)) : std::nullopt;
    }

    std::optional<SharedLink> readLinkOf (const CommandValue& record, const juce::String& address)
    {
        auto link = readLinkAlone (record, address);

        if (! link.has_value())
            return std::nullopt;

        link->notes = readCount (record, "notes");
        link->openNotes = readCount (record, "openNotes");
        link->mixes = readMixes (record);
        return link->mixes.empty() ? std::nullopt : std::move (link);
    }
} // namespace

// not user text in the block below: HTTP's own words
struct SharingServer::Request
{
    juce::String address {}, method { "GET" };
    juce::MemoryBlock body {};
    juce::String bodyType {};
    std::function<void (double)> onProgress {};
    juce::String tag {};              // what is known already, as the server called it: it says no more where that is so still
    bool sendsKey = true;             // which says who asks
    size_t maxBytes = maxAnswerBytes; // of the answer, or of a line of it
    int wait = timeout;               // for the connection, and for more to come, in milliseconds

    // Takes each line of a good answer as it comes, with its end, and nothing of it is kept.
    std::function<void (std::string_view)> onLine {};

    juce::String writeHeaders (const juce::String& sharingKey) const
    {
        juce::String headers;
        headers << "User-Agent: Phazite/" << getVersionString();

        if (sendsKey)
            headers << "\r\nAuthorization: Bearer " << sharingKey;

        if (bodyType.isNotEmpty())
            headers << "\r\nContent-Type: " << bodyType;

        if (tag.isNotEmpty())
            headers << "\r\nIf-None-Match: " << tag;

        return headers;
    }
};

struct SharingServer::Answer
{
    int status = 0; // 0 where none came
    std::string body {};
    juce::String tag {}; // what the server calls it

    bool isGood() const noexcept { return status >= 200 && status < 300; }

    // Whether the same may work a moment later: none came, or the server had trouble of its own.
    bool isTrouble() const noexcept { return status == 0 || status >= 500; }
};

//==============================================================================
const SharedMix* SharedLink::findHeard() const noexcept
{
    const auto found = std::ranges::find_if (mixes, &SharedMix::isReady);
    return found != mixes.end() ? &*found : nullptr;
}

int SharedLink::getNumHeard() const noexcept
{
    return (int) std::ranges::count_if (mixes, &SharedMix::isReady);
}

const SharedMix* SharedLink::findMix (int number) const noexcept
{
    const auto found = std::ranges::find (mixes, number, &SharedMix::number);
    return found != mixes.end() ? &*found : nullptr;
}

juce::String SharedLink::getTitle() const
{
    const auto* heard = findHeard();
    return heard != nullptr ? heard->title : mixes.empty() ? juce::String() : mixes.front().title;
}

void SharedLinks::addMix (const SharedLink& sent)
{
    auto link = sent;

    if (const auto known = std::ranges::find (links, sent.id, &SharedLink::id); known != links.end())
    {
        // Those that are heard: one that still waited for its sound went as this one was sent. Their stems go too, as only the
        // newest has some.
        for (const auto& mix : known->mixes)
            if (mix.isReady && sent.findMix (mix.number) == nullptr)
                link.mixes.emplace_back (mix).stems = 0;

        link.notes = known->notes;
        link.openNotes = known->openNotes;
        links.erase (known);
    }

    if (mostMixes > 0 && (int) link.mixes.size() > mostMixes)
        link.mixes.resize ((size_t) mostMixes);

    links.insert (links.begin(), std::move (link));
}

// Written out, not defaulted: a defaulted one would compare doubles with ==, which GCC's -Wfloat-equal refuses.
bool ListenerNote::operator== (const ListenerNote& other) const
{
    return id == other.id && mix == other.mix && version == other.version && juce::exactlyEqual (seconds, other.seconds)
           && juce::exactlyEqual (bar, other.bar) && stem == other.stem && text == other.text && name == other.name && made == other.made
           && isDone == other.isDone && replies == other.replies;
}

//==============================================================================
SharingServer::SharingServer (juce::String serverAddress, juce::String ownKey)
    : address (std::move (serverAddress)),
      key (std::move (ownKey))
{
}

// not user text in the block below: addresses
bool SharingServer::isAddress (const juce::String& text)
{
    const juce::StringArray here { "127.0.0.1", "localhost" };
    const auto isPlain = text.startsWith ("http://");
    const auto place = text.fromFirstOccurrenceOf ("://", false, false);
    const auto name = place.upToFirstOccurrenceOf (":", false, false);
    return (isPlain ? here.contains (name) : text.startsWith ("https://")) && name.isNotEmpty()
           && place.containsOnly ("abcdefghijklmnopqrstuvwxyz0123456789.-:");
}

//==============================================================================
// not user text in the block below: the names of what the server takes
std::string SharingServer::writeSong (const SharedSong& song, juce::Time today, const SentFile& sound, const SentFile& stems)
{
    const auto writeFile = [] (const SentFile& file)
    {
        auto written = CommandValue::makeRecord();
        written.set ("bytes", (std::int64_t) file.bytes);
        written.set ("sha256", file.hash);
        return written;
    };

    auto version = CommandValue::makeRecord(), bars = CommandValue::makeList(), sections = CommandValue::makeList();
    version.set ("name", song.version);
    version.set ("date", today.formatted ("%Y-%m-%d"));

    for (const auto second : song.bars)
        bars.add (second);

    for (const auto& section : song.sections)
    {
        auto written = CommandValue::makeRecord();
        written.set ("name", section.name);
        written.set ("bar", section.bar);
        written.set ("colour", getTrackColourWord (section.colour));
        sections.add (std::move (written));
    }

    auto whole = CommandValue::makeRecord();
    whole.set ("title", song.title);
    whole.set ("version", std::move (version));
    whole.set ("seconds", std::round (song.seconds * 10000.0) / 10000.0);
    whole.set ("bars", std::move (bars));
    whole.set ("sections", std::move (sections));
    whole.set ("waveform", juce::Base64::toBase64 (song.waveform.data(), song.waveform.size()));
    whole.set ("sound", writeFile (sound));

    if (! song.stems.empty())
    {
        auto parts = CommandValue::makeRecord(), tracks = CommandValue::makeList();

        for (const auto& stem : song.stems)
        {
            auto written = CommandValue::makeRecord();
            written.set ("name", stem.name);
            written.set ("colour", getTrackColourWord (stem.colour));
            tracks.add (std::move (written));
        }

        parts.set ("tracks", std::move (tracks));
        parts.set ("sound", writeFile (stems));
        whole.set ("stems", std::move (parts));
    }

    return writeJson (whole);
}

std::optional<SharedLink> SharingServer::readLink (std::string_view json, const juce::String& serverAddress)
{
    const auto record = readRecord (json);
    return record.has_value() ? readLinkOf (*record, serverAddress) : std::nullopt;
}

// not user text in the block below: the names of what the server answers
std::optional<SharedLinks> SharingServer::readLinks (std::string_view json, const juce::String& serverAddress)
{
    const auto record = readRecord (json);
    const auto most = record.has_value() ? readCount (*record, "most") : std::nullopt;
    auto links = most.has_value()
                     ? readEach (record->find ("links"), [&] (const CommandValue& link) { return readLinkOf (link, serverAddress); })
                     : std::nullopt;

    if (! links.has_value())
        return std::nullopt;

    return SharedLinks { .most = *most, .mostMixes = readCount (*record, "mostMixes").value_or (0), .links = *std::move (links) };
}

// not user text in the block below: the names of what the server answers
CommandValue SharingServer::writeLinks (const SharedLinks& links)
{
    auto list = CommandValue::makeList();

    for (const auto& link : links.links)
    {
        auto mixes = CommandValue::makeList();

        for (const auto& mix : link.mixes)
        {
            auto written = CommandValue::makeRecord();
            written.set ("number", mix.number);
            written.set ("title", mix.title);
            written.set ("version", mix.version);
            written.set ("made", (std::int64_t) mix.made.toMilliseconds());
            written.set ("ends", (std::int64_t) mix.ends.toMilliseconds());
            written.set ("stems", mix.stems);
            written.set ("isReady", mix.isReady);
            mixes.add (std::move (written));
        }

        auto written = CommandValue::makeRecord();
        written.set ("id", link.id);
        written.set ("page", link.page);
        written.set ("ends", (std::int64_t) link.ends.toMilliseconds());

        if (link.notes.has_value())
            written.set ("notes", *link.notes);

        if (link.openNotes.has_value())
            written.set ("openNotes", *link.openNotes);

        written.set ("mixes", std::move (mixes));
        list.add (std::move (written));
    }

    auto whole = CommandValue::makeRecord();
    whole.set ("most", links.most);
    whole.set ("mostMixes", links.mostMixes);
    whole.set ("links", std::move (list));
    return whole;
}

// not user text in the block below: the names of what the server answers
std::optional<ListenerNote> SharingServer::readNote (const CommandValue& record)
{
    const auto id = readText (record, "id");
    const auto mix = readMixNumber (record, "mix");
    const auto seconds = readPlace (record, "at", 0.0, maxSharedSeconds);
    const auto bar = readPlace (record, "bar", 1.0, maxSharedBars + 1.0);
    const auto* under = record.find ("replies");
    auto replies = under != nullptr ? readEach (under, readReply) : std::vector<ListenerReply>();

    if (! isID (id) || ! mix.has_value() || ! seconds.has_value() || ! bar.has_value() || ! replies.has_value())
        return std::nullopt;

    return ListenerNote { .id = id,
                          .mix = *mix,
                          .version = toSharedText (readText (record, "version"), maxSharedName),
                          .seconds = *seconds,
                          .bar = *bar,
                          .stem = toSharedText (readText (record, "stem"), maxSharedName),
                          .text = toNoteText (readText (record, "text")),
                          .name = toNoteName (readText (record, "name")),
                          .made = readTime (record, "made").value_or (juce::Time()),
                          .isDone = readFlag (record, "isDone", false),
                          .replies = *std::move (replies) };
}

// not user text in the block below: the names of what the server answers
std::optional<ListenerReply> SharingServer::readReply (const CommandValue& record)
{
    const auto id = readText (record, "id");

    if (! isID (id))
        return std::nullopt;

    return ListenerReply { .id = id,
                           .text = toNoteText (readText (record, "text")),
                           .name = toNoteName (readText (record, "name")),
                           .made = readTime (record, "made").value_or (juce::Time()),
                           .isFromOwner = readFlag (record, "isFromOwner", false) };
}

// not user text in the block below: the names of what the server answers
std::optional<std::vector<ListenerNote>> SharingServer::readNotes (const CommandValue& record)
{
    return readEach (record.find ("notes"), readNote);
}

juce::String SharingServer::toNoteText (const juce::String& text)
{
    juce::String lines;
    auto isAfterEmpty = false;

    // No more than one of them empty in a row. What comes long after there is no room for any more isn't looked at: there may be
    // megabytes of it, where it isn't Phazite's server that answers.
    for (const auto& written : juce::StringArray::fromLines (cutTo (text, 4 * maxNoteText)))
    {
        const auto line = toLine (written, maxNoteText);

        if (line.isNotEmpty())
            lines << (lines.isEmpty() ? "" : isAfterEmpty ? "\n\n" : "\n") << line;

        isAfterEmpty = line.isEmpty();
    }

    return toShown (lines, maxNoteText);
}

juce::String SharingServer::toNoteName (const juce::String& name)
{
    return toShown (toLine (cutTo (name, 4 * maxNoteName), maxNoteName), maxNoteName);
}

juce::String SharingServer::cutTo (const juce::String& text, int mostLetters)
{
    auto end = text.getCharPointer();

    for (auto left = mostLetters; ! end.isEmpty(); ++end)
        if ((left -= *end > 0xffff ? 2 : 1) < 0)
            break;

    return { text.getCharPointer(), end };
}

// not user text in the block below: how events are written, and the names in them
std::optional<SharingServer::Heard> SharingServer::readHeard (std::string_view line)
{
    constexpr std::string_view begin = "data:";
    const auto record = line.starts_with (begin) ? readRecord (line.substr (begin.size()), maxLineBytes) : std::nullopt;
    const auto link = record.has_value() ? readText (*record, "id") : juce::String();

    if (! isID (link))
        return std::nullopt;

    const auto changes = readNumber (*record, "changes");
    return Heard { .link = link, .changes = changes.value_or (-1) >= 0 ? changes : std::nullopt };
}

// Written "17-abc" or "17", in quotes, which W/ may stand before where something on the way changed how the answer is written.
std::optional<std::int64_t> SharingServer::countChanges (const juce::String& tag)
{
    const auto number = tag.fromFirstOccurrenceOf ("\"", false, false).initialSectionContainingOnly ("0123456789");
    return number.isNotEmpty() && number.length() <= 15 ? std::optional<std::int64_t> (number.getLargeIntValue()) : std::nullopt;
}

// not user text in the block below: the names of what the server answers
CommandValue SharingServer::writeNote (const ListenerNote& note)
{
    auto written = CommandValue::makeRecord(), replies = CommandValue::makeList();

    for (const auto& reply : note.replies)
        replies.add (writeReply (reply));

    written.set ("id", note.id);
    written.set ("mix", note.mix);
    written.set ("version", note.version);
    written.set ("at", note.seconds);
    written.set ("bar", note.bar);
    written.set ("stem", note.stem);
    written.set ("text", note.text);
    written.set ("name", note.name);
    written.set ("made", (std::int64_t) note.made.toMilliseconds());
    written.set ("isDone", note.isDone);
    written.set ("replies", std::move (replies));
    return written;
}

// not user text in the block below: the names of what the server answers
CommandValue SharingServer::writeReply (const ListenerReply& reply)
{
    auto written = CommandValue::makeRecord();
    written.set ("id", reply.id);
    written.set ("text", reply.text);
    written.set ("name", reply.name);
    written.set ("made", (std::int64_t) reply.made.toMilliseconds());
    written.set ("isFromOwner", reply.isFromOwner);
    return written;
}

// not user text in the block below: the names of what the server answers
std::optional<SharingServer::MadeMix> SharingServer::readMade (std::string_view json, const juce::String& serverAddress)
{
    const auto record = readRecord (json);
    auto link = record.has_value() ? readLinkAlone (*record, serverAddress) : std::nullopt;
    const auto number = record.has_value() ? readMixNumber (*record, "mix") : std::nullopt;

    if (! link.has_value() || ! number.has_value())
        return std::nullopt;

    link->mixes = { { .number = *number, .ends = link->ends, .isReady = false } };
    const auto readAddress = [&] (const char* name)
    {
        const auto* upload = record->find (name);
        const auto given = upload != nullptr ? readText (*upload, "url") : juce::String();
        return isOwnAddress (given, serverAddress) ? given : juce::String();
    };
    return MadeMix { .link = *std::move (link), .soundAddress = readAddress ("upload"), .stemsAddress = readAddress ("stemsUpload") };
}

//==============================================================================
juce::Result SharingServer::share (const SharedSong& song, const SharedFiles& files, const juce::String& onLink,
                                   const std::function<void (double)>& onProgress, SharedLink& made)
{
    if (isCancelled())
        return refuse ({}); // before a large file is read for nothing

    const auto hasStems = ! song.stems.empty();
    juce::MemoryBlock sound, stems;
    auto read = readSound (files.song, sound, songWords::tooLong ((int) (maxSharedSeconds / 60.0)));

    if (read.wasOk() && hasStems)
        read = readSound (files.stems, stems, songWords::stemsTooLarge);

    if (read.failed())
        return read;

    const auto written = writeSong (song, juce::Time::getCurrentTime(), describeFile (sound), hasStems ? describeFile (stems) : SentFile());
    const auto answer = ask ({ .address = getLinkAddress (onLink) + (onLink.isEmpty() ? "" : "/mixes"), // not user text: an address
                               .method = "POST",                                                        // not user text: HTTP's
                               .body = juce::MemoryBlock (written.data(), written.size()),
                               .bodyType = "application/json" }); // not user text: a kind of file

    if (! answer.isGood())
        return refuse (answer);

    const auto given = readMade (answer.body, address);

    if (! given.has_value())
        return refuse (answer);

    made = given->link;
    auto& mix = made.mixes.front();
    mix.title = song.title;
    mix.version = song.version;
    mix.made = juce::Time::getCurrentTime();
    mix.stems = (int) song.stems.size();

    if (given->soundAddress.isEmpty() || (hasStems && given->stemsAddress.isEmpty()))
        return refuse (answer);

    // Each file's part of what goes, by its bytes.
    const auto songsPart = (double) sound.getSize() / (double) (sound.getSize() + stems.getSize());
    const auto tell = [&onProgress] (double from, double part)
    {
        return [&onProgress, from, part] (double done)
        {
            if (onProgress != nullptr)
                onProgress (from + part * done);
        };
    };

    auto sent = sendFile (*given, false, std::move (sound), tell (0.0, songsPart));

    if (sent.wasOk() && hasStems)
        sent = sendFile (*given, true, std::move (stems), tell (songsPart, 1.0 - songsPart));

    mix.isReady = sent.wasOk();
    return sent;
}

juce::Result SharingServer::sendFile (const MadeMix& made, bool isStems, juce::MemoryBlock bytes,
                                      const std::function<void (double)>& onProgress)
{
    // not user text in the block below: HTTP's own words
    const Request sending { .address = isStems ? made.stemsAddress : made.soundAddress,
                            .method = "PUT",
                            .body = std::move (bytes),
                            .bodyType = "audio/mp4",
                            .onProgress = onProgress };

    for (int tries = 1;; ++tries)
    {
        const auto answer = ask (sending);

        if (answer.isGood())
            return juce::Result::ok();

        if (! answer.isTrouble() || tries == maxTries || isCancelled())
            return isStems && answer.status == 413 ? juce::Result::fail (songWords::stemsTooLarge) : refuse (answer);

        // It may be there all the same, only its answer lost.
        waitToAskAgain();
        const auto state = ask ({ .address = getLinkAddress (made.link.id) });

        if (state.isGood())
        {
            if (const auto record = readRecord (state.body); record.has_value() && readLinkOf (*record, address).has_value())
            {
                const auto isThere = hasFile (*record, made.link.mixes.front().number,
                                              isStems ? "stems" : "sound"); // not user text: the server's names for them

                if (! isThere.has_value())
                    return juce::Result::fail (words::sharing::linkGone);

                if (*isThere)
                    return juce::Result::ok();
            }
        }
        else if (! state.isTrouble())
        {
            return refuse (state);
        }
    }
}

juce::Result SharingServer::getLinks (SharedLinks& links)
{
    const auto answer = ask ({ .address = getLinkAddress() });
    auto read = answer.isGood() ? readLinks (answer.body, address) : std::nullopt;

    if (! read.has_value())
        return refuse (answer);

    links = *std::move (read);
    return juce::Result::ok();
}

// not user text in the block below: addresses, and HTTP's own words
SharingServer::Answer SharingServer::askToStop (const juce::String& id, int mix)
{
    return ask ({ .address = getLinkAddress (id) + (mix > 0 ? "/mixes/" + juce::String (mix) : juce::String()), .method = "DELETE" });
}

juce::Result SharingServer::stopSharing (const juce::String& id, int mix)
{
    const auto answer = askToStop (id, mix);
    return answer.isGood() || answer.status == 404 ? juce::Result::ok() : refuse (answer);
}

bool SharingServer::removeMix (const juce::String& id, int mix)
{
    const auto answer = askToStop (id, mix);
    return answer.isGood() || (answer.status >= 400 && answer.status < 500 && answer.status != 429);
}

//==============================================================================
// not user text in the block below: addresses, and HTTP's own words
SharingServer::Outcome SharingServer::getNotes (const juce::String& link, juce::String& tag, std::vector<ListenerNote>& notes)
{
    const auto answer =
        ask ({ .address = getLinkAddress (link) + "/notes", .tag = toTag (tag), .sendsKey = false, .maxBytes = maxNotesBytes });

    if (answer.status == 304)
        return { .kind = Outcome::Kind::done };

    const auto record = answer.isGood() ? readRecord (answer.body, maxNotesBytes) : std::nullopt;
    auto read = record.has_value() ? readNotes (*record) : std::nullopt;

    if (! read.has_value())
        return answer.isGood() ? Outcome { .problem = refuse (answer).getErrorMessage() } : tellOf (answer);

    tag = toTag (answer.tag);
    notes = *std::move (read);
    return { .kind = Outcome::Kind::done };
}

// With a body, though it says nothing, as not every server on the way takes a PUT that has none.
// not user text in the block below: addresses, and HTTP's own words
SharingServer::Outcome SharingServer::tickNote (const juce::String& link, const juce::String& note, bool isDone)
{
    const auto place = getLinkAddress (link) + "/notes/" + note + "/done";
    return tellOf (isDone ? ask ({ .address = place, .method = "PUT", .body = juce::MemoryBlock ("{}", 2), .bodyType = "application/json" })
                          : ask ({ .address = place, .method = "DELETE" }));
}

// not user text in the block below: addresses, and HTTP's own words
SharingServer::Outcome SharingServer::removeNote (const juce::String& link, const juce::String& note)
{
    return tellOf (ask ({ .address = getLinkAddress (link) + "/notes/" + note, .method = "DELETE" }));
}

// not user text in the block below: addresses, the names of what the server takes, and HTTP's own words
SharingServer::Outcome SharingServer::putReply (const juce::String& link, const juce::String& note, const ListenerReply& reply)
{
    auto written = CommandValue::makeRecord();
    written.set ("text", reply.text);
    written.set ("name", reply.name);
    const auto json = writeJson (written);
    const auto answer = ask ({ .address = getLinkAddress (link) + "/notes/" + note + "/replies/" + reply.id,
                               .method = "PUT",
                               .body = juce::MemoryBlock (json.data(), json.size()),
                               .bodyType = "application/json" });

    // For good, though where songs are shared it means too many at the moment.
    if (readRefusal (answer.body) == "too_many")
        return { .kind = Outcome::Kind::refused, .problem = words::sharing::tooManyReplies };

    return tellOf (answer);
}

// not user text in the block below: addresses, and HTTP's own words
SharingServer::Outcome SharingServer::removeReply (const juce::String& link, const juce::String& note, const juce::String& reply)
{
    return tellOf (ask ({ .address = getLinkAddress (link) + "/notes/" + note + "/replies/" + reply, .method = "DELETE" }));
}

// not user text in the block below: an address
SharingServer::Outcome SharingServer::listen (const juce::StringArray& links, const std::function<void (const Heard&)>& tell)
{
    auto hasHeard = false;
    const auto answer = ask ({ .address = address + "/api/v1/live?links=" + links.joinIntoString (","),
                               .sendsKey = false,
                               .maxBytes = maxLineBytes,
                               .wait = listenTimeout,
                               .onLine = [&] (std::string_view line)
                               {
                                   if (const auto heard = readHeard (line); heard.has_value() && links.contains (heard->link))
                                   {
                                       hasHeard = true;
                                       tell (*heard);
                                   }
                               } });

    if (hasHeard)
        return { .kind = Outcome::Kind::done };

    return answer.isGood() ? Outcome { .problem = refuse (answer).getErrorMessage() } : tellOf (answer);
}

//==============================================================================
// not user text in the block below: addresses, and HTTP's own words
SharingServer::Outcome SharingServer::sendUsage (const juce::String& json)
{
    return sendText ("/api/v1/usage", json, "application/json");
}

// not user text in the block below: addresses, and HTTP's own words
SharingServer::Outcome SharingServer::sendCrash (const juce::String& report)
{
    return sendText ("/api/v1/crashes", report, "text/plain; charset=utf-8");
}

SharingServer::Outcome SharingServer::sendText (const juce::String& place, const juce::String& text, const juce::String& type)
{
    const auto bytes = getBytes (text);
    return tellOf (ask ({ .address = address + place,
                          .method = "POST", // not user text: HTTP's own word
                          .body = juce::MemoryBlock (bytes.data(), bytes.size()),
                          .bodyType = type,
                          .sendsKey = false }));
}

// By the server's own word, not by the status alone, which something on the way there can answer with too.
// not user text in the block below: the server's own words
SharingServer::Outcome SharingServer::tellOf (const Answer& answer) const
{
    using Kind = Outcome::Kind;

    if (answer.isGood())
        return { .kind = Kind::done };

    const auto why = readRefusal (answer.body);
    const auto isForGood = juce::StringArray { "bad_request", "no_key", "not_allowed", "not_yours", "too_big" }.contains (why);
    return { .kind = why == "not_found" || why == "note_gone" ? Kind::gone
                     : isForGood                              ? Kind::refused
                                                              : Kind::later,
             .problem = refuse (answer).getErrorMessage() };
}

//==============================================================================
juce::String SharingServer::getLinkAddress (const juce::String& id) const
{
    return address + "/api/v1/links" + (id.isEmpty() ? juce::String() : "/" + id); // not user text: an address
}

// Why it wasn't done, in the words the user reads. A server that says yes, and nothing that can be read, comes here too.
juce::Result SharingServer::refuse (const Answer& answer) const
{
    const auto server = juce::URL (address).getDomain();

    if (answer.status == 0)
        return juce::Result::fail (words::downloads::noConnection (server));

    const auto why = readRefusal (answer.body);

    if (why == "too_many")
        return juce::Result::fail (words::sharing::tooMany);

    if (why == "full")
        return juce::Result::fail (words::sharing::full);

    if (why == "uploads_off")
        return juce::Result::fail (words::sharing::takesNoSongs);

    if (why == "too_much_today")
        return juce::Result::fail (words::sharing::tooMuchToday);

    if (why == "not_found")
        return juce::Result::fail (words::sharing::linkGone);

    if (why == "note_gone")
        return juce::Result::fail (words::sharing::noteGone);

    if (answer.status == 413)
        return juce::Result::fail (songWords::tooLong ((int) (maxSharedSeconds / 60.0)));

    if (answer.status == 429 || answer.isTrouble())
        return juce::Result::fail (words::sharing::busy (server, answer.status));

    return juce::Result::fail (words::sharing::notUnderstood (server, answer.status));
}

SharingServer::Answer SharingServer::ask (const Request& request)
{
   #if JUCE_WINDOWS
    // Windows' own client makes two connections to a server and no more, unless it is told otherwise, and what else is asked
    // waits: one that listens would take one of them for as long as that lasts, and a song on its way the other. JUCE
    // workaround W115 (docs/juce-workarounds.md).
    static const auto hasRoom = []
    {
        DWORD most = 8;
        return InternetSetOptionW (nullptr, INTERNET_OPTION_MAX_CONNS_PER_SERVER, &most, sizeof (most));
    }();
    juce::ignoreUnused (hasRoom);
   #endif

    struct Told final : public WebStream::Listener
    {
        explicit Told (const std::function<void (double)>& t)
            : tell (t)
        {
        }

        bool postDataSendProgress (WebStream&, int bytesSent, int totalBytes) override
        {
            if (tell != nullptr && totalBytes > 0)
                tell ((double) bytesSent / (double) totalBytes);

            return true;
        }

        const std::function<void (double)>& tell;
    };

    const juce::URL url (request.address);
    WebStream asked (request.body.isEmpty() ? url : url.withPOSTData (request.body), false);
    asked.withCustomRequestCommand (request.method)
        .withExtraHeaders (request.writeHeaders (key))
        .withConnectionTimeout (request.wait)
        .withNumRedirectsToFollow (0);
    Told told (request.onProgress);
    Answer answer;

    {
        const juce::ScopedLock sl (lock);

        if (cancelled)
            return answer;

        stream = &asked;
    }

    if (asked.connect (&told))
    {
        answer.status = asked.getStatusCode();
        answer.tag = asked.getResponseHeaders()["ETag"]; // not user text: an HTTP header's name
        std::array<char, 8192> piece;

        // Lines are read a byte at a time: the stream gives nothing until all that was asked for has come. JUCE workaround W80
        // (docs/juce-workarounds.md).
        const auto byLine = request.onLine != nullptr && answer.isGood();

        while (answer.body.size() < request.maxBytes)
        {
            const auto got = asked.read (piece.data(), byLine ? 1 : (int) piece.size());

            if (got <= 0)
                break;

            answer.body.append (piece.data(), (size_t) got);

            if (byLine && answer.body.back() == '\n')
                request.onLine (std::exchange (answer.body, {}));
        }
    }

    const juce::ScopedLock sl (lock);
    stream = nullptr;
    return cancelled ? Answer() : answer;
}

void SharingServer::cancel()
{
    const juce::ScopedLock sl (lock);
    cancelled = true;

    if (stream != nullptr)
        stream->cancel(); // ends a connection being made, a body being sent or an answer waited for
}

void SharingServer::waitToAskAgain() const
{
    // In short steps, so that a cancel ends it soon.
    for (int waited = 0; waited < waitBetween && ! cancelled; waited += 50)
        juce::Thread::sleep (std::min (50, waitBetween - waited));
}
} // namespace phazite
