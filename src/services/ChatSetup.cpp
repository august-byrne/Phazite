// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ChatSetup.h"
#include "services/Download.h"

#include <PhaziteText/services.h>
#include <algorithm>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::services::assistant;

struct ChatSetup::Asked
{
    ChatConnection connection {};
    ChatExchange exchange {};
    ChatExchange::Result result {}; // written on the job's thread before the message thread hears of it
};

ChatSetup::ChatSetup (Settings& s, std::unique_ptr<SecretStore> store)
    : settings (s),
      secrets (std::move (store))
{
    JUCE_ASSERT_MESSAGE_THREAD
    settings.addListener (this);

    // Nothing is asked for as Phazite opens: the settings' group and the first message do.
    const auto& facts = getFacts (getProvider());
    keyHeld = facts.takesKey && secrets->read (facts.id).isNotEmpty();
}

ChatSetup::~ChatSetup()
{
    settings.removeListener (this);
    dropAsked();
    jobs.removeAll (true);
}

ChatProvider ChatSetup::getProvider() const
{
    return findChatProvider (settings.get (Settings::assistantProvider));
}

void ChatSetup::setProvider (ChatProvider provider)
{
    if (provider == getProvider())
        return;

    {
        const juce::ScopedValueSetter<bool> setting (changing, true);
        settings.set (Settings::assistantProvider, getFacts (provider).id);
        settings.set (Settings::assistantModel, {});
    }

    startAfresh();
}

juce::String ChatSetup::getAddress() const
{
    const auto provider = getProvider();

    if (testAddress.first == provider && provider != ChatProvider::none)
        return testAddress.second;

    return provider == ChatProvider::other ? settings.get (Settings::assistantAddress) : juce::String (getFacts (provider).address);
}

juce::String ChatSetup::getServerName() const
{
    return phazite::getServerName (getProvider(), getAddress());
}

juce::String ChatSetup::setAddress (const juce::String& given)
{
    const auto address = tidyChatAddress (given);

    if (address == settings.get (Settings::assistantAddress))
        return {};

    if (address.isNotEmpty() && ! isAllowedChatAddress (address, false))
        return words::addressNotAllowed;

    // The key first, so that it never goes to a server it wasn't given for.
    if (! secrets->remove (getFacts (ChatProvider::other).id))
        return words::keyNotRemoved;

    {
        const juce::ScopedValueSetter<bool> setting (changing, true);
        settings.set (Settings::assistantAddress, address);

        if (getProvider() == ChatProvider::other)
            settings.set (Settings::assistantModel, {});
    }

    startAfresh();
    return {};
}

juce::String ChatSetup::setKey (const juce::String& given)
{
    const auto& facts = getFacts (getProvider());
    const auto key = given.trim();

    if (! facts.takesKey)
        return {};

    if (key.isEmpty())
    {
        if (! secrets->remove (facts.id))
            return words::keyNotRemoved;
    }
    else
    {
        if (! isChatKey (key))
            return words::notAKey;

        // Plain HTTP carries a key where anyone on the way reads it; and without an address it has nowhere to go.
        if (const auto address = getAddress(); ! isAllowedChatAddress (address, true))
            return address.startsWithIgnoreCase ("http:") ? words::keyNeedsHttps : words::addressNotAllowed; // not user text: a scheme

        if (! secrets->write (facts.id, key))
            return words::keyNotSaved;
    }

    startAfresh();
    return {};
}

juce::String ChatSetup::getModel() const
{
    return settings.get (Settings::assistantModel);
}

juce::String ChatSetup::getModelName() const
{
    const auto id = getModel();
    const auto found = std::find_if (models.begin(), models.end(), [&id] (const ChatModel& model) { return model.id == id; });
    return found != models.end() ? found->name : id;
}

void ChatSetup::setModel (const juce::String& id)
{
    if (id == getModel())
        return;

    {
        const juce::ScopedValueSetter<bool> setting (changing, true);
        settings.set (Settings::assistantModel, id);
    }

    tellChanged();
}

bool ChatSetup::canAskForModels() const
{
    const auto& facts = getFacts (getProvider());
    return facts.provider != ChatProvider::none && getAddress().isNotEmpty() && (keyHeld || ! facts.needsKey);
}

bool ChatSetup::isReady() const
{
    return canAskForModels() && getModel().isNotEmpty();
}

juce::String ChatSetup::getProblem() const
{
    if (state == Models::listed && models.empty() && getModel().isEmpty())
        return words::noModelsListed (getServerName());

    return problem;
}

ChatSetup::Reach ChatSetup::getReach() const
{
    const auto provider = getProvider();

    if (provider == ChatProvider::none)
        return Reach::thisComputer;

    if (! isOnThisComputer (getAddress()))
        return Reach::elsewhere;

    if (provider != ChatProvider::ollama)
        return Reach::programHere;

    // Its list says which of its models run elsewhere, and their names do before they are listed ("gpt-oss:120b-cloud").
    const auto id = getModel();
    const auto isListedSo =
        std::any_of (models.begin(), models.end(), [&id] (const ChatModel& model) { return model.id == id && model.elsewhere; });
    return isListedSo || id.endsWithIgnoreCase ("cloud") ? Reach::elsewhere : Reach::thisComputer; // not user text: a model's id
}

ChatConnection ChatSetup::getConnection() const
{
    const auto& facts = getFacts (getProvider());
    ChatConnection connection { .provider = facts.provider, .address = getAddress(), .model = getModel() };

    // Asked again as it is used: the address may have been changed in the settings' file.
    if (facts.takesKey && isAllowedChatAddress (connection.address, true))
        connection.key = secrets->read (facts.id);

    return connection;
}

juce::String ChatSetup::whyUnreachable (const ChatConnection& connection)
{
    if (! isAllowedChatAddress (connection.address, connection.key.isNotEmpty()))
        return words::addressNotAllowed;

    // not user text: an address's scheme
    return connection.address.startsWithIgnoreCase ("https:") && ! Download::canUseWeb() ? juce::String (words::noHttps) : juce::String();
}

//==============================================================================
void ChatSetup::startAfresh()
{
    const auto& facts = getFacts (getProvider());
    dropAsked();
    keyHeld = facts.takesKey && secrets->read (facts.id).isNotEmpty();
    state = Models::notAsked;
    models.clear();
    problem = {};

    if (canAskForModels())
        askForModels();
    else
        tellChanged();
}

void ChatSetup::dropAsked()
{
    if (asked != nullptr)
        asked->exchange.cancel();

    asked = nullptr;
}

void ChatSetup::askForModels()
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (state == Models::asking || ! canAskForModels())
        return;

    const auto connection = getConnection();

    if (const auto why = whyUnreachable (connection); why.isNotEmpty())
    {
        state = Models::failed;
        problem = why;
        tellChanged();
        return;
    }

    state = Models::asking;
    asked = std::make_shared<Asked>();
    asked->connection = connection;

    jobs.add (
        [this, mine = asked, request = makeModelsRequest (connection)] (const BackgroundJobs::ShouldStop&)
        {
            mine->result = mine->exchange.run (request, listTimeout);

            // Its own list alone, still the latest: this goes with every job waited for, so what a job posted runs later
            // only while the list it asked for is this one's.
            juce::MessageManager::callAsync (
                [this, weak = std::weak_ptr<Asked> (mine)]
                {
                    if (const auto answered = weak.lock(); answered != nullptr && ! answered->exchange.isCancelled() && answered == asked)
                        takeModels (*answered);
                });
        });

    tellChanged();
}

void ChatSetup::takeModels (const Asked& answered)
{
    const auto& result = answered.result;
    const auto isOther = answered.connection.provider == ChatProvider::other;
    const auto read = result.status == 200 ? readJson (result.body) : JsonRead {};

    // One of the user's own that has no list says there is no such page, and still answers with a model given by its name.
    if (isOther && result.status == 404)
        problem = {};
    else if (result.status != 200)
        problem = describeChatFailure (answered.connection, result.status, result.body, result.retryAfter);
    else if (! read.value.has_value())
        problem = words::unreadableAnswer;
    else
        problem = {};

    models = read.value.has_value() ? readChatModels (answered.connection.provider, *read.value) : std::vector<ChatModel>();
    state = problem.isEmpty() ? Models::listed : Models::failed;
    asked = nullptr;

    if (state == Models::listed && models.empty() && ! isOther)
    {
        state = Models::failed;
        problem = words::noModels (phazite::getServerName (answered.connection.provider, answered.connection.address));
    }

    // The provider's best known where none is chosen, or the one chosen is gone; else the first that runs where the server is.
    // One given for a server of the user's own stays, listed there or not.
    const auto has = [this] (const juce::String& id)
    { return std::any_of (models.begin(), models.end(), [&id] (const ChatModel& model) { return model.id == id; }); };
    const auto isKept = has (getModel()) || (isOther && getModel().isNotEmpty());

    if (! models.empty() && ! isKept)
    {
        const juce::String preferred (getFacts (answered.connection.provider).preferredModel);
        const auto here = std::find_if (models.begin(), models.end(), [] (const ChatModel& model) { return ! model.elsewhere; });
        const juce::ScopedValueSetter<bool> setting (changing, true);
        settings.set (Settings::assistantModel, has (preferred) ? preferred : (here != models.end() ? here->id : juce::String()));
    }

    tellChanged();
}

void ChatSetup::tellChanged()
{
    listeners.call ([] (Listener& listener) { listener.chatSetupChanged(); });
}

void ChatSetup::settingChanged (const juce::String& key)
{
    // Set by another than this (the settings' group reset).
    if (! changing && (key == Settings::assistantProvider.key || key == Settings::assistantAddress.key))
        startAfresh();
    else if (! changing && key == Settings::assistantModel.key)
        tellChanged();
}

void ChatSetup::setAddressForTests (ChatProvider provider, const juce::String& address)
{
    testAddress = { provider, address };
    startAfresh();
}
} // namespace phazite
