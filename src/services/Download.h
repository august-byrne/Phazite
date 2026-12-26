// SPDX-License-Identifier: AGPL-3.0-or-later
// One download, as the sound pack (services/SoundPack.h) and the update check (services/Updates.h) make theirs: an address
// read over HTTPS only, redirects followed here, to HTTPS only and no more than maxRedirects of them, never more bytes than a
// cap, hashed with SHA-256 as the bytes arrive, into a temporary file beside the file it is for (fetch()) or, for something
// small, into memory (fetchToMemory()). It blocks on its caller's thread and starts none; another thread may cancel it. A
// local file's address (as tests give them) is read as it is. What a caller does with what arrived (its size and hash
// checked against what it expects, the file moved into place or unpacked) is the caller's.
#pragma once

#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>
#include <memory>

namespace phazite
{
class Download
{
public:
    // What one address answered, without following a redirect. Phazite's own is the web's stream (openWeb(), WebStream.h);
    // tests give stand-ins.
    struct Connection
    {
        virtual ~Connection() = default;
        virtual bool connect() = 0; // blocks until the answer's headers are in: false if none came
        virtual int getStatusCode() = 0;
        virtual juce::String getLocation() = 0;   // a redirect's Location header
        virtual juce::InputStream& getBody() = 0; // once connected
        virtual void cancel() = 0;                // from another thread: a connect() or a read that waits returns
    };

    using Opener = std::function<std::unique_ptr<Connection> (const juce::URL&)>;
    static std::unique_ptr<Connection> openWeb (const juce::URL&);

    // Whether Phazite reaches the web over HTTPS here: everywhere but on a Linux without libcurl (CurlStream.h).
    static bool canUseWeb();

    // For tests: while set, canUseWeb() answers as it does there, on every system, so that what Phazite shows and does there is
    // tested where the tests run. Returns what was set before.
    static bool setActingWithoutWeb (bool);

    // GitHub's downloads take one.
    static constexpr int maxRedirects = 5;

    // Whether a redirect may be followed: to HTTPS only, never from HTTPS to HTTP, nor to an address without its host, nor
    // to one with white space, a control character or anything but printable ASCII anywhere in it.
    static bool isAllowedRedirect (const juce::String& location);

    struct Options
    {
        juce::int64 maxSize = 0;                    // more than this stops it, and what arrived goes
        juce::int64 expectedSize = 0;               // for the progress; none: 0
        std::function<void (double)> onProgress {}; // after each read, from 0 to 1 of expectedSize, on the caller's thread
        Opener open = openWeb;
    };

    // Why a download didn't arrive whole, if it didn't.
    enum class Problem
    {
        none,
        cancelled,       // cancel()
        noFile,          // a local file's address names no file
        notHttps,        // the address isn't HTTPS
        noConnection,    // no answer came
        refusedRedirect, // a redirect to anything but HTTPS, or one more than maxRedirects
        badStatus,       // an answer other than 200 or a redirect: Result::status
        tooLarge,        // more than Options::maxSize arrived
        cannotWrite      // the temporary file couldn't be made (one left there couldn't go) or written
    };

    struct Result
    {
        Problem problem = Problem::none;
        juce::URL address {}; // where it was read from in the end, or where it stopped
        int status = 0;       // the last answer's status (200 when it arrived, a redirect's where one was refused); 0 if none came

        // What arrived, all of it: fetch()'s temporary file, beside the file it is for (its name and ".part"), which goes
        // with this unless overwriteTargetFileWithTemporary() moves it there first, or fetchToMemory()'s bytes; its size; its
        // SHA-256, in lowercase hexadecimal. Nothing if it didn't arrive.
        std::unique_ptr<juce::TemporaryFile> file;
        juce::MemoryBlock bytes {};
        juce::int64 size = 0;
        juce::String sha256 {};

        bool arrived() const noexcept { return problem == Problem::none; }
    };

    Download() = default;

    // Reads the address into a temporary file beside `to` (whose folder must exist), as the options say. A file there
    // already (left by a download that didn't finish) goes first; if it can't, nothing is read (cannotWrite). Once
    // cancelled, it reads nothing more.
    Result fetch (const juce::URL&, const juce::File& to, const Options&);

    // The same into memory, for something small: no more than the options' cap is ever held.
    Result fetchToMemory (const juce::URL&, const Options&);

    // Stops a fetch under way, and every one after: any thread.
    void cancel();

private:
    // Where the body goes, made once the answer is the body: none if it can't be.
    using SinkMaker = std::function<juce::OutputStream*()>;

    // The address read into a sink, its redirects followed: both fetches'.
    Result read (const juce::URL&, const Options&, const SinkMaker&);

    juce::CriticalSection lock;
    std::unique_ptr<Connection> connection; // while it reads one; set and reset under lock
    std::atomic<bool> cancelled { false };

    JUCE_DECLARE_NON_COPYABLE (Download)
};
} // namespace phazite
