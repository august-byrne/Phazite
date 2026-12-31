// SPDX-License-Identifier: AGPL-3.0-or-later
// The listener note that is open, as its band has it under its heading and scrolls it (ListenerNotesLane.h): its words, to
// select and to copy; under them the replies to it, each with who wrote it and when, and a menu of what to do with it; and,
// while the user writes one, the form for it, after the last or in the place of the one of theirs that it changes: Return
// sends it, Escape closes it. What was written there and not sent stays while Phazite runs, as the user goes on to another note
// and comes back, and where they closed the form.
#pragma once

#include "services/ListenerNotes.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace phazite::ui
{
class ListenerNotesLane;

class ListenerConversation : public juce::Component
{
public:
    explicit ListenerConversation (ListenerNotesLane&);
    ~ListenerConversation() override;

    // After the note that is open, or what there is of it, changed: whether it is another one than before. And whether there
    // is one to show: also one that has just gone, while the user writes under it, until they are through with that, as what
    // they type would go to the song.
    bool update();
    bool hasNote() const noexcept { return shown != ListenerNotes::Name(); }
    bool hasNoteGone() const noexcept { return hasGone; }
    bool hasReplies() const noexcept { return ! rows.empty(); }

    // Whether the form is open; and whether something is in it.
    bool isWriting() const noexcept;
    bool isWritingIn (const juce::Component&) const;

    // Lays it out at a width, as tall as it is then; and what of it to see, once the user has done something in it, where there
    // is room for so much: the form, or of a taller one what they are at; and once that has closed the reply it changed, or
    // the end.
    void layOut (int width);
    juce::Rectangle<int> getPartInUse (int height) const;

    // Opens the form with the keyboard in it, for a new reply or for other words in one of the user's, by its ID: with what was
    // written there before. And closes it: whether it was open.
    void write (const juce::String& reply = {});
    bool closeForm();

    // Told as the user opens or closes the form, or writes in it, for which it is to be in sight; and whether it wants another
    // height since.
    std::function<void (bool isOtherHeight)> onEdited;

    // The user's name as it was under their last reply, which the next begins with; and told where they send one with another.
    void setWriter (const juce::String& name) { writer = name; }
    std::function<void (const juce::String& name)> onWriterChanged;

    // Told of what was written under a note and not sent, once that has gone; but not where the user deletes that themselves,
    // or the reply that it changes, by its ID.
    std::function<void (const juce::String& text)> onDraftLost;
    void forget (const ListenerNotes::Name&, const juce::String& reply = {});

    // What to do with a reply, by its ID: its button's menu, and that of a right click on it (tests run its items).
    juce::PopupMenu getMenuFor (const juce::String& reply);
    std::function<void (const juce::String&)> copyText; // onto the clipboard, unless replaced (tests)

private:
    class Field;
    class Form;
    class Row;

    // What the user has written and not sent, under any note: a new reply, or other words for one of theirs.
    struct Draft
    {
        ListenerNotes::Name note {};
        juce::String reply {}; // the one it changes, by its ID, or none
        juce::String text {}, name {};
        bool isOpen = false; // it is in the form while its note shows: one of each note at most
    };

    ListenerNotesLane& lane;
    ListenerNotes::Name shown {};
    bool hasGone = false;
    juce::String writer;
    std::vector<Draft> drafts;
    std::unique_ptr<juce::TextEditor> textBox; // made as the first note opens: most playlists never show one
    std::vector<std::unique_ptr<Row>> rows;    // the replies, in their order
    std::unique_ptr<Form> form;                // made as the user writes the first
    juce::String lastChanged;                  // the reply that it was open for last, by its ID, or none

    const ListenerNotes::Note* getNote() const noexcept; // the one that is open, or nullptr
    Draft* findDraft();                                  // the one in the form, as that says it now, or nullptr
    void makeTextBox();
    void makeForm();
    void show (const ListenerNotes::Note&, bool isOther);
    void showForm();
    juce::String whyNotSend() const; // to the note that shows: or nothing where a reply to it can be sent
    void formChanged();
    void send();
    void close (Draft&); // which stays where it says anything that isn't there
    static bool saysAnything (const Draft&);
    void offerLost();
    void edited (bool isOtherHeight = true);
    void letKeysGo(); // from the form, which goes, to the song

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ListenerConversation)
};
} // namespace phazite::ui
