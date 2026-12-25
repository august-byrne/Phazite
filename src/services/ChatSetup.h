// SPDX-License-Identifier: AGPL-3.0-or-later
// The model the Assistant talks to, as the user chose it in the settings' AI group: whose it is (ChatFormats.h), at what
// address, with what key, and which of its models. None at first, and then nothing is sent anywhere. Choosing a provider, or
// giving its key, asks its server for its models, which shows whether it can be reached and the key is good; the model the
// provider is best known for is chosen where the list has it, else the first; a server of the user's own may have no list,
// so there a model can be given by its name. Each provider's key is kept apart in the system's store of secrets
// (SecretStore.h), so that going back to one needs no key again, and is read from there as it is needed; the rest is in the
// settings. A key given for a server of the user's own goes with that server's address: another address, no key. Message
// thread.
#pragma once

#include "model/base/BackgroundJobs.h"
#include "services/ChatExchange.h"
#include "services/ChatFormats.h"
#include "services/SecretStore.h"
#include "services/Settings.h"

#include <juce_events/juce_events.h>

#include <memory>
#include <vector>

namespace phazite
{
class ChatSetup : private Settings::Listener
{
public:
    ChatSetup (Settings&, std::unique_ptr<SecretStore>);
    ~ChatSetup() override; // a list being read is cancelled, and waited for

    ChatProvider getProvider() const;
    void setProvider (ChatProvider); // its models are asked for where it has what it needs

    // Another server's address (ChatProvider::other), empty before it is given; setAddress() says why it isn't one, or
    // nothing where it took it. A new one drops the key and the model of the one before.
    juce::String getAddress() const;
    juce::String setAddress (const juce::String&);
    juce::String getServerName() const; // the provider's, or where another server is (ChatFormats.h)

    // The provider's key: whether there is one (it is never shown again), and one given, or an empty one to remove it.
    // setKey() says why it wasn't kept, or nothing where it was.
    bool hasKey() const { return keyHeld; }
    juce::String setKey (const juce::String&);

    juce::String getModel() const; // its id, empty while none is chosen
    juce::String getModelName() const;
    void setModel (const juce::String& id); // one listed, or for another server any that it knows

    // Its models, as its server listed them last: asked for as the provider, its key or its address changes, and by
    // askForModels() (the settings shown, Try Again).
    enum class Models
    {
        notAsked, // no provider, or its key or address isn't given yet
        asking,
        listed,
        failed // why in getProblem()
    };

    bool canAskForModels() const; // it has the address and the key it needs
    void askForModels();
    Models getModelsState() const noexcept { return state; }
    const std::vector<ChatModel>& getModels() const noexcept { return models; }
    juce::String getProblem() const; // or that another server lists none, while no model is given

    // Where what the model reads of a song goes, as far as Phazite can know, each further than the one before: no further than
    // this computer (Ollama, which says which of its models run on its maker's servers); to a program on this computer that
    // may pass it on, as LM Studio does with a model of another computer's and a server of the user's own may; or to another
    // computer.
    enum class Reach
    {
        thisComputer,
        programHere,
        elsewhere
    };

    Reach getReach() const;

    // Whether a message can be sent, and who is asked, with the key.
    bool isReady() const;
    ChatConnection getConnection() const;

    // Why a connection can't be used at all, whoever answers there: its address isn't one that may be asked, or this build
    // has no HTTPS. Nothing where it can.
    static juce::String whyUnreachable (const ChatConnection&);

    // Told on the message thread as any of it changes.
    struct Listener
    {
        virtual ~Listener() = default;
        virtual void chatSetupChanged() = 0;
    };

    void addListener (Listener* listener) { listeners.add (listener); }
    void removeListener (Listener* listener) { listeners.remove (listener); }

    // Another address for a provider's server: tests'.
    void setAddressForTests (ChatProvider, const juce::String& address);

    static constexpr int listTimeout = 10000; // milliseconds

private:
    struct Asked; // one list asked for: its answer, once it comes

    Settings& settings;
    std::unique_ptr<SecretStore> secrets;
    bool keyHeld = false; // whether the store has the provider's key, looked up as the provider or the key changes
    Models state = Models::notAsked;
    std::vector<ChatModel> models;
    juce::String problem;
    std::shared_ptr<Asked> asked; // the latest, which alone is listened to
    std::pair<ChatProvider, juce::String> testAddress { ChatProvider::none, {} };
    bool changing = false; // it sets the settings itself
    juce::ListenerList<Listener> listeners;
    BackgroundJobs jobs { "Phazite AI models", 1, juce::Thread::Priority::background }; // not user text: a thread's name

    void startAfresh(); // what was listed forgotten, the key looked up, and the models asked for
    void dropAsked();
    void takeModels (const Asked&);
    void tellChanged();
    void settingChanged (const juce::String& key) override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ChatSetup)
};
} // namespace phazite
