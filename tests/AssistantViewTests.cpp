// SPDX-License-Identifier: AGPL-3.0-or-later
// The AI Assistant in the left panel (ui/shell/AssistantView.h), in the whole window: what it says until a model is chosen,
// and the button that leads to where one is; a message sent with Enter, and Send that is Stop meanwhile; the conversation at
// its end while the user leaves it there; a failure and Try Again; what a screen reader reads; the keys left to the window
// until its field is clicked; and nothing laid out while it can't be seen.
#include "AppScreen.h"
#include "ChatServer.h"
#include "PaintCheck.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "services/Settings.h"
#include "ui/shell/AssistantView.h"
#include "ui/theme/DesignTokens.h"

#include <PhaziteText/services.h>
#include <PhaziteText/ui-shell.h>
#include <atomic>
#include <mutex>
#include <string>
#include <string_view>

namespace
{
using namespace phazite::test;
using namespace std::string_view_literals;
using phazite::ChatProvider;
using phazite::ui::AssistantView;
namespace words = ::phazite::text::ui::shell::assistantView;

// The window with a song open, and a model's server that the test answers for.
struct Screen : public AppScreen
{
    Screen()
    {
        REQUIRE (
            registry.add ({ .id = "options.assistantSettings", .name = "AI Assistant Settings", .perform = [this] { ++settingsOpened; } }));
        session.openAtStartup();
        dispatchPendingMessages();
        REQUIRE (dispatchMessagesUntil ([this] { return ! session.getContext().isHoldingForWork(); }));
    }

    AssistantView& show() { return showView<AssistantView> ("view.assistant"); }

    void chooseModel()
    {
        auto& setup = services.chatSetup;
        setup.setAddressForTests (ChatProvider::ollama, server.getAddress());
        setup.setProvider (ChatProvider::ollama);
        REQUIRE (dispatchMessagesUntil ([&setup] { return setup.isReady(); }));
        dispatchPendingMessages();
    }

    void click (juce::Component& component)
    {
        Mouse mouse (component);
        mouse.click (component.getLocalBounds().getCentre());
        dispatchPendingMessages();
    }

    void type (AssistantView& view, const juce::String& text)
    {
        view.getField().setText (text);
        dispatchPendingMessages();
    }

    void waitForAnswer()
    {
        REQUIRE (dispatchMessagesUntil ([this] { return ! shell.getAssistantChat().isRunning(); }));
        dispatchPendingMessages();
    }

    void setAnswer (const juce::String& said)
    {
        const std::lock_guard held (answering);
        says = said.toStdString();
    }

    juce::String getAnswer()
    {
        const std::lock_guard held (answering);
        return juce::String::fromUTF8 (says.c_str());
    }

    int settingsOpened = 0;
    std::atomic<bool> holds { false }, fails { false };
    std::atomic<bool> calls { false }; // the next answer calls a tool, once
    std::mutex answering;              // the server's thread reads what the test says it answers
    std::string says { "It is in C." };
    ChatServer server { [this] (const ChatServer::Request& request)
                        {
                            if (request.method == "GET")
                                return makeOllamaModels ({ "qwen3:8b" });

                            if (fails)
                                return ChatServer::Answer { .status = 500, .pieces = { "{\"error\":\"no memory\"}" } };

                            if (calls.exchange (false))
                                return makeOllamaAnswer ({}, { { "song_describe", phazite::CommandValue::makeRecord() } });

                            auto answer = makeOllamaAnswer ({ getAnswer() });
                            answer.holds = holds;

                            if (holds)
                                answer.pieces.resize (1);

                            return answer;
                        } };
};
} // namespace

TEST_CASE ("Until a model is chosen, the AI Assistant says so, and its button opens the settings where one is")
{
    Screen screen;
    auto& view = screen.show();
    CHECK (view.getTitle() == "AI Assistant");
    CHECK (view.getHint() == juce::String (words::setup::none));
    CHECK_FALSE (view.getField().isVisible());
    CHECK_FALSE (view.getSendButton().isVisible());
    REQUIRE (view.getChooseButton().isShowing());
    CHECK (view.getChooseButton().getTooltip().startsWith (juce::String (words::tooltips::chooseModel)));
    screen.click (view.getChooseButton());
    CHECK (screen.settingsOpened == 1);
    CHECK (screen.server.countRequests() == 0); // nobody was asked for anything

    // A provider without its key yet, and one with neither address nor key.
    auto& setup = screen.services.chatSetup;
    setup.setProvider (ChatProvider::claude);
    CHECK (view.getHint() == juce::String (words::setup::key ("Claude"sv)));
    setup.setProvider (ChatProvider::other);
    CHECK (view.getHint() == juce::String (words::setup::address));

    screen.chooseModel();
    CHECK (view.getHint() == juce::String (words::hint));
    CHECK_FALSE (view.getChooseButton().isVisible());
    CHECK (view.getField().isShowing());
    CHECK (view.getModelButton().getButtonText() == "qwen3:8b");
    CHECK (view.getModelButton().getTooltip() == juce::String (words::tooltips::modelHere));
    screen.click (view.getModelButton());
    CHECK (screen.settingsOpened == 2);
    checkChildrenApart (view);
    checkPaints (view, "the AI Assistant with nothing said yet");
}

TEST_CASE ("A message is sent with Enter, Send is Stop until the answer ends, and both show in the conversation")
{
    Screen screen;
    screen.chooseModel();
    auto& view = screen.show();
    auto& send = view.getSendButton();
    CHECK_FALSE (send.isEnabled());
    CHECK_FALSE (view.getNewButton().isEnabled());

    // The view takes the keys as it shows, not its field: Space plays on until the field is clicked.
    CHECK_FALSE (view.getField().hasKeyboardFocus (true));
    screen.click (view.getField());
    REQUIRE (view.getField().hasKeyboardFocus (true));

    screen.type (view, "What key");
    CHECK (send.isEnabled());
    CHECK (send.getTitle() == juce::String (words::buttons::send));

    // Shift and Enter start a line, which the field grows for.
    const auto oneLine = view.getField().getHeight();
    view.getField().moveCaretToEnd();
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::returnKey, juce::ModifierKeys::shiftModifier, 0));
    dispatchPendingMessages();
    CHECK (view.getField().getText() == "What key\n");
    CHECK (view.getField().getHeight() > oneLine);
    screen.type (view, "What key?");
    CHECK (view.getField().getHeight() == oneLine);

    screen.holds = true;
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    CHECK (view.getField().getText().isEmpty());
    CHECK (screen.shell.getAssistantChat().isRunning());
    CHECK (view.showsThinking());
    CHECK (send.isEnabled());
    CHECK (send.getTitle() == juce::String (words::buttons::stop));
    CHECK (view.getHint().isEmpty());
    REQUIRE (dispatchMessagesUntil ([&view] { return view.getNumEntries() == 2; }));
    CHECK_FALSE (view.showsThinking()); // the answer shows as it is written
    CHECK (view.getEntry (0).getTitle() == juce::String (words::said::you ("What key?"sv)));
    CHECK (view.getEntry (1).getTitle() == "It is in C.");
    checkPaints (view, "the AI Assistant answering");

    // Its Stop stays while it goes on, even with no model chosen for the next.
    auto& settings = screen.services.settings;
    settings.set (phazite::Settings::assistantModel, {});
    CHECK_FALSE (screen.services.chatSetup.isReady());
    CHECK (send.isShowing());
    CHECK (send.isEnabled());
    CHECK_FALSE (view.getChooseButton().isVisible());
    settings.set (phazite::Settings::assistantModel, "qwen3:8b");

    // Another can be written meanwhile, but not sent.
    screen.type (view, "And the tempo?");
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    CHECK (view.getField().getText() == "And the tempo?");

    screen.click (send);
    screen.waitForAnswer();
    CHECK (send.getTitle() == juce::String (words::buttons::send));
    CHECK (send.isEnabled());
    CHECK (view.getNumEntries() == 3);
    CHECK (view.getEntry (2).getTitle() == juce::String (::phazite::text::services::assistant::stopped));

    screen.holds = false;
    screen.click (send);
    screen.waitForAnswer();
    CHECK (view.getNumEntries() == 5);

    REQUIRE (view.getNewButton().isEnabled());
    screen.click (view.getNewButton());
    CHECK (view.getNumEntries() == 0);
    CHECK (view.getHint() == juce::String (words::hint));
}

TEST_CASE ("The conversation follows its end, unless the user scrolled back, and wraps to the panel's width")
{
    Screen screen;
    screen.chooseModel();
    auto& view = screen.show();
    juce::String longText;

    for (int line = 0; line < 60; ++line)
        longText << "Line " << line << " of an answer that is long enough to wrap in a panel this narrow.\n";

    screen.setAnswer (longText);
    const auto say = [&]
    {
        screen.type (view, "Go on");
        view.send();
        screen.waitForAnswer();
    };
    say();

    auto& scroll = view.getScroll();
    const auto getEnd = [&scroll] { return scroll.getViewedComponent()->getHeight() - scroll.getViewHeight(); };
    REQUIRE (getEnd() > 0);
    CHECK (scroll.getViewPositionY() == getEnd());

    // The entries one under the other, each as wide as the view leaves them.
    for (int i = 1; i < view.getNumEntries(); ++i)
        CHECK (view.getEntry (i).getY() >= view.getEntry (i - 1).getBottom());

    CHECK (view.getEntry (1).getRight() <= scroll.getViewWidth());

    // An answer that comes while the user reads further up leaves them there; their own message goes to the end.
    screen.holds = true;
    screen.type (view, "More");
    view.send();
    CHECK (scroll.getViewPositionY() == getEnd());
    scroll.setViewPosition (0, 40);
    REQUIRE (dispatchMessagesUntil ([&view] { return view.getNumEntries() == 4; }));
    CHECK (scroll.getViewPositionY() == 40);
    screen.shell.getAssistantChat().stop();

    // Hidden, it lays out nothing; shown again, it has what came meanwhile.
    REQUIRE (screen.registry.invoke ("view.assistant"));
    dispatchPendingMessages();
    REQUIRE_FALSE (view.isShowing());
    const auto shown = view.getNumEntries();
    screen.holds = false;
    REQUIRE (screen.shell.getAssistantChat().send ("While hidden"));
    screen.waitForAnswer();
    CHECK (view.getNumEntries() == shown);
    REQUIRE (screen.registry.invoke ("view.assistant"));
    dispatchPendingMessages();
    CHECK (view.getNumEntries() == shown + 2);
}

TEST_CASE ("A failure says why, with Try Again under it until it is asked again")
{
    Screen screen;
    screen.chooseModel();
    auto& view = screen.show();
    screen.fails = true;
    screen.type (view, "Hello");
    view.send();
    screen.waitForAnswer();
    REQUIRE (view.getNumEntries() == 2);
    CHECK (view.getEntry (1).getTitle() == juce::String (::phazite::text::services::assistant::refusedSaying ("Ollama"sv, "no memory"sv)));
    REQUIRE (view.getTryAgainButton().isShowing());
    CHECK (view.getTryAgainButton().getTooltip() == juce::String (words::tooltips::tryAgain));
    checkPaints (view, "the AI Assistant's failure");

    // Its button is as wide as its name again once the panel, narrowed to nothing, is wide again.
    const auto bounds = view.getBounds();
    const auto buttonWidth = view.getTryAgainButton().getWidth();
    view.setSize (1, bounds.getHeight());
    view.setBounds (bounds);
    CHECK (view.getTryAgainButton().getWidth() == buttonWidth);

    screen.fails = false;
    screen.click (view.getTryAgainButton());
    screen.waitForAnswer();
    CHECK_FALSE (view.getTryAgainButton().isVisible());
    CHECK (view.getEntry (view.getNumEntries() - 1).getTitle() == "It is in C.");
}

TEST_CASE ("A command the model runs shows as a line of the conversation, tall enough for its icon")
{
    Screen screen;
    screen.chooseModel();
    auto& view = screen.show();
    screen.calls = true;
    screen.type (view, "What is in the song?");
    view.send();
    screen.waitForAnswer();
    REQUIRE (view.getNumEntries() == 3);
    CHECK (view.getEntry (1).getTitle() == juce::String (words::said::stepDone ("Describe Song"sv)));
    CHECK ((float) view.getEntry (1).getHeight() >= phazite::ui::History::rowIconSize);
    CHECK (view.getEntry (2).getTitle() == "It is in C.");
}

TEST_CASE ("No control or word of the AI Assistant is cut in the panel as it opens")
{
    Screen screen;
    screen.chooseModel();
    auto& view = screen.show();
    screen.type (view, "Hello");
    view.send();
    screen.waitForAnswer();
    CHECK (findCutControls (view) == juce::StringArray());
    CHECK (findCutWords (view) == juce::StringArray());
    checkChildrenApart (view);
}
