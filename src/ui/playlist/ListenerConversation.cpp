// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ListenerConversation.h"

#include "ListenerNotesLane.h"
#include "text/Text.h"
#include "ui/components/Controls.h"
#include "ui/components/ListenerNoteText.h"
#include "ui/components/WrappedLabel.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/Icons.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Popups.h"

#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-playlist.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::playlist::listenerNotesLane::conversation;
namespace bandWords = ::phazite::text::ui::playlist::listenerNotesLane::band;
namespace shared = ::phazite::text::ui::components;

namespace
{
    constexpr int firstLine = ToolRowTint::button; // how tall a reply's is: as its button

    // Makes a field so wide, and so tall that all its lines show: the band scrolls, and nothing in it does. Less tall than one
    // line first, as its text is said to be as tall as the field at least.
    void fitToLines (juce::TextEditor& field, int width)
    {
        field.setSize (width, 1);
        field.setSize (width, field.getTextHeight() + field.getTopIndent() + field.getBorder().getTopAndBottom());
    }

    void setUpText (juce::Label& label, float size)
    {
        label.setFont (juce::FontOptions (size));
        label.setBorderSize ({});
        label.setMinimumHorizontalScale (1.0f);        // cut short rather than squeezed
        label.setInterceptsMouseClicks (false, false); // a right click on it is one on what it is in
        label.setAccessible (false);                   // which says it too
    }

    int getWidthOf (const juce::Label& label)
    {
        return (int) std::ceil (juce::GlyphArrangement::getStringWidth (label.getFont(), label.getText())) + 1;
    }
} // namespace

//==============================================================================
// A field of the form: Return sends what is written and Escape closes the form, as in the AI Assistant's; in the text, which
// has several lines, Shift+Return starts one. It takes as many letters as the server does.
class ListenerConversation::Field final : public juce::TextEditor,
                                          private juce::TextEditor::InputFilter
{
public:
    Field (const juce::String& name, int most)
        : mostLetters (most)
    {
        setTitle (name);
        setFont (juce::FontOptions (TextSize::body));
        setInputFilter (this, false);
    }

    // The last: after any other key in it and as the mouse drags over it, which may have changed what it says (told of with a
    // message of its own, later) or moved the caret alone.
    std::function<void()> onSend, onClose, onUsed;

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress (juce::KeyPress::returnKey))
            onSend();
        else if (key == juce::KeyPress (juce::KeyPress::escapeKey))
            onClose();
        else if (isMultiLine() && key == juce::KeyPress (juce::KeyPress::returnKey, juce::ModifierKeys::shiftModifier, 0))
            insertTextAtCaret ("\n");
        else if (! juce::TextEditor::keyPressed (key))
            return false;
        else
            onUsed();

        return true;
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        juce::TextEditor::mouseDrag (e);
        onUsed();
    }

private:
    const int mostLetters;

    juce::String filterNewText (juce::TextEditor&, const juce::String& added) override
    {
        const auto count = [] (const juce::String& text)
        { return (int) juce::CharPointer_UTF16::getBytesRequiredFor (text.getCharPointer()) / 2; };
        return SharingServer::cutTo (added, mostLetters - count (getText()) + count (getHighlightedText()));
    }
};

//==============================================================================
// What a reply is written in, in the place it will have: its text, as tall as its lines, and the user's name under it, with
// Send and Cancel; beside the text where that leaves it room, else under it.
class ListenerConversation::Form final : public juce::Component
{
public:
    Form()
        : text (words::textTitle, SharingServer::maxNoteText),
          name (words::nameTitle, SharingServer::maxNoteName),
          cancel (shared::buttons::cancel)
    {
        setUpText (writer, TextSize::small);
        writer.setText (shared::listenerNote::you, juce::dontSendNotification);
        setThemeColour (writer, juce::Label::textColourId, &Palette::textMuted);

        // As tall with one line as the controls beside it, its text in the same place.
        text.setMultiLine (true, true);
        text.setScrollbarsShown (false); // it shows whole
        text.setReturnKeyStartsNewLine (true);
        text.setIndents (Space::s - 2, (controlHeight - text.getBorder().getTopAndBottom() - juce::roundToInt (TextSize::body)) / 2);
        name.setJustification (juce::Justification::centredLeft);
        name.setIndents (Space::s - 2, 0);

        text.setTooltip (words::textTip);
        setPrimary (send, true);

        for (auto* button : { &send, &cancel })
        {
            setButtonIntent (*button, ButtonIntent::act);
            button->setMouseClickGrabsKeyboardFocus (false); // Space still plays
        }

        for (auto* part : std::initializer_list<juce::Component*> { &writer, &text, &name, &send, &cancel })
            addAndMakeVisible (part);

        lookAndFeelChanged();
    }

    // Lays it out at a width, as tall as it is then.
    void layOut (int width)
    {
        const auto sendWidth = send.getBestWidthForHeight (controlHeight), cancelWidth = cancel.getBestWidthForHeight (controlHeight);
        const auto rest = ListenerNoteTint::nameField + Space::s + sendWidth + Space::xs + cancelWidth;
        auto left = ListenerNoteTint::replyWriter + Space::s;
        writer.setVisible (width - left >= ListenerNoteTint::leastWords);
        writer.setBounds (0, 0, ListenerNoteTint::replyWriter, controlHeight);

        if (! writer.isVisible())
            left = 0;

        const auto isOneRow = width - left - rest - Space::s >= ListenerNoteTint::leastWords;
        const auto textWidth = std::max (1, width - left - (isOneRow ? rest + Space::s : 0));
        text.setTopLeftPosition (left, 0);
        fitToLines (text, textWidth);

        // Beside its last line, where the user writes, or under that.
        auto row = isOneRow ? juce::Rectangle<int> (width - rest, text.getHeight() - controlHeight, rest, controlHeight)
                            : juce::Rectangle<int> (left, text.getHeight() + Space::xs, textWidth, controlHeight);
        const auto height = row.getBottom();
        name.setBounds (row.removeFromLeft (
            std::max (0, std::min ((int) ListenerNoteTint::nameField, row.getWidth() - sendWidth - Space::xs - cancelWidth - Space::s))));
        row.removeFromLeft (Space::s);
        send.setBounds (row.removeFromLeft (sendWidth));
        row.removeFromLeft (Space::xs);
        cancel.setBounds (row.removeFromLeft (cancelWidth));
        setSize (width, std::max (height, text.getHeight()));
    }

    void lookAndFeelChanged() override
    {
        const auto muted = getPalette (*this).textMuted;
        text.setTextToShowWhenEmpty (words::textHint, muted);
        name.setTextToShowWhenEmpty (words::nameHint, muted);
    }

    juce::Label writer;
    Field text, name;
    juce::TextButton send, cancel;
};

//==============================================================================
// A reply: who wrote it, its words beside that or, where they have too little room there, under it, when, and its menu.
class ListenerConversation::Row final : public juce::Component,
                                        public juce::SettableTooltipClient
{
public:
    Row (ListenerConversation& c, juce::String replyID)
        : id (std::move (replyID)),
          conversation (c),
          menuButton (words::menuTitle, Icon::moreActions)
    {
        setUpText (writer, TextSize::small);
        setUpText (text, TextSize::body);
        setUpText (time, TextSize::small);
        text.setJustificationType (juce::Justification::topLeft);
        time.setJustificationType (juce::Justification::centredRight);
        setThemeColour (writer, juce::Label::textColourId, &Palette::textMuted);

        setButtonIntent (menuButton, ButtonIntent::open);
        menuButton.setToolbarStyle (true);
        menuButton.setMouseClickGrabsKeyboardFocus (false); // Space still plays
        menuButton.onClick = [this]
        { conversation.getMenuFor (id).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&menuButton)); };

        for (auto* part : std::initializer_list<juce::Component*> { &writer, &text, &time, &menuButton })
            addAndMakeVisible (part);
    }

    const juce::String& getID() const noexcept { return id; }
    juce::String getText() const { return text.getText(); }

    void show (const ListenerReply& reply, ListenerNotes::Sent sent, const juce::String& whyNot)
    {
        using Sent = ListenerNotes::Sent;
        const auto who = describeWriter (reply);
        const auto when = sent == Sent::notYet         ? juce::String (words::notSent)
                          : sent == Sent::refused      ? juce::String (words::refused)
                          : reply.made != juce::Time() ? describeWhen (reply.made)
                                                       : juce::String();
        writer.setText (who, juce::dontSendNotification);
        text.setText (reply.text, juce::dontSendNotification);
        time.setText (when, juce::dontSendNotification);
        setThemeColour (time, juce::Label::textColourId, sent == Sent::refused ? &Palette::warning : &Palette::textMuted);
        setTitle (words::reply (who, reply.text, when));
        setTooltip (sent == Sent::refused ? whyNot : sent == Sent::notYet ? juce::String (words::notSentTip) : juce::String());
        menuButton.setTooltip (reply.isFromOwner ? words::ownMenuTip : words::menuTip);
    }

    // Lays it out at a width, as tall as it is then.
    void layOut (int width)
    {
        auto line = juce::Rectangle<int> (width, firstLine);
        menuButton.setBounds (line.removeFromRight (firstLine));
        line.removeFromRight (Space::xs);
        const auto isBeside =
            line.getWidth() - ListenerNoteTint::replyWriter - getWidthOf (time) - 2 * Space::s >= ListenerNoteTint::leastWords;
        time.setBounds (line.removeFromRight (std::min (line.getWidth(), getWidthOf (time))));
        line.removeFromRight (Space::s);

        if (isBeside)
        {
            writer.setBounds (line.removeFromLeft (ListenerNoteTint::replyWriter));
            line.removeFromLeft (Space::s);
            line.removeFromTop ((firstLine - juce::roundToInt (TextSize::body)) / 2); // its first line level with the others
        }
        else
        {
            writer.setBounds (line);
            line = { 0, firstLine, width, 0 };
        }

        text.setBounds (line.withHeight (text.getHeightFor (line.getWidth())));
        setSize (width, std::max ((int) firstLine, text.getBottom() + Space::xs));
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            conversation.getMenuFor (id).showMenuAsync (getContextMenuOptions (*this, e));
    }

    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::group);
    }

private:
    const juce::String id;
    ListenerConversation& conversation;
    juce::Label writer, time;
    WrappedLabel text;
    IconButton menuButton;
};

//==============================================================================
ListenerConversation::ListenerConversation (ListenerNotesLane& l)
    : copyText (&juce::SystemClipboard::copyTextToClipboard),
      lane (l)
{
    setTitle (words::title);
}

ListenerConversation::~ListenerConversation() = default;

const ListenerNotes::Note* ListenerConversation::getNote() const noexcept
{
    const auto* notes = lane.getNotes();
    return notes != nullptr ? notes->getChosen() : nullptr;
}

ListenerConversation::Draft* ListenerConversation::findDraft()
{
    const auto found = std::ranges::find_if (drafts, [this] (const Draft& draft) { return draft.isOpen && draft.note == shown; });

    if (found == drafts.end())
        return nullptr;

    // The field tells of a letter typed only with a message of its own, which may come after this.
    if (form != nullptr && form->isVisible())
    {
        found->text = form->text.getText();
        found->name = form->name.getText();
    }

    return &*found;
}

bool ListenerConversation::update()
{
    const auto* note = getNote();
    const auto* notes = lane.getNotes();
    const auto hasDraft = findDraft() != nullptr;

    // The one that went while the user writes under it is there again, as when its writer undid that.
    if (note == nullptr && hasGone && hasDraft && notes != nullptr && notes->find (shown) != nullptr)
    {
        lane.choose (shown);
        note = getNote();
    }

    if (const auto hadGone = std::exchange (hasGone, note == nullptr && hasDraft && notes != nullptr && notes->hasGone (shown));
        hasGone && ! hadGone)
        juce::AccessibilityHandler::postAnnouncement (bandWords::gone, juce::AccessibilityHandler::AnnouncementPriority::medium);

    const auto now = note != nullptr ? note->name : hasGone ? shown : ListenerNotes::Name();
    const auto isOther = std::exchange (shown, now) != now;

    if (isOther)
    {
        rows.clear();
        letKeysGo();

        if (form != nullptr)
            form->setVisible (false); // it says what was written under the one before
    }

    // A form left open with nothing in it doesn't come back with its note.
    std::erase_if (drafts, [this] (const Draft& draft) { return draft.note != shown && ! saysAnything (draft); });

    if (note != nullptr)
        show (*note, isOther);

    offerLost();
    showForm();
    return isOther;
}

void ListenerConversation::show (const ListenerNotes::Note& note, bool isOther)
{
    if (textBox == nullptr)
        makeTextBox();

    // What is selected in it to copy stays while its words do.
    if (note.said.text != textBox->getText())
        textBox->setText (note.said.text, false);

    textBox->setDescription (describeListenerNoteWithTime (note.said));
    auto before = std::exchange (rows, {});
    juce::StringArray arrived;

    for (const auto& reply : note.said.replies)
    {
        // As it was, so that what has the keyboard or the pointer in it keeps that.
        const auto known = std::ranges::find_if (before, [&reply] (const auto& row) { return row != nullptr && row->getID() == reply.id; });

        if (known != before.end())
            rows.push_back (std::move (*known));
        else
        {
            rows.push_back (std::make_unique<Row> (*this, reply.id));
            addAndMakeVisible (*rows.back());

            if (! isOther && ! reply.isFromOwner)
                arrived.add (words::arrived (describeWriter (reply), reply.text));
        }

        rows.back()->show (reply, lane.getNotes()->getSent (note.name, reply.id), lane.getNotes()->getRefusal (note.name, reply.id));
    }

    // Other words for a reply that is gone are a new one.
    for (auto& draft : drafts)
        if (draft.note == shown && std::ranges::none_of (rows, [&draft] (const auto& row) { return row->getID() == draft.reply; }))
            draft.reply.clear();

    for (const auto& said : arrived)
        juce::AccessibilityHandler::postAnnouncement (said, juce::AccessibilityHandler::AnnouncementPriority::medium);
}

void ListenerConversation::makeTextBox()
{
    textBox = std::make_unique<juce::TextEditor>();
    textBox->setTitle (bandWords::textTitle);
    textBox->setReadOnly (true);
    textBox->setMultiLine (true, true);
    textBox->setScrollbarsShown (false); // it shows whole
    textBox->setCaretVisible (false);
    textBox->setFont (juce::FontOptions (TextSize::body));
    textBox->setBorder ({});
    textBox->setIndents (0, 0);

    for (const auto colour :
         { juce::TextEditor::backgroundColourId, juce::TextEditor::outlineColourId, juce::TextEditor::focusedOutlineColourId })
        textBox->setColour (colour, juce::Colours::transparentBlack);

    addAndMakeVisible (*textBox);
}

//==============================================================================
void ListenerConversation::layOut (int width)
{
    auto y = 0;
    const auto place = [&y, width] (auto& part)
    {
        part.setTopLeftPosition (0, y);
        part.layOut (width);
        y = part.getBottom();
    };

    if (textBox != nullptr)
    {
        fitToLines (*textBox, std::max (1, width));
        y = textBox->getBottom() + Space::xs;
    }

    const auto* draft = findDraft();

    for (const auto& row : rows)
    {
        const auto isBeingChanged = draft != nullptr && draft->reply == row->getID();
        row->setVisible (! isBeingChanged);

        if (isBeingChanged)
            place (*form);
        else
            place (*row);
    }

    if (draft != nullptr && draft->reply.isEmpty())
        place (*form);

    setSize (width, y);
}

bool ListenerConversation::isWriting() const noexcept
{
    return form != nullptr && form->isVisible();
}

bool ListenerConversation::isWritingIn (const juce::Component& part) const
{
    return isWriting() && form->isParentOf (&part);
}

juce::Rectangle<int> ListenerConversation::getPartInUse (int height) const
{
    if (! isWriting())
    {
        const auto row = std::ranges::find_if (rows, [this] (const auto& one) { return one->getID() == lastChanged; });
        return row != rows.end() ? (*row)->getBounds() : getLocalBounds().removeFromBottom (1);
    }

    if (form->getHeight() <= height)
        return form->getBounds();

    // Of one that is taller, what has the keyboard; and of a text that is taller still the line that is written on.
    const auto& text = form->text;

    for (const auto* part : form->getChildren())
        if (part != &text && part->hasKeyboardFocus (true))
            return getLocalArea (part, part->getLocalBounds());

    const auto line = text.getCaretRectangle().expanded (0, Space::s).getIntersection (text.getLocalBounds());
    return getLocalArea (&text, text.getHeight() <= height ? text.getLocalBounds() : line);
}

//==============================================================================
void ListenerConversation::write (const juce::String& reply)
{
    const auto* note = getNote();

    if (note == nullptr || note->name != shown || whyNotSend().isNotEmpty())
        return;

    if (auto* open = findDraft(); open != nullptr && open->reply != reply)
        close (*open);

    const auto isIt = [this, &reply] (const Draft& draft) { return draft.note == shown && draft.reply == reply; };

    if (const auto known = std::ranges::find_if (drafts, isIt); known != drafts.end())
        known->isOpen = true;
    else if (const auto before = std::ranges::find (note->said.replies, reply, &ListenerReply::id); before != note->said.replies.end())
        drafts.push_back ({ .note = shown, .reply = reply, .text = before->text, .name = before->name, .isOpen = true });
    else
        drafts.push_back ({ .note = shown, .name = writer, .isOpen = true });

    if (form == nullptr)
        makeForm();

    form->setVisible (false); // so that what it said last isn't taken for this one's
    showForm();
    edited();
    form->text.moveCaretToEnd (false);

    if (form->text.isShowing())
        form->text.grabKeyboardFocus();

    edited (false); // the line with the caret, where that is all there is room for
}

bool ListenerConversation::closeForm()
{
    auto* open = findDraft();

    if (open == nullptr)
        return false;

    lastChanged = open->reply;
    close (*open);
    letKeysGo();
    update();
    edited();
    return true;
}

bool ListenerConversation::saysAnything (const Draft& draft)
{
    return SharingServer::toNoteText (draft.text).isNotEmpty();
}

void ListenerConversation::close (Draft& draft)
{
    draft.isOpen = false;
    const auto* note = getNote();
    juce::String there;

    if (note != nullptr && note->name == draft.note)
        if (const auto known = std::ranges::find (note->said.replies, draft.reply, &ListenerReply::id); known != note->said.replies.end())
            there = known->text;

    if (! saysAnything (draft) || draft.text.trim() == there)
        drafts.erase (drafts.begin() + (&draft - drafts.data()));
}

void ListenerConversation::send()
{
    const auto* open = findDraft();

    if (open == nullptr || ! saysAnything (*open) || whyNotSend().isNotEmpty())
    {
        showForm(); // which says why not: a link may have ended since
        return;
    }

    const auto written = *open;
    lastChanged = written.reply;
    drafts.erase (drafts.begin() + (open - drafts.data()));
    letKeysGo();

    if (const auto name = SharingServer::toNoteName (written.name);
        written.reply.isEmpty() && std::exchange (writer, name) != name && onWriterChanged != nullptr)
        onWriterChanged (name);

    lane.reply (written.note, written.text, written.name, written.reply); // which shows it
    edited();
}

void ListenerConversation::forget (const ListenerNotes::Name& note, const juce::String& reply)
{
    std::erase_if (drafts, [&] (const Draft& draft) { return draft.note == note && (reply.isEmpty() || draft.reply == reply); });
}

//==============================================================================
void ListenerConversation::makeForm()
{
    form = std::make_unique<Form>();

    for (auto* field : { &form->text, &form->name })
    {
        field->onSend = [this] { send(); };
        field->onClose = [this] { closeForm(); };
        field->onUsed = field->onTextChange = [this] { formChanged(); };
    }

    form->send.onClick = [this] { send(); };
    form->cancel.onClick = [this] { closeForm(); };
    addChildComponent (*form);
}

void ListenerConversation::showForm()
{
    if (form == nullptr)
        return;

    const auto* draft = findDraft();

    if (draft != nullptr)
    {
        const auto why = whyNotSend();
        const auto isNew = draft->reply.isEmpty();
        form->text.setText (draft->text, false);
        form->name.setText (draft->name, false);
        form->name.setTooltip (isNew ? words::nameTip : words::changedNameTip);
        form->cancel.setTooltip (isNew ? words::cancelTip : words::cancelChangeTip);
        form->send.setButtonText (isNew ? words::send : words::save);
        form->send.setTooltip (why.isNotEmpty() ? why : juce::String (isNew ? words::sendTip : words::saveTip));
        form->send.setEnabled (why.isEmpty() && saysAnything (*draft));
    }

    form->setVisible (draft != nullptr);
}

juce::String ListenerConversation::whyNotSend() const
{
    const auto* notes = lane.getNotes();
    return notes != nullptr ? notes->whyNotReply (shown) : juce::String();
}

void ListenerConversation::formChanged()
{
    if (findDraft() == nullptr)
        return;

    showForm();
    const auto before = form->getHeight();
    form->layOut (form->getWidth());
    edited (form->getHeight() != before);
}

void ListenerConversation::offerLost()
{
    const auto* notes = lane.getNotes();

    if (notes == nullptr)
        return;

    // But one that is still in sight, whose note has gone, once the user is through with it.
    juce::StringArray lost;
    std::erase_if (drafts,
                   [this, notes, &lost] (const Draft& draft)
                   {
                       const auto isLost = draft.note != shown && notes->hasGone (draft.note);

                       if (isLost)
                           lost.add (draft.text);

                       return isLost;
                   });

    if (onDraftLost != nullptr)
        for (const auto& text : lost)
            onDraftLost (text);
}

void ListenerConversation::edited (bool isOtherHeight)
{
    if (onEdited != nullptr)
        onEdited (isOtherHeight);
}

void ListenerConversation::letKeysGo()
{
    if (form != nullptr && form->hasKeyboardFocus (true))
        lane.takeKeys();
}

//==============================================================================
juce::PopupMenu ListenerConversation::getMenuFor (const juce::String& reply)
{
    juce::PopupMenu menu;
    const auto row = std::ranges::find_if (rows, [&reply] (const auto& one) { return one->getID() == reply; });

    if (row == rows.end())
        return menu;

    const auto* note = getNote();
    const auto isThere = note != nullptr && note->name == shown;
    menu.addItem (words::copy, [copy = copyText, text = (*row)->getText()] { copy (text); });

    if (isThere)
    {
        const auto known = std::ranges::find (note->said.replies, reply, &ListenerReply::id);
        const juce::Component::SafePointer<ListenerConversation> safeThis (this);

        if (known == note->said.replies.end())
            return menu;

        if (known->isFromOwner)
            menu.addItem (words::edit, whyNotSend().isEmpty(), false,
                          [safeThis, reply]
                          {
                              if (safeThis != nullptr)
                                  safeThis->write (reply);
                          });

        menu.addSeparator();
        menu.addItem (words::deleteReply,
                      [safeThis, name = shown, seen = *known]
                      {
                          if (safeThis != nullptr)
                              safeThis->lane.deleteReply (name, seen);
                      });
    }

    return menu;
}
} // namespace phazite::ui
