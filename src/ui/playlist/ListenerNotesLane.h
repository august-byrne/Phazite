// SPDX-License-Identifier: AGPL-3.0-or-later
// What listeners wrote about the song on its share links (services/ListenerNotes.h; docs/design/sharing.md), in the playlist.
// Under the time bar, a strip while there are notes that aren't dealt with, or that are but have a new reply, each a mark at
// the bar it is about with its first words, and with a dot while there is something in it that the user hasn't seen; where they
// are too near one another for a mark each, they share one, with their number. A click on a mark goes there and opens its note
// in the band under the strip, which has all of it, with who wrote it and when, the replies to it and a form for one of the
// user's (ListenerConversation.h), Done, the note before and the next, the version of the song that its writer heard, to open
// in the song's place, and Delete...; another click on the mark goes on to its next note, and after its last closes the band,
// or back to a note that has the mark to itself, where the playhead has gone from it. The strip's header, over the track
// headers, has how many aren't dealt with and a menu for all of them.
#pragma once

#include "ListenerConversation.h"
#include "services/ListenerNotes.h"
#include "ui/components/StepButton.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/Icons.h"
#include "ui/theme/KeptText.h"
#include "ui/timeline/TimelineEditor.h"

#include <juce_events/juce_events.h>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace phazite
{
class CommandRegistry;
}

namespace phazite::ui
{
class ListenerNotesLane : public juce::Component,
                          public juce::SettableTooltipClient,
                          private juce::ChangeListener
{
public:
    static constexpr int preferredHeight = ListenerNoteTint::laneHeight;

    // In an editor, whose project's song the notes are about.
    explicit ListenerNotesLane (TimelineEditor&);
    ~ListenerNotesLane() override;

    // The notes, which outlive this: without them, where Phazite has no sharing server, there is nothing here, and no command
    // of theirs. And whether the strip shows those that aren't dealt with; one that is chosen shows, whatever this says.
    void setNotes (ListenerNotes*);
    const ListenerNotes* getNotes() const noexcept { return notes; }
    void setShowsNotes (bool);
    bool showsNotes() const noexcept { return isShowing; }

    // Called when any of this may have changed: whether the strip has marks, for which it shows; the note chosen, which the
    // band shows; and how many aren't dealt with.
    std::function<void()> onChange;
    bool hasMarks() const noexcept { return ! marks.empty(); }
    const ListenerNote* getChosen() const;
    int getNumOpen() const;

    // The editor calls these: as another project opens or the bars are others, as the view scrolls or zooms, and as another
    // project opens or its versions, or the one that is open, are others.
    void barsChanged();
    void viewChanged();
    void versionsChanged();

    // Chooses a note and moves the playhead to it, but not while a take is being recorded, which that would end; and to the
    // next that isn't dealt with, or the one before, from the playhead's place, round from the song's other end. And lets go
    // of the one that is chosen.
    void goTo (const ListenerNotes::Name&);
    void goToNext (bool forward);
    bool canGoToNext (bool forward) const;
    void close();

    // Ticks the chosen one off as dealt with, or takes the tick away; and deletes it, once the user said yes (askToDelete),
    // and tells of it, or of a reply by its ID (deleteReply()), so that what they were writing there goes too.
    void toggleDone();
    void deleteChosen();
    std::function<void (const ListenerNotes::Name&, const juce::String& reply)> onDeleted;

    // Asks for the form for a reply to the chosen one: told as the command runs; and why there can't be one, or nothing where
    // it can. Sends what was written in that, a new reply or other words for one, by its ID (ListenerNotes::reply()); and
    // deletes a reply, whoever wrote it, once the user said yes (askToDeleteReply).
    std::function<void()> onReply;
    juce::String whyNotReply() const;
    void reply (const ListenerNotes::Name&, const juce::String& text, const juce::String& by, const juce::String& change);
    void deleteReply (const ListenerNotes::Name&, const ListenerReply&);

    // Opens a note where the song is, without going to its bar.
    void choose (const ListenerNotes::Name&);

    // Told the track of the stem that a note is about as the note is gone to, the playhead at its bar and the track selected,
    // also where it was selected already: what shows that track shows it there.
    std::function<void (TrackID)> onStemTrackPicked;

    // Gives the song the keyboard, from something of a note's that goes, so that Space plays and typing is its shortcuts again.
    void takeKeys();

    // Opens the version of the song that the chosen one's writer heard (services/SharedVersions.h) in the song's place, and
    // goes to the note's bar there; or, while that one is open, the song as it is now again (model/versions/VersionsModel.h).
    // Whether it is open; and why it can't be opened, or left, or nothing where it can. And told where it was asked for, and
    // read, and couldn't be opened after all: why (not where the user cancelled it).
    void toggleHeardVersion();
    bool isHeardVersionOpen() const;
    juce::String whyNotToggleHeardVersion() const;
    std::function<void (const juce::String& why)> onHeardVersionNotOpened;

    // Looks for new ones, as the user asked; and told once it has: why it couldn't, or nothing, and how much of listeners' came
    // meanwhile, notes and replies. Not where another project has opened meanwhile.
    void look();
    std::function<void (const juce::String& problem, int numNew)> onLooked;

    // Asks whether to delete a note, with the replies to it, or a reply, and calls back with the answer: an alert window, unless
    // replaced (tests).
    std::function<void (const ListenerNote&, std::function<void (bool deletes)>)> askToDelete;
    std::function<void (std::function<void (bool deletes)>)> askToDeleteReply;

    // The notes' commands: the way to the next and the one before, Done, a reply, the version its writer heard, Delete..., all
    // of them done, and a look for new ones.
    void addCommands (CommandRegistry&);

    // The menu a right-click at a place shows: of a mark with one note, which it chooses, what to do with it; of one with
    // several, those, to go to; and everywhere the header's. Shown at once by clicks; tests run its items.
    juce::PopupMenu getMenuAt (juce::Point<int>);
    void addMenuForAll (juce::PopupMenu&) const;

    // Escape while the mouse is down on a mark (TimelineEditor::keyPressed()): the click comes to nothing. Whether there was one.
    bool cancelPress();

    // Its marks, from the song's start: where each is, what it says, whether it has the dot, and the notes in it (for tests).
    int getNumMarks() const noexcept { return (int) marks.size(); }
    juce::Rectangle<int> getMarkArea (int index) const;
    juce::String getMarkText (int index) const;
    bool isMarkNew (int index) const { return marks.at ((size_t) index).isNew; }
    std::vector<ListenerNotes::Name> getMarkNotes (int index) const;

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    // A note as the strip shows it, read as the notes or the bars change, and its words laid out once.
    struct Shown
    {
        ListenerNotes::Name name;
        BeatPosition beat;
        KeptText words;
        bool isDone = false, isNew = false, isChosen = false;
    };

    // Those from one of shown on that are too near one another for a mark each, or one alone.
    struct Mark
    {
        size_t first = 0, count = 1;
        size_t spoken = 0; // the one whose words it says: the chosen one, or its first
        KeptText number;   // how many, where there are several
        int width = 0;     // in pixels, from where the first is
        bool hasWords = false, isDone = false, isNew = false, isChosen = false;
    };

    TimelineEditor& editor;
    ProjectContext& context;
    ListenerNotes* notes = nullptr;
    bool isShowing = true;
    std::vector<Shown> shown;
    std::vector<Mark> marks;                  // of those, for the zoom they were laid out for
    double laidOutFor = 0.0;                  // in pixels a beat
    std::optional<size_t> hovered;            // the mark under the pointer
    std::vector<ListenerNotes::Name> pressed; // the notes of the mark the mouse went down on, which may move on under it

    // A look the user asked for, while it is under way: in which project, and how much had come before it.
    struct Asked
    {
        int project = 0, numNews = 0;
    };

    std::optional<Asked> asked;

    // A version that the user asked to open for a note, in which project, until it is there: which may take a wait for the
    // plug-ins' settings, and then reading it. Let go of where either ends otherwise, so that the version, opened later, doesn't
    // go to the note.
    struct Opening
    {
        int project = 0;
        ListenerNotes::Name note {};
        juce::String version {};
        bool isBeingRead = false;
    };

    std::optional<Opening> opening;
    juce::String getHeardVersion() const; // by its ID, or nothing where it isn't known
    juce::String describeToggle() const;  // the command's name now
    void goToHeard (const ListenerNotes::Name&);
    void selectTrackOf (const ListenerNotes::Note&);

    void changeListenerCallback (juce::ChangeBroadcaster*) override; // the notes
    void read();                                                     // the notes and where they are, and lays the marks out
    void layOut();
    void change(); // reads, and tells: at once after a change of its own, before the notes tell of it
    void setHovered (std::optional<size_t>);
    std::optional<size_t> findMark (juce::Point<int>) const;
    void click (const std::vector<ListenerNotes::Name>&); // on the mark that has them
    BeatPosition getBeat (const ListenerNote&) const;
    bool isPlayheadAt (const ListenerNote&) const;
    const ListenerNotes::Note* findNext (bool forward) const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ListenerNotesLane)
};

//==============================================================================
// Left of the strip, over the track headers: its name, how many notes aren't dealt with, and the menu for all of them.
class ListenerNotesHeader : public juce::Component
{
public:
    ListenerNotesHeader (ListenerNotesLane&, CommandBridge&);

    void update(); // after the notes changed

    void paint (juce::Graphics&) override;
    void resized() override;

    juce::PopupMenu getMoreMenu(); // what its button shows (tests run its items)

private:
    ListenerNotesLane& lane;
    juce::Label nameLabel, numberLabel;
    // not user text: a symbol, the mark of a button that opens a menu (its title names it)
    juce::TextButton moreButton { "..." };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ListenerNotesHeader)
};

//==============================================================================
// The chosen note, whole, across the playlist under the strip: Done and the way to the notes beside it over the track headers,
// then who wrote it, about what bar, mix and when, Reply, and under that its words with the replies and the form for one, to
// scroll through where they are many.
class ListenerNoteBand : public juce::Component,
                         private juce::FocusChangeListener
{
public:
    static constexpr int preferredHeight = ListenerNoteTint::bandHeight; // at least

    ListenerNoteBand (ListenerNotesLane&, CommandBridge&);
    ~ListenerNoteBand() override;

    void update();                                                   // after the chosen note, or what it says, changed
    bool hasNote() const noexcept { return conversation.hasNote(); } // whether it has something to show
    void updateVersion();        // after anything that opening the version its writer heard depends on did
    void setHeaderWidth (int);   // of the track headers under it
    void refreshShortcutTexts(); // its buttons' tooltips, after the shortcuts changed

    // How tall it is to be, so wide, for all that is in it, as far as it goes: as that was when the note was opened, or when the
    // user did something in it last, so that nothing moves under their hands as a reply comes in. Told as they did.
    int getHeightFor (int width);
    std::function<void()> onHeightChange;

    ListenerConversation& getConversation() noexcept { return conversation; }

    bool keyPressed (const juce::KeyPress&) override; // Escape closes the form that is open in it, and then the note
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    ListenerNotesLane& lane;
    CommandBridge& commands;
    int headerWidth = 0;
    juce::ToggleButton doneButton;
    StepButton previousButton, nextButton;
    juce::TextButton versionButton, replyButton, deleteButton; // Open Version, or Back to Now while that is open
    IconButton closeButton;
    KeptText heading;
    juce::Rectangle<int> headingArea;
    ListenerConversation conversation;
    juce::Viewport scroll;         // of that
    std::optional<int> bestHeight; // for a width, as it was measured last
    int measuredWidth = 0;
    juce::Component::SafePointer<juce::Component> lastFocused; // what had the keyboard last, in the band or elsewhere

    int getConversationWidth (int bandWidth) const;
    void layOutConversation (int bandWidth, juce::Rectangle<int> place); // of what scrolls it
    void bringIntoView (juce::Rectangle<int> partOfConversation);
    void showPartInUse();
    void globalFocusChanged (juce::Component*) override; // what the Tab key goes to scrolls into view
    void close();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ListenerNoteBand)
};
} // namespace phazite::ui
