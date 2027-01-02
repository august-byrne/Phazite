// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Host.h"
#include "devices/core/OutsideXml.h"

#include <juce_events/juce_events.h>

#include <PhaziteText/host.h>
#include <algorithm>
#include <type_traits>
#include <vector>

namespace phazite::host
{
using sandbox::MessageReader;
using sandbox::MessageType;
namespace messages = sandbox::messages;
namespace words = ::phazite::text::host;

namespace
{
    constexpr int noticesPerSecond = 30;
    constexpr double maximumSampleRate = 768000.0; // the highest a plug-in is prepared for

    // A rate a plug-in plays at: a request with another is refused, as a channel that doesn't open is.
    bool isPlayable (double sampleRate)
    {
        return sampleRate > 0.0 && sampleRate <= maximumSampleRate;
    }
} // namespace

class Host::Pipe final : public juce::InterprocessConnection
{
public:
    explicit Pipe (Host& h)
        : juce::InterprocessConnection (false), // its callbacks on its own thread
          owner (h)
    {
    }

    ~Pipe() override { disconnect(); }

private:
    Host& owner;

    void connectionMade() override {}

    // Phazite closed, or crashed: the helper goes too.
    void connectionLost() override
    {
        juce::MessageManager::callAsync ([] { juce::JUCEApplicationBase::quit(); });
    }

    void messageReceived (const juce::MemoryBlock& message) override { owner.received (message); }
};

Host::Host()
{
    addPluginFormats (formats);
}

Host::~Host()
{
    stopTimer();
    editors.clear();   // before their plug-ins
    instances.clear(); // their threads stopped, before the pipe goes
    pipe = nullptr;
    endsWithPhazite = nullptr;
}

bool Host::connect (const juce::String& commandLine)
{
    const auto prefix = juce::String ("--") + sandbox::helperProcessID + ":";
    const auto argument = commandLine.fromFirstOccurrenceOf (prefix, false, false).upToFirstOccurrenceOf (" ", false, false).unquoted();

    if (argument.isEmpty())
        return false;

    // Its reads wait for as long as it takes (JUCE takes one that times out for the pipe's loss): the pipe is quiet while
    // a song plays, and breaks at once if Phazite goes.
    pipe = std::make_unique<Pipe> (*this);

    if (! pipe->connectToPipe (argument, -1))
        return false;

    endsWithPhazite = endWithPhazite();
    startTimerHz (noticesPerSecond);
    return true;
}

void Host::received (const juce::MemoryBlock& message)
{
    // On the pipe's thread: handled on the message thread, in the order they came.
    juce::MessageManager::callAsync ([this, message] { handle (message); });
}

Instance* Host::findInstance (std::int64_t id) const
{
    const auto found = instances.find (id);
    return found != instances.end() ? found->second.get() : nullptr;
}

template <typename Request, typename Reply>
void Host::answer (MessageReader& reader, Reply (Host::*handler) (const Request&))
{
    static_assert (std::is_same_v<Reply, typename Request::Reply>, "a request is answered with its own reply");

    // One that doesn't read whole is refused under its number, so that what waits for its answer stops at once.
    if (const auto request = sandbox::decode<Request> (reader))
        send (sandbox::encode ((this->*handler) (*request), reader.getRequest()));
    else
        send (sandbox::encode (messages::Refused {}, reader.getRequest()));
}

template <typename Notice>
void Host::take (MessageReader& reader, void (Host::*handler) (const Notice&))
{
    if (const auto notice = sandbox::decode<Notice> (reader))
        (this->*handler) (*notice);
}

void Host::handle (const juce::MemoryBlock& message)
{
    MessageReader reader (message);

    switch (reader.getType())
    {
        case MessageType::hello:
            return answer (reader, &Host::hello);
        case MessageType::heartbeat:
            return answer (reader, &Host::heartbeat);
        case MessageType::openInstance:
            return answer (reader, &Host::openInstance);
        case MessageType::closeInstance:
            return answer (reader, &Host::closeInstance);
        case MessageType::prepareInstance:
            return answer (reader, &Host::prepareInstance);
        case MessageType::getState:
            return answer (reader, &Host::getState);
        case MessageType::setState:
            return answer (reader, &Host::setState);
        case MessageType::parameterText:
            return answer (reader, &Host::parameterText);
        case MessageType::parameterValue:
            return answer (reader, &Host::parameterValue);
        case MessageType::stats:
            return answer (reader, &Host::stats);
        case MessageType::setProgram:
            return answer (reader, &Host::setProgram);
        case MessageType::openEditor:
            return answer (reader, &Host::openEditor);
        case MessageType::closeEditor:
            return answer (reader, &Host::closeEditor);
        case MessageType::scan:
            return answer (reader, &Host::scan);
        case MessageType::quit:
            return take (reader, &Host::quit);
        case MessageType::setParameter:
            return take (reader, &Host::setParameter);
        case MessageType::placeEditor:
            return take (reader, &Host::placeEditor);
        case MessageType::setEditorKeys:
            return take (reader, &Host::setEditorKeys);
        case MessageType::playLive:
            return take (reader, &Host::playLive);

        // The helper's own notices, and answers: none come to it.
        case MessageType::parameterChanged:
        case MessageType::gesture:
        case MessageType::latencyChanged:
        case MessageType::stateChanged:
        case MessageType::parametersChanged:
        case MessageType::editorResized:
        case MessageType::editorKey:
        case MessageType::programPlayed:
        case MessageType::reply:
        case MessageType::refused:
            return;
    }
}

void Host::send (const juce::MemoryBlock& message)
{
    if (pipe != nullptr)
        pipe->sendMessage (message);
}

void Host::timerCallback()
{
    for (auto& [id, instance] : instances)
        instance->takeNotices ([this] (const juce::MemoryBlock& notice) { send (notice); });
}

messages::Hello::Reply Host::hello (const messages::Hello&)
{
    return { sandbox::protocolVersion };
}

messages::Done Host::heartbeat (const messages::Heartbeat&)
{
    return {};
}

messages::OpenInstance::Reply Host::openInstance (const messages::OpenInstance& asked)
{
    const auto refuse = [] (const juce::String& why) { return messages::OpenInstance::Reply { false, why, {} }; };
    juce::PluginDescription description;

    if (const auto xml = devices::parseOutsideXml (asked.description); xml == nullptr || ! description.loadFromXml (*xml))
        return refuse (words::refusals::descriptionCut);

    auto channel = isPlayable (asked.sampleRate) ? sandbox::BlockChannel::open (asked.channel.toStdString(), asked.limits) : nullptr;

    if (channel == nullptr)
        return refuse (words::refusals::channelNotOpened);

    juce::String error;
    auto plugin = formats.createPluginInstance (description, asked.sampleRate, asked.limits.maxSamples, error);

    if (plugin == nullptr)
        return refuse (error.isNotEmpty() ? error : juce::String (words::refusals::notLoaded));

    // Its settings as the song keeps them, before it plays.
    if (! asked.state.get().isEmpty())
        setPluginState (*plugin, asked.state.get());

    auto instance = std::make_unique<Instance> (asked.instance, std::move (plugin), std::move (channel), asked.sampleRate);
    messages::OpenInstance::Reply opened { true, {}, instance->describe() };
    instances[asked.instance] = std::move (instance);
    return opened;
}

messages::Done Host::closeInstance (const messages::CloseInstance& asked)
{
    editors.erase (asked.instance);
    instances.erase (asked.instance);
    return {};
}

messages::PrepareInstance::Reply Host::prepareInstance (const messages::PrepareInstance& asked)
{
    // Refused for a rate no plug-in plays at (as a channel that doesn't open is): its channel stays as it was.
    auto* instance = findInstance (asked.instance);
    auto channel = instance != nullptr && isPlayable (asked.sampleRate)
                       ? sandbox::BlockChannel::open (asked.channel.toStdString(), asked.limits)
                       : nullptr;

    if (channel == nullptr)
        return { false };

    instance->prepare (std::move (channel), asked.sampleRate);
    return { true };
}

messages::GetState::Reply Host::getState (const messages::GetState& asked)
{
    auto* instance = findInstance (asked.instance);

    if (instance == nullptr)
        return {};

    // What it changed and waits for the next tick is told before the answer, so that whoever takes the answer knows the
    // values its settings hold (known bug 304: a version saved as the plug-in was given other settings held the values from
    // before them).
    messages::GetState::Reply reply { sandbox::Bytes (instance->getState()) }; // its own, moved in
    instance->takeNotices ([this] (const juce::MemoryBlock& notice) { send (notice); });
    return reply;
}

messages::Done Host::setState (const messages::SetState& asked)
{
    if (auto* instance = findInstance (asked.instance))
        instance->setState (asked.state.get(), asked.number, asked.moved);

    return {};
}

messages::ParameterText::Reply Host::parameterText (const messages::ParameterText& asked)
{
    auto* instance = findInstance (asked.instance);
    return { instance != nullptr ? instance->getParameterText (asked.parameter, (float) asked.value) : juce::String() };
}

messages::ParameterValue::Reply Host::parameterValue (const messages::ParameterValue& asked)
{
    auto* instance = findInstance (asked.instance);
    return { instance != nullptr ? (double) instance->getParameterValue (asked.parameter, asked.text) : 0.0 };
}

messages::Stats::Reply Host::stats (const messages::Stats&)
{
    return { getProcessCpuSeconds(), getProcessMemoryBytes() };
}

messages::Done Host::setProgram (const messages::SetProgram& asked)
{
    if (auto* instance = findInstance (asked.instance))
        instance->setProgram (asked.program, asked.number);

    return {};
}

messages::OpenEditor::Reply Host::openEditor (const messages::OpenEditor& asked)
{
    // The plug-in's own, made once (asked again, the one there is), not shown until Phazite places it.
    const auto id = asked.instance;
    auto* instance = findInstance (id);
    auto& editor = editors[id];

    if (instance != nullptr && editor == nullptr)
    {
        const auto resized = [this, id] (int width, int height)
        { send (sandbox::encode (messages::EditorResized { id, (std::int32_t) width, (std::int32_t) height })); };

        const auto key = [this, id] (bool isDown, const juce::KeyPress& pressed, int scanCode)
        {
            send (sandbox::encode (messages::EditorKey { id, isDown, (std::int32_t) pressed.getKeyCode(),
                                                         (std::int32_t) pressed.getModifiers().getRawFlags(), (std::int32_t) scanCode }));
        };

        editor = std::make_unique<Editor> (instance->getPlugin(), resized, key);
    }

    if (editor == nullptr || ! editor->isOpen())
    {
        editors.erase (id);
        return { false, 0, 0, false };
    }

    const auto bounds = editor->getBounds();
    return { true, (std::int32_t) bounds.getWidth(), (std::int32_t) bounds.getHeight(), editor->isResizable() };
}

messages::Done Host::closeEditor (const messages::CloseEditor& asked)
{
    editors.erase (asked.instance);
    return {};
}

messages::Scan::Reply Host::scan (const messages::Scan& asked)
{
    // What the file holds, as its format finds it: a crash or a hang here is the helper's, which Phazite ends.
    juce::OwnedArray<juce::PluginDescription> found;

    for (auto* format : formats.getFormats())
        if (format->getName() == asked.format)
            format->findAllTypesForFile (found, asked.file);

    // How many it holds, and the first of them that an answer names (sandbox::maxScannedPlugins).
    messages::Scan::Reply reply;
    reply.found = (std::int32_t) found.size();

    for (int i = 0; i < std::min (found.size(), sandbox::maxScannedPlugins); ++i)
        reply.descriptions.push_back (found[i]->createXml()->toString (juce::XmlElement::TextFormat().withoutHeader().singleLine()));

    return reply;
}

void Host::quit (const messages::Quit&)
{
    juce::JUCEApplicationBase::quit();
}

void Host::setParameter (const messages::SetParameter& told)
{
    if (auto* instance = findInstance (told.instance))
        instance->setParameter (told.parameter, (float) told.value, told.number, told.isMoved);
}

void Host::placeEditor (const messages::PlaceEditor& told)
{
    if (const auto found = editors.find (told.instance); found != editors.end())
        found->second->place (told.window, { told.x, told.y, told.width, told.height });
}

void Host::setEditorKeys (const messages::SetEditorKeys& told)
{
    std::vector<juce::KeyPress> keys;
    keys.reserve (told.keys.size());

    for (const auto& [code, modifiers] : told.keys)
        keys.emplace_back (code, juce::ModifierKeys (modifiers), 0);

    if (const auto found = editors.find (told.instance); found != editors.end())
        found->second->setKeys (told.getsEveryKey, std::move (keys), told.places);
}

void Host::playLive (const messages::PlayLive& told)
{
    if (auto* instance = findInstance (told.instance))
        instance->playLive();
}
} // namespace phazite::host
