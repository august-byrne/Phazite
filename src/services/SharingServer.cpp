// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SharingServer.h"

#include "model/base/Utf8.h"
#include "model/commands/CommandValue.h"
#include "model/engine/AppInfo.h"

#include <juce_cryptography/juce_cryptography.h>

#include <PhaziteText/player-project.h>
#include <PhaziteText/services.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::services;
namespace songWords = ::phazite::text::player::project::sharing;

namespace
{
    // The most of an answer that is read, a list's: about half a kilobyte for each mix of each song.
    constexpr size_t maxAnswerBytes = 1024 * 1024;

    // The most of a sound that the server takes.
    constexpr size_t maxSoundBytes = 95'000'000;

    // How often a sound is sent before Phazite gives up.
    constexpr int maxTries = 3;

    // not user text in the block below: the server's own words, and HTTP's
    std::optional<CommandValue> readRecord (std::string_view json)
    {
        auto read = readJson (json, { .maxBytes = maxAnswerBytes, .maxDepth = 8, .maxMembers = 64, .maxItems = 100'000 }).value;
        return read.has_value() && read->isRecord() ? std::move (read) : std::nullopt;
    }

    juce::String readText (const CommandValue& record, const char* name)
    {
        const auto* found = record.find (name);
        return found != nullptr ? found->asText().value_or (juce::String()) : juce::String();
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

        const auto* ready = record.find ("isReady");
        return SharedMix { .number = *number,
                           .title = toSharedText (readText (record, "title"), maxSharedTitle),
                           .version = toSharedText (readText (record, "version"), maxSharedName),
                           .made = readTime (record, "made").value_or (juce::Time()),
                           .ends = *ends,
                           .isReady = ready == nullptr || ready->asBoolean().value_or (true) };
    }

    // The mixes a record has, the newest first, or none where one of them can't be read.
    std::vector<SharedMix> readMixes (const CommandValue& record)
    {
        std::vector<SharedMix> mixes;

        if (const auto* list = record.find ("mixes"); list != nullptr && list->isList())
            for (int i = 0; i < list->size(); ++i)
            {
                auto mix = readMix ((*list)[i]);

                if (! mix.has_value())
                    return {};

                mixes.push_back (*std::move (mix));
            }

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

    // not user text in the block below: HTTP's own words
    juce::String writeHeaders (const juce::String& key, const juce::String& bodyType)
    {
        juce::String headers;
        headers << "Authorization: Bearer " << key << "\r\nUser-Agent: Phazite/" << getVersionString();

        if (bodyType.isNotEmpty())
            headers << "\r\nContent-Type: " << bodyType;

        return headers;
    }
} // namespace

// not user text in the block below: HTTP's own words
struct SharingServer::Request
{
    juce::String address {}, method { "GET" };
    juce::MemoryBlock body {};
    juce::String bodyType {};
    std::function<void (double)> onProgress {};
};

struct SharingServer::Answer
{
    int status = 0; // 0 where none came
    std::string body {};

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
        // Those that are heard: one that still waited for its sound went as this one was sent.
        for (const auto& mix : known->mixes)
            if (mix.isReady && sent.findMix (mix.number) == nullptr)
                link.mixes.push_back (mix);

        link.notes = known->notes;
        link.openNotes = known->openNotes;
        links.erase (known);
    }

    if (mostMixes > 0 && (int) link.mixes.size() > mostMixes)
        link.mixes.resize ((size_t) mostMixes);

    links.insert (links.begin(), std::move (link));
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
std::string SharingServer::writeSong (const SharedSong& song, juce::Time today, juce::int64 soundBytes, const juce::String& soundHash)
{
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

    auto sound = CommandValue::makeRecord();
    sound.set ("bytes", (std::int64_t) soundBytes);
    sound.set ("sha256", soundHash);

    auto whole = CommandValue::makeRecord();
    whole.set ("title", song.title);
    whole.set ("version", std::move (version));
    whole.set ("seconds", std::round (song.seconds * 10000.0) / 10000.0);
    whole.set ("bars", std::move (bars));
    whole.set ("sections", std::move (sections));
    whole.set ("waveform", juce::Base64::toBase64 (song.waveform.data(), song.waveform.size()));
    whole.set ("sound", std::move (sound));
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
    const auto most = record.has_value() ? readNumber (*record, "most") : std::nullopt;
    const auto* links = record.has_value() ? record->find ("links") : nullptr;

    if (! most.has_value() || links == nullptr || ! links->isList())
        return std::nullopt;

    SharedLinks read { .most = (int) std::clamp<std::int64_t> (*most, 0, 1'000'000),
                       .mostMixes = readCount (*record, "mostMixes").value_or (0) };

    for (int i = 0; i < links->size(); ++i)
    {
        auto link = readLinkOf ((*links)[i], serverAddress);

        if (! link.has_value())
            return std::nullopt;

        read.links.push_back (*std::move (link));
    }

    return read;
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
std::optional<SharingServer::MadeMix> SharingServer::readMade (std::string_view json, const juce::String& serverAddress)
{
    const auto record = readRecord (json);
    auto link = record.has_value() ? readLinkAlone (*record, serverAddress) : std::nullopt;
    const auto number = record.has_value() ? readMixNumber (*record, "mix") : std::nullopt;

    if (! link.has_value() || ! number.has_value())
        return std::nullopt;

    link->mixes = { { .number = *number, .ends = link->ends, .isReady = false } };
    const auto* upload = record->find ("upload");
    const auto given = upload != nullptr ? readText (*upload, "url") : juce::String();
    return MadeMix { .link = *std::move (link), .soundAddress = isOwnAddress (given, serverAddress) ? given : juce::String() };
}

//==============================================================================
juce::Result SharingServer::share (const SharedSong& song, const juce::File& sound, const juce::String& onLink,
                                   const std::function<void (double)>& onProgress, SharedLink& made)
{
    juce::MemoryBlock bytes;

    if (isCancelled())
        return refuse ({}); // before a large file is read for nothing

    if (! sound.loadFileAsData (bytes) || bytes.isEmpty())
        return juce::Result::fail (words::downloads::noFile (sound.getFullPathName()));

    if (bytes.getSize() > maxSoundBytes)
        return juce::Result::fail (songWords::tooLong ((int) (maxSharedSeconds / 60.0)));

    const auto written = writeSong (song, juce::Time::getCurrentTime(), (juce::int64) bytes.getSize(), juce::SHA256 (bytes).toHexString());
    const auto answer = ask ({ .address = getLinkAddress (onLink) + (onLink.isEmpty() ? "" : "/mixes"), // not user text: an address
                               .method = "POST",                                                        // not user text: HTTP's
                               .body = juce::MemoryBlock (written.data(), written.size()),
                               .bodyType = "application/json" }); // not user text: a kind of file

    if (! answer.isGood())
        return refuse (answer);

    const auto read = readMade (answer.body, address);

    if (! read.has_value())
        return refuse (answer);

    made = read->link;
    auto& mix = made.mixes.front();
    mix.title = song.title;
    mix.version = song.version;
    mix.made = juce::Time::getCurrentTime();
    const auto sent = read->soundAddress.isNotEmpty() ? sendSound (*read, std::move (bytes), onProgress) : refuse (answer);
    mix.isReady = sent.wasOk();
    return sent;
}

juce::Result SharingServer::sendSound (const MadeMix& made, juce::MemoryBlock sound, const std::function<void (double)>& onProgress)
{
    // not user text in the block below: HTTP's own words
    const Request sending { .address = made.soundAddress,
                            .method = "PUT",
                            .body = std::move (sound),
                            .bodyType = "audio/mp4",
                            .onProgress = onProgress };

    for (int tries = 1;; ++tries)
    {
        const auto answer = ask (sending);

        if (answer.isGood())
            return juce::Result::ok();

        if (! answer.isTrouble() || tries == maxTries || isCancelled())
            return refuse (answer);

        // It may be there all the same, only its answer lost.
        waitToAskAgain();
        const auto state = ask ({ .address = getLinkAddress (made.link.id) });

        if (state.isGood())
        {
            if (const auto link = readLink (state.body, address); link.has_value())
            {
                const auto* mix = link->findMix (made.link.mixes.front().number);

                if (mix == nullptr)
                    return juce::Result::fail (words::sharing::linkGone);

                if (mix->isReady)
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

    // The server's own word for why, each of which is one its README lists.
    const auto record = readRecord (answer.body);
    const auto why = record.has_value() ? readText (*record, "error") : juce::String(); // not user text: a name in its answer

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

    if (answer.status == 413)
        return juce::Result::fail (songWords::tooLong ((int) (maxSharedSeconds / 60.0)));

    if (answer.status == 429 || answer.isTrouble())
        return juce::Result::fail (words::sharing::busy (server, answer.status));

    return juce::Result::fail (words::sharing::notUnderstood (server, answer.status));
}

SharingServer::Answer SharingServer::ask (const Request& request)
{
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
        .withExtraHeaders (writeHeaders (key, request.bodyType))
        .withConnectionTimeout (timeout)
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
        std::array<char, 8192> piece;

        while (answer.body.size() < maxAnswerBytes)
        {
            const auto got = asked.read (piece.data(), (int) piece.size());

            if (got <= 0)
                break;

            answer.body.append (piece.data(), (size_t) got);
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
