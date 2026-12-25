// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AssistantChat.h"
#include "model/base/Utf8.h"
#include "model/scripting/AssistantEdits.h"
#include "services/ChatExchange.h"

#include <PhaziteText/services.h>
#include <algorithm>
#include <mutex>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::services::assistant;

// An answer being read: what its thread has of it, for the message thread to take, which hears of its text once for all that
// came since it looked last, and of its end once, after all its text.
struct AssistantChat::Reading
{
    ChatExchange exchange {};

    std::mutex lock {}; // guards what follows
    juce::String added {};
    bool told = false; // of the text added
    bool finished = false;
    ChatExchange::Result result {};
    ChatAnswer answer {};
};

struct AssistantChat::Run
{
    ChatConnection connection {};
    ChatSetup::Reach reach = ChatSetup::Reach::thisComputer; // of what it reads
    AssistantClient client {};
    std::vector<AiTool> tools {};
    size_t begins = 0; // the conversation's length before the user's message
    int requests = 0;
    std::shared_ptr<Reading> reading {};
    int answerEntry = -1; // the entry the answer under way grows, once it has text

    // The calls of the last answer, run in order: results has those done.
    std::vector<ChatToolCall> calls {};
    std::vector<ChatToolResult> results {};
};

//==============================================================================
AssistantChat::AssistantChat (ChatSetup& s, CommandRegistry& r, ProjectContext& c)
    : setup (s),
      registry (r),
      context (c),
      projectNumber (c.getProjectNumber())
{
    JUCE_ASSERT_MESSAGE_THREAD
    context.addListener (this);
    setup.addListener (this);
}

AssistantChat::~AssistantChat()
{
    stopTimer();
    setup.removeListener (this);
    context.removeListener (this);
    *alive = false;

    if (run != nullptr && run->reading != nullptr)
        run->reading->exchange.cancel();

    jobs.removeAll (true);
}

bool AssistantChat::send (const juce::String& text)
{
    JUCE_ASSERT_MESSAGE_THREAD
    const auto message = text.trim();

    if (isRunning() || message.isEmpty() || ! setup.isReady() || ! context.hasProject())
        return false;

    add ({ .kind = Entry::Kind::user, .text = message });

    // One with no answer yet and this are one message: some models take the user's and theirs only in turns.
    if (! conversation.empty() && conversation.back().from == ChatMessage::From::user)
        conversation.back().text << "\n\n" << message;
    else
        conversation.push_back ({ .from = ChatMessage::From::user, .text = message });

    begin();
    return true;
}

void AssistantChat::tryAgain()
{
    if (canTryAgain() && setup.isReady() && context.hasProject())
        begin();
}

void AssistantChat::begin()
{
    retriable = false;
    run = std::make_unique<Run>();
    run->connection = setup.getConnection();
    run->reach = setup.getReach();
    const auto& facts = getFacts (run->connection.provider);
    run->client = { .session = "assistant", // not user text: what tells its calls from an app's
                    .name = toClientName (setup.getModelName()),
                    .ownChat = true,
                    .model = juce::String (facts.id) + " " + run->connection.model,
                    .turn = ++turns };

    // A provider's own models choose well among every tool; the small set is for a server's of the user's own, which may
    // run any model.
    run->tools = makeAiTools (registry, facts.needsKey ? AiToolSet::full : AiToolSet::small);

    // The message this answers, from which a declined answer's messages go.
    run->begins = conversation.size();

    while (run->begins > 0 && conversation[run->begins - 1].from != ChatMessage::From::user)
        --run->begins;

    if (run->begins > 0)
        --run->begins;

    ask();
}

void AssistantChat::ask()
{
    if (const auto why = setup.whyUnreachable (run->connection); why.isNotEmpty())
        return fail (why, true);

    if (run->requests >= maxRequests)
    {
        add ({ .kind = Entry::Kind::note, .text = words::tooManyRequests (maxRequests) });
        return end();
    }

    ++run->requests;
    run->answerEntry = -1;
    run->reading = std::make_shared<Reading>();

    // not user text in the block below: two texts of the table, one after the other
    const auto instructions = juce::String (::phazite::text::services::aiControl::instructions) + " " + juce::String (words::instructions);
    const auto format = getFacts (run->connection.provider).format;

    // What its thread has the message thread hear, unless this answer is no longer the one awaited: weak holds it only while it
    // is, or while its job runs, which this waits for as it goes.
    const auto post = [this] (const std::shared_ptr<Reading>& mine, void (AssistantChat::*hear)())
    {
        juce::MessageManager::callAsync (
            [this, hear, weak = std::weak_ptr<Reading> (mine)]
            {
                if (const auto told = weak.lock();
                    told != nullptr && ! told->exchange.isCancelled() && run != nullptr && run->reading == told)
                    (this->*hear)();
            });
    };

    jobs.add (
        [mine = run->reading, post, format,
         request = makeAnswerRequest (run->connection, instructions, conversation, run->tools)] (const BackgroundJobs::ShouldStop&)
        {
            const auto addText = [&] (const juce::String& added)
            {
                {
                    const std::lock_guard held (mine->lock);
                    mine->added << added;

                    if (std::exchange (mine->told, true))
                        return;
                }

                post (mine, &AssistantChat::textCame);
            };

            const auto reader = ChatAnswerReader::make (format, addText);
            auto result = mine->exchange.run (request, answerTimeout,
                                              [&reader] (std::string_view piece)
                                              {
                                                  reader->read (piece);
                                                  return ! reader->isBroken();
                                              });

            {
                auto answer = reader->finish();
                const std::lock_guard held (mine->lock);
                mine->result = std::move (result);
                mine->answer = std::move (answer);
                mine->finished = true;
            }

            post (mine, &AssistantChat::answerCame);
        });

    tell();
}

bool AssistantChat::isAnswerIn() const
{
    if (run == nullptr || run->reading == nullptr)
        return false;

    const std::lock_guard held (run->reading->lock);
    return run->reading->finished;
}

void AssistantChat::textCame()
{
    // Whoever shows it lays out all of it again each time, which for each piece alone costs more the longer it grows.
    if (! isTimerRunning())
        startTimer (textInterval);
}

void AssistantChat::timerCallback()
{
    stopTimer();

    if (run == nullptr || run->reading == nullptr)
        return;

    takeText();
    tell();
}

void AssistantChat::answerCame()
{
    stopTimer();
    takeText(); // what came since the last look
    takeAnswer();
}

void AssistantChat::takeText()
{
    juce::String added;

    {
        const std::lock_guard held (run->reading->lock);
        std::swap (added, run->reading->added);
        run->reading->told = false;
    }

    // White space alone shows nothing: some models begin each answer with it.
    if (added.isEmpty() || (run->answerEntry < 0 && added.trim().isEmpty()))
        return;

    if (run->answerEntry < 0)
    {
        run->answerEntry = (int) entries.size();
        entries.push_back ({ .kind = Entry::Kind::model, .state = Entry::State::running });
        added = added.trimStart();
    }

    entries[(size_t) run->answerEntry].text << added;
    markChanged (run->answerEntry);
}

void AssistantChat::takeAnswer()
{
    // Its thread is done with it.
    const auto reading = std::exchange (run->reading, nullptr);
    const auto& connection = run->connection;
    auto& answer = reading->answer;

    if (run->answerEntry >= 0)
    {
        entries[(size_t) run->answerEntry].state = Entry::State::done;
        markChanged (run->answerEntry);
    }

    if (reading->result.status != 200)
        return fail (describeChatFailure (connection, reading->result.status, reading->result.body, reading->result.retryAfter), true);

    switch (answer.end)
    {
        case ChatAnswer::End::broken:
        {
            const auto said = tidyServerWords (answer.error, connection.key);
            return fail (said.isNotEmpty() ? words::brokenOffSaying (said) : juce::String (words::brokenOff), true);
        }

        case ChatAnswer::End::declined:
            // The messages that led there go, as a model that declined one goes on declining what follows it.
            conversation.resize (run->begins);
            return fail (words::declined (getServerName (connection.provider, connection.address)), false);

        case ChatAnswer::End::cutShort:
            // Its calls aren't whole, so none is run: what it said is kept, as any model's.
            if (answer.text.trim().isNotEmpty())
                conversation.push_back ({ .from = ChatMessage::From::model, .text = answer.text });

            add ({ .kind = Entry::Kind::note, .text = words::cutShort });
            return end();

        case ChatAnswer::End::finished:
            break;
    }

    if (answer.calls.empty() && answer.text.trim().isEmpty())
        return fail (words::emptyAnswer, true);

    if (answer.calls.size() > (size_t) maxCalls)
        return fail (words::tooManyCalls (maxCalls), true);

    conversation.push_back ({ .from = ChatMessage::From::model,
                              .text = answer.text,
                              .calls = answer.calls,
                              .raw = std::move (answer.raw),
                              .origin = makeOrigin (connection) });

    if (answer.calls.empty())
        return end();

    run->calls = std::move (answer.calls);
    run->results.clear();
    callNext();
}

//==============================================================================
void AssistantChat::callNext()
{
    if (run->results.size() == run->calls.size())
        return sendResults();

    // Copies, as the run may end while its command does, or as its step is told of (Stop).
    const auto call = run->calls[run->results.size()];
    const auto client = run->client;
    const auto name = tidyServerWords (call.name, {}); // a tool made up is shown by the name it was given
    const auto* tool = findAiTool (run->tools, call.name);
    const auto isTool = tool != nullptr;
    const auto commandID = isTool ? juce::String (tool->commandID) : juce::String();
    add ({ .kind = Entry::Kind::step, .text = isTool ? tool->title : name, .state = Entry::State::running });
    tell();

    const auto turn = client.turn;

    if (run == nullptr || run->client.turn != turn)
        return;

    const auto refuse = [this, turn] (const juce::String& why) { takeResult (turn, CommandResult::failure (why)); };

    if (! isTool)
        return refuse (words::unknownTool (name));

    if (call.problem.isNotEmpty())
        return refuse (call.problem);

    if (whyNoCalls != nullptr)
        if (const auto why = whyNoCalls(); why.isNotEmpty())
            return refuse (why);

    runForAssistant (context, registry, client, commandID, call.arguments,
                     [this, stillAlive = alive, turn] (CommandResult result)
                     {
                         if (*stillAlive)
                             takeResult (turn, result);
                     });
}

void AssistantChat::takeResult (int turn, const CommandResult& result)
{
    // One of a message that ended meanwhile: stop() answered it.
    if (run == nullptr || run->client.turn != turn || run->results.size() >= run->calls.size())
        return;

    const auto& call = run->calls[run->results.size()];
    run->results.push_back ({ .id = call.id,
                              .name = call.name,
                              .text = result.ok ? writeJson (result.value) : std::string (getBytes (result.error)),
                              .failed = ! result.ok });

    // The step under way is the last entry: nothing else is added meanwhile.
    auto& step = entries.back();
    step.state = result.ok ? Entry::State::done : Entry::State::failed;
    step.detail = result.error;
    markChanged ((int) entries.size() - 1);
    tell();

    // The next in a message of its own, so that the window paints between them.
    juce::MessageManager::callAsync (
        [this, stillAlive = alive, turn]
        {
            if (*stillAlive && run != nullptr && run->client.turn == turn && run->reading == nullptr)
                callNext();
        });
}

void AssistantChat::sendResults()
{
    conversation.push_back ({ .from = ChatMessage::From::tools, .results = std::exchange (run->results, {}) });
    run->calls.clear();
    ask();
}

//==============================================================================
void AssistantChat::stop()
{
    if (run == nullptr)
        return;

    if (run->reading != nullptr)
    {
        run->reading->exchange.cancel();
        takeText();

        // What it had said by then is kept, as any model's: its answer isn't whole as its server gave it.
        if (run->answerEntry >= 0)
        {
            auto& entry = entries[(size_t) run->answerEntry];
            entry.state = Entry::State::done;
            markChanged (run->answerEntry);
            conversation.push_back ({ .from = ChatMessage::From::model, .text = entry.text });
        }
    }

    // Each call has its result, or the conversation couldn't go on: those not run say so.
    if (! run->calls.empty())
    {
        if (run->results.size() < run->calls.size() && ! entries.empty() && entries.back().state == Entry::State::running)
        {
            entries.back().state = Entry::State::failed;
            markChanged ((int) entries.size() - 1);
        }

        while (run->results.size() < run->calls.size())
        {
            const auto& call = run->calls[run->results.size()];
            run->results.push_back (
                { .id = call.id, .name = call.name, .text = std::string (getBytes (juce::String (words::stoppedCall))), .failed = true });
        }

        conversation.push_back ({ .from = ChatMessage::From::tools, .results = std::exchange (run->results, {}) });
    }

    add ({ .kind = Entry::Kind::note, .text = words::stopped });
    end();
}

void AssistantChat::startNew()
{
    if (run != nullptr)
        stop();

    entries.clear();
    conversation.clear();
    retriable = false;
    markChanged (0);
    tell();
}

void AssistantChat::fail (const juce::String& why, bool canRetry)
{
    add ({ .kind = Entry::Kind::problem, .text = why });
    retriable = canRetry;
    end();
}

void AssistantChat::end()
{
    // Gone before its edit rests, whose telling comes back here.
    const auto client = run->client;
    run = nullptr;
    stopTimer();
    endAssistantSession (context, client);
    tell();
}

void AssistantChat::add (Entry entry)
{
    entries.push_back (std::move (entry));
    markChanged ((int) entries.size() - 1);
}

void AssistantChat::markChanged (int entry)
{
    changedFrom = std::min (changedFrom, entry);
}

void AssistantChat::tell()
{
    const auto first = std::exchange (changedFrom, (int) entries.size());
    listeners.call ([first] (Listener& listener) { listener.assistantChatChanged (first); });
}

void AssistantChat::projectChanged()
{
    if (context.getProjectNumber() == projectNumber)
        return;

    // The IDs of another song name other things.
    projectNumber = context.getProjectNumber();
    startNew();
}

void AssistantChat::assistantChanged()
{
    // Stopped in the transport bar.
    if (run != nullptr && isAssistantTurnStopped (context, run->client.turn))
        stop();
}

void AssistantChat::chatSetupChanged()
{
    if (run == nullptr)
        return;

    const auto now = setup.getConnection();
    const auto& asked = run->connection;

    // Nothing goes where the user no longer wants it, nor further than the settings say from now on: one of Ollama's own
    // models chosen in place of one on its maker's servers. Any other model answers from the next message on.
    if (now.provider != asked.provider || now.address != asked.address || now.key != asked.key || setup.getReach() < run->reach)
        stop();
}
} // namespace phazite
