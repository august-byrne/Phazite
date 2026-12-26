// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Download.h"

#include "WebStream.h"

#include <juce_cryptography/juce_cryptography.h>

#include <atomic>
#include <cstring>

namespace phazite
{
namespace
{
    constexpr int connectionTimeout = 20000; // milliseconds
    constexpr int blockSize = 65536;         // what one read of the body asks for

    bool isRedirect (int status)
    {
        return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
    }

    bool isHttps (const juce::URL& address)
    {
        return address.toString (false).startsWithIgnoreCase ("https://");
    }

    // The web's stream (JUCE's, or libcurl's on Linux), told to follow no redirect: it would follow one to http://.
    struct WebConnection final : Download::Connection
    {
        explicit WebConnection (const juce::URL& address)
            : stream (address, false)
        {
            stream.withConnectionTimeout (connectionTimeout).withNumRedirectsToFollow (0);
        }

        bool connect() override { return stream.connect (nullptr); }
        int getStatusCode() override { return stream.getStatusCode(); }
        juce::String getLocation() override { return stream.getResponseHeaders()["Location"]; } // not user text: an HTTP header's name
        juce::InputStream& getBody() override { return stream; }
        void cancel() override { stream.cancel(); }

        WebStream stream;
    };

    // The body, read a block at a time into the temporary file as SHA-256 reads it, so that the hash is of the bytes written,
    // read once. It ends at the body's end, or stops, saying why, at the cap, a cancel or a write that fails.
    class Copier final : public juce::InputStream
    {
    public:
        Copier (juce::InputStream& from, juce::OutputStream& to, const Download::Options& o, const std::atomic<bool>& c)
            : source (from),
              out (to),
              options (o),
              cancelled (c)
        {
        }

        // Fills what it is asked for unless the body ends or stops, as SHA-256 takes a short read for the end.
        int read (void* destination, int wanted) override
        {
            auto* bytes = static_cast<char*> (destination);
            int given = 0;

            while (given < wanted && (position < filled || refill()))
            {
                const auto count = juce::jmin (wanted - given, filled - position);
                std::memcpy (bytes + given, block.getData() + position, (size_t) count);
                position += count;
                given += count;
            }

            return given;
        }

        juce::int64 getTotalLength() override { return -1; }
        bool isExhausted() override { return ended && position == filled; }
        juce::int64 getPosition() override { return total - (filled - position); }
        bool setPosition (juce::int64) override { return false; }

        juce::int64 total = 0; // read from the body, and written
        Download::Problem problem = Download::Problem::none;

    private:
        juce::InputStream& source;
        juce::OutputStream& out;
        const Download::Options& options;
        const std::atomic<bool>& cancelled;
        juce::HeapBlock<char> block { blockSize };
        int position = 0, filled = 0;
        bool ended = false;

        bool refill()
        {
            if (ended)
                return false;

            const auto got = cancelled ? 0 : source.read (block.getData(), blockSize);

            // A cancelled read ends as if the body had: the cancel says which.
            if (cancelled)
                return stop (Download::Problem::cancelled);

            if (got <= 0)
                return stop (Download::Problem::none);

            total += got;

            // Never more than the cap, whatever the server sends.
            if (total > options.maxSize)
                return stop (Download::Problem::tooLarge);

            if (! out.write (block.getData(), (size_t) got))
                return stop (Download::Problem::cannotWrite);

            if (options.onProgress != nullptr && options.expectedSize > 0)
                options.onProgress ((double) total / (double) options.expectedSize);

            position = 0;
            filled = got;
            return true;
        }

        bool stop (Download::Problem why)
        {
            ended = true;
            problem = why;
            return false;
        }
    };
} // namespace

namespace
{
    std::atomic<bool> actingWithoutWeb { false };
} // namespace

bool Download::canUseWeb()
{
#if JUCE_LINUX || JUCE_BSD
    if (! CurlStream::isAvailable())
        return false;
#endif

    return ! actingWithoutWeb.load();
}

bool Download::setActingWithoutWeb (bool without)
{
    return actingWithoutWeb.exchange (without);
}

std::unique_ptr<Download::Connection> Download::openWeb (const juce::URL& address)
{
    return std::make_unique<WebConnection> (address);
}

bool Download::isAllowedRedirect (const juce::String& location)
{
    if (! location.startsWithIgnoreCase ("https://") || location.length() <= 8)
        return false;

    // An address is written in printable ASCII, other characters percent-encoded: white space, a control character or
    // anything else, anywhere in it, refuses it, as a header could hide anything behind them.
    for (auto text = location.getCharPointer(); ! text.isEmpty();)
        if (const auto c = text.getAndAdvance(); c <= 0x20 || c >= 0x7f)
            return false;

    return true;
}

void Download::cancel()
{
    const juce::ScopedLock sl (lock);
    cancelled = true;

    if (connection != nullptr)
        connection->cancel(); // stops a connect or a read that waits for the network
}

Download::Result Download::fetch (const juce::URL& url, const juce::File& to, const Options& options)
{
    const auto part = to.getSiblingFile (to.getFileName() + ".part");
    std::unique_ptr<juce::TemporaryFile> temporary;
    std::unique_ptr<juce::FileOutputStream> out;

    auto result = read (url, options,
                        [&]() -> juce::OutputStream*
                        {
                            // A stream adds to a file that is there already: one left by a download that didn't finish goes
                            // first, or nothing is read, and the stream starts at the file's start, cut there, all the same.
                            if (! part.deleteFile())
                                return nullptr;

                            temporary = std::make_unique<juce::TemporaryFile> (to, part);
                            out = std::make_unique<juce::FileOutputStream> (part);

                            if (! out->openedOk() || ! out->setPosition (0) || out->truncate().failed())
                                return nullptr;

                            return out.get();
                        });

    if (out != nullptr)
    {
        out->flush();

        if (result.arrived() && ! out->getStatus().wasOk())
            result.problem = Problem::cannotWrite;

        out = nullptr; // closed before its file moves into place or goes
    }

    if (result.arrived())
        result.file = std::move (temporary);

    return result;
}

Download::Result Download::fetchToMemory (const juce::URL& url, const Options& options)
{
    juce::MemoryOutputStream out;
    auto result = read (url, options, [&out] { return &out; });

    if (result.arrived())
        result.bytes = out.getMemoryBlock();

    return result;
}

Download::Result Download::read (const juce::URL& url, const Options& options, const SinkMaker& makeSink)
{
    jassert (options.maxSize > 0); // a download has a cap

    Result result;
    result.address = url;

    const auto stopped = [&result] (Problem why)
    {
        result.problem = why;
        return std::move (result);
    };

    const juce::ScopeGuard forget { [this]
                                    {
                                        const juce::ScopedLock sl (lock);
                                        connection = nullptr;
                                    } };
    std::unique_ptr<juce::InputStream> localFile;
    juce::InputStream* body = nullptr;

    if (url.isLocalFile())
    {
        localFile = url.getLocalFile().createInputStream();

        if (localFile == nullptr)
            return stopped (Problem::noFile);

        body = localFile.get();
    }
    else
    {
        for (int redirects = 0;; ++redirects)
        {
            if (! isHttps (result.address))
                return stopped (Problem::notHttps);

            if (cancelled)
                return stopped (Problem::cancelled);

            auto made = options.open (result.address);
            Connection* opened = made.get();

            {
                const juce::ScopedLock sl (lock);

                if (cancelled)
                    return stopped (Problem::cancelled);

                connection = std::move (made);
            }

            if (opened == nullptr || ! opened->connect())
                return stopped (cancelled ? Problem::cancelled : Problem::noConnection);

            const auto answer = opened->getStatusCode();
            result.status = answer;

            if (isRedirect (answer))
            {
                const auto location = opened->getLocation();

                if (redirects == maxRedirects || ! isAllowedRedirect (location))
                    return stopped (Problem::refusedRedirect);

                result.address = juce::URL (location);
                continue;
            }

            if (answer != 200)
                return stopped (Problem::badStatus);

            body = &opened->getBody();
            break;
        }
    }

    auto* out = makeSink();

    if (out == nullptr)
        return stopped (Problem::cannotWrite);

    Copier copier (*body, *out, options, cancelled);
    const juce::SHA256 hash (copier, -1);

    if (copier.problem != Problem::none)
        return stopped (copier.problem);

    result.size = copier.total;
    result.sha256 = hash.toHexString();
    return result;
}
} // namespace phazite
