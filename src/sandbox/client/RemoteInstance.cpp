// SPDX-License-Identifier: AGPL-3.0-or-later
#include "RemoteInstance.h"

#include <PhaziteText/sandbox.h>
#include <type_traits>

namespace phazite::sandbox
{
namespace words = ::phazite::text::sandbox;

namespace
{
    // A channel's name no other has: short, for the operating systems' limits.
    std::string makeChannelName()
    {
        return "c" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()).substring (0, 14).toStdString();
    }

    // Answered within the time, as Helper::request() takes an answer: none if the helper went first.
    template <typename Request>
    bool isAnswered (const Answer<Request>& answer, int timeoutMilliseconds)
    {
        return answer->wait (timeoutMilliseconds) && answer.read().has_value();
    }
} // namespace

RemoteInstance::RemoteInstance (Helper& h, std::int64_t instanceID, std::unique_ptr<BlockChannel> blockChannel)
    : helper (h),
      id (instanceID),
      channel (std::move (blockChannel))
{
}

std::unique_ptr<RemoteInstance> RemoteInstance::open (Helper& helper, const juce::String& descriptionXml, const juce::MemoryBlock& state,
                                                      double sampleRate, const BlockChannel::Limits& limits, juce::String& error,
                                                      int timeoutMilliseconds, Unopened* why)
{
    const auto name = makeChannelName();
    auto channel = BlockChannel::create (name, limits);

    const auto unopened = [why] (Unopened kind)
    {
        if (why != nullptr)
            *why = kind;
    };

    if (channel == nullptr)
    {
        error = words::opening::channelNotMade;
        unopened (Unopened::channelNotMade);
        return nullptr;
    }

    std::unique_ptr<RemoteInstance> instance (new RemoteInstance (helper, helper.makeNumber(), std::move (channel)));
    const messages::OpenInstance asked { instance->id, juce::String (name), limits, sampleRate, descriptionXml, state };
    const auto answer = helper.request (asked, timeoutMilliseconds);
    instance->channel->forgetName(); // opened by the helper, or never to be

    if (! answer.has_value())
    {
        const auto running = helper.isRunning();
        error = running ? words::opening::tookTooLong : words::opening::helperGone;
        unopened (running ? Unopened::tookTooLong : Unopened::helperGone);
        return nullptr;
    }

    if (! answer->ok)
    {
        error = keepSentence (answer->why);
        unopened (Unopened::refused);
        return nullptr;
    }

    instance->info = answer->info;
    instance->channelRate = sampleRate;
    instance->latency = instance->info.latencySamples;
    instance->program = instance->info.program;
    return instance;
}

RemoteInstance::~RemoteInstance()
{
    // The helper's instance closed, without waiting for the helper (known bug 69: closing a project waited for each plug-in
    // in turn): the helper keeps the channel's memory it opened until it has closed the instance, whatever this side does
    // with its own.
    if (helper.isRunning())
        helper.post (messages::CloseInstance { id });
}

bool RemoteInstance::prepare (double sampleRate, const BlockChannel::Limits& limits, int timeoutMilliseconds)
{
    auto asked = askToPrepare (sampleRate, limits);

    if (asked == nullptr)
        return false;

    asked->reply->wait (timeoutMilliseconds);
    return finishPreparing (*asked);
}

std::unique_ptr<RemoteInstance::Preparing> RemoteInstance::askToPrepare (double sampleRate, const BlockChannel::Limits& limits)
{
    const auto name = makeChannelName();
    auto newChannel = BlockChannel::create (name, limits);

    if (newChannel == nullptr)
        return nullptr;

    auto asked = std::make_unique<Preparing>();
    asked->channel = std::move (newChannel);
    asked->sampleRate = sampleRate;
    asked->reply = helper.send (messages::PrepareInstance { id, juce::String (name), limits, sampleRate },
                                false); // the heartbeat's own limit goes on meanwhile
    return asked;
}

bool RemoteInstance::finishPreparing (Preparing& asked)
{
    // Opened by the helper, or never to be: the helper keeps its name no longer.
    asked.channel->forgetName();
    const auto prepared = asked.reply.read();

    if (! prepared.has_value() || ! prepared->ok || ! helper.isRunning())
        return false;

    channel = std::move (asked.channel);
    channelRate = asked.sampleRate;
    return true;
}

std::optional<juce::MemoryBlock> RemoteInstance::getState (int timeoutMilliseconds)
{
    const auto reply = askState();
    reply->wait (timeoutMilliseconds);
    return readState (reply);
}

Answer<messages::GetState> RemoteInstance::askState()
{
    return helper.send (messages::GetState { id });
}

std::optional<juce::MemoryBlock> RemoteInstance::readState (const Answer<messages::GetState>& answer)
{
    if (auto reply = answer.read())
        return reply->state.take();

    return {};
}

bool RemoteInstance::setState (const juce::MemoryBlock& state, int timeoutMilliseconds)
{
    return isAnswered (askToSetState (state), timeoutMilliseconds);
}

Answer<messages::SetState> RemoteInstance::askToSetState (const juce::MemoryBlock& state, const std::vector<int>& moved)
{
    return helper.send (messages::SetState { id, state, ++numGiven, moved }); // borrowed: send() writes it into the message at once
}

bool RemoteInstance::setProgram (int index, int timeoutMilliseconds)
{
    return isAnswered (askToSetProgram (index), timeoutMilliseconds);
}

Answer<messages::SetProgram> RemoteInstance::askToSetProgram (int index)
{
    // Its program from now on, as the helper sets it in turn.
    const auto number = ++numGiven;

    {
        const juce::ScopedLock held (programLock);
        programNumber = number;
        program = index;
    }

    return helper.send (messages::SetProgram { id, (std::int32_t) index, number });
}

bool RemoteInstance::takeProgram (int told, std::int64_t after)
{
    // Not one it told before it had the one set last, which it is on by now: it tells that one no more, as Phazite's own
    // choice (host/core/Instance.h: toldProgram).
    const auto now = keepProgram (told, (int) info.programs.size());
    const juce::ScopedLock held (programLock);
    return after >= programNumber && program.exchange (now) != now;
}

Answer<messages::OpenEditor> RemoteInstance::askToOpenEditor()
{
    return helper.send (messages::OpenEditor { id });
}

std::optional<RemoteInstance::EditorSize> RemoteInstance::readEditor (const Answer<messages::OpenEditor>& answer)
{
    const auto opened = answer.read();

    if (! opened.has_value() || ! opened->ok)
        return {};

    return EditorSize { keepEditorSide (opened->width), keepEditorSide (opened->height), opened->isResizable };
}

void RemoteInstance::placeEditor (std::int64_t window, int x, int y, int width, int height)
{
    helper.post (messages::PlaceEditor { id, window, (std::int32_t) x, (std::int32_t) y, (std::int32_t) width, (std::int32_t) height });
}

void RemoteInstance::closeEditor()
{
    helper.post (messages::CloseEditor { id });
}

Answer<messages::CloseEditor> RemoteInstance::askToCloseEditor()
{
    // Its answer comes once the helper has closed it; it holds off no hang (the helper closes it at once, and a window of
    // Phazite's that waits for it gives up in time).
    return helper.send (messages::CloseEditor { id }, false);
}

void RemoteInstance::setEditorKeys (bool getsEveryKey, const std::vector<std::pair<int, int>>& keys,
                                    const std::vector<std::pair<int, int>>& places)
{
    helper.post (messages::SetEditorKeys { id, getsEveryKey, keys, places });
}

Answer<messages::PlayLive> RemoteInstance::askToPlayLive()
{
    return helper.send (messages::PlayLive { id }, false); // it holds off no hang
}

void RemoteInstance::setParameter (int index, float value, bool isMoved)
{
    helper.post (messages::SetParameter { id, (std::int32_t) index, (double) value, ++numGiven, isMoved });
}

Answer<messages::ParameterText> RemoteInstance::askParameterText (int index, float value)
{
    // Answered at once by a helper whose message thread answers: one that doesn't is ended for it, as for its heartbeat.
    return helper.send (messages::ParameterText { id, (std::int32_t) index, (double) value }, false);
}

Answer<messages::ParameterValue> RemoteInstance::askParameterValue (int index, const juce::String& text)
{
    return helper.send (messages::ParameterValue { id, (std::int32_t) index, keepText (text) }, false);
}

std::optional<juce::String> RemoteInstance::readParameterText (const Answer<messages::ParameterText>& answer)
{
    if (const auto reply = answer.read())
        return keepText (reply->text);

    return {};
}

std::optional<float> RemoteInstance::readParameterValue (const Answer<messages::ParameterValue>& answer)
{
    if (const auto reply = answer.read())
        return keepUnitValue (reply->value);

    return {};
}

std::optional<juce::String> RemoteInstance::getParameterText (int index, float value, int timeoutMilliseconds)
{
    const auto reply = askParameterText (index, value);
    reply->wait (timeoutMilliseconds);
    return readParameterText (reply);
}

std::optional<float> RemoteInstance::getParameterValue (int index, const juce::String& text, int timeoutMilliseconds)
{
    const auto reply = askParameterValue (index, text);
    reply->wait (timeoutMilliseconds);
    return readParameterValue (reply);
}

void RemoteInstance::handleNotice (const HelperNotice& notice)
{
    auto* told = listener.load();

    std::visit (
        [this, told] (const auto& said)
        {
            using Notice = std::decay_t<decltype (said)>;

            // Its latency and program, kept whoever listens.
            if constexpr (std::is_same_v<Notice, messages::LatencyChanged>)
            {
                const auto samples = keepLatency (said.samples);
                latency = samples;

                if (told != nullptr)
                    told->latencyChanged (samples);
            }
            else if constexpr (std::is_same_v<Notice, messages::StateChanged>)
            {
                const auto isAnother = takeProgram (said.program, said.after);

                if (told != nullptr)
                {
                    if (isAnother)
                        told->programChanged();

                    told->stateChanged (said.after, said.isGiven);
                }
            }
            else if constexpr (std::is_same_v<Notice, messages::ProgramPlayed>)
            {
                // A program the song's MIDI set: its program now, and the values it set, which are no change of the
                // plug-in's own (told where the program is older than one set since, too: that one tells only the values it
                // changed of these).
                takeProgram (said.program, said.after);

                if (told != nullptr)
                {
                    told->programPlayed();

                    for (const auto& [index, value] : said.values)
                        if (const auto kept = keepUnitValue (value))
                            told->parameterSetByProgram ({ index, *kept, said.after, false });
                }
            }
            else
            {
                if (told == nullptr)
                    return;

                if constexpr (std::is_same_v<Notice, messages::ParameterChanged>)
                {
                    if (const auto kept = keepUnitValue (said.value))
                        told->parameterChanged ({ said.parameter, *kept, said.after, said.isGiven });
                }
                else if constexpr (std::is_same_v<Notice, messages::Gesture>)
                {
                    told->gestureChanged (said.parameter, said.starting);
                }
                else if constexpr (std::is_same_v<Notice, messages::ParametersChanged>)
                {
                    told->parametersChanged (said.parameters);
                }
                else if constexpr (std::is_same_v<Notice, messages::EditorResized>)
                {
                    told->editorResized (keepEditorSide (said.width), keepEditorSide (said.height));
                }
                else if constexpr (std::is_same_v<Notice, messages::EditorKey>)
                {
                    told->editorKey (said.isDown, said.keyCode, keepModifiers (said.modifiers),
                                     juce::jlimit (0, 0xff, (int) said.scanCode));
                }
                else
                {
                    static_assert (std::is_same_v<Notice, void>, "each of the helper's notices is handled");
                }
            }
        },
        notice);
}
} // namespace phazite::sandbox
