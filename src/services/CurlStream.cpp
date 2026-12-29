// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CurlStream.h"

#include "ChatFormats.h"

#include <algorithm>
#include <cstring>
#include <curl/curl.h>
#include <dlfcn.h>
#include <string>
#include <string_view>
#include <sys/socket.h>

namespace phazite
{
namespace
{
    // One wait for the network, in milliseconds, which what comes, a cancel and libcurl's own timers end sooner.
    constexpr int longestWait = 1000;

    // What JUCE's stream calls itself on the other systems, so that a server learns no more of who asks here.
    constexpr const char* userAgent = "juce"; // not user text: a request's header

    // libcurl's functions, each found by its name in the system's library. Never closed: a thread of libcurl's that looks up a
    // name can outlast the request that was cancelled meanwhile, and Phazite. So not a juce::DynamicLibrary, which would be a
    // leak to JUCE's leak detector.
    // not user text in the block below: the library's names
    struct Curl
    {
        bool isLoaded = false;
        decltype (&::curl_easy_init) easyInit = nullptr;
        decltype (&::curl_easy_setopt) easySet = nullptr;
        decltype (&::curl_easy_cleanup) easyCleanUp = nullptr;
        decltype (&::curl_multi_init) multiInit = nullptr;
        decltype (&::curl_multi_add_handle) multiAdd = nullptr;
        decltype (&::curl_multi_remove_handle) multiRemove = nullptr;
        decltype (&::curl_multi_perform) multiPerform = nullptr;
        decltype (&::curl_multi_poll) multiPoll = nullptr;
        decltype (&::curl_multi_wakeup) multiWakeUp = nullptr;
        decltype (&::curl_multi_cleanup) multiCleanUp = nullptr;
        decltype (&::curl_slist_append) listAppend = nullptr;
        decltype (&::curl_slist_free_all) listFree = nullptr;

        static const Curl& get()
        {
            static const auto& curl = *new Curl();
            return curl;
        }

    private:
        void* library = nullptr;

        Curl()
        {
            decltype (&::curl_global_init) globalInit = nullptr;

            // The one built with OpenSSL, or Debian's with GnuTLS, which much of its desktop uses.
            for (const auto* name : { "libcurl.so.4", "libcurl-gnutls.so.4" })
                if (library == nullptr)
                    library = dlopen (name, RTLD_LOCAL | RTLD_NOW);

            isLoaded = library != nullptr && find (globalInit, "curl_global_init") && find (easyInit, "curl_easy_init")
                       && find (easySet, "curl_easy_setopt") && find (easyCleanUp, "curl_easy_cleanup")
                       && find (multiInit, "curl_multi_init") && find (multiAdd, "curl_multi_add_handle")
                       && find (multiRemove, "curl_multi_remove_handle") && find (multiPerform, "curl_multi_perform")
                       && find (multiPoll, "curl_multi_poll") && find (multiWakeUp, "curl_multi_wakeup")
                       && find (multiCleanUp, "curl_multi_cleanup") && find (listAppend, "curl_slist_append")
                       && find (listFree, "curl_slist_free_all") && globalInit (CURL_GLOBAL_DEFAULT) == CURLE_OK;
        }

        template <typename Function>
        bool find (Function& function, const char* name)
        {
            function = reinterpret_cast<Function> (dlsym (library, name));
            return function != nullptr;
        }
    };
} // namespace

// The request as libcurl makes it, and what has come of its answer. The thread that reads alone uses it, but for wakeUp().
struct CurlStream::Transfer
{
    explicit Transfer (const Curl& c)
        : curl (c),
          multi (curl.multiInit()),
          easy (curl.easyInit())
    {
    }

    ~Transfer()
    {
        if (isAdded)
            curl.multiRemove (multi, easy);

        if (easy != nullptr)
            curl.easyCleanUp (easy);

        if (multi != nullptr)
            curl.multiCleanUp (multi);

        curl.listFree (requestHeaders);
    }

    Transfer (const Transfer&) = delete;
    Transfer& operator= (const Transfer&) = delete;

    bool begin (const juce::URL& url, const juce::String& method, const juce::String& extraHeaders, int timeout)
    {
        const auto address = url.toString (true);

        // not user text in the block below: addresses' schemes and a request's headers
        if (multi == nullptr || easy == nullptr || isAdded
            || (! address.startsWithIgnoreCase ("https://") && ! address.startsWithIgnoreCase ("http://")))
            return false;

        // The body goes at once, rather than once the server has said that it takes one that long.
        const juce::String atOnce ("Expect:"); // not user text: a request's header, taken off
        for (const auto& line : juce::StringArray::fromLines (extraHeaders + "\n" + atOnce))
            if (line.isNotEmpty())
                requestHeaders = curl.listAppend (requestHeaders, line.toRawUTF8());

        // Not libcurl's signals, which are the whole program's; and no redirect. The server's certificate and its name are
        // checked, as libcurl does by itself.
        auto isSet = set (CURLOPT_URL, address.toRawUTF8()) && set (CURLOPT_HTTPHEADER, requestHeaders)
                     && set (CURLOPT_USERAGENT, userAgent) && set (CURLOPT_NOSIGNAL, 1L) && set (CURLOPT_FOLLOWLOCATION, 0L)
                     && set (CURLOPT_SUPPRESS_CONNECT_HEADERS, 1L) && set (CURLOPT_WRITEFUNCTION, &Transfer::takeBody)
                     && set (CURLOPT_WRITEDATA, (void*) this) && set (CURLOPT_HEADERFUNCTION, &Transfer::takeHeader)
                     && set (CURLOPT_HEADERDATA, (void*) this) && set (CURLOPT_OPENSOCKETFUNCTION, &Transfer::makeSocket)
                     && set (CURLOPT_XFERINFOFUNCTION, &Transfer::takeProgress) && set (CURLOPT_XFERINFODATA, (void*) this)
                     && set (CURLOPT_NOPROGRESS, 0L);

        // A name still being looked up isn't waited for as this goes; a libcurl older than 7.87 waits.
#if LIBCURL_VERSION_NUM >= 0x075700
        set (CURLOPT_QUICK_EXIT, 1L);
#endif

        body = url.getPostDataAsMemoryBlock(); // which libcurl reads where it is

        if (! body.isEmpty())
            isSet = isSet && set (CURLOPT_POST, 1L) && set (CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t) body.getSize())
                    && set (CURLOPT_POSTFIELDS, static_cast<const char*> (body.getData()));

        if (method.isNotEmpty())
            isSet = isSet && set (CURLOPT_CUSTOMREQUEST, method.toRawUTF8()); // which libcurl keeps a copy of

        // Then less than a byte a second for as long.
        if (timeout > 0)
            isSet = isSet && set (CURLOPT_CONNECTTIMEOUT_MS, (long) timeout) && set (CURLOPT_LOW_SPEED_LIMIT, 1L)
                    && set (CURLOPT_LOW_SPEED_TIME, ((long) timeout + 999) / 1000);

        // A server on this computer is asked itself, whatever proxy the environment names.
        if (isOnThisComputer (address))
            isSet = isSet && set (CURLOPT_PROXY, "");

        isAdded = isSet && curl.multiAdd (multi, easy) == CURLM_OK;
        return isAdded;
    }

    // Waits for the network, or for wakeUp(), and takes what has come. False once the request has ended.
    bool goOn()
    {
        int running = 0;
        hasEnded = hasEnded || curl.multiPoll (multi, nullptr, 0, longestWait, nullptr) != CURLM_OK
                   || curl.multiPerform (multi, &running) != CURLM_OK || running == 0;
        return ! hasEnded;
    }

    // Any thread: ends a wait under way, or the next.
    void wakeUp()
    {
        if (multi != nullptr)
            curl.multiWakeUp (multi);
    }

    const Curl& curl;
    CURLM* const multi;
    CURL* const easy;
    curl_slist* requestHeaders = nullptr;
    juce::MemoryBlock body;
    int numSent = 0; // of the body
    bool isAdded = false, hasEnded = false;

    int status = 0;
    bool headersIn = false;
    juce::StringPairArray headers;
    std::string came;   // of the body
    size_t numRead = 0; // of what came

private:
    template <typename Value>
    bool set (CURLoption option, Value value)
    {
        return curl.easySet (easy, option, value) == CURLE_OK;
    }

    // A connection's socket, which the plug-ins' helpers that Phazite starts meanwhile don't get too, as they would get
    // libcurl's own: a request cancelled then lived on for its server, a model on this computer writing its answer to nobody.
    static curl_socket_t makeSocket (void*, curlsocktype, curl_sockaddr* address)
    {
        return ::socket (address->family, address->socktype | SOCK_CLOEXEC, address->protocol);
    }

    static int takeProgress (void* transfer, curl_off_t, curl_off_t, curl_off_t, curl_off_t sent)
    {
        auto& self = *static_cast<Transfer*> (transfer);
        self.numSent = (int) std::clamp<curl_off_t> (sent, self.numSent, (curl_off_t) self.body.getSize());
        return 0; // go on
    }

    static size_t takeBody (char* bytes, size_t size, size_t count, void* transfer)
    {
        static_cast<Transfer*> (transfer)->came.append (bytes, size * count);
        return size * count;
    }

    // A line of an answer's headers, whole: its status first, an empty one last. An answer that only says to go on (100) comes
    // before the one that counts.
    static size_t takeHeader (char* bytes, size_t size, size_t count, void* transfer)
    {
        auto& self = *static_cast<Transfer*> (transfer);
        const auto line = juce::String::fromUTF8 (bytes, (int) (size * count)).trimEnd();

        // not user text in the block below: how HTTP writes its answers
        if (line.startsWith ("HTTP/"))
        {
            self.headers.clear();
            self.status = line.fromFirstOccurrenceOf (" ", false, false).getIntValue();
        }
        else if (line.isEmpty())
        {
            self.headersIn = self.status >= 200;
        }
        else
        {
            self.headers.set (line.upToFirstOccurrenceOf (":", false, false).trim(), line.fromFirstOccurrenceOf (":", false, false).trim());
        }

        return size * count;
    }
};

bool CurlStream::isAvailable()
{
    return Curl::get().isLoaded;
}

CurlStream::CurlStream (const juce::URL& address, bool addParametersToRequestBody)
    : url (address)
{
    jassertquiet (! addParametersToRequestBody);

    if (isAvailable())
        transfer = std::make_unique<Transfer> (Curl::get());
}

CurlStream::~CurlStream() = default;

CurlStream& CurlStream::withExtraHeaders (const juce::String& headers)
{
    extraHeaders = headers;
    return *this;
}

CurlStream& CurlStream::withCustomRequestCommand (const juce::String& command)
{
    method = command;
    return *this;
}

CurlStream& CurlStream::withConnectionTimeout (int milliseconds)
{
    timeout = milliseconds;
    return *this;
}

CurlStream& CurlStream::withNumRedirectsToFollow (int none)
{
    jassertquiet (none == 0);
    return *this;
}

bool CurlStream::connect (Listener* listener)
{
    if (transfer == nullptr || cancelled || ! transfer->begin (url, method, extraHeaders, timeout))
        return false;

    int numTold = 0;

    while (! cancelled && ! transfer->headersIn && transfer->goOn())
    {
        if (listener == nullptr || transfer->numSent == numTold)
            continue;

        numTold = transfer->numSent;

        if (! listener->postDataSendProgress (*this, numTold, (int) transfer->body.getSize()))
            cancel();
    }

    return ! cancelled && transfer->headersIn;
}

int CurlStream::getStatusCode() const noexcept
{
    return transfer != nullptr ? transfer->status : 0;
}

juce::StringPairArray CurlStream::getResponseHeaders() const
{
    return transfer != nullptr ? transfer->headers : juce::StringPairArray();
}

void CurlStream::cancel()
{
    cancelled = true;

    if (transfer != nullptr)
        transfer->wakeUp();
}

int CurlStream::read (void* destination, int wanted)
{
    if (transfer == nullptr || ! transfer->headersIn)
        return 0;

    auto& came = transfer->came;
    auto& numRead = transfer->numRead;
    int given = 0;

    while (given < wanted && ! cancelled)
    {
        if (numRead == came.size())
        {
            came.clear();
            numRead = 0;

            if (! transfer->goOn() && came.empty())
                break;
        }

        const auto count = std::min (came.size() - numRead, (size_t) (wanted - given));
        std::memcpy (static_cast<char*> (destination) + given, came.data() + numRead, count);
        numRead += count;
        given += (int) count;
    }

    position += given;
    return given;
}

bool CurlStream::isExhausted()
{
    return cancelled || transfer == nullptr || (transfer->hasEnded && transfer->numRead == transfer->came.size());
}
} // namespace phazite
