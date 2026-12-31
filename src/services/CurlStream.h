// SPDX-License-Identifier: AGPL-3.0-or-later
// One request of the web's on Linux, over the system's own libcurl: HTTP and HTTPS, with the certificates the system trusts
// and the proxies the environment names (https_proxy and the others). It has those names of juce::WebInputStream that
// Phazite's requests use, which are made with JUCE's stream on the other systems (WebStream.h). JUCE's own over libcurl isn't
// used, as one cancelled while it connects waits on for as long as its limit is: JUCE workaround W90
// (docs/juce-workarounds.md). libcurl is opened as it is first asked for, not linked, so that Phazite starts where it isn't
// installed, and has no web then (isAvailable()). One thread makes a stream, connects it and reads it; any other may cancel
// it while it lives.
#pragma once

#include <juce_core/juce_core.h>

#include <atomic>
#include <memory>

namespace phazite
{
class CurlStream final : public juce::InputStream
{
public:
    // Whether the system has a libcurl that can do this (7.68 or newer). Any thread.
    static bool isAvailable();

    // A GET of the address with its parameters, or a POST of what the URL has to post (withPOSTData()).
    CurlStream (const juce::URL&, bool addParametersToRequestBody);
    ~CurlStream() override;

    // Another method than those (PUT, DELETE), with the same body or none; how long the connection may take, and then each
    // wait for more of the answer; and no redirect is followed.
    CurlStream& withExtraHeaders (const juce::String&);
    CurlStream& withCustomRequestCommand (const juce::String& method);
    CurlStream& withConnectionTimeout (int milliseconds);
    CurlStream& withNumRedirectsToFollow (int none);

    // Told how much of the body has gone, on the thread that connects, and says whether to go on.
    class Listener
    {
    public:
        virtual ~Listener() = default;
        virtual bool postDataSendProgress (CurlStream&, int bytesSent, int totalBytes) = 0;
    };

    // Sends the request and waits for the answer's headers: false if none came.
    bool connect (Listener*);
    int getStatusCode() const noexcept;
    juce::StringPairArray getResponseHeaders() const;

    // Ends the request: a connect() or a read() that waits comes back at once, the read with what it had by then, and every
    // one after with nothing.
    void cancel();

    // The answer's body: a read waits for all it asks for, or for the body's end.
    int read (void* destination, int wanted) override;
    bool isExhausted() override;
    juce::int64 getPosition() override { return position; }
    juce::int64 getTotalLength() override { return -1; }
    bool setPosition (juce::int64) override { return false; }

private:
    struct Transfer;

    const juce::URL url;
    juce::String extraHeaders, method;
    int timeout = 0; // milliseconds; 0: libcurl's own for the connection, and none for the answer
    juce::int64 position = 0;
    std::atomic<bool> cancelled { false };
    std::unique_ptr<Transfer> transfer; // none without a libcurl

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CurlStream)
};
} // namespace phazite
