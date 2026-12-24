// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AssistantSettings.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-shell.h>
#include <algorithm>
#include <iterator>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell::settingsPanel::assistant;

namespace
{
    // A provider's row in the list, by its place in the enum: a ComboBox's items count from 1.
    int getItemID (ChatProvider provider)
    {
        return (int) provider + 1;
    }
} // namespace

void addChatProviders (juce::ComboBox& box)
{
    const auto add = [&box] (ChatProvider provider) { box.addItem (getProviderName (provider), getItemID (provider)); };

    add (ChatProvider::none);
    box.addSectionHeading (words::onThisComputer);
    add (ChatProvider::ollama);
    add (ChatProvider::lmStudio);
    box.addSectionHeading (words::withAnApiKey);
    add (ChatProvider::claude);
    add (ChatProvider::openAi);
    add (ChatProvider::gemini);
    add (ChatProvider::other);
}

ChatProvider getChatProvider (const juce::ComboBox& box)
{
    return box.getSelectedId() > 0 ? (ChatProvider) (box.getSelectedId() - 1) : ChatProvider::none;
}

void showChatProvider (juce::ComboBox& box, ChatProvider provider)
{
    box.setSelectedId (getItemID (provider), juce::dontSendNotification);
}

juce::String describeChatKey (const ChatSetup& setup)
{
    const auto name = setup.getServerName();
    const auto whose =
        getFacts (setup.getProvider()).needsKey ? juce::String (words::keyYours (name)) : juce::String (words::keyIfAsked (name));

    // Where SecretStore keeps it.
#if JUCE_WINDOWS
    return whose + " " + juce::String (words::keptByWindows (name));
#else
    return whose + " " + juce::String (words::keptInFile (name));
#endif
}

juce::String describeWhatLeaves (const ChatSetup& setup)
{
    const auto name = setup.getServerName();

    switch (setup.getReach())
    {
        case ChatSetup::Reach::thisComputer:
            return words::leavesNothing (name);
        case ChatSetup::Reach::programHere:
            return words::leavesToProgram (name);
        case ChatSetup::Reach::elsewhere:
            break;
    }

    return words::leavesText (name);
}

juce::String identifyChatServer (const ChatSetup& setup)
{
    return juce::String (getFacts (setup.getProvider()).id) + " " + setup.getAddress();
}

//==============================================================================
ApiKeyControl::ApiKeyControl()
    : saveButton (words::saveKey),
      removeButton (words::removeKey),
      pageButton (words::getKey)
{
    field.setTitle (words::key);
    field.setPasswordCharacter ((juce::juce_wchar) 0x2022); // a bullet
    field.setFont (juce::FontOptions (TextSize::body));
    field.onTextChange = [this] { saveButton.setEnabled (field.getText().trim().isNotEmpty()); };
    field.onReturnKey = [this]
    {
        if (saveButton.isEnabled())
            keep (field.getText());
    };
    addAndMakeVisible (field);

    setButtonIntent (saveButton, ButtonIntent::act);
    saveButton.setEnabled (false);
    saveButton.onClick = [this] { keep (field.getText()); };
    setButtonIntent (removeButton, ButtonIntent::act);
    removeButton.onClick = [this] { keep ({}); };
    setButtonIntent (pageButton, ButtonIntent::open);
    pageButton.setTooltip (words::getKeyTip);
    pageButton.onClick = [this]
    {
        if (onGetKey != nullptr)
            onGetKey();
    };

    for (auto* button : { &saveButton, &removeButton, &pageButton })
        addAndMakeVisible (*button);

    showPrompt();
    setSize (SettingsTint::choiceWidth + getButtonsWidth(), SettingsTint::controlHeight);
}

void ApiKeyControl::show (const juce::String& server, bool hasKey, bool hasKeyPage)
{
    if (std::exchange (shownServer, server) != server)
        clearField();

    keyHeld = hasKey;
    removeButton.setEnabled (hasKey);
    pageButton.setVisible (hasKeyPage);
    showPrompt();
    resized();
}

void ApiKeyControl::keep (const juce::String& key)
{
    if (onKeep == nullptr)
        return;

    const auto whyNot = onKeep (key);

    if (whyNot.isEmpty())
        clearField();

    if (onKept != nullptr)
        onKept (whyNot);
}

void ApiKeyControl::clearField()
{
    field.clear(); // and what its own Undo would bring back
    saveButton.setEnabled (false);
}

void ApiKeyControl::showPrompt()
{
    field.setTextToShowWhenEmpty (keyHeld ? words::keySaved : words::pasteKey, getPalette (*this).textMuted);
    field.repaint();
}

void ApiKeyControl::lookAndFeelChanged()
{
    showPrompt();
}

int ApiKeyControl::getButtonsWidth()
{
    auto width = 0;

    for (auto* button : { &saveButton, &removeButton, &pageButton })
        width += button->isVisible() ? Space::s + button->getBestWidthForHeight (SettingsTint::controlHeight) : 0;

    return width;
}

void ApiKeyControl::resized()
{
    // The buttons as wide as their names, each time anew, as a layout too narrow for them cuts them; the field what is left
    // before them.
    auto area = getLocalBounds();
    field.setBounds (area.removeFromLeft (juce::jlimit (0, SettingsTint::choiceWidth, area.getWidth() - getButtonsWidth())));

    for (auto* button : { &saveButton, &removeButton, &pageButton })
    {
        if (! button->isVisible())
            continue;

        area.removeFromLeft (Space::s);
        button->setBounds (area.removeFromLeft (button->getBestWidthForHeight (SettingsTint::controlHeight)));
    }
}

//==============================================================================
ChatModelControl::ChatModelControl (ChatSetup& s)
    : setup (s),
      againButton (words::listAgain, Icon::reload)
{
    box.setTitle (words::model);
    box.onChange = [this] { choose(); };
    addAndMakeVisible (box);
    againButton.setQuiet (true);
    setButtonIntent (againButton, ButtonIntent::act);
    againButton.setTooltip (words::listAgain);
    againButton.onClick = [this] { setup.askForModels(); };
    addAndMakeVisible (againButton);
    setSize (SettingsTint::choiceWidth + Space::xs + SettingsTint::controlHeight, SettingsTint::controlHeight);
}

void ChatModelControl::choose()
{
    const auto& models = setup.getModels();

    if (const auto index = box.getSelectedItemIndex(); juce::isPositiveAndBelow (index, (int) models.size()))
        setup.setModel (models[(size_t) index].id);
    else if (box.isTextEditable())
        setup.setModel (box.getText().trim());
}

void ChatModelControl::show()
{
    const auto& models = setup.getModels();
    const auto chosen = setup.getModel();
    const auto isOther = setup.getProvider() == ChatProvider::other;
    const auto isAsking = setup.getModelsState() == ChatSetup::Models::asking;
    juce::StringArray names, listed;

    for (const auto& model : models)
        names.add (model.elsewhere ? juce::String (words::modelElsewhere (model.name)) : model.name);

    for (int i = 0; i < box.getNumItems(); ++i)
        listed.add (box.getItemText (i));

    // Made again only where they changed, so that an open list stays.
    if (listed != names)
    {
        box.clear (juce::dontSendNotification);
        box.addItemList (names, 1);
    }

    box.setEditableText (isOther);

    if (! (isOther && box.hasKeyboardFocus (true)))
    {
        const auto found = std::find_if (models.begin(), models.end(), [&chosen] (const ChatModel& model) { return model.id == chosen; });

        // One not listed, not yet or never, by its own name.
        if (found != models.end())
            box.setSelectedItemIndex ((int) std::distance (models.begin(), found), juce::dontSendNotification);
        else
            box.setText (chosen, juce::dontSendNotification);
    }

    box.setTextWhenNothingSelected (isAsking  ? juce::String (words::asking (setup.getServerName()))
                                    : isOther ? juce::String (words::typeModel)
                                              : juce::String (words::noModel));
    box.setEnabled (isOther || ! models.empty());
    againButton.setEnabled (! isAsking);
}

void ChatModelControl::resized()
{
    auto area = getLocalBounds();
    againButton.setBounds (area.removeFromRight (SettingsTint::controlHeight));
    box.setBounds (area.withTrimmedRight (Space::xs));
}
} // namespace phazite::ui
