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
    // The most of an answer that is read, a list's: about half a kilobyte for each song.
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

    std::optional<SharedLink> readLinkOf (const CommandValue& record, const juce::String& address)
    {
        SharedLink link { .id = readText (record, "id"), .page = readText (record, "page") };
        const auto ends = readTime (record, "ends");

        if (! isID (link.id) || ! isOwnAddress (link.page, address) || ! ends.has_value())
            return std::nullopt;

        link.title = toSharedText (readText (record, "title"), maxSharedTitle);
        link.version = toSharedText (readText (record, "version"), maxSharedName);
        link.made = readTime (record, "made").value_or (juce::Time());
        link.ends = *ends;

        if (const auto notes = readNumber (record, "notes"); notes.has_value())
            link.notes = (int) std::clamp<std::int64_t> (*notes, 0, 1'000'000);

        if (const auto* ready = record.find ("isReady"))
            link.isReady = ready->asBoolean().value_or (true);

        return link;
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

    SharedLinks read { .most = (int) std::clamp<std::int64_t> (*most, 0, 1'000'000) };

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
juce::String SharingServer::readSoundAddress (std::string_view json, const juce::String& serverAddress)
{
    const auto record = readRecord (json);
    const auto* upload = record.has_value() ? record->find ("upload") : nullptr;
    const auto given = upload != nullptr ? readText (*upload, "url") : juce::String();
    return isOwnAddress (given, serverAddress) ? given : juce::String();
}

//==============================================================================
juce::Result SharingServer::share (const SharedSong& song, const juce::File& sound, const std::function<void (double)>& onProgress,
                                   SharedLink& made)
{
    juce::MemoryBlock bytes;

    if (isCancelled())
        return refuse ({}); // before a large file is read for nothing

    if (! sound.loadFileAsData (bytes) || bytes.isEmpty())
        return juce::Result::fail (words::downloads::noFile (sound.getFullPathName()));

    if (bytes.getSize() > maxSoundBytes)
        return juce::Result::fail (songWords::tooLong ((int) (maxSharedSeconds / 60.0)));

    const auto written = writeSong (song, juce::Time::getCurrentTime(), (juce::int64) bytes.getSize(), juce::SHA256 (bytes).toHexString());
    const auto answer = ask ({ .address = getLinkAddress(),
                               .method = "POST", // not user text: HTTP's
                               .body = juce::MemoryBlock (written.data(), written.size()),
                               .bodyType = "application/json" }); // not user text: a kind of file

    if (! answer.isGood())
        return refuse (answer);

    const auto link = readLink (answer.body, address);

    if (! link.has_value())
        return refuse (answer);

    made = *link;
    made.title = song.title;
    made.version = song.version;
    made.made = juce::Time::getCurrentTime();
    made.notes = 0;
    made.isReady = false;

    const auto place = readSoundAddress (answer.body, address);
    const auto sent = place.isNotEmpty() ? sendSound (made.id, place, std::move (bytes), onProgress) : refuse (answer);
    made.isReady = sent.wasOk();
    return sent;
}

juce::Result SharingServer::sendSound (const juce::String& id, const juce::String& place, juce::MemoryBlock sound,
                                       const std::function<void (double)>& onProgress)
{
    // not user text in the block below: HTTP's own words
    const Request sending { .address = place,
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
        const auto state = ask ({ .address = getLinkAddress (id) });

        if (state.isGood())
        {
            if (const auto link = readLink (state.body, address); link.has_value() && link->isReady)
                return juce::Result::ok();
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

juce::Result SharingServer::stopSharing (const juce::String& id)
{
    const auto answer = ask ({ .address = getLinkAddress (id), .method = "DELETE" }); // not user text: HTTP's
    return answer.isGood() || answer.status == 404 ? juce::Result::ok() : refuse (answer);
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
