// SPDX-License-Identifier: AGPL-3.0-or-later
// One request to a model's server (ChatFormats.h makes it), its answer handed on as it comes: over the system's own HTTP and
// HTTPS (WebStream.h), following no redirect, as one could carry the key elsewhere; where there is none (a Linux without
// libcurl), over a plain socket, HTTP alone. It blocks on its caller's thread and starts none; another thread may cancel it.
// What the answer means is ChatFormats.h's, and nothing here is logged.
#pragma once

#include "services/ChatFormats.h"
#include "services/WebStream.h"

#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace phazite
{
class ChatExchange
{
public:
    struct Result
    {
        int status = 0;             // the answer's, or 0 if none came
        std::string body {};        // a 200's where nothing takes its pieces, at most maxBodyBytes; another's, at most maxErrorBytes
        juce::String retryAfter {}; // its Retry-After header
        bool whole = true;          // false where the body was cut at its most
    };

    // Takes a piece of an answer as it comes, cut anywhere, and says whether to read on.
    using TakePiece = std::function<bool (std::string_view)>;

    ChatExchange() = default;

    // Sends it and waits for its answer, at most `timeout` milliseconds for each step (the connection, then each piece of the
    // answer). A 200's body goes to TakePiece where one is given. Once cancelled, it gives what it had.
    Result run (const ChatHttpRequest&, int timeout, const TakePiece& = {});

    // Ends the request under way, and every one after: any thread. Over a plain socket, a server still being looked for is
    // waited for first: as long as the system takes to look up its name, then some seconds for each address that has.
    void cancel();
    bool isCancelled() const noexcept { return cancelled.load(); }

    static constexpr size_t maxBodyBytes = 8 * 1024 * 1024, maxErrorBytes = 64 * 1024;

private:
    juce::CriticalSection lock;
    std::unique_ptr<WebStream> stream; // while it reads one; set and reset under lock
    std::atomic<bool> cancelled { false };

    void runOverWeb (const ChatHttpRequest&, int timeout, const TakePiece&, Result&);
    void runOverSocket (const ChatHttpRequest&, int timeout, const TakePiece&, Result&);

    JUCE_DECLARE_NON_COPYABLE (ChatExchange)
};
} // namespace phazite
