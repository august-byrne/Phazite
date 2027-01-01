// SPDX-License-Identifier: AGPL-3.0-or-later
// The replies to a listener's note, as the window shows them and as the user writes theirs: under the note that is open in the
// playlist (src/ui/playlist/ListenerConversation.h), used as the user would, and in the notices that tell of what listeners
// write (src/ui/shell/ListenerNoteNotices.h), the notes coming from a stand-in for the sharing server (SharedNotes.h). The
// strip and the open note itself are in ListenerNotesLaneTests.cpp, what Phazite knows of the notes in ListenerNotesTests.cpp,
// and the whole window in MainWindowTests.cpp.
#include "ButtonIntentWalk.h"
#include "NotesScreen.h"
#include "PaintCheck.h"
#include "SharedNotes.h"
#include "TestHelpers.h"
#include "TestLabels.h"
#include "UiTestHelpers.h"
#include "ui/components/WrappedLabel.h"
#include "ui/shell/ListenerNoteNotices.h"
#include "ui/shell/Notices.h"
#include "ui/theme/DesignTokens.h"

#include <algorithm>
#include <functional>
#include <utility>
#include <vector>

using phazite::ListenerNotes;
using phazite::test::dispatchMessagesUntil;
using phazite::test::dispatchPendingMessages;
using phazite::test::findAll;
using phazite::test::findComponentWithTitle;
using phazite::test::findMenuItem;
using phazite::test::Mouse;
using phazite::test::runMenuItem;
using phazite::test::SharedNotes;
using phazite::test::SharingStandIn;

namespace
{
namespace ListenerNoteTint = phazite::ui::ListenerNoteTint;

constexpr const char *replyButton = "Reply to this listener note", *wordsTitle = "Your reply", *nameTitle = "Your name under the reply";

// The playlist with a note that may be open, and what is written under it.
struct ReplyScreen : phazite::test::NotesScreen
{
    explicit ReplyScreen (int width = 1000, int height = 600)
        : NotesScreen (width, height)
    {
        conversation.copyText = [this] (const juce::String& text) { copied.add (text); };
        conversation.onDraftLost = [this] (const juce::String& text) { lost.add (text); };
        conversation.onWriterChanged = [this] (const juce::String& name) { names.add (name); };
        registry.add ({ .id = "transport.playStop",
                        .name = "Play",
                        .category = "Test",
                        .description = "A test's",
                        .perform = [this] { ++numPlayed; } });
    }

    // What shows under the note's words, from the top: each reply as a screen reader says it, but for when it was written; and
    // the form.
    juce::StringArray getShown()
    {
        std::vector<juce::Component*> parts;

        for (auto* part : conversation.getChildren())
            if (part->isVisible() && part->getTitle() != "What the listener wrote")
                parts.push_back (part);

        std::ranges::stable_sort (parts, std::ranges::less(), [] (const auto* part) { return part->getY(); });
        juce::StringArray shown;

        for (const auto* part : parts)
            shown.add (part->getTitle().isEmpty() ? "(the form)" : part->getTitle().upToLastOccurrenceOf (" (", false, false));

        return shown;
    }

    // When a reply that shows was written, as it says.
    juce::String getWhen (const juce::String& reply)
    {
        for (const auto* part : conversation.getChildren())
            if (part->getTitle().startsWith (reply + " ("))
                return part->getTitle().fromLastOccurrenceOf (" (", false, false).upToLastOccurrenceOf (")", false, false);

        return "(none)";
    }

    juce::TextEditor& getField (const juce::String& title) { return dynamic_cast<juce::TextEditor&> (getInBand (title)); }
    bool isWriting() { return getShown().contains ("(the form)"); }
    bool isTyping (const juce::String& field) { return isWriting() && getField (field).hasKeyboardFocus (false); }

    // The form's buttons, by what they say.
    juce::Button& getFormButton (const juce::String& text)
    {
        CAPTURE (text);
        juce::Button* found = nullptr;

        for (auto* button : findAll<juce::TextButton> (conversation))
            if (button->isShowing() && button->getButtonText() == text)
                found = button;

        REQUIRE (found != nullptr);
        return *found;
    }

    void pressInForm (const juce::String& text)
    {
        auto& button = getFormButton (text);
        Mouse mouse (button);
        mouse.click (button.getLocalBounds().getCentre());
        dispatchPendingMessages();
    }

    void pressKey (const juce::KeyPress& key)
    {
        window.pressKey (key);
        dispatchPendingMessages();
    }

    void type (const juce::String& words)
    {
        for (auto letter = words.getCharPointer(); ! letter.isEmpty(); ++letter)
            window.pressKey (juce::KeyPress (juce::CharacterFunctions::toUpperCase (*letter), {}, *letter));

        dispatchPendingMessages();
    }

    // The replies to a note as the server has them, each with who wrote it.
    juce::StringArray getSent (const juce::String& link, size_t note) const
    {
        const auto onLink = shared.server.getNotes (link);
        juce::StringArray sent;

        for (const auto& reply : onLink.at (note).replies)
            sent.add (reply.name + (reply.isFromOwner ? " (owner)" : "") + ": " + reply.text);

        return sent;
    }

    // One of the user's own, as the server has it from an earlier run.
    void addOwnReply (const juce::String& link, size_t note, const juce::String& id, const juce::String& text)
    {
        shared.addReply (link, note, id, text);
        shared.change (link, note,
                       [] (SharingStandIn::Note& changed)
                       {
                           changed.replies.back().isFromOwner = true;
                           changed.replies.back().name = "August";
                       });
    }

    size_t countSent() const { return shared.server.getRequests ("PUT", "").size(); }

    phazite::ui::ListenerConversation& conversation = band.getConversation();
    juce::StringArray copied, lost, names;
    int numPlayed = 0;
};

const juce::KeyPress returnKey (juce::KeyPress::returnKey), escapeKey (juce::KeyPress::escapeKey);

// Whether an area of a component shows, in all that it is in.
bool isInSight (const juce::Component& part, juce::Rectangle<int> area)
{
    for (const auto* in = &part; in != nullptr; in = in->getParentComponent())
        if (! in->getLocalBounds().contains (in->getLocalArea (&part, area)))
            return false;

    return true;
}

bool isInSight (const juce::Component& part)
{
    return isInSight (part, part.getLocalBounds());
}
} // namespace

TEST_CASE (
    "Reply opens a form under the open note with the keyboard in it, and Return sends what is written there, under a name that stays")
{
    ReplyScreen screen;
    screen.look();
    CHECK_FALSE (screen.isEnabled ("project.replyToListenerNote")); // none is open
    screen.click (1);
    CHECK_FALSE (screen.isWriting());
    CHECK (screen.getShown().isEmpty());

    screen.press (replyButton);
    REQUIRE (screen.isTyping (wordsTitle));
    CHECK (screen.getField (wordsTitle).isEmpty());
    CHECK (screen.getField (nameTitle).isEmpty()); // which Phazite hasn't been told
    CHECK_FALSE (screen.getFormButton ("Send").isEnabled());

    // What is typed is the reply's, not the song's: a space plays nothing. Return in a reply's words sends them, so a line more
    // takes Shift; and the name is on one line.
    screen.type ("Which drum?");
    screen.pressKey (juce::KeyPress (juce::KeyPress::returnKey, juce::ModifierKeys::shiftModifier, 0));
    screen.type ("The snare?");
    CHECK (screen.getField (wordsTitle).getText() == "Which drum?\nThe snare?");
    CHECK (screen.numPlayed == 0);
    CHECK (screen.getFormButton ("Send").isEnabled());
    screen.getField (nameTitle).grabKeyboardFocus();
    screen.type ("August");
    CHECK (screen.countSent() == 0);
    screen.pressKey (returnKey);

    CHECK (screen.getShown() == juce::StringArray { "You: Which drum?\nThe snare?" });
    CHECK (screen.names == juce::StringArray { "August" });
    REQUIRE (dispatchMessagesUntil ([&screen] { return ! screen.getSent ("friends", 1).isEmpty(); }));
    CHECK (screen.getSent ("friends", 1) == juce::StringArray { "August (owner): Which drum?\nThe snare?" });
    REQUIRE (dispatchMessagesUntil ([&screen] { return screen.getWhen ("You: Which drum?\nThe snare?") != "Not sent yet"; }));
    CHECK (screen.getOpen() == "Note 2");
    CHECK_FALSE (screen.lane.getChosen()->isDone);

    // The keyboard is the song's again.
    screen.type (" ");
    CHECK (screen.numPlayed == 1);

    // The next, on another note, by the menu's command and the button: the name is there already.
    screen.click (3);
    screen.run ("project.replyToListenerNote");
    REQUIRE (screen.isTyping (wordsTitle));
    CHECK (screen.getField (wordsTitle).isEmpty());
    CHECK (screen.getField (nameTitle).getText() == "August");
    screen.type ("Yes");
    screen.pressInForm ("Send");
    CHECK (screen.getShown() == juce::StringArray { "You: Yes" });
    CHECK (screen.names.size() == 1);
    REQUIRE (dispatchMessagesUntil ([&screen] { return screen.getSent ("friends", 2) == juce::StringArray { "August (owner): Yes" }; }));

    // Nothing of this is a change of the song.
    CHECK_FALSE (screen.song->getHistory().canUndo());
}

TEST_CASE ("What was written under a note and not sent is there again after Escape, Cancel or another note")
{
    ReplyScreen screen;
    screen.look();
    screen.click (1);
    screen.press (replyButton);
    screen.type ("Half a thought");

    // Escape closes the form, not the note, from wherever in it the keyboard is.
    screen.pressKey (escapeKey);
    CHECK_FALSE (screen.isWriting());
    CHECK (screen.getOpen() == "Note 2");
    screen.press (replyButton);
    screen.getFormButton ("Cancel").grabKeyboardFocus();
    screen.pressKey (escapeKey);
    CHECK_FALSE (screen.isWriting());
    CHECK (screen.getOpen() == "Note 2");
    screen.press (replyButton);
    REQUIRE (screen.isTyping (wordsTitle));
    auto& words = screen.getField (wordsTitle);
    CHECK (words.getText() == "Half a thought");
    CHECK (words.getCaretPosition() == words.getText().length());
    CHECK (words.getHighlightedRegion().isEmpty());
    screen.type (", and more");

    // On to another note with the form open: nothing of it there. And back, where it is open as it was, but takes no keys, which
    // the user hasn't asked for.
    screen.click (3);
    CHECK (screen.getOpen() == "Note 3");
    CHECK_FALSE (screen.isWriting());
    CHECK_FALSE (screen.band.hasKeyboardFocus (true));
    screen.press (replyButton);
    CHECK (words.isEmpty());
    screen.click (1);
    REQUIRE (screen.isWriting());
    CHECK (words.getText() == "Half a thought, and more");
    CHECK_FALSE (screen.band.hasKeyboardFocus (true));

    // Where nothing was written, nothing comes back.
    screen.click (3);
    CHECK_FALSE (screen.isWriting());

    // Cancel keeps it too, with the name that was written; and an emptied one goes.
    screen.click (1);
    screen.getField (nameTitle).grabKeyboardFocus();
    screen.type ("Gus");
    screen.pressInForm ("Cancel");
    CHECK_FALSE (screen.isWriting());
    screen.press (replyButton);
    CHECK (words.getText() == "Half a thought, and more");
    CHECK (screen.getField (nameTitle).getText() == "Gus");
    words.selectAll();
    screen.pressKey (juce::KeyPress (juce::KeyPress::backspaceKey));
    screen.type ("  ");
    CHECK_FALSE (screen.getFormButton ("Send").isEnabled());
    screen.pressKey (returnKey); // which sends nothing of that
    CHECK (screen.isWriting());
    screen.pressInForm ("Cancel");
    screen.press (replyButton);
    CHECK (words.isEmpty());
    CHECK (screen.getField (nameTitle).isEmpty());

    // Closed with the note, and opened with it again.
    screen.type ("Later");
    screen.press ("Close the listener note");
    CHECK_FALSE (screen.band.isVisible());
    CHECK_FALSE (screen.band.hasKeyboardFocus (true));
    screen.click (1);
    CHECK (screen.isWriting());
    CHECK (words.getText() == "Later");
    CHECK (screen.countSent() == 0);
    CHECK (screen.names.isEmpty());
    CHECK (screen.lost.isEmpty());
}

TEST_CASE ("The user's own reply can be changed in its place, anyone's copied, and any of them deleted for everyone, once asked")
{
    ReplyScreen screen;
    screen.addOwnReply ("friends", 1, "mine", "Which one?");
    screen.shared.addReply ("friends", 1, "bens", "The snare");
    screen.look();
    screen.click (1);
    CHECK (screen.getShown() == juce::StringArray { "You: Which one?", "Ben: The snare" });

    // Someone else's.
    const auto bens = screen.conversation.getMenuFor ("bens");
    CHECK (findMenuItem (bens, { "Edit Reply" }) == nullptr);
    REQUIRE (runMenuItem (bens, { "Copy Reply" }));
    CHECK (screen.copied == juce::StringArray { "The snare" });

    // The user's: the form has its words and its name, where it is. As it was, it isn't sent.
    REQUIRE (runMenuItem (screen.conversation.getMenuFor ("mine"), { "Edit Reply" }));
    dispatchPendingMessages();
    REQUIRE (screen.isTyping (wordsTitle));
    CHECK (screen.getShown() == juce::StringArray { "(the form)", "Ben: The snare" });
    CHECK (screen.getField (wordsTitle).getText() == "Which one?");
    CHECK (screen.getField (wordsTitle).getCaretPosition() == 10);
    CHECK (screen.getField (nameTitle).getText() == "August");
    screen.pressInForm ("Save");
    CHECK (screen.getShown() == juce::StringArray { "You: Which one?", "Ben: The snare" });
    CHECK (screen.countSent() == 0);

    // Its name is that one's, not the one the next reply is to begin with.
    REQUIRE (runMenuItem (screen.conversation.getMenuFor ("mine"), { "Edit Reply" }));
    dispatchPendingMessages();
    screen.type (" The kick?");
    screen.pressKey (returnKey);
    CHECK (screen.getShown() == juce::StringArray { "You: Which one? The kick?", "Ben: The snare" });
    CHECK (screen.names.isEmpty());
    REQUIRE (dispatchMessagesUntil ([&screen] { return screen.getSent ("friends", 1)[0] == "August (owner): Which one? The kick?"; }));
    CHECK (screen.getSent ("friends", 1).size() == 2);

    // Begun, left for a new one, and gone on with: each has its own words.
    REQUIRE (runMenuItem (screen.conversation.getMenuFor ("mine"), { "Edit Reply" }));
    dispatchPendingMessages();
    screen.type (" Or both?");
    screen.press (replyButton);
    CHECK (screen.getShown() == juce::StringArray { "You: Which one? The kick?", "Ben: The snare", "(the form)" });
    CHECK (screen.getField (wordsTitle).isEmpty());
    screen.type ("Thanks");
    REQUIRE (runMenuItem (screen.conversation.getMenuFor ("mine"), { "Edit Reply" }));
    dispatchPendingMessages();
    CHECK (screen.getField (wordsTitle).getText() == "Which one? The kick? Or both?");
    screen.press (replyButton);
    CHECK (screen.getField (wordsTitle).getText() == "Thanks");
    screen.pressKey (escapeKey);

    // Deleted only once the user said so, by the menu of whoever's it is.
    REQUIRE (runMenuItem (screen.conversation.getMenuFor ("bens"), { "Delete Reply..." }));
    CHECK (screen.askedToDelete == juce::StringArray { "a reply" });
    screen.answerToDelete (false);
    dispatchPendingMessages();
    CHECK (screen.getShown().size() == 2);
    REQUIRE (runMenuItem (screen.conversation.getMenuFor ("bens"), { "Delete Reply..." }));
    screen.answerToDelete (true);
    dispatchPendingMessages();
    CHECK (screen.getShown() == juce::StringArray { "You: Which one? The kick?" });
    REQUIRE (dispatchMessagesUntil ([&screen] { return screen.getSent ("friends", 1).size() == 1; }));

    // One that went while its menu was open: nothing to do with it any more.
    CHECK (screen.conversation.getMenuFor ("bens").getNumItems() == 0);

    // With one of theirs goes what they had begun to make of it: a new reply has nothing of that.
    REQUIRE (runMenuItem (screen.conversation.getMenuFor ("mine"), { "Edit Reply" }));
    dispatchPendingMessages();
    CHECK (screen.getField (wordsTitle).getText() == "Which one? The kick? Or both?");
    screen.pressKey (escapeKey);
    REQUIRE (runMenuItem (screen.conversation.getMenuFor ("mine"), { "Delete Reply..." }));
    screen.answerToDelete (true);
    dispatchPendingMessages();
    screen.shared.run->waitUntilLooked();
    CHECK (screen.getShown().isEmpty());
    screen.press (replyButton);
    CHECK (screen.getField (wordsTitle).getText() == "Thanks"); // begun as a new one, before
    screen.pressInForm ("Send");
    screen.shared.run->waitUntilLooked();
    CHECK (screen.lost.isEmpty());
}

TEST_CASE ("The form says what becomes of what is written in it, for a new reply and for one that is changed")
{
    ReplyScreen screen;
    screen.addOwnReply ("friends", 1, "mine", "Which one?");
    screen.look();
    screen.click (1);
    const auto getTips = [&screen] (const juce::String& send)
    {
        return juce::StringArray { screen.getFormButton (send).getTooltip(), screen.getFormButton ("Cancel").getTooltip(),
                                   screen.getField (nameTitle).getTooltip() };
    };

    for (int time = 0; time < 2; ++time)
    {
        screen.press (replyButton);
        CHECK (getTips ("Send")
               == juce::StringArray { "Send the reply (Return). Whoever has the link can read it.",
                                      "Close the form. What you wrote is there again when you reply to this note.",
                                      "The name that whoever has the link sees with your reply. Your next reply starts with it." });
        REQUIRE (runMenuItem (screen.conversation.getMenuFor ("mine"), { "Edit Reply" }));
        dispatchPendingMessages();
        CHECK (getTips ("Save")
               == juce::StringArray { "Save your changes (Return). Whoever has the link sees them.",
                                      "Close the form. What you changed is there again when you edit this reply.",
                                      "The name that whoever has the link sees with your reply." });
    }
}

TEST_CASE ("A reply that its writer changes while the user is asked whether to delete it stays")
{
    ReplyScreen screen;
    screen.shared.addReply ("friends", 1, "bens", "The snare");
    screen.look();
    screen.click (1);
    REQUIRE (runMenuItem (screen.conversation.getMenuFor ("bens"), { "Delete Reply..." }));
    screen.shared.change ("friends", 1, [] (SharingStandIn::Note& note) { note.replies[0].text = "The kick, I mean"; });
    screen.lookAgain();
    screen.answerToDelete (true);
    dispatchPendingMessages();
    CHECK (screen.getShown() == juce::StringArray { "Ben: The kick, I mean" });
    CHECK_FALSE (screen.notes.isLooking());
}

TEST_CASE ("A reply that comes in while the user writes under the note takes nothing from them: not a letter, the caret, nor the keyboard")
{
    ReplyScreen screen;
    screen.shared.addReply ("friends", 1, "first", "Me too");
    screen.look();
    screen.click (1);
    screen.press (replyButton);
    screen.type ("Which drm?");
    auto& words = screen.getField (wordsTitle);
    words.setCaretPosition (8);
    const auto height = screen.band.getHeight();

    screen.shared.addReply ("friends", 1, "second", "And me");
    screen.lookAgain();
    CHECK (screen.getShown() == juce::StringArray { "Ben: Me too", "Ben: And me", "(the form)" });
    CHECK (words.getText() == "Which drm?");
    CHECK (words.getCaretPosition() == 8);
    CHECK (screen.isTyping (wordsTitle));
    CHECK (screen.band.getHeight() == height); // nothing else moves under their hands
    screen.type ("u");
    CHECK (words.getText() == "Which drum?");

    // The one they are changing goes, deleted elsewhere: their words are a reply of their own then.
    screen.addOwnReply ("friends", 1, "mine", "Which one?");
    screen.lookAgain();
    REQUIRE (runMenuItem (screen.conversation.getMenuFor ("mine"), { "Edit Reply" }));
    dispatchPendingMessages();
    screen.type (" The kick?");
    CHECK (screen.getShown() == juce::StringArray { "Ben: Me too", "Ben: And me", "(the form)" });
    screen.shared.change ("friends", 1, [] (SharingStandIn::Note& note) { note.replies.pop_back(); });
    screen.lookAgain();
    CHECK (screen.isTyping (wordsTitle));
    CHECK (words.getText() == "Which one? The kick?");
    screen.pressInForm ("Send");
    CHECK (screen.getShown() == juce::StringArray { "Ben: Me too", "Ben: And me", "You: Which one? The kick?" });
    REQUIRE (dispatchMessagesUntil ([&screen] { return screen.getSent ("friends", 1).size() == 3; }));
}

TEST_CASE ("A reply that comes in leaves what is selected to copy, and the keyboard on another reply's menu, as they are")
{
    ReplyScreen screen;
    screen.shared.addReply ("friends", 1, "first", "Me too");
    screen.look();
    screen.click (1);
    auto& note = screen.getField ("What the listener wrote");
    note.setHighlightedRegion ({ 0, 4 });
    screen.shared.addReply ("friends", 1, "second", "And me");
    screen.lookAgain();
    REQUIRE (screen.getShown() == juce::StringArray { "Ben: Me too", "Ben: And me" });
    CHECK (note.getHighlightedText() == "Note");

    const juce::Component::SafePointer<juce::Component> menu (&screen.getButton ("Reply menu"));
    menu->grabKeyboardFocus();
    screen.shared.addReply ("friends", 1, "third", "Not me");
    screen.lookAgain();
    REQUIRE (screen.getShown().size() == 3);
    REQUIRE (menu != nullptr);
    CHECK (menu->hasKeyboardFocus (false));

    // Another note is chosen, and shows with the next message: until then a menu is of the reply that shows, to copy alone, also
    // where one over there has the same ID, which is for its writer to choose.
    screen.shared.addReply ("friends", 2, "first", "Elsewhere");
    screen.lookAgain();
    CHECK (screen.conversation.getMenuFor ("first").getNumItems() > 1);
    screen.notes.choose (screen.shared.run->getName ("Note 3"));
    const auto between = screen.conversation.getMenuFor ("first");
    CHECK (between.getNumItems() == 1);
    REQUIRE (runMenuItem (between, { "Copy Reply" }));
    CHECK (screen.copied == juce::StringArray { "Me too" });
    dispatchPendingMessages();
    CHECK (screen.getShown() == juce::StringArray { "Ben: Elsewhere" });
}

TEST_CASE ("A reply says that it isn't sent yet, or couldn't be and why, in the place of when it was written")
{
    ReplyScreen screen;
    screen.look();
    screen.click (1);
    screen.shared.server.refusals.push_back ({ .method = "PUT", .pathEnd = "", .status = 503, .error = "try_again" });
    screen.press (replyButton);
    screen.type ("Now?");
    screen.pressKey (returnKey);
    screen.shared.run->waitUntilLooked();
    CHECK (screen.getWhen ("You: Now?") == "Not sent yet");
    screen.lookAgain();
    CHECK (screen.getSent ("friends", 1).size() == 1);
    CHECK (screen.getWhen ("You: Now?") != "Not sent yet");

    // Refused for good: it stays, with why, to be copied, changed or deleted.
    screen.shared.server.refusals.push_back ({ .method = "PUT", .pathEnd = "", .status = 409, .error = "too_many" });
    screen.press (replyButton);
    screen.type ("Once more");
    screen.pressKey (returnKey);
    REQUIRE (dispatchMessagesUntil ([&screen] { return screen.getWhen ("You: Once more") == "Couldn't be sent"; }));
    auto* row = findComponentWithTitle (screen.conversation, "You: Once more (Couldn't be sent)");
    REQUIRE (row != nullptr);
    CHECK (dynamic_cast<juce::SettableTooltipClient&> (*row).getTooltip() == "There's no room for more replies on this link.");
    CHECK (screen.getSent ("friends", 1).size() == 1);
}

TEST_CASE (
    "The open note grows with the replies to it and with what the user writes, up to a height from which it scrolls, the form in sight")
{
    const phazite::test::AppFontLook look; // whose letters' height decides what fits
    ReplyScreen screen;

    for (int i = 0; i < 3; ++i)
        screen.shared.addReply ("friends", 1, "ben-" + juce::String (i), "Reply " + juce::String (i));

    for (int i = 0; i < 12; ++i)
        screen.shared.addReply ("friends", 2, "ben-" + juce::String (i), "Reply " + juce::String (i));

    screen.look();

    // A few: all of them in sight; with the form too.
    screen.click (1);
    const auto withReplies = screen.band.getHeight();
    CHECK (withReplies > ListenerNoteTint::bandHeight);
    CHECK (withReplies < ListenerNoteTint::tallestBand);
    CHECK (isInSight (screen.conversation));
    screen.press (replyButton);
    CHECK (screen.band.getHeight() > withReplies);
    CHECK (isInSight (screen.conversation));

    // Each line more in it takes its room, up to that height: what is being written stays in sight, and Send.
    const auto withForm = screen.band.getHeight();
    auto& words = screen.getField (wordsTitle);
    auto height = withForm;

    for (int line = 0; line < 8; ++line)
    {
        CAPTURE (line);
        screen.type ("Line");
        screen.pressKey (juce::KeyPress (juce::KeyPress::returnKey, juce::ModifierKeys::shiftModifier, 0));
        CHECK (screen.band.getHeight() >= height);
        CHECK (screen.band.getHeight() <= ListenerNoteTint::tallestBand);
        height = screen.band.getHeight();
        CHECK (isInSight (words, words.getCaretRectangle()));
        CHECK (isInSight (words));
        CHECK (isInSight (screen.getFormButton ("Send")));
    }

    CHECK (height > withForm);
    screen.pressKey (escapeKey);
    CHECK (screen.band.getHeight() == withReplies);

    // Many: from the last, which is the newest. A new one shows there too; but where the user has scrolled up to read, nothing
    // moves.
    screen.click (3);
    CHECK (screen.band.getHeight() == ListenerNoteTint::tallestBand);
    const auto findRow = [&screen] (const juce::String& start) -> const juce::Component&
    {
        for (const auto* part : screen.conversation.getChildren())
            if (part->getTitle().startsWith (start))
                return *part;

        FAIL ("no such reply: " << start.toStdString());
        return screen.conversation;
    };

    const auto shows = [&] (const juce::String& start) { return isInSight (findRow (start)); };
    CHECK (shows ("Ben: Reply 11 ("));
    CHECK_FALSE (shows ("Ben: Reply 0 ("));
    screen.shared.addReply ("friends", 2, "newest", "Newest");
    screen.lookAgain();
    CHECK (shows ("Ben: Newest ("));
    auto& scroll = *findAll<juce::Viewport> (screen.band).getFirst();
    scroll.setViewPosition (0, 0);
    screen.shared.addReply ("friends", 2, "last", "Last");
    screen.lookAgain();
    CHECK (scroll.getViewPositionY() == 0);
    CHECK (isInSight (screen.getInBand ("What the listener wrote")));

    // The form comes into sight from there; so it does as the user types on in it, having scrolled up to read; and what the Tab
    // key goes to does.
    screen.press (replyButton);
    CHECK (isInSight (words));
    scroll.setViewPosition (0, 0);
    REQUIRE_FALSE (isInSight (words));
    screen.type ("a");
    CHECK (isInSight (words));
    scroll.setViewPosition (0, 0);
    screen.pressKey (juce::KeyPress (juce::KeyPress::tabKey));
    CHECK (screen.isTyping (nameTitle));
    CHECK (isInSight (screen.getField (nameTitle)));

    // But not as the user comes back from another program, whose window took the keyboard, nor as they scroll with its bar.
    scroll.setViewPosition (0, 0);
    juce::Component::unfocusAllComponents();
    dispatchPendingMessages();
    screen.getField (nameTitle).grabKeyboardFocus();
    dispatchPendingMessages();
    CHECK (scroll.getViewPositionY() == 0);
    Mouse bar (scroll.getVerticalScrollBar());
    bar.click (scroll.getVerticalScrollBar().getLocalBounds().getCentre());
    dispatchPendingMessages();
    CHECK (screen.isTyping (nameTitle));
    screen.pressKey (escapeKey);

    // Nor does the bar take the keyboard from the song: Space still plays.
    const auto* song = juce::Component::getCurrentlyFocusedComponent();
    REQUIRE (song != nullptr);
    bar.click (scroll.getVerticalScrollBar().getLocalBounds().getCentre());
    dispatchPendingMessages();
    CHECK (juce::Component::getCurrentlyFocusedComponent() == song);
    screen.type (" ");
    CHECK (screen.numPlayed == 1);

    // An early reply of theirs, once they have changed it, or have not: not the last one.
    screen.addOwnReply ("friends", 2, "mine", "Which one?");
    screen.shared.change ("friends", 2, [] (SharingStandIn::Note& note) { std::ranges::rotate (note.replies, note.replies.end() - 1); });
    screen.lookAgain();

    for (const auto isSaved : { false, true })
    {
        CAPTURE (isSaved);
        screen.press (replyButton); // for a new one, at the end
        screen.pressKey (escapeKey);
        CHECK (scroll.getViewArea().getBottom() == screen.conversation.getHeight());
        REQUIRE_FALSE (shows ("You: Which one?"));
        REQUIRE (runMenuItem (screen.conversation.getMenuFor ("mine"), { "Edit Reply" }));
        dispatchPendingMessages();
        CHECK (isInSight (words));
        screen.type (" The kick?");
        screen.pressKey (isSaved ? returnKey : escapeKey);
        CHECK_FALSE (screen.isWriting());
        CHECK (shows (isSaved ? "You: Which one? The kick?" : "You: Which one? ("));
    }

    // Left open in the place of that one, the form is in sight again with its note.
    screen.shared.run->waitUntilLooked();
    REQUIRE (runMenuItem (screen.conversation.getMenuFor ("mine"), { "Edit Reply" }));
    dispatchPendingMessages();
    screen.click (1);
    REQUIRE_FALSE (screen.isWriting());
    screen.click (3);
    REQUIRE (screen.isWriting());
    CHECK (isInSight (words));
}

TEST_CASE ("However much was said, the open note leaves the tracks half of the playlist, or all but its three lines of a low one")
{
    ReplyScreen screen;

    for (int i = 0; i < 12; ++i)
        screen.shared.addReply ("friends", 1, "ben-" + juce::String (i), "Reply " + juce::String (i));

    screen.look();
    screen.click (1);
    REQUIRE (screen.band.getHeight() == ListenerNoteTint::tallestBand);

    for (const auto& [height, most] : { std::pair { 460, 230 }, std::pair { 300, 150 }, std::pair { 180, 93 }, std::pair { 600, 240 } })
    {
        CAPTURE (height);
        screen.window.setSize (1000, height);
        CHECK (screen.playlist.getHeight() == height);
        CHECK (screen.band.getHeight() == most);
        CHECK (isInSight (screen.band));
    }
}

TEST_CASE ("The line that the user writes on is in sight at every letter, however long the reply, narrow the window or low the playlist")
{
    const phazite::test::AppFontLook look; // whose letters' widths decide where a line ends

    for (const auto height : { 180, 240, 600 })
        for (const auto width : { 560, 1000 })
        {
            CAPTURE (height);
            CAPTURE (width);
            ReplyScreen screen (width, height);
            screen.shared.addReply ("friends", 1, "bens",
                                    "Which part do you mean? The one after the second chorus, where the hats come in?");
            screen.look();
            screen.click (1);
            screen.press (replyButton);
            auto& words = screen.getField (wordsTitle);
            auto& name = screen.getField (nameTitle);
            const auto text = juce::String::repeatedString ("The snare is too loud there, and it comes in a little early. ", 9);
            auto numHidden = 0;

            const auto checkCaret = [&] { numHidden += isInSight (words, words.getCaretRectangle()) ? 0 : 1; };

            for (int letter = 0; letter < text.length(); ++letter)
            {
                screen.type (text.substring (letter, letter + 1));
                checkCaret();
            }

            CHECK (words.getText() == text);
            CHECK (numHidden == 0);

            if (width == 1000)
                CHECK (isInSight (screen.getFormButton ("Send"))); // beside the last line

            // On to the name, and back to the line they were on.
            screen.pressKey (juce::KeyPress (juce::KeyPress::tabKey));
            REQUIRE (screen.isTyping (nameTitle));
            CHECK (isInSight (name));
            screen.type ("Gus");
            CHECK (isInSight (name));
            screen.pressKey (juce::KeyPress (juce::KeyPress::tabKey, juce::ModifierKeys::shiftModifier, 0));
            REQUIRE (screen.isTyping (wordsTitle));
            CHECK (isInSight (words, words.getCaretRectangle()));

            // Closed and opened again they are at its end, and so with the button while it is open.
            for (const auto isClosed : { true, false })
            {
                CAPTURE (isClosed);
                words.setCaretPosition (0);

                if (isClosed)
                    screen.pressKey (escapeKey);

                screen.press (replyButton);
                CHECK (screen.isTyping (wordsTitle));
                CHECK (words.getCaretPosition() == text.length());
                CHECK (isInSight (words, words.getCaretRectangle()));
            }

            // Up through the lines to the first, and selecting from there to the last with the mouse, a little further each time.
            const auto end = words.getCaretRectangle();

            for (int y = end.getY(); y >= 0; y -= 7)
            {
                screen.pressKey (juce::KeyPress (juce::KeyPress::upKey));
                checkCaret();
            }

            const auto start = words.getCaretRectangle();
            CHECK (start.getY() < 14);
            CHECK (end.getY() > 14 * 5);
            Mouse mouse (words);
            mouse.press (start.getCentre());

            for (int y = start.getCentreY(); y <= end.getBottom(); y += 5)
            {
                mouse.dragTo ({ end.getX(), y });
                checkCaret();
            }

            mouse.release();
            CHECK (words.getHighlightedRegion().getEnd() == text.length());
            CHECK (numHidden == 0);

            // And as the lines go again, one after another.
            words.moveCaretToEnd (false);

            for (int left = 200; --left >= 0 && words.getText().length() > 60;)
            {
                screen.pressKey (juce::KeyPress (juce::KeyPress::backspaceKey, juce::ModifierKeys::ctrlModifier, 0));
                checkCaret();
            }

            CHECK (words.getText().length() <= 60);
            CHECK (numHidden == 0);
            phazite::test::checkChildrenApart (screen.conversation);
        }
}

TEST_CASE ("What is in sight of the open note stays that as a long reply comes in, the window is made narrower and the headers wider")
{
    const phazite::test::AppFontLook look; // whose letters' widths decide where a line ends
    ReplyScreen screen (1400, 600);
    const auto sentence = juce::String ("The drums are a little too loud in the second verse. ");

    for (int i = 0; i < 6; ++i)
        screen.shared.addReply ("friends", 1, "ben-" + juce::String (i), juce::String::repeatedString (sentence, 4).trim());

    screen.look();
    screen.click (1);
    auto& scroll = *findAll<juce::Viewport> (screen.band).getFirst();
    REQUIRE (scroll.getVerticalScrollBar().isVisible());
    const auto isAtEnd = [&] { return scroll.getViewArea().getBottom() == screen.conversation.getHeight(); };
    CHECK (isAtEnd());
    screen.shared.addReply ("friends", 1, "long", juce::String::repeatedString (sentence, 12).trim());
    screen.lookAgain();
    CHECK (isAtEnd());

    for (const auto isWriting : { false, true })
    {
        CAPTURE (isWriting);

        if (isWriting)
        {
            // In the place of one among them: the form is in sight, which what is above it moves as that needs more lines.
            screen.addOwnReply ("friends", 1, "mine", "Which one?");
            screen.shared.change ("friends", 1, [] (SharingStandIn::Note& note)
                                  { std::rotate (note.replies.begin() + 4, note.replies.end() - 1, note.replies.end()); });
            screen.lookAgain();
            REQUIRE (runMenuItem (screen.conversation.getMenuFor ("mine"), { "Edit Reply" }));
            dispatchPendingMessages();
            screen.type (" " + sentence);
        }

        const auto isKept = [&] { return isWriting ? isInSight (screen.getField (wordsTitle)) : isAtEnd(); };
        CHECK (isKept());

        for (const auto width : { 1200, 900, 700, 560, 1400 })
        {
            CAPTURE (width);
            screen.window.setSize (width, 600);
            CHECK (isKept());
        }

        for (const auto width : { phazite::ui::Playlist::maxHeaderWidth, phazite::ui::Playlist::minHeaderWidth })
        {
            CAPTURE (width);
            screen.playlist.setHeaderWidth (width);
            CHECK (isKept());
        }
    }
}

TEST_CASE ("The open note is as tall as what it says at every width of the tracks' headers")
{
    const phazite::test::AppFontLook look; // whose letters' widths decide where a line ends
    ReplyScreen screen (900, 700);
    screen.shared.change ("friends", 1, [] (SharingStandIn::Note& note)
                          { note.text = juce::String::repeatedString ("The drums are a little too loud here. ", 9).trim(); });
    screen.look();
    screen.click (1);
    screen.playlist.setHeaderWidth (phazite::ui::Playlist::minHeaderWidth);
    const auto narrow = screen.band.getHeight();
    CHECK (isInSight (screen.conversation));
    screen.playlist.setHeaderWidth (phazite::ui::Playlist::maxHeaderWidth);
    CHECK (screen.band.getHeight() > narrow); // its words have less room beside them
    CHECK (isInSight (screen.conversation));
    screen.playlist.setHeaderWidth (phazite::ui::Playlist::minHeaderWidth);
    CHECK (screen.band.getHeight() == narrow);
}

TEST_CASE ("A note that goes while the user writes under it stays until they are through, and what they wrote isn't lost")
{
    ReplyScreen screen;
    screen.look();
    const auto deleteOnServer = [&screen] (const juce::String& link, size_t index)
    {
        auto left = screen.shared.server.getNotes (link);
        left.erase (left.begin() + (std::ptrdiff_t) index);
        screen.shared.server.setNotes (link, left);
        screen.lookAgain();
    };

    // Written under Bass?, and closed, as one of theirs there that they left as it was; and under the second, which is open.
    screen.addOwnReply ("band", 0, "mine", "Which one?");
    screen.lookAgain();
    screen.click (2);
    REQUIRE (runMenuItem (screen.conversation.getMenuFor ("mine"), { "Edit Reply" }));
    dispatchPendingMessages();
    REQUIRE (screen.isTyping (wordsTitle));
    screen.pressKey (escapeKey);
    screen.press (replyButton);
    screen.type ("Louder?");
    screen.pressKey (escapeKey);
    screen.click (1);
    screen.press (replyButton);
    screen.type ("Which dr");
    deleteOnServer ("band", 0);
    CHECK (screen.lost == juce::StringArray { "Louder?" }); // at once, as nothing of it shows
    CHECK (screen.isTyping (wordsTitle));

    deleteOnServer ("friends", 1);
    CHECK (screen.getOpen().isEmpty());
    CHECK (screen.band.isVisible());
    CHECK (screen.isTyping (wordsTitle));
    screen.type ("um?"); // which would play the song otherwise, or worse
    CHECK (screen.numPlayed == 0);
    CHECK (screen.getField (wordsTitle).getText() == "Which drum?");
    CHECK (screen.lost.size() == 1);

    // Nothing can be done with the note any more, and the form says why.
    for (const auto* button : { replyButton, "Delete this listener note" })
        CHECK_FALSE (screen.getButton (button).isEnabled());

    CHECK_FALSE (findAll<juce::ToggleButton> (screen.band).getFirst()->isEnabled());
    CHECK_FALSE (screen.getFormButton ("Send").isEnabled());
    CHECK (screen.getFormButton ("Send").getTooltip() == "The note isn't there any more.");
    screen.pressKey (returnKey);
    CHECK (screen.isWriting());
    CHECK (screen.countSent() == 0);
    phazite::test::checkPaints (screen.band, "a note that has gone");

    // Once they close it, their words are offered.
    screen.pressKey (escapeKey);
    CHECK_FALSE (screen.band.isVisible());
    CHECK (screen.lost == juce::StringArray { "Louder?", "Which drum?" });

    // Where it is the user who deletes the note, what they had begun goes with it, without a word.
    screen.click (0);
    screen.press (replyButton);
    screen.type ("Never mind");
    screen.pressKey (escapeKey);
    screen.press ("Delete this listener note");
    screen.answerToDelete (true);
    dispatchPendingMessages();
    CHECK_FALSE (screen.band.isVisible());
    screen.lookAgain();
    CHECK (screen.lost.size() == 2);

    // And with another project nothing of this one's is told, nor stays.
    screen.click (0);
    REQUIRE (screen.getOpen() == "Note 3");
    screen.press (replyButton);
    screen.type ("Of this song");
    screen.shared.run->links.setProjectFile ({});
    dispatchPendingMessages();
    CHECK_FALSE (screen.band.isVisible());
    CHECK (screen.lost.size() == 2);
}

TEST_CASE ("A note that is there again, as its writer had it back, takes the reply that the user was still writing")
{
    ReplyScreen screen;
    screen.look();
    const auto notes = screen.shared.server.getNotes ("friends");
    const auto isThere = [&] (bool should)
    {
        auto now = notes;

        if (! should)
            now.erase (now.begin() + 1);

        screen.shared.server.setNotes ("friends", now);
        screen.lookAgain();
    };

    screen.click (1);
    screen.press (replyButton);
    screen.type ("Which dr");
    isThere (false);
    REQUIRE (screen.getOpen().isEmpty());
    screen.type ("u");
    isThere (true);
    CHECK (screen.getOpen() == "Note 2");
    CHECK (screen.isTyping (wordsTitle));
    screen.type ("m?");
    CHECK (screen.getFormButton ("Send").isEnabled());
    CHECK (screen.getButton (replyButton).isEnabled());
    screen.pressKey (returnKey);
    CHECK (screen.getShown() == juce::StringArray { "You: Which drum?" });
    screen.shared.run->waitUntilLooked();
    CHECK (screen.getSent ("friends", 1).size() == 1);
    CHECK (screen.numPlayed == 0);
    CHECK (screen.lost.isEmpty());

    // But one that they are through with isn't opened for that, whether they closed the form or the note.
    for (const auto isByButton : { false, true })
    {
        CAPTURE (isByButton);

        if (isByButton)
            screen.click (1);

        screen.press (replyButton);
        screen.type ("Never mind");
        isThere (false);
        REQUIRE (screen.band.isVisible());

        if (isByButton)
            screen.press ("Close the listener note");
        else
            screen.pressKey (escapeKey);

        CHECK_FALSE (screen.band.isVisible());
        CHECK (screen.lost.size() == (isByButton ? 2 : 1));
        CHECK (screen.lost[isByButton ? 1 : 0] == "Never mind");
        isThere (true);
        CHECK_FALSE (screen.band.isVisible());
        CHECK (screen.getOpen().isEmpty());
    }
}

TEST_CASE ("Where a note's link has ended, the button, the command and the open form say why there can't be a reply")
{
    ReplyScreen screen;
    screen.look();
    screen.click (1);
    screen.press (replyButton);
    screen.type ("Too late?");
    screen.shared.server.end ("friends");
    screen.lookAgain();
    const juce::String why = "The link has ended, so nobody would read a reply.";
    CHECK (screen.getOpen() == "Note 2"); // which stays, as what was said of the song
    CHECK_FALSE (screen.getButton (replyButton).isEnabled());
    CHECK (screen.getButton (replyButton).getTooltip() == why);
    CHECK_FALSE (screen.getFormButton ("Send").isEnabled());
    CHECK (screen.getFormButton ("Send").getTooltip() == why);
    CHECK_FALSE (screen.isEnabled ("project.replyToListenerNote"));
    CHECK (screen.registry.find ("project.replyToListenerNote")->currentName().contains (why.dropLastCharacters (1).substring (4)));
    screen.pressKey (returnKey);
    CHECK (screen.countSent() == 0);
    CHECK (screen.getField (wordsTitle).getText() == "Too late?");
}

TEST_CASE (
    "A note with something the user hasn't seen has a dot in the strip until they open it, also one that is done and has a new reply")
{
    ReplyScreen screen;
    screen.shared.change ("friends", 0, [] (SharingStandIn::Note& note) { note.isDone = true; });
    screen.look();
    const auto getNew = [&screen]
    {
        juce::StringArray marks;

        for (int mark = 0; mark < screen.lane.getNumMarks(); ++mark)
            if (screen.lane.isMarkNew (mark))
                marks.add (screen.lane.getMarkText (mark));

        return marks.joinIntoString (", ");
    };

    // What was there as Phazite first looked is new to it.
    CHECK (screen.getMarks().joinIntoString (", ") == "Note 1, Note 2, Bass?, Note 3");
    screen.run ("project.allListenerNotesDone");
    CHECK (screen.getMarks().isEmpty());

    // A reply to one that is done: it shows again, until it was read.
    screen.shared.addReply ("friends", 1, "bens", "Better now");
    screen.lookAgain();
    CHECK (screen.getMarks().joinIntoString (", ") == "Note 2");
    CHECK (getNew() == "Note 2");
    const auto withDot = screen.lane.createComponentSnapshot (screen.lane.getMarkArea (0));
    screen.click (0);
    CHECK (screen.getOpen() == "Note 2");
    CHECK (getNew().isEmpty());
    REQUIRE (screen.lane.getMarkArea (0).getWidth() > ListenerNoteTint::shortestBlock);
    CHECK (withDot.getWidth() == screen.lane.getMarkArea (0).getWidth() + (int) ListenerNoteTint::newDot + phazite::ui::Space::xs);
    CHECK (screen.getShown() == juce::StringArray { "Ben: Better now" });

    // What comes in while it is open has one again, until the user goes on: they may be away.
    screen.shared.addReply ("friends", 1, "bens-too", "Much");
    screen.lookAgain();
    CHECK (getNew() == "Note 2");
    CHECK (screen.getShown().size() == 2);
    screen.press ("Close the listener note");
    CHECK (screen.getMarks().isEmpty());

    // One not done yet stays without the dot; and where several share a mark, one new one gives it that.
    screen.shared.server.setNotes (
        "band", { { .id = "early", .at = 1.0, .bar = 1.0, .text = "Early" }, { .id = "later", .at = 1.5, .bar = 1.25, .text = "Later" } });
    screen.lookAgain();
    CHECK (getNew() == "Early, Later");
    screen.click (0);
    screen.press ("Close the listener note");
    CHECK (screen.getMarks().joinIntoString (", ") == "Early, Later");
    CHECK (getNew() == "Later");
    screen.playlist.zoomTo ({ phazite::test::at (0.0), phazite::test::at (256.0) });
    REQUIRE (screen.lane.getNumMarks() == 1);
    CHECK (screen.lane.isMarkNew (0));
    phazite::test::checkPaints (screen.lane, "the strip with something new");
    CHECK (phazite::test::drawsSomething (withDot));
}

TEST_CASE ("The form takes as many letters as the server does, in the words and in the name, however they come")
{
    ReplyScreen screen;
    screen.look();
    screen.click (1);
    screen.press (replyButton);
    auto& words = screen.getField (wordsTitle);
    words.insertTextAtCaret (juce::String::repeatedString ("a", phazite::SharingServer::maxNoteText - 1));
    screen.type ("bc");
    CHECK (words.getText().length() == phazite::SharingServer::maxNoteText);
    CHECK (words.getText().endsWith ("ab"));

    // What is selected makes room for what is typed over it; and a letter beyond the first 65,536 takes that of two.
    words.setHighlightedRegion ({ 0, 3 });
    words.insertTextAtCaret (juce::String::repeatedString (juce::String::charToString (0x1f941), 5));
    CHECK (words.getText().length() == phazite::SharingServer::maxNoteText - 3 + 1);

    // It takes that of two from then on too: one more has room.
    screen.type ("xy");
    CHECK (words.getText().length() == phazite::SharingServer::maxNoteText - 3 + 2);

    auto& name = screen.getField (nameTitle);
    name.grabKeyboardFocus();
    name.insertTextAtCaret ("Two\nlines " + juce::String::repeatedString ("n", 100));
    CHECK (name.getText().length() == phazite::SharingServer::maxNoteName);
    CHECK (name.getText().startsWith ("Two lines n"));
    screen.pressKey (returnKey);
    REQUIRE (dispatchMessagesUntil ([&screen] { return ! screen.getSent ("friends", 1).isEmpty(); }));
}

TEST_CASE ("Everything under the open note has its place at every width: whole, apart, named, and painted in both themes")
{
    const phazite::test::AppFontLook look; // whose letters' widths decide what fits
    ReplyScreen screen;
    const auto longName = juce::String::repeatedString ("Mia Middle ", 5).trim();
    const auto longText = juce::String::repeatedString ("The drums are a little too loud in the second verse. ", 6).trim();
    screen.addOwnReply ("friends", 1, "mine", longText);
    screen.shared.addReply ("friends", 1, "bens", "Yes");
    screen.shared.change ("friends", 1, [&] (SharingStandIn::Note& note) { note.replies.back().name = longName; });
    screen.look();
    screen.click (1);

    for (const auto isWriting : { false, true })
        for (const auto width : { 460, 520, 700, 1000, 1700 })
        {
            CAPTURE (isWriting);
            CAPTURE (width);
            screen.window.setSize (width, 700);

            if (isWriting && ! screen.isWriting())
            {
                screen.press (replyButton);
                screen.type ("A few words");
            }

            phazite::test::checkChildrenApart (screen.band);
            phazite::test::checkChildrenApart (screen.conversation);

            for (auto* part : screen.conversation.getChildren())
                if (part->isVisible())
                    phazite::test::checkChildrenApart (*part);

            // Every word of a reply shows; a name that is too long is cut short.
            for (auto* label : findAll<phazite::ui::WrappedLabel> (screen.conversation))
                if (label->isShowing())
                    CHECK (phazite::test::showsWhole (*label));

            if (isWriting)
                for (const auto* title : { wordsTitle, nameTitle })
                    CHECK (screen.getField (title).getWidth() >= 60);

            phazite::test::checkPaints (screen.band, "the open note with replies");
        }

    phazite::test::checkButtonIntents (screen.band, "the open note with replies and a form");
    CHECK (screen.window.paintEverything().isValid());
}

//==============================================================================
namespace
{
// The notices of a window whose project has the notes of SharedNotes.h.
struct NoticeScreen
{
    NoticeScreen()
    {
        told.onPicked = [this] (const ListenerNotes::Name& name)
        { picked.add (notes.find (name) != nullptr ? notes.find (name)->said.text : juce::String ("(gone)")); };
        told.isOpenInSight = [this] { return isInSight; };
        told.copyText = [this] (const juce::String& text) { copied.add (text); };
    }

    // Asks the server, as the user does; what is told of it, or nothing.
    juce::String look()
    {
        shared.run->look();
        return takeLast();
    }

    // The notice that shows, which it closes.
    juce::String takeLast (bool pressesItsButton = false)
    {
        dispatchPendingMessages();

        if (notices.getNumNotices() == 0)
            return {};

        REQUIRE (notices.getNumNotices() == 1);
        const auto said = notices.getTitle (0) + "\n" + notices.getText (0);
        isProblem = notices.isProblem (0);
        action = notices.getActionButton (0) != nullptr ? notices.getActionButton (0)->getButtonText() : juce::String();
        auto& button = pressesItsButton ? *notices.getActionButton (0) : notices.getCloseButton (0);
        Mouse mouse (button);
        mouse.click (button.getLocalBounds().getCentre());
        dispatchPendingMessages();
        REQUIRE (notices.getNumNotices() == 0);
        return said;
    }

    SharedNotes shared;
    ListenerNotes& notes = shared.start (false).notes;
    phazite::ui::Notices notices;
    phazite::test::TestWindow window { notices, 500, 600 };
    phazite::ui::ListenerNoteNotices told { notices, notes };
    juce::StringArray picked, copied;
    juce::String action;
    bool isInSight = false, isProblem = false;
};

// A line of a notice, or several, with the dot between where and who.
juce::String withDots (const juce::String& text)
{
    return text.replace ("*", juce::String::fromUTF8 ("\xc2\xb7"));
}
} // namespace

TEST_CASE ("What listeners write is told in one notice as it comes: how much, the first few in their words, and the way there")
{
    NoticeScreen screen;
    auto& shared = screen.shared;

    // The first look finds what was written while Phazite was closed: more than has room.
    CHECK (screen.look()
           == withDots ("4 new listener notes\nBar 1 * No name: Note 1\nBar 2 * No name: Note 2\nBar 2 * No name: Bass?\nand 1 more"));
    CHECK_FALSE (screen.isProblem);
    CHECK (screen.action == "Show");
    CHECK (screen.look().isEmpty()); // told once

    // A reply; a note that its writer changed, which is to be read again; both.
    shared.addReply ("friends", 1, "bens", "Same here");
    screen.shared.run->look();
    CHECK (screen.takeLast (true) == withDots ("New reply to a listener note\nBar 2 * Ben replied: Same here"));
    CHECK (screen.picked == juce::StringArray { "Note 2" });
    shared.change ("friends", 0,
                   [] (SharingStandIn::Note& note)
                   {
                       note.text = "Softer\n\nhere";
                       note.name = "Mia";
                   });
    CHECK (screen.look() == withDots ("New listener note\nBar 1 * Mia: Softer here"));
    shared.addReply ("friends", 0, "bens-too", "Yes");
    shared.addReply ("friends", 2, "bens-third", "No");
    screen.shared.run->look();
    CHECK (screen.takeLast (true) == withDots ("2 new replies to listener notes\nBar 1 * Ben replied: Yes\nBar 3 * Ben replied: No"));
    CHECK (screen.picked == juce::StringArray { "Note 2", "Softer\n\nhere" }); // the first of them
    shared.addReply ("friends", 2, "bens-fourth", juce::String::repeatedString ("Very long ", 20).trim());
    auto notes = shared.server.getNotes ("band");
    notes.push_back ({ .id = "another", .at = 20.0, .bar = 11.0, .text = "Nice", .name = "Ana", .stem = "Bass" });
    shared.server.setNotes ("band", notes);
    CHECK (screen.look()
           == withDots ("2 new listener notes and replies\nBar 3 * Ben replied: " + juce::String::repeatedString ("Very long ", 8).trim()
                        + juce::String::charToString (0x2026) + "\nBar 11 * Bass * Ana: Nice"));

    // What the user themselves writes and does isn't news, nor is what others take away.
    screen.shared.run->reply ("Nice", "Thanks");
    screen.shared.run->tick ("Bass?");
    screen.shared.run->waitUntilLooked();
    notes = shared.server.getNotes ("friends");
    notes.erase (notes.begin());
    shared.server.setNotes ("friends", notes);
    CHECK (screen.look().isEmpty());

    // In the note that is open in sight it shows already; but not where the playlist can't be seen, nor for another note.
    screen.notes.choose (screen.shared.run->getName ("Note 2"));
    screen.isInSight = true;
    shared.addReply ("friends", 0, "seen", "Seen");
    CHECK (screen.look().isEmpty());
    screen.isInSight = false;
    shared.addReply ("friends", 0, "not-seen", "Not seen");
    CHECK (screen.look() == withDots ("New reply to a listener note\nBar 2 * Ben replied: Not seen"));
    screen.isInSight = true;
    shared.addReply ("friends", 0, "seen-too", "Seen");
    shared.addReply ("band", 0, "elsewhere", "Elsewhere");
    CHECK (screen.look() == withDots ("New reply to a listener note\nBar 2 * Ben replied: Elsewhere"));
}

TEST_CASE ("A reply that nobody will read is told of: why, with the way to it, or its words, to copy, where its note has gone")
{
    NoticeScreen screen;
    screen.look();

    // The link has no room for more.
    screen.shared.server.refusals.push_back ({ .method = "PUT", .pathEnd = "", .status = 409, .error = "too_many" });
    screen.shared.run->reply ("Note 2", "Which drum?");
    screen.shared.run->waitUntilLooked();
    CHECK (screen.takeLast (true) == "Couldn't send your reply\nThere's no room for more replies on this link.");
    CHECK (screen.isProblem);
    CHECK (screen.action == "Show");
    CHECK (screen.picked == juce::StringArray { "Note 2" });

    // The note was deleted meanwhile.
    auto notes = screen.shared.server.getNotes ("band");
    notes.clear();
    screen.shared.server.setNotes ("band", notes);
    screen.shared.run->reply ("Bass?", "Louder?\nOr softer?");
    screen.shared.run->waitUntilLooked();
    CHECK (screen.takeLast (true) == "The note you were replying to is gone\nYou wrote: Louder? Or softer?");
    CHECK (screen.isProblem);
    CHECK (screen.action == "Copy Reply");
    CHECK (screen.copied == juce::StringArray { "Louder?\nOr softer?" });

    // And one that wasn't sent, of which the open note tells.
    screen.told.tellLost ("Half a thought");
    CHECK (screen.takeLast() == "The note you were replying to is gone\nYou wrote: Half a thought");
    CHECK (screen.copied.size() == 1);
    CHECK (screen.picked.size() == 1);
}
