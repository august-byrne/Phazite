// SPDX-License-Identifier: AGPL-3.0-or-later
// The Assistant's conversation (ui/shell/AssistantView.h shows it): the user's messages, sent to the model of their choice
// (ChatSetup.h) with Phazite's tools (AiTools.h), its answers as they are written, and the tools it calls, each run one
// after another through the same rules as an AI app's calls (model/scripting/AssistantEdits.h): every change on a branch of
// its own, a version of it saved as each answer ends. What the model asks for, its results and its next answer go round
// until it calls nothing more, at most maxRequests times for one message. The conversation is about the open project and
// lasts as long as it is open: it is kept in memory alone, and another project begins another. Message thread; the server is
// read on a thread of its own.
#pragma once

#include "model/base/BackgroundJobs.h"
#include "model/commands/CommandRegistry.h"
#include "model/project/ProjectContext.h"
#include "model/scripting/AssistantClient.h"
#include "services/AiTools.h"
#include "services/ChatFormats.h"
#include "services/ChatSetup.h"

#include <juce_events/juce_events.h>

#include <functional>
#include <memory>
#include <vector>

namespace phazite
{
class AssistantChat : private ProjectContext::Listener,
                      private ChatSetup::Listener,
                      private juce::Timer
{
public:
    AssistantChat (ChatSetup&, CommandRegistry&, ProjectContext&);
    ~AssistantChat() override; // an answer being read is cancelled, and waited for

    // What the panel shows, in order.
    struct Entry
    {
        enum class Kind
        {
            user,   // a message sent
            model,  // an answer, growing while it is written
            step,   // a tool called: its command's name, and why it failed where it did
            note,   // what Phazite says of the conversation: stopped, cut short
            problem // why no answer came
        };

        enum class State
        {
            done,
            running,
            failed
        };

        Kind kind = Kind::note;
        juce::String text {};
        State state = State::done;
        juce::String detail {}; // a failed step's reason
    };

    const std::vector<Entry>& getEntries() const noexcept { return entries; }

    // Sends a message: false, and nothing sent, while an answer is under way, with no model ready, no project open or
    // nothing written. tryAgain() asks again for the answer that didn't come, where canTryAgain().
    bool send (const juce::String&);
    bool canTryAgain() const noexcept { return retriable && ! isRunning(); }
    void tryAgain();

    // Ends the answer under way: nothing more is asked or changed, and what the model changed is saved as a version on its
    // branch. It ends so by itself as the user turns the Assistant off, chooses another provider or server, or removes or
    // replaces the key: nothing more goes where they no longer send it. Another model answers from the next message on.
    void stop();
    bool isRunning() const noexcept { return run != nullptr; }

    // Forgets the conversation, stopping it first. What the model changed in the song stays where it is.
    void startNew();

    // The app's: why no model may run a tool now (Phazite is closing), or nothing.
    std::function<juce::String()> whyNoCalls;

    // Told on the message thread as the entries or isRunning() change: how many of the first entries are as they were.
    struct Listener
    {
        virtual ~Listener() = default;
        virtual void assistantChatChanged (int firstChangedEntry) = 0;
    };

    void addListener (Listener* listener) { listeners.add (listener); }
    void removeListener (Listener* listener) { listeners.remove (listener); }

    static constexpr int maxRequests = 60;       // for one message, so that a model going in circles ends
    static constexpr int maxCalls = 100;         // of one answer
    static constexpr int answerTimeout = 600000; // milliseconds without a byte: a model on this computer may load for minutes
    static constexpr int textInterval = 50;      // milliseconds between two looks at an answer as it is written

    // For tests: whether all of the answer under way has come from its server, taken here or not.
    bool isAnswerIn() const;

private:
    struct Run;     // the message being answered
    struct Reading; // one answer being read, shared with its thread

    ChatSetup& setup;
    CommandRegistry& registry;
    ProjectContext& context;
    int projectNumber;
    std::vector<Entry> entries;
    std::vector<ChatMessage> conversation; // what the model is sent
    std::unique_ptr<Run> run;
    bool retriable = false;
    int turns = 0;       // counted up with each message and each try (AssistantClient::turn)
    int changedFrom = 0; // the first entry changed since the listeners were told
    juce::ListenerList<Listener> listeners;
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);                     // what waits for a command's end checks it
    BackgroundJobs jobs { "Phazite AI answers", 1, juce::Thread::Priority::normal }; // not user text: a thread's name

    void begin();
    void ask();
    void textCame();   // some of the answer under way has: shown with what follows it within textInterval
    void answerCame(); // all of it has
    void takeText();
    void takeAnswer();
    void callNext();
    void takeResult (int turn, const CommandResult&);
    void sendResults();
    void end(); // the message's answer is over, however it ended
    void fail (const juce::String& why, bool canRetry);

    // What changes is marked as it does, and the listeners told of it all once the conversation is whole again.
    void add (Entry);
    void markChanged (int entry);
    void tell();

    void projectChanged() override;
    void assistantChanged() override;
    void chatSetupChanged() override;
    void timerCallback() override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AssistantChat)
};
} // namespace phazite
