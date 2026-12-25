// SPDX-License-Identifier: AGPL-3.0-or-later
// The AI Assistant in the left panel, as VS Code's chat: the conversation (services/AssistantChat.h), the messages sent in
// boxes, the answers as plain text as they are written, and between them a line for each command the model ran, with why where
// one failed; under it the field for the next message (Enter sends it, Shift+Enter starts a line) with Send, which is Stop
// while an answer is under way, and the model's name, which opens the settings' AI Assistant group. Until a model is chosen
// there, a sentence says what is missing, and a button opens that group. A right-click on a message copies it. The
// conversation scrolls to what comes last while its end is in view, and stays where the user scrolled it otherwise. It lays
// nothing out while it can't be seen, and catches up as it is seen again.
#pragma once

#include "services/AssistantChat.h"
#include "services/ChatSetup.h"
#include "ui/components/SightWatcher.h"
#include "ui/components/ViewTitle.h"
#include "ui/input/CommandBridge.h"
#include "ui/theme/Icons.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

namespace phazite::ui
{
class AssistantView : public juce::Component,
                      private AssistantChat::Listener,
                      private ChatSetup::Listener,
                      private ProjectContext::Listener
{
public:
    // The conversation, the model it is with and the project it is about, which outlive this. The group of the settings opens
    // with its command ("options.assistantSettings").
    AssistantView (CommandBridge&, AssistantChat&, ChatSetup&, ProjectContext&);
    ~AssistantView() override;

    void refreshTooltips(); // with the commands' keys, after the keymap changed

    // Sends what the field holds, as Enter does.
    void send();

    // For tests: the field, the buttons, the sentence shown while there is no model or nothing was said yet, the line shown
    // while an answer is awaited, and the messages as they show, in order, with what a screen reader reads of each.
    juce::TextEditor& getField() noexcept;
    juce::Button& getSendButton() noexcept { return sendButton; }
    juce::Button& getModelButton() noexcept;
    juce::Button& getChooseButton() noexcept { return chooseButton; }
    juce::Button& getNewButton() noexcept { return newButton; }
    juce::Button& getTryAgainButton() noexcept;
    juce::String getHint() const { return hint.isVisible() ? hint.getText() : juce::String(); }
    bool showsThinking() const;
    int getNumEntries() const;
    juce::Component& getEntry (int index) const;
    juce::Viewport& getScroll() noexcept { return scroll; }

    void paint (juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override;

private:
    class EntryView;    // one message, answer or step
    class Conversation; // them all, which the viewport scrolls
    class Field;        // the message being written
    class ModelButton;

    CommandBridge& commands;
    AssistantChat& chat;
    ChatSetup& setup;
    ProjectContext& context;

    ViewTitle title;
    IconButton newButton, settingsButton;
    juce::Viewport scroll;
    std::unique_ptr<Conversation> conversation;
    juce::Label hint;
    std::unique_ptr<Field> field;
    std::unique_ptr<ModelButton> modelButton;
    juce::TextButton chooseButton;
    IconButton sendButton;

    int firstChanged = 0; // the first entry not shown as it is now
    bool wasRunning = false;
    std::unique_ptr<SightWatcher> sight;

    void refresh();     // the entries changed, the buttons and the sentence, where the view can be seen
    void showButtons(); // Send or Stop, enabled where there is something to do
    juce::String describeSetup() const;
    juce::String describeModel() const;
    void announceAnswer();

    void assistantChatChanged (int firstChangedEntry) override;
    void chatSetupChanged() override { refresh(); }
    void projectChanged() override { refresh(); }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AssistantView)
};
} // namespace phazite::ui
