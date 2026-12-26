// SPDX-License-Identifier: AGPL-3.0-or-later
// Reaching the AI Assistant's models: a request to a server and its answer in pieces, ended from another thread, over the
// system's web and over a plain socket (services/ChatExchange.h); the choice of a provider, its key and its model, from a
// server of the tests' own (services/ChatSetup.h); and the system's store the keys are kept in, under a name of the test's own
// (SecretStore.h).
#include "ChatServer.h"
#include "SoundPackTestHelpers.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "services/ChatExchange.h"
#include "services/ChatSetup.h"
#include "services/SecretStore.h"
#include "services/Settings.h"

#include <PhaziteText/services.h>
#include <atomic>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#if ! JUCE_WINDOWS
    #include <sys/stat.h>
#endif

namespace
{
using namespace phazite::test;
using namespace std::string_view_literals;
using phazite::ChatExchange;
using phazite::ChatProvider;
using phazite::ChatSetup;
using phazite::CommandValue;
using phazite::Settings;
using Models = phazite::ChatSetup::Models;
using Reach = phazite::ChatSetup::Reach;
namespace words = ::phazite::text::services::assistant;

// The choice of a model, with settings and keys in memory.
struct Chosen
{
    Settings settings; // in memory: no file is given
    phazite::MemorySecretStore* store = nullptr;
    std::unique_ptr<ChatSetup> setup;

    Chosen()
    {
        auto secrets = std::make_unique<phazite::MemorySecretStore>();
        store = secrets.get();
        setup = std::make_unique<ChatSetup> (settings, std::move (secrets));
    }

    Models waitForModels()
    {
        REQUIRE (dispatchMessagesUntil ([this] { return setup->getModelsState() != Models::asking; }));
        return setup->getModelsState();
    }
};

struct CountChanges final : public ChatSetup::Listener
{
    explicit CountChanges (ChatSetup& s)
        : setup (s)
    {
        setup.addListener (this);
    }

    ~CountChanges() override { setup.removeListener (this); }

    void chatSetupChanged() override { ++count; }

    ChatSetup& setup;
    int count = 0;
};
} // namespace

namespace
{
// The way a test's requests go, for as long as it holds this, the test run once for each: over the system's web, and, as where
// there is none (a Linux without libcurl), over a plain socket.
std::unique_ptr<WithoutWeb> goEachWay()
{
    std::unique_ptr<WithoutWeb> withoutWeb;
    SUBCASE ("over the system's web")
    {
    }
    SUBCASE ("over a plain socket")
    {
        withoutWeb = std::make_unique<WithoutWeb>();
    }
    return withoutWeb;
}
} // namespace

TEST_CASE ("A request to a model's server is sent whole, and its answer read in pieces as they come")
{
    const auto way = goEachWay();
    const std::string body = "{\"text\":\"Gr\xc3\xb6\xc3\x9f"
                             "e\"}";
    ChatServer server { [] (const ChatServer::Request& request)
                        {
                            // In chunks, as most servers write an answer whose length they don't know yet.
                            if (request.path == "/chunks")
                                return ChatServer::Answer { .pieces = { "4\r\none\n\r\n", "4\r\ntwo\n\r", "\n5\r\nthree\r\n0\r\n\r\n" },
                                                            .headers = "Transfer-Encoding: chunked\r\n" };

                            return ChatServer::Answer { .pieces = { "one\n", "two\n", "thr", "ee" } };
                        } };
    ChatExchange exchange;

    for (const juce::String path : { "/v1/chat", "/chunks" })
    {
        INFO (path);
        std::string came;
        const auto result = exchange.run ({ .address = server.getAddress() + path,
                                            .headers = "Content-Type: application/json\r\nAuthorization: Bearer test-key",
                                            .body = body },
                                          hangTimeout,
                                          [&came] (std::string_view piece)
                                          {
                                              came += piece;
                                              return true;
                                          });
        CHECK (result.status == 200);
        CHECK (result.body.empty());
        CHECK (came == "one\ntwo\nthree");

        const auto request = server.getRequests().back();
        CHECK (request.method == "POST");
        CHECK (request.path == path);
        CHECK (request.body == body);
        CHECK (request.getHeader ("Host") == server.getAddress().fromFirstOccurrenceOf ("://", false, false));
        CHECK (request.getHeader ("Content-Type") == "application/json");
        CHECK (request.getHeader ("Authorization") == "Bearer test-key");

        // Nothing taking its pieces, it is kept whole.
        CHECK (exchange.run ({ .address = server.getAddress() + path }, hangTimeout).body == came);
        CHECK (server.getRequests().back().method == "GET");
    }

    CHECK (server.countRequests() == 4);
}

TEST_CASE ("An answer whose taker wants no more of it is left there, and one kept is cut at its most")
{
    const auto way = goEachWay();
    ChatServer server { [] (const ChatServer::Request& request)
                        {
                            return ChatServer::Answer { .status = request.path == "/refused" ? 500 : 200,
                                                        .pieces = { std::string (ChatExchange::maxErrorBytes, 'a') + "\n", "more\n" } };
                        } };
    ChatExchange exchange;
    int taken = 0;
    CHECK (exchange
               .run ({ .address = server.getAddress() }, hangTimeout,
                     [&taken] (std::string_view)
                     {
                         ++taken;
                         return false;
                     })
               .status
           == 200);
    CHECK (taken == 1);

    const auto refused = exchange.run ({ .address = server.getAddress() + "/refused" }, hangTimeout);
    CHECK (refused.status == 500);
    CHECK (refused.body == std::string (ChatExchange::maxErrorBytes, 'a'));
    CHECK_FALSE (refused.whole);
}

TEST_CASE ("Over a plain socket, a server is reached by its name or its number, whole address and all, and HTTPS isn't tried")
{
    const WithoutWeb withoutWeb;
    ChatServer server { [] (const ChatServer::Request&) { return ChatServer::Answer { .pieces = { "here" } }; } };
    const auto port = server.getAddress().fromLastOccurrenceOf (":", true, false);
    ChatExchange exchange;

    // Not on Windows, which looks for the name at ::1 first, where nothing listens: JUCE's connection waits there for all the
    // time it has. JUCE workaround T14 (docs/juce-workarounds.md).
#if ! JUCE_WINDOWS
    CHECK (exchange.run ({ .address = "http://localhost" + port }, hangTimeout).body == "here");
#endif
    CHECK (exchange.run ({ .address = server.getAddress() }, hangTimeout).body == "here");
    CHECK (server.getRequests().back().path == "/");
    CHECK (exchange.run ({ .address = "HTTP://127.0.0.1" + port + "/a?b=c" }, hangTimeout).body == "here");
    CHECK (server.getRequests().back().path == "/a?b=c");

    // No HTTPS without the web, not even asked for.
    const auto asked = server.countRequests();
    CHECK (exchange.run ({ .address = "https://127.0.0.1" + port }, hangTimeout).status == 0);
    CHECK (server.countRequests() == asked);
}

TEST_CASE ("Over a plain socket, what a server says before it has read a whole request is read, though it closes there")
{
    const WithoutWeb withoutWeb;
    ChatServer server { [] (const ChatServer::Request&) { return ChatServer::Answer { .status = 413, .pieces = { "too much" } }; }, false };
    ChatExchange exchange;

    // More than the two sides' buffers hold, so that it can't all be sent.
    const auto refused = exchange.run ({ .address = server.getAddress(), .body = std::string (16 * 1024 * 1024, 'a') }, hangTimeout);
    CHECK (server.countRequests() == 1);

#if JUCE_LINUX
    CHECK (refused.status == 413);
    CHECK (refused.body == "too much");
#else
    // Elsewhere the system can drop an answer not read yet as the other side resets the connection.
    CHECK ((refused.status == 413 || refused.status == 0));
#endif
}

TEST_CASE ("A server's refusal comes with its words and how long to wait, and a redirect isn't followed")
{
    const auto way = goEachWay();
    ChatServer server { [] (const ChatServer::Request& request)
                        {
                            if (request.path == "/moved")
                                return ChatServer::Answer { .status = 302, .headers = "Location: /elsewhere\r\n" };

                            return ChatServer::Answer { .status = 429,
                                                        .pieces = { "{\"error\":\"slow down\"}" },
                                                        .headers = "Retry-After: 7\r\n" };
                        } };

    bool pieceCame = false;
    const auto takePiece = [&pieceCame] (std::string_view)
    {
        pieceCame = true;
        return true;
    };
    ChatExchange exchange;
    const auto refused = exchange.run ({ .address = server.getAddress() + "/v1" }, hangTimeout, takePiece);
    CHECK (refused.status == 429);
    CHECK (refused.body == "{\"error\":\"slow down\"}");
    CHECK (refused.retryAfter == "7");
    CHECK_FALSE (pieceCame);

    // It could carry the key to another server.
    CHECK (exchange.run ({ .address = server.getAddress() + "/moved" }, hangTimeout).status == 302);
    CHECK (server.countRequests() == 2);
}

TEST_CASE ("A request is ended from another thread while its server says nothing, and none is sent after")
{
    const auto way = goEachWay();
    ChatServer server { [] (const ChatServer::Request&) { return ChatServer::Answer { .pieces = { "first\n" }, .holds = true }; } };
    ChatExchange exchange;
    juce::WaitableEvent firstCame;
    ChatExchange::Result result;
    std::thread reader (
        [&]
        {
            result = exchange.run ({ .address = server.getAddress() }, hangTimeout,
                                   [&firstCame] (std::string_view)
                                   {
                                       firstCame.signal();
                                       return true;
                                   });
        });
    const auto came = firstCame.wait (hangTimeout);
    exchange.cancel();
    reader.join(); // hangs where cancel() doesn't end the read
    CHECK (came);
    CHECK (exchange.isCancelled());
    CHECK (result.status == 200);
    CHECK (exchange.run ({ .address = server.getAddress() }, hangTimeout).status == 0);
    CHECK (server.countRequests() == 1);
}

//==============================================================================
TEST_CASE ("No model is chosen at first, and nothing is asked of anyone")
{
    Chosen chosen;
    auto& setup = *chosen.setup;
    CHECK (setup.getProvider() == ChatProvider::none);
    CHECK_FALSE (setup.isReady());
    CHECK_FALSE (setup.canAskForModels());
    CHECK (setup.getReach() == Reach::thisComputer);
    setup.askForModels();
    CHECK (setup.getModelsState() == Models::notAsked);
}

TEST_CASE ("A provider's own server is on another computer, which Phazite says before it sends anything there")
{
    Chosen chosen;
    auto& setup = *chosen.setup;

    for (const auto provider : { ChatProvider::claude, ChatProvider::openAi, ChatProvider::gemini })
    {
        const auto& facts = phazite::getFacts (provider);
        INFO (facts.id);
        setup.setProvider (provider);
        CHECK (setup.getAddress() == juce::String (facts.address)); // the real one, asked nothing as it has no key
        CHECK_FALSE (setup.canAskForModels());
        CHECK (setup.getModelsState() == Models::notAsked);
        CHECK (setup.getReach() == Reach::elsewhere);
    }
}

TEST_CASE ("A server on this computer is asked for its models as it is chosen, and the first that runs there is taken")
{
    ChatServer server { [] (const ChatServer::Request&) { return makeOllamaModels ({ "qwen3:8b", "llama4:8b" }, { "big:120b-cloud" }); } };
    Chosen chosen;
    auto& setup = *chosen.setup;
    const CountChanges changes (setup);
    setup.setAddressForTests (ChatProvider::ollama, server.getAddress());
    setup.setProvider (ChatProvider::ollama);
    CHECK (setup.getModelsState() == Models::asking);
    REQUIRE (chosen.waitForModels() == Models::listed);
    CHECK (changes.count >= 2);
    REQUIRE (setup.getModels().size() == 3);
    CHECK (setup.getModel() == "qwen3:8b");
    CHECK (setup.isReady());
    CHECK (setup.getReach() == Reach::thisComputer);
    CHECK (server.getRequests().at (0).path == "/api/tags");
    CHECK (server.getRequests().at (0).method == "GET");

    // One that Ollama runs on its maker's servers.
    setup.setModel ("big:120b-cloud");
    CHECK (setup.getReach() == Reach::elsewhere);

    // Kept: another start of Phazite has it, asks nothing, and says before any list that it runs elsewhere.
    ChatSetup again (chosen.settings, std::make_unique<phazite::MemorySecretStore>());
    CHECK (again.getProvider() == ChatProvider::ollama);
    CHECK (again.getModel() == "big:120b-cloud");
    CHECK (again.isReady());
    CHECK (again.getReach() == Reach::elsewhere);
    CHECK (again.getModelsState() == Models::notAsked);
    CHECK (server.countRequests() == 1);

    // None: nothing of it is left.
    setup.setProvider (ChatProvider::none);
    CHECK_FALSE (setup.isReady());
    CHECK (setup.getModels().empty());
    CHECK (setup.getModel().isEmpty());
}

TEST_CASE ("A provider that takes a key is asked once it has one, which the settings never hold, and takes its best known model")
{
    ChatServer server {
        [] (const ChatServer::Request& request)
        {
            if (request.getHeader ("x-api-key") != "good-key")
                return ChatServer::Answer { .status = 401, .pieces = { "{}" } };

            return ChatServer::Answer { .pieces = { "{\"data\":[{\"id\":\"claude-haiku-5-5\",\"display_name\":\"Claude Haiku 5.5\"},"
                                                    "{\"id\":\"claude-opus-5-5\",\"display_name\":\"Claude Opus 5.5\"}]}" } };
        }
    };
    Chosen chosen;
    auto& setup = *chosen.setup;
    setup.setAddressForTests (ChatProvider::claude, server.getAddress());
    setup.setProvider (ChatProvider::claude);
    CHECK (setup.getModelsState() == Models::notAsked);
    CHECK (server.countRequests() == 0);

    CHECK (setup.setKey ("two words") == juce::String (words::notAKey));
    CHECK_FALSE (setup.hasKey());

    CHECK (setup.setKey (" bad-key ").isEmpty());
    CHECK (setup.hasKey());
    REQUIRE (chosen.waitForModels() == Models::failed);
    CHECK (setup.getProblem() == juce::String (words::keyRefused ("Claude"sv)));
    CHECK_FALSE (setup.isReady());

    CHECK (setup.setKey ("good-key").isEmpty());
    REQUIRE (chosen.waitForModels() == Models::listed);
    CHECK (setup.getProblem().isEmpty());
    CHECK (setup.getModel() == "claude-opus-5-5");
    CHECK (setup.getModelName() == "Claude Opus 5.5");
    CHECK (setup.isReady());
    CHECK (setup.getConnection().key == "good-key");
    CHECK (chosen.store->read ("claude") == "good-key");

    CHECK (chosen.settings.get (Settings::assistantProvider) == "claude");
    CHECK (chosen.settings.get (Settings::assistantModel) == "claude-opus-5-5");
    CHECK (chosen.settings.get (Settings::assistantAddress).isEmpty());

    // Back to it, no key asked for again.
    setup.setProvider (ChatProvider::none);
    CHECK_FALSE (setup.hasKey());
    setup.setProvider (ChatProvider::claude);
    CHECK (setup.hasKey());
    REQUIRE (chosen.waitForModels() == Models::listed);

    // Removed, or not kept where the store refuses it, which says so.
    CHECK (setup.setKey ({}).isEmpty());
    CHECK_FALSE (setup.hasKey());
    CHECK_FALSE (setup.isReady());
    CHECK (chosen.store->read ("claude").isEmpty());
    chosen.store->refusesWrites = true;
    CHECK (setup.setKey ("good-key") == juce::String (words::keyNotSaved));
    CHECK_FALSE (setup.hasKey());
}

TEST_CASE ("Another server's key goes with its address, and never over plain HTTP to another computer")
{
    Chosen chosen;
    auto& setup = *chosen.setup;
    setup.setProvider (ChatProvider::other);
    CHECK_FALSE (setup.canAskForModels());
    CHECK (setup.setAddress ("example.com") == juce::String (words::addressNotAllowed));
    CHECK (setup.setAddress ("http://example.com/v1") == juce::String (words::addressNotAllowed));
    CHECK (setup.getAddress().isEmpty());

    // A key has nowhere to go before there is one.
    CHECK (setup.setKey ("a-key") == juce::String (words::addressNotAllowed));
    CHECK_FALSE (setup.hasKey());

    ChatServer server { [] (const ChatServer::Request&) { return ChatServer::Answer { .pieces = { "{\"data\":[{\"id\":\"one\"}]}" } }; } };
    CHECK (setup.setAddress (server.getAddress() + "/v1/").isEmpty());
    REQUIRE (chosen.waitForModels() == Models::listed);
    CHECK (setup.getAddress() == server.getAddress() + "/v1");
    CHECK (server.getRequests().at (0).path == "/v1/models");
    CHECK (server.getRequests().at (0).getHeader ("Authorization").isEmpty());
    CHECK (setup.getServerName() == "127.0.0.1");
    CHECK (setup.getReach() == Reach::programHere); // which may ask another computer

    CHECK (setup.setKey ("a-key").isEmpty());
    REQUIRE (chosen.waitForModels() == Models::listed);
    CHECK (server.getRequests().back().getHeader ("Authorization") == "Bearer a-key");

    // Another address: the key of the one before isn't sent there.
    ChatServer another { [] (const ChatServer::Request&) { return ChatServer::Answer { .pieces = { "{\"data\":[{\"id\":\"two\"}]}" } }; } };
    CHECK (setup.setAddress (another.getAddress()).isEmpty());
    CHECK_FALSE (setup.hasKey());
    REQUIRE (chosen.waitForModels() == Models::listed);
    CHECK (setup.getModel() == "two");
    CHECK (another.getRequests().at (0).getHeader ("Authorization").isEmpty());

    // On the local network it is asked without a key alone. Nothing is asked here: no address of a computer that may be there.
    setup.setAddressForTests (ChatProvider::other, "http://192.0.2.1:9");
    CHECK (setup.setKey ("a-key") == juce::String (words::keyNeedsHttps));
}

TEST_CASE ("A server of the user's own that lists no models answers with one given by its name, which stays")
{
    std::atomic<bool> lists { false };
    ChatServer server { [&lists] (const ChatServer::Request&)
                        {
                            return lists ? ChatServer::Answer { .pieces = { "{\"data\":[{\"id\":\"one\"}]}" } }
                                         : ChatServer::Answer { .status = 404, .pieces = { "Not here" } };
                        } };
    Chosen chosen;
    auto& setup = *chosen.setup;
    setup.setProvider (ChatProvider::other);
    CHECK (setup.setAddress (server.getAddress()).isEmpty());
    REQUIRE (chosen.waitForModels() == Models::listed);
    CHECK (setup.getModels().empty());
    CHECK_FALSE (setup.isReady());
    CHECK (setup.getProblem() == juce::String (words::noModelsListed ("127.0.0.1"sv)));

    setup.setModel ("my-model");
    CHECK (setup.isReady());
    CHECK (setup.getProblem().isEmpty());
    CHECK (setup.getModelName() == "my-model");
    CHECK (setup.getConnection().model == "my-model");

    // It may know one that it doesn't list.
    lists = true;
    setup.askForModels();
    REQUIRE (chosen.waitForModels() == Models::listed);
    CHECK (setup.getModels().size() == 1);
    CHECK (setup.getModel() == "my-model");
}

TEST_CASE ("A server that isn't there, or lists nothing Phazite can use, says so, and is asked again when told to")
{
    int port = 0;

    {
        juce::StreamingSocket closed;
        REQUIRE (closed.createListener (0, "127.0.0.1"));
        port = closed.getBoundPort();
    }

    Chosen chosen;
    auto& setup = *chosen.setup;
    setup.setAddressForTests (ChatProvider::ollama, "http://127.0.0.1:" + juce::String (port));
    setup.setProvider (ChatProvider::ollama);
    REQUIRE (chosen.waitForModels() == Models::failed);
    CHECK (setup.getProblem() == juce::String (words::notRunning ("Ollama"sv)));

    ChatServer server { [] (const ChatServer::Request&) { return makeOllamaModels ({ "nomic-embed-text" }); } };
    setup.setAddressForTests (ChatProvider::ollama, server.getAddress());
    REQUIRE (chosen.waitForModels() == Models::failed);
    CHECK (setup.getProblem() == juce::String (words::noModels ("Ollama"sv)));
    setup.askForModels();
    REQUIRE (chosen.waitForModels() == Models::failed);
    CHECK (server.countRequests() == 2);
}

TEST_CASE ("A list still awaited is dropped as another provider is chosen, and as Phazite closes")
{
    ChatServer server { [] (const ChatServer::Request&) { return ChatServer::Answer { .holds = true }; } };
    Chosen chosen;
    chosen.setup->setAddressForTests (ChatProvider::ollama, server.getAddress());
    chosen.setup->setProvider (ChatProvider::ollama);
    REQUIRE (dispatchMessagesUntil ([&server] { return server.countRequests() == 1; }));
    chosen.setup->setProvider (ChatProvider::none);
    REQUIRE (dispatchMessagesUntil ([&server] { return server.countGone() == 1; }));
    CHECK (chosen.setup->getModelsState() == Models::notAsked);

    chosen.setup->setProvider (ChatProvider::ollama);
    REQUIRE (dispatchMessagesUntil ([&server] { return server.countRequests() == 2; }));
    chosen.setup = nullptr; // hangs where it waits for the server
    dispatchPendingMessages();
}

//==============================================================================
TEST_CASE ("The system's store keeps a secret by its name until it is removed")
{
    TemporaryFolder temporary;
    const auto store = phazite::SecretStore::makeForSystem (temporary.folder);
    const auto name = "test" + juce::Uuid().toString(); // never a provider's
    const juce::ScopeGuard removed { [&store, &name] { store->remove (name); } };

    CHECK (store->read (name).isEmpty());
    CHECK (store->remove (name)); // none there is as asked
    REQUIRE (store->write (name, "first-secret"));
    CHECK (store->read (name) == "first-secret");
    const auto files = temporary.folder.findChildFiles (juce::File::findFiles, false);

#if JUCE_WINDOWS
    CHECK (files.isEmpty()); // in the system's store
#else
    // A file that no other account of the computer can read.
    struct stat info {};
    REQUIRE (files.size() == 1);
    REQUIRE (::stat (files[0].getFullPathName().toRawUTF8(), &info) == 0);
    CHECK ((info.st_mode & 0777) == 0600);
#endif

    REQUIRE (store->write (name, "second-secret"));
    CHECK (store->read (name) == "second-secret");
    CHECK (store->read (name + "x").isEmpty());
    CHECK_FALSE (store->write (name, {}));
    CHECK (store->remove (name));
    CHECK (store->read (name).isEmpty());
}
