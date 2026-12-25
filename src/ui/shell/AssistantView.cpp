// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AssistantView.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Popups.h"

#include <PhaziteText/ui-shell.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>
#include <vector>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell::assistantView;

namespace
{
    juce::Font getBodyFont()
    {
        return juce::FontOptions (TextSize::body);
    }

    juce::Font getSmallFont()
    {
        return juce::FontOptions (TextSize::small);
    }

    juce::TextLayout layOutText (const juce::String& text, const juce::Font& font, juce::Colour colour, int width)
    {
        juce::AttributedString string (text);
        string.setFont (font);
        string.setColour (colour);
        string.setWordWrap (juce::AttributedString::byWord);
        juce::TextLayout layout;
        layout.createLayout (string, (float) juce::jmax (1, width));
        return layout;
    }

    int getTextHeight (const juce::String& text, const juce::Font& font, int width)
    {
        return text.isEmpty() ? 0 : juce::roundToInt (std::ceil (layOutText (text, font, {}, width).getHeight()));
    }

    // A row of the view's own, inside its sides, with a control so tall in its middle (SideBar).
    juce::Rectangle<int> inField (juce::Rectangle<int> row, int height)
    {
        const auto field = row.withTrimmedLeft (SideBar::fieldLeft).withTrimmedRight (SideBar::fieldRight);
        return field.withSizeKeepingCentre (field.getWidth(), height);
    }
} // namespace

//==============================================================================
class AssistantView::EntryView final : public juce::Component
{
public:
    using Kind = AssistantChat::Entry::Kind;
    using State = AssistantChat::Entry::State;

    explicit EntryView (const AssistantChat::Entry& shown)
        : check (Icon::check),
          failed (Icon::error)
    {
        show (shown);
    }

    void show (const AssistantChat::Entry& shown)
    {
        entry = shown;
        laidOutWidth = 0;
        setTitle (describe());
        repaint();
    }

    Kind getKind() const noexcept { return entry.kind; }

    // Its height at a width, its text laid out for it.
    int getHeightFor (int width)
    {
        layOut (width);

        const auto textHeight = juce::roundToInt (std::ceil (text.getHeight()));
        const auto detailHeight = juce::roundToInt (std::ceil (detail.getHeight()));
        return textHeight + detailHeight + (entry.kind == Kind::user ? 2 * boxPadding : entry.kind == Kind::step ? 2 * getStepInset() : 0);
    }

    void paint (juce::Graphics& g) override
    {
        layOut (getWidth()); // again where the theme changed
        const auto& p = getPalette (*this);
        auto area = getLocalBounds().toFloat();

        if (entry.kind == Kind::user)
        {
            g.setColour (p.selectedInactive);
            g.fillRoundedRectangle (area, itemCornerRadius);
            area = area.reduced ((float) Space::s, (float) boxPadding);
        }

        if (entry.kind == Kind::step)
        {
            area = area.reduced (0.0f, (float) getStepInset());
            const auto line = area.withHeight (getSmallFont().getHeight());
            const auto icon = line.withWidth (History::rowIconSize).withSizeKeepingCentre (History::rowIconSize, History::rowIconSize);

            if (entry.state == State::done)
                check.draw (g, icon, p.textMuted);
            else if (entry.state == State::failed)
                failed.draw (g, icon, p.warning);

            area.removeFromLeft ((float) stepTextLeft);
        }

        text.draw (g, area);
        detail.draw (g, area.withTrimmedTop (std::ceil (text.getHeight())));
    }

    void lookAndFeelChanged() override
    {
        laidOutWidth = 0;
        repaint();
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            makeMenu().showMenuAsync (getContextMenuOptions (*this, e));
    }

    juce::PopupMenu makeMenu() const
    {
        juce::PopupMenu menu;
        menu.addItem (words::copy, [copied = getWholeText()] { juce::SystemClipboard::copyTextToClipboard (copied); });
        return menu;
    }

    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::staticText);
    }

private:
    static constexpr int boxPadding = Space::xs + Space::xs / 2;
    static constexpr int stepTextLeft = (int) History::rowIconSize + Space::xs;

    // What a step has over and under its text, whose icon is taller than a line of it.
    static int getStepInset()
    {
        return juce::jmax (0, juce::roundToInt (std::ceil ((History::rowIconSize - getSmallFont().getHeight()) / 2.0f)));
    }

    AssistantChat::Entry entry;
    TintedIcon check, failed;
    juce::TextLayout text, detail;
    int laidOutWidth = 0;

    juce::String getWholeText() const { return entry.detail.isEmpty() ? entry.text : entry.text + "\n" + entry.detail; }

    // What a screen reader reads: whose a message is, and how a step ended.
    juce::String describe() const
    {
        switch (entry.kind)
        {
            case Kind::user:
                return words::said::you (entry.text);
            case Kind::step:
                return entry.state == State::failed    ? juce::String (words::said::stepFailed (entry.text, entry.detail))
                       : entry.state == State::running ? juce::String (words::said::stepRunning (entry.text))
                                                       : juce::String (words::said::stepDone (entry.text));
            case Kind::model:
            case Kind::note:
            case Kind::problem:
                break;
        }

        return entry.text;
    }

    void layOut (int width)
    {
        if (std::exchange (laidOutWidth, width) == width)
            return;

        const auto& p = getPalette (*this);

        switch (entry.kind)
        {
            case Kind::user:
                text = layOutText (entry.text, getBodyFont(), p.text, width - 2 * Space::s);
                break;
            case Kind::model:
                text = layOutText (entry.text, getBodyFont(), p.text, width);
                break;
            case Kind::step:
                text = layOutText (entry.text, getSmallFont(), entry.state == State::running ? p.text : p.textMuted, width - stepTextLeft);
                detail = entry.detail.isEmpty() ? juce::TextLayout()
                                                : layOutText (entry.detail, getSmallFont(), p.textMuted, width - stepTextLeft);
                break;
            case Kind::note:
                text = layOutText (entry.text, getSmallFont(), p.textMuted, width);
                break;
            case Kind::problem:
                text = layOutText (entry.text, getBodyFont(), p.warning, width);
                break;
        }
    }
};

//==============================================================================
class AssistantView::Conversation final : public juce::Component
{
public:
    Conversation()
    {
        thinking.setText (words::thinking, juce::dontSendNotification);
        thinking.setFont (getSmallFont());
        thinking.setBorderSize ({});
        setThemeColour (thinking, juce::Label::textColourId, &Palette::textMuted);
        addChildComponent (thinking);

        setButtonIntent (tryAgain, ButtonIntent::act);
        addChildComponent (tryAgain);
    }

    // The entries from the first that changed on made as they are now, those that went gone.
    void show (const std::vector<AssistantChat::Entry>& all, int firstChangedEntry, bool isThinking, bool canTryAgain)
    {
        const auto first = (size_t) juce::jlimit (0, (int) views.size(), firstChangedEntry);

        if (views.size() > all.size())
            views.resize (all.size());

        for (auto i = first; i < all.size(); ++i)
        {
            if (i < views.size())
            {
                views[i]->show (all[i]);
                continue;
            }

            views.push_back (std::make_unique<EntryView> (all[i]));
            addAndMakeVisible (*views.back());
        }

        thinking.setVisible (isThinking);
        tryAgain.setVisible (canTryAgain);
        firstToLayOut = std::min (firstToLayOut, first);
    }

    // Lays the entries out one under the other at a width: those from the first that changed, or all at another width.
    void layOut (int width)
    {
        const auto first = std::exchange (laidOutWidth, width) == width ? std::min (firstToLayOut, views.size()) : (size_t) 0;
        const auto textWidth = juce::jmax (1, width - SideBar::fieldLeft - Space::xs);
        auto y = first == 0 ? Space::xs : views[first - 1]->getBottom();

        for (auto i = first; i < views.size(); ++i)
        {
            y += i == 0 ? 0 : getGap (views[i - 1]->getKind(), views[i]->getKind());
            const auto height = views[i]->getHeightFor (textWidth);
            views[i]->setBounds (SideBar::fieldLeft, y, textWidth, height);
            y += height;
        }

        firstToLayOut = views.size();

        if (thinking.isVisible())
        {
            const auto height = juce::roundToInt (std::ceil (thinking.getFont().getHeight()));
            thinking.setBounds (SideBar::fieldLeft, y + Space::s, textWidth, height);
            y = thinking.getBottom();
        }

        if (tryAgain.isVisible())
        {
            const auto buttonWidth = juce::jmin (textWidth, tryAgain.getBestWidthForHeight (SideBar::controlHeight));
            tryAgain.setBounds (SideBar::fieldLeft, y + Space::s, buttonWidth, SideBar::controlHeight);
            y = tryAgain.getBottom();
        }

        setSize (width, y + Space::s);
    }

    std::vector<std::unique_ptr<EntryView>> views;
    juce::Label thinking;
    juce::TextButton tryAgain { words::buttons::tryAgain };

private:
    int laidOutWidth = 0;
    size_t firstToLayOut = 0;

    // The steps of one answer close together, a new message further from what came before it.
    static int getGap (EntryView::Kind above, EntryView::Kind below)
    {
        using Kind = EntryView::Kind;

        if (above == Kind::step && below == Kind::step)
            return Space::xs;

        return below == Kind::user ? Space::l : Space::s;
    }
};

//==============================================================================
// The message being written: Enter sends it and Shift+Enter starts a line, as in VS Code's chat and every other.
class AssistantView::Field final : public juce::TextEditor
{
public:
    std::function<void()> onSend;

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress (juce::KeyPress::returnKey))
        {
            if (onSend != nullptr)
                onSend();

            return true;
        }

        if (key == juce::KeyPress (juce::KeyPress::returnKey, juce::ModifierKeys::shiftModifier, 0))
        {
            insertTextAtCaret ("\n");
            return true;
        }

        return juce::TextEditor::keyPressed (key);
    }

    // As tall as its lines as they wrap, up to a few; it scrolls from there.
    int getHeightFor (int width) const
    {
        const auto lineHeight = juce::roundToInt (getFont().getHeight() * 1.2f);
        const auto written = getText();
        // not user text: a letter measured, never drawn, for an empty line's height
        const auto measured = written.isEmpty() || written.endsWithChar ('\n') ? written + "M" : written;
        const auto lines = layOutText (measured, getFont(), {}, width - (SideBar::controlHeight - lineHeight)).getNumLines();
        return SideBar::controlHeight + lineHeight * (juce::jlimit (1, History::messageLines, lines) - 1);
    }
};

//==============================================================================
// Which model answers: its name, muted, washed under the pointer. A click opens the settings where it is chosen.
class AssistantView::ModelButton final : public juce::Button
{
public:
    ModelButton()
        : juce::Button (words::titles::model)
    {
        setButtonIntent (*this, ButtonIntent::open);
    }

    void setModel (const juce::String& name)
    {
        if (getButtonText() == name)
            return;

        setButtonText (name);
        setTitle (words::said::model (name));
        repaint();
    }

    void paintButton (juce::Graphics& g, bool isHighlighted, bool isDown) override
    {
        const auto& p = getPalette (*this);
        const auto bounds = getLocalBounds().toFloat();

        if (isHighlighted || isDown)
        {
            g.setColour (isDown ? p.selected : p.hover);
            g.fillRoundedRectangle (bounds, cornerRadius);
        }

        if (isDrawnFocused (*this))
        {
            g.setColour (p.focus);
            g.drawRoundedRectangle (bounds.reduced (0.5f), cornerRadius, 1.0f);
        }

        g.setColour (isHighlighted || isDown ? p.text : p.textMuted);
        g.setFont (getSmallFont());
        g.drawText (getButtonText(), getLocalBounds().reduced (Space::xs, 0), juce::Justification::centredLeft, true);
    }
};

//==============================================================================
AssistantView::AssistantView (CommandBridge& bridge, AssistantChat& c, ChatSetup& s, ProjectContext& project)
    : commands (bridge),
      chat (c),
      setup (s),
      context (project),
      title (words::title),
      newButton (words::buttons::newConversation, Icon::plus),
      settingsButton (words::buttons::settings, Icon::settings),
      conversation (std::make_unique<Conversation>()),
      field (std::make_unique<Field>()),
      modelButton (std::make_unique<ModelButton>()),
      chooseButton (words::buttons::chooseModel),
      sendButton (words::buttons::send, Icon::send)
{
    setTitle (words::title);

    // As every view, it takes the keys as it shows, never its field, and as its conversation is clicked, so that Space plays.
    setWantsKeyboardFocus (true);

    newButton.setQuiet (true);
    setButtonIntent (newButton, ButtonIntent::act);
    newButton.onClick = [this] { chat.startNew(); };
    settingsButton.setQuiet (true);
    setButtonIntent (settingsButton, ButtonIntent::open);
    const auto openSettings = [this] { commands.invoke ("options.assistantSettings"); };
    settingsButton.onClick = openSettings;
    title.addAction (newButton);
    title.addAction (settingsButton);

    scroll.setViewedComponent (conversation.get(), false);
    scroll.setScrollBarsShown (true, false);
    scroll.setTitle (words::titles::conversation);
    conversation->tryAgain.onClick = [this] { chat.tryAgain(); };

    hint.setFont (getSmallFont());
    hint.setJustificationType (juce::Justification::topLeft);
    hint.setBorderSize ({});
    hint.setMinimumHorizontalScale (1.0f);
    setThemeColour (hint, juce::Label::textColourId, &Palette::textMuted);

    field->setTitle (words::titles::message);
    field->setMultiLine (true, true);
    field->setReturnKeyStartsNewLine (true);
    field->setScrollbarsShown (true);
    field->setFont (getBodyFont());
    field->onSend = [this] { send(); };
    field->onTextChange = [this]
    {
        showButtons();
        resized(); // it grows with its lines
    };

    modelButton->onClick = openSettings;
    setButtonIntent (chooseButton, ButtonIntent::open);
    chooseButton.onClick = openSettings;

    setButtonIntent (sendButton, ButtonIntent::act);
    sendButton.onClick = [this]
    {
        if (chat.isRunning())
            chat.stop();
        else
            send();
    };

    addAndMakeVisible (title);
    addAndMakeVisible (scroll);

    for (auto* child : std::initializer_list<juce::Component*> { &hint, field.get(), modelButton.get(), &chooseButton, &sendButton })
        addChildComponent (child);

    lookAndFeelChanged();
    refreshTooltips();
    chat.addListener (this);
    setup.addListener (this);
    context.addListener (this);
    sight = std::make_unique<SightWatcher> (*this, [this] { refresh(); });
    refresh();
}

AssistantView::~AssistantView()
{
    sight = nullptr;
    context.removeListener (this);
    setup.removeListener (this);
    chat.removeListener (this);
}

juce::TextEditor& AssistantView::getField() noexcept
{
    return *field;
}

juce::Button& AssistantView::getModelButton() noexcept
{
    return *modelButton;
}

juce::Button& AssistantView::getTryAgainButton() noexcept
{
    return conversation->tryAgain;
}

bool AssistantView::showsThinking() const
{
    return conversation->thinking.isVisible();
}

int AssistantView::getNumEntries() const
{
    return (int) conversation->views.size();
}

juce::Component& AssistantView::getEntry (int index) const
{
    return *conversation->views[(size_t) index];
}

void AssistantView::refreshTooltips()
{
    namespace tips = words::tooltips;
    newButton.setTooltip (tips::newConversation);
    settingsButton.setTooltip (withShortcut (commands, tips::settings, "options.assistantSettings"));
    chooseButton.setTooltip (withShortcut (commands, tips::chooseModel, "options.assistantSettings"));
    conversation->tryAgain.setTooltip (tips::tryAgain);
    showButtons();
}

//==============================================================================
void AssistantView::send()
{
    if (chat.isRunning() || ! chat.send (field->getText()))
        return;

    field->setText ({}, juce::dontSendNotification);
    showButtons();
    resized();
    scroll.setViewPosition (0, conversation->getHeight()); // what was just sent, wherever the view was
}

void AssistantView::assistantChatChanged (int firstChangedEntry)
{
    firstChanged = std::min (firstChanged, firstChangedEntry);
    refresh();
}

void AssistantView::refresh()
{
    if (! isInSight (*this))
        return;

    // The model chosen before Phazite opened is used as it is, with nothing asked of a provider on the web until a message is
    // sent. A server on this computer is asked for its models as the view shows: it may have been started since, and it says
    // which of them run elsewhere. chatSetupChanged() comes back here.
    if (setup.getModelsState() == ChatSetup::Models::notAsked && (! setup.isReady() || getFacts (setup.getProvider()).isLocal))
        setup.askForModels();

    // While an answer is under way its Stop stays, whatever the settings lack meanwhile.
    const auto& entries = chat.getEntries();
    const auto ready = setup.isReady();
    const auto running = chat.isRunning();
    const auto canWrite = ready || running;
    const auto atEnd = scroll.getViewPositionY() + scroll.getViewHeight() >= conversation->getHeight() - Space::xl;

    // Nothing of the answer shows yet, or the model was given what its last step told.
    const auto isThinking = running && (entries.empty() || entries.back().state != AssistantChat::Entry::State::running);
    conversation->show (entries, std::exchange (firstChanged, (int) entries.size()), isThinking, chat.canTryAgain() && ready);

    hint.setText (! canWrite ? describeSetup() : entries.empty() ? juce::String (words::hint) : juce::String(), juce::dontSendNotification);
    hint.setVisible (hint.getText().isNotEmpty());
    chooseButton.setVisible (! canWrite);
    modelButton->setVisible (ready);
    modelButton->setModel (setup.getModelName());
    modelButton->setTooltip (describeModel());
    field->setVisible (canWrite);
    sendButton.setVisible (canWrite);
    newButton.setEnabled (! entries.empty());
    showButtons();
    resized();

    if (atEnd)
        scroll.setViewPosition (0, conversation->getHeight());

    if (std::exchange (wasRunning, running) && ! running)
        announceAnswer();
}

void AssistantView::showButtons()
{
    const auto running = chat.isRunning();
    const auto text = running ? juce::String (words::buttons::stop) : juce::String (words::buttons::send);

    if (sendButton.getButtonText() != text)
    {
        sendButton.setButtonText (text);
        sendButton.setTitle (text);
        sendButton.setIcon (running ? Icon::stop : Icon::send);
        sendButton.setAccented (! running);
    }

    sendButton.setTooltip (running ? words::tooltips::stop : words::tooltips::send);
    sendButton.setEnabled (running || (context.hasProject() && field->getText().trim().isNotEmpty()));
}

juce::String AssistantView::describeSetup() const
{
    namespace said = words::setup;
    const auto& facts = getFacts (setup.getProvider());
    const auto name = setup.getServerName();

    if (facts.provider == ChatProvider::none)
        return said::none;

    if (setup.getAddress().isEmpty())
        return said::address;

    if (facts.needsKey && ! setup.hasKey())
        return said::key (name);

    if (setup.getModelsState() == ChatSetup::Models::asking)
        return said::asking (name);

    const auto problem = setup.getProblem();
    return problem.isNotEmpty() ? problem : juce::String (said::model (name));
}

juce::String AssistantView::describeModel() const
{
    namespace tips = words::tooltips;
    const auto name = setup.getServerName();

    switch (setup.getReach())
    {
        case ChatSetup::Reach::thisComputer:
            return tips::modelHere;
        case ChatSetup::Reach::programHere:
            return tips::modelAtProgram (name);
        case ChatSetup::Reach::elsewhere:
            break;
    }

    return tips::modelElsewhere (name);
}

void AssistantView::announceAnswer()
{
    // What came last of the answer, or why there is none: the entries themselves are read as they are walked through.
    const auto& entries = chat.getEntries();

    if (! entries.empty())
        juce::AccessibilityHandler::postAnnouncement (entries.back().text, juce::AccessibilityHandler::AnnouncementPriority::medium);
}

//==============================================================================
void AssistantView::lookAndFeelChanged()
{
    field->setTextToShowWhenEmpty (words::placeholder, getPalette (*this).textMuted);
}

void AssistantView::paint (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).surface);
}

void AssistantView::resized()
{
    auto area = getLocalBounds();
    title.setBounds (area.removeFromTop (SideBar::titleHeight));

    const auto placeHint = [this] (juce::Rectangle<int> row) { hint.setBounds (inField (row, row.getHeight())); };
    const auto hintHeight =
        hint.isVisible() ? getTextHeight (hint.getText(), hint.getFont(), area.getWidth() - SideBar::fieldLeft - SideBar::fieldRight) : 0;

    if (field->isVisible())
    {
        // The model's name and Send at the foot, the field over them.
        auto row = inField (area.removeFromBottom (SideBar::buttonRowHeight), SideBar::controlHeight);
        sendButton.setBounds (row.removeFromRight (juce::jmin (row.getWidth(), History::buttonWidth + Space::s)));
        row.removeFromRight (Space::xs);
        modelButton->setBounds (row);

        const auto fieldHeight = field->getHeightFor (area.getWidth() - SideBar::fieldLeft - SideBar::fieldRight);
        field->setBounds (inField (area.removeFromBottom (fieldHeight + SideBar::inputRowHeight - SideBar::controlHeight), fieldHeight));
    }

    if (conversation->views.empty())
    {
        // Nothing said yet: what the view is for, or what is missing with the button that leads there, at the top.
        placeHint (area.removeFromTop (hintHeight + Space::s));

        if (chooseButton.isVisible())
            chooseButton.setBounds (inField (area.removeFromTop (SideBar::buttonRowHeight), SideBar::controlHeight));
    }
    else if (chooseButton.isVisible())
    {
        chooseButton.setBounds (inField (area.removeFromBottom (SideBar::buttonRowHeight), SideBar::controlHeight));
        placeHint (area.removeFromBottom (hintHeight + Space::s));
    }

    scroll.setBounds (area);
    conversation->layOut (juce::jmax (0, area.getWidth() - scroll.getScrollBarThickness()));
}
} // namespace phazite::ui
