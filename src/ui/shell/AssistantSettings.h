// SPDX-License-Identifier: AGPL-3.0-or-later
// The controls and the sentences of the settings' AI Assistant group (SettingsPanel::addAssistantRows()): the list of the
// providers, those on this computer apart from those that take an API key; the key's field, which shows no key, neither the
// one being pasted nor the one kept; and the list of the provider's models, which can be asked for again, and in which one of
// another server's can be typed.
#pragma once

#include "services/ChatSetup.h"
#include "ui/theme/Icons.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace phazite::ui
{
// The providers in a list to pick from, under a heading each for those on this computer and those with a key; and the one a
// row of it is, and the row it is on.
void addChatProviders (juce::ComboBox&);
ChatProvider getChatProvider (const juce::ComboBox&);
void showChatProvider (juce::ComboBox&, ChatProvider); // without a change message

// The key's row says whose key it is and where Phazite keeps it, the last row what leaves this computer.
juce::String describeChatKey (const ChatSetup&);
juce::String describeWhatLeaves (const ChatSetup&);

// Which server a key given now would go to: another text for another provider or another address.
juce::String identifyChatServer (const ChatSetup&);

//==============================================================================
// A key pasted into a field that masks it, kept by Save or Enter, and gone from the field then, or as another server is
// chosen, which it wasn't pasted for; Remove, for the one kept; and Get a Key, which opens the provider's page for it in the
// web browser, where it has one.
class ApiKeyControl final : public juce::Component
{
public:
    ApiKeyControl();

    // Keeps a key, or removes the one kept (an empty one): why it couldn't, or nothing.
    std::function<juce::String (const juce::String& key)> onKeep;
    std::function<void (const juce::String& whyNot)> onKept; // after each, with what it said
    std::function<void()> onGetKey;

    void show (const juce::String& server, bool hasKey, bool hasKeyPage); // identifyChatServer()

    juce::TextEditor& getField() noexcept { return field; }
    juce::Button& getSaveButton() noexcept { return saveButton; }
    juce::Button& getRemoveButton() noexcept { return removeButton; }
    juce::Button& getPageButton() noexcept { return pageButton; }

    void resized() override;
    void lookAndFeelChanged() override;

private:
    juce::TextEditor field;
    juce::TextButton saveButton, removeButton, pageButton;
    juce::String shownServer;
    bool keyHeld = false;

    void keep (const juce::String& key);
    void clearField();
    void showPrompt();
    int getButtonsWidth(); // of those that show, each with the gap before it
};

//==============================================================================
// The models listed, one picked from them or, for another server, which may list none, typed by its name; and the button that
// asks for them again. The setup outlives it.
class ChatModelControl final : public juce::Component
{
public:
    explicit ChatModelControl (ChatSetup&);

    void show(); // as the setup has them now, but for a name that is being typed

    juce::ComboBox& getBox() noexcept { return box; }
    juce::Button& getAgainButton() noexcept { return againButton; }

    void resized() override;

private:
    ChatSetup& setup;
    juce::ComboBox box;
    IconButton againButton;

    void choose();
};
} // namespace phazite::ui
