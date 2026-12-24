// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AiControl.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>

#if ! JUCE_WINDOWS
 #include <fcntl.h>
 #include <sys/stat.h>
 #include <unistd.h>
#endif

#include <PhaziteText/services.h>

namespace phazite
{
namespace words = ::phazite::text::services::aiControl;

namespace
{
    constexpr int tokenDigits = 64;
    constexpr juce::int64 maxTokenFileBytes = 1024;

    bool isToken (const juce::String& text)
    {
        return text.length() == tokenDigits && text.containsOnly ("0123456789abcdef");
    }
} // namespace

//==============================================================================
// A call of a tool: posted to the message thread, begun there unless it was answered first (by the wait's end or a stop),
// answered once.
struct AiControl::Call
{
    enum class Stage
    {
        waiting,
        running,
        answered
    };

    std::mutex lock;
    std::condition_variable answeredOrNot;
    Stage stage = Stage::waiting;
    CommandResult result;

    // Whether it may run: not where it was answered already, which leaves it never run.
    bool begin()
    {
        const std::lock_guard held (lock);

        if (stage != Stage::waiting)
            return false;

        stage = Stage::running;
        return true;
    }

    void answer (CommandResult given)
    {
        {
            const std::lock_guard held (lock);

            if (stage == Stage::answered)
                return;

            stage = Stage::answered;
            result = std::move (given);
        }

        answeredOrNot.notify_all();
    }

    // Its result, or, after the time, a failure, which its result coming later doesn't change.
    CommandResult wait (int milliseconds)
    {
        std::unique_lock held (lock);

        if (! answeredOrNot.wait_for (held, std::chrono::milliseconds (milliseconds), [this] { return stage == Stage::answered; }))
        {
            stage = Stage::answered;
            result = CommandResult::failure (words::noAnswer);
        }

        return result;
    }
};

//==============================================================================
AiControl::AiControl (Settings& s, CommandRegistry& r, juce::File f)
    : settings (s),
      registry (r),
      folder (std::move (f)),
      mcp ([this] { return getTools(); }, [this] (const AiClient& client, const AiTool& tool, const CommandValue& arguments)
           { return callFromRequest (client, tool, arguments); }, [this] (const AiClient& client) { endedFromRequest (client); }),
      http ([this] (const HttpRequest& request) { return mcp.handle (request); }, {},
            [this] (const HttpRequest& head) { return mcp.checkHead (head); })
{
    JUCE_ASSERT_MESSAGE_THREAD

    readToken();
    portSetting = juce::roundToInt (settings.get (Settings::aiControlPort));
    makeTools();
    settings.addListener (this);
    registry.addListener (this);
    follow();
}

AiControl::~AiControl()
{
    registry.removeListener (this);
    settings.removeListener (this);
    *alive = false; // what it posted, and what the threads post until they end, doesn't run

    {
        const std::lock_guard held (callsLock);
        refusingCalls = true;
    }

    failCalls();
    http.stop();
}

juce::File AiControl::getTokenFile (const juce::File& tokenFolder)
{
    return tokenFolder.getChildFile ("ai-control-token.txt"); // not user text: a file's name
}

juce::String AiControl::getAddress() const
{
    // not user text: the server's address
    return state == State::listening ? "http://127.0.0.1:" + juce::String (listeningPort) + McpServer::path : juce::String();
}

juce::String AiControl::getToken() const
{
    return token;
}

void AiControl::makeNewToken()
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (! renewToken())
    {
        failForToken();
        return;
    }

    follow(); // where it had stopped for want of a token, it may listen now
    tellChanged();
}

bool AiControl::renewToken()
{
    token = makeSecretHex (tokenDigits);
    tokenNotStored = ! writeToken (token);

    if (tokenNotStored)
        token = {}; // never handed out (Copy Setup) or taken: it would be lost as Phazite next opens

    mcp.setToken (token);
    return ! tokenNotStored;
}

void AiControl::failForToken()
{
    stop();
    state = State::failed;
    whyNot = words::tokenNotSaved (getTokenFile (folder).getFullPathName());
    tellChanged();
}

int AiControl::countCallsWaiting()
{
    const std::lock_guard held (callsLock);
    return (int) calls.size();
}

// not user text in the block below: an MCP client's settings' names
juce::String AiControl::getClientSetup() const
{
    const auto port = state == State::listening ? listeningPort : juce::roundToInt (settings.get (Settings::aiControlPort));

    auto headers = CommandValue::makeRecord();
    headers.set ("Authorization", "Bearer " + token);

    auto server = CommandValue::makeRecord();
    server.set ("type", "http");
    server.set ("url", "http://127.0.0.1:" + juce::String (port) + McpServer::path);
    server.set ("headers", std::move (headers));

    auto servers = CommandValue::makeRecord();
    servers.set ("phazite", std::move (server));

    auto setup = CommandValue::makeRecord();
    setup.set ("mcpServers", std::move (servers));
    const auto json = writeJson (setup);
    return juce::String::fromUTF8 (json.data(), (int) json.size());
}

void AiControl::addListener (Listener* listener)
{
    listeners.add (listener);
}

void AiControl::removeListener (Listener* listener)
{
    listeners.remove (listener);
}

std::shared_ptr<const std::vector<AiTool>> AiControl::getTools() const
{
    const std::lock_guard held (toolsLock);
    return tools;
}

//==============================================================================
void AiControl::follow()
{
    JUCE_ASSERT_MESSAGE_THREAD

    const auto set = settings.get (Settings::aiControlTools) == juce::String ("full") ? AiToolSet::full : AiToolSet::small;

    if (set != toolSet)
    {
        // Every session ends: each was told the tools never change (listChanged: false), so its client initializes and
        // lists them again.
        toolSet = set;
        makeTools();
        mcp.endSessions();
    }

    if (! settings.get (Settings::aiControl))
    {
        // Off, or failed while off for a token it couldn't store, which the row goes on saying until one is stored.
        if (tokenNotStored)
        {
            if (state != State::failed)
                failForToken();
        }
        else if (state != State::off)
        {
            stop();
            state = State::off;
            whyNot = {};
            tellChanged();
        }

        return;
    }

    const auto port = juce::roundToInt (settings.get (Settings::aiControlPort));

    if (state == State::listening && listeningPort == port && token.isNotEmpty())
        return;

    // Turned on for the first time (or where it couldn't be stored before): its token, which the client's setup carries.
    if (token.isEmpty() && ! renewToken())
    {
        failForToken();
        return;
    }

    stop();
    mcp.setPort (port);

    {
        const std::lock_guard held (callsLock);
        refusingCalls = false;
    }

    juce::String why;

    if (http.start (port, &why))
    {
        state = State::listening;
        listeningPort = http.getPort();
        whyNot = {};
    }
    else
    {
        stop();
        state = State::failed;
        whyNot = why;
    }

    tellChanged();
}

void AiControl::stop()
{
    {
        const std::lock_guard held (callsLock);
        refusingCalls = true;
    }

    failCalls(); // before the server stops, which waits for the requests that wait for them
    http.stop();
    mcp.setPort (0);
    mcp.endSessions();
    listeningPort = 0;
}

void AiControl::makeTools()
{
    auto made = std::make_shared<const std::vector<AiTool>> (makeAiTools (registry, toolSet));
    const std::lock_guard held (toolsLock);
    tools = std::move (made);
}

void AiControl::readToken()
{
    const auto file = getTokenFile (folder);

    if (file.existsAsFile() && file.getSize() <= maxTokenFileBytes)
        if (const auto text = file.loadFileAsString().trim(); isToken (text))
            token = text;

    mcp.setToken (token);
}

bool AiControl::writeToken (const juce::String& text)
{
    const auto file = getTokenFile (folder);

    if (! folder.createDirectory())
        return false;

#if JUCE_WINDOWS
    // The user's application data, which only they (and administrators) may read.
    return file.replaceWithText (text);
#else
    // Readable and writable by its user alone, from the moment it exists: JUCE writes a file with the process's umask (often
    // readable by everyone) and has no call to set a file's permissions. JUCE workaround W76 (docs/juce-workarounds.md).
    const auto path = file.getFullPathName();
    const auto handle = ::open (path.toRawUTF8(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, S_IRUSR | S_IWUSR);

    if (handle < 0)
        return false;

    const auto bytes = text.toStdString();
    auto written = ::fchmod (handle, S_IRUSR | S_IWUSR) == 0 && ::write (handle, bytes.data(), bytes.size()) == (ssize_t) bytes.size();
    written = ::close (handle) == 0 && written;
    return written;
#endif
}

void AiControl::failCalls()
{
    std::vector<std::shared_ptr<Call>> waiting;

    {
        const std::lock_guard held (callsLock);
        waiting = calls;
    }

    for (auto& call : waiting)
        call->answer (CommandResult::failure (words::stopped));
}

void AiControl::tellChanged()
{
    listeners.call ([] (Listener& listener) { listener.aiControlChanged(); });
}

CommandResult AiControl::callFromRequest (const AiClient& client, const AiTool& tool, const CommandValue& arguments)
{
    auto call = std::make_shared<Call>();

    {
        const std::lock_guard held (callsLock);

        if (refusingCalls)
            return CommandResult::failure (words::stopped);

        calls.push_back (call);
    }

    // Run on the message thread, where commands run, unless the wait ended or AI Control stopped first.
    const auto posted = juce::MessageManager::callAsync (
        [this, stillAlive = alive, call, client, commandID = tool.commandID, arguments]
        {
            if (! *stillAlive || ! call->begin())
                return;

            auto done = [call] (CommandResult result) { call->answer (std::move (result)); };

            // Only through the app's hook, which puts an AI's changes on a branch of their own: never the registry's
            // invoke() on the song as it is.
            if (callTool != nullptr)
                callTool (client, commandID, arguments, std::move (done));
            else
                done (CommandResult::failure (words::notReady));
        });

    const auto result = posted ? call->wait (callTimeout.load()) : CommandResult::failure (words::stopped);

    {
        const std::lock_guard held (callsLock);
        calls.erase (std::remove (calls.begin(), calls.end(), call), calls.end());
    }

    return result;
}

void AiControl::endedFromRequest (const AiClient& client)
{
    if (juce::MessageManager::existsAndIsCurrentThread())
    {
        if (sessionEnded != nullptr)
            sessionEnded (client);

        return;
    }

    juce::MessageManager::callAsync (
        [this, stillAlive = alive, client]
        {
            if (*stillAlive && sessionEnded != nullptr)
                sessionEnded (client);
        });
}

void AiControl::settingChanged (const juce::String& key)
{
    if (key == Settings::aiControlPort.key)
    {
        const auto port = juce::roundToInt (settings.get (Settings::aiControlPort));

        // A new port, a new token: the user copies the setup again for the new address anyway. One that can't be stored
        // leaves none, which follow() says.
        if (port != portSetting)
        {
            portSetting = port;

            if (token.isNotEmpty())
                renewToken();
        }
    }

    if (key == Settings::aiControl.key || key == Settings::aiControlPort.key || key == Settings::aiControlTools.key)
        follow();
}

void AiControl::commandAdded (const Command& command)
{
    if (command.assistant != AssistantTools::none)
        makeTools();
}
} // namespace phazite
