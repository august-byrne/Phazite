// SPDX-License-Identifier: AGPL-3.0-or-later
// AI Control: an AI app the user chooses (a local model's, or any that speaks the Model Context Protocol) reads and changes
// their songs through Phazite's commands (docs/design/privacy-licences.md). What the app owns of it: the MCP server
// (McpServer.h on HttpServer.h) on 127.0.0.1 alone, off until the user turns it on, listening while the settings say so, at
// their port, offering their set of tools (AiTools.h), started, stopped and moved as they change; a set changed ends every
// session, so that clients list the tools again. A request takes the token, kept in a file of its own in the app's data
// folder (never in the settings file), made the first time AI Control is turned on and again with each new port (a program
// that held the old port while Phazite was off has caught a token that no longer opens anything); it never listens with a
// token it couldn't store. A call of a tool runs on the message thread through the app's hook (callTool), where the
// request's thread posts it and waits for its result, at most callTimeout; the tools' list is made there too. Message thread, but for what the request threads do inside.
#pragma once

#include "services/AiTools.h"
#include "services/McpServer.h"
#include "services/Settings.h"

#include <juce_events/juce_events.h>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace phazite
{
class AiControl : private Settings::Listener,
                  private CommandRegistry::Listener
{
public:
    // The token's file is in folder (the app's data folder, Settings::getFolder(); a folder of their own in tests).
    AiControl (Settings&, CommandRegistry&, juce::File folder = Settings::getFolder());
    ~AiControl() override; // every thread ended, every waiting call answered with a failure; nothing it posted runs after

    // What runs a call of a tool on the message thread: by the client, the command's id and the arguments, calling done once
    // with its result (at once or later). The app's, which puts an AI's changes on a branch of their own
    // (model/scripting/AssistantEdits.h); without one, every call is refused, so that no AI's change ever runs on the
    // branch the user is on.
    using CallTool = std::function<void (const AiClient&, const juce::String& commandID, const CommandValue& arguments,
                                         std::function<void (CommandResult)> done)>;
    CallTool callTool;

    // Told on the message thread of a session that ended: the client's DELETE, a 17th taking its place, or AI Control
    // stopping or moving (not as it is destroyed).
    std::function<void (const AiClient&)> sessionEnded;

    // How it stands, for the settings' row.
    enum class State
    {
        off,       // turned off
        listening, // at getAddress()
        failed     // not listening, for getWhyNot(): the port in use, or a token it couldn't store (said even while off)
    };

    State getState() const noexcept { return state; }
    int getPort() const noexcept { return listeningPort; } // while it listens
    juce::String getAddress() const;                       // http://127.0.0.1:<port>/mcp, while it listens
    juce::String getWhyNot() const { return whyNot; }

    // The token, 64 hexadecimal digits, or none before AI Control was first turned on, or where it couldn't be stored.
    // makeNewToken() replaces it (and makes one where there was none): clients then need the new one; where it can't be
    // stored, there is none, and the server stops (State::failed).
    juce::String getToken() const;
    void makeNewToken();
    static juce::File getTokenFile (const juce::File& folder);

    // The JSON an MCP client's settings take to reach it, with the address at the setting's port and the token:
    // {"mcpServers":{"phazite":{"type":"http","url":...,"headers":{"Authorization":"Bearer ..."}}}}.
    juce::String getClientSetup() const;

    // Told on the message thread when how it stands changes (getState(), the port, why not, the token).
    struct Listener
    {
        virtual ~Listener() = default;
        virtual void aiControlChanged() = 0;
    };

    void addListener (Listener*);
    void removeListener (Listener*);

    // The longest a call waits for the message thread; tests set less.
    void setCallTimeout (int milliseconds) noexcept { callTimeout = milliseconds; }
    static constexpr int defaultCallTimeout = 120000;

    // For tests: the server's sessions and connections now, and the tools offered now.
    int countSessions() const { return mcp.countSessions(); }
    int countConnections() const { return http.countConnections(); }
    int countCallsWaiting();
    std::shared_ptr<const std::vector<AiTool>> getTools() const;

private:
    struct Call;

    Settings& settings;
    CommandRegistry& registry;
    const juce::File folder;
    juce::String token;
    State state = State::off;
    int listeningPort = 0;
    juce::String whyNot;
    AiToolSet toolSet = AiToolSet::small;
    int portSetting = 0;                                 // as it was last heard, so that a new one makes a new token
    bool tokenNotStored = false;                         // the last token made couldn't be written: none is held
    std::atomic<int> callTimeout { defaultCallTimeout }; // read on the request threads
    juce::ListenerList<Listener> listeners;
    std::shared_ptr<bool> alive = std::make_shared<bool> (true); // what it posts checks, on the message thread

    mutable std::mutex toolsLock; // guards tools, which request threads read
    std::shared_ptr<const std::vector<AiTool>> tools = std::make_shared<std::vector<AiTool>>();

    std::mutex callsLock; // guards what follows, which request threads add to
    std::vector<std::shared_ptr<Call>> calls;
    bool refusingCalls = true; // while it doesn't listen, and as it stops

    McpServer mcp;
    HttpServer http;

    void follow(); // the settings, now
    void stop();
    void makeTools();
    void readToken();
    bool writeToken (const juce::String&);
    bool renewToken();   // false where it couldn't be stored, leaving none
    void failForToken(); // stopped, failed, for want of a stored token
    void failCalls();
    void tellChanged();

    CommandResult callFromRequest (const AiClient&, const AiTool&, const CommandValue& arguments); // on a request's thread
    void endedFromRequest (const AiClient&);                                                       // any thread

    void settingChanged (const juce::String& key) override;
    void commandAdded (const Command&) override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AiControl)
};
} // namespace phazite
