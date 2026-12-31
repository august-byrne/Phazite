// SPDX-License-Identifier: AGPL-3.0-or-later
// A playlist on a song in 4/4, as the app shows it, with the notes of SharedNotes.h: "Note 1", "Note 2" and "Note 3" in bars
// 1, 2 and 3, and "Bass?" halfway through bar 2. For the tests of the strip and the open note (ListenerNotesLaneTests.cpp) and
// of the replies written there (ListenerConversationTests.cpp).
#pragma once

#include "SharedNotes.h"
#include "TestClips.h"
#include "TestEngine.h"
#include "UiTestHelpers.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Playhead.h"
#include "player/transport/internal/Playback.h"
#include "ui/input/KeyDispatcher.h"
#include "ui/playlist/ListenerConversation.h"
#include "ui/playlist/ListenerNotesLane.h"
#include "ui/playlist/Playlist.h"

#include <functional>
#include <utility>

namespace phazite::test
{
struct NotesScreen
{
    explicit NotesScreen (int width = 1000, int height = 600)
        : window (playlist, width, height)
    {
        insertMidiClip (*song, ensureTracks (*song, 2)[0], { at (0.0), at (256.0) }, nullptr);
        song->getHistory().clear();
        ui::addTimelineCommands (registry, [this] { return &playlist; });
        playlist.setListenerNotes (&notes);
        playlist.addCommands (registry);
        lane.askToDelete = [this] (const ListenerNote& note, std::function<void (bool)> answer)
        {
            askedToDelete.add (note.text);
            answerToDelete = std::move (answer);
        };
        lane.askToDeleteReply = [this] (std::function<void (bool)> answer)
        {
            askedToDelete.add ("a reply");
            answerToDelete = std::move (answer);
        };
        window.addKeyListener (&keys);
        setSong (context, song.get());
        dispatchPendingMessages();
    }

    ~NotesScreen()
    {
        window.removeKeyListener (&keys);

        if (isSongPlaying (*song))
            playOrStop (*song);

        setSong (context, nullptr);
    }

    template <typename Type>
    Type& find()
    {
        auto* found = findAll<Type> (playlist).getFirst();
        REQUIRE (found != nullptr);
        return *found;
    }

    // The notes' first look, as Phazite comes to the front, and so many beats show.
    void look (double beatsInView = 16.0)
    {
        startToLook();
        shared.run->waitUntilLooked();
        playlist.zoomTo ({ at (0.0), at (beatsInView) });
        dispatchPendingMessages();
    }

    void startToLook()
    {
        notes.setLooksByItself (true);
        notes.setInFront (true);
        REQUIRE (notes.isLooking());
    }

    // Another look, for what the server says now.
    void lookAgain()
    {
        shared.run->look();
        dispatchPendingMessages();
    }

    // The marks' words, those of one after another.
    juce::StringArray getMarks() const
    {
        juce::StringArray marks;

        for (int mark = 0; mark < lane.getNumMarks(); ++mark)
            marks.add (lane.getMarkText (mark));

        return marks;
    }

    void click (int mark, juce::ModifierKeys modifiers = {})
    {
        Mouse mouse (lane);
        mouse.click (lane.getMarkArea (mark).getCentre(), modifiers);
        dispatchPendingMessages();
    }

    void run (const juce::String& command)
    {
        CAPTURE (command);
        REQUIRE (commands.invoke (command));
        dispatchPendingMessages();
    }

    bool isEnabled (const juce::String& command) const
    {
        const auto* found = registry.find (command);
        REQUIRE (found != nullptr);
        return found->isEnabled == nullptr || found->isEnabled();
    }

    // What the open note says, or nothing.
    juce::String getOpen() const { return lane.getChosen() != nullptr ? lane.getChosen()->text : juce::String(); }
    double getPlayhead() const { return playlist.getPlayheadBeat().inBeats(); }

    juce::Component& getInBand (const juce::String& title)
    {
        CAPTURE (title);
        auto* found = findComponentWithTitle (band, title);
        REQUIRE (found != nullptr);
        return *found;
    }

    juce::Button& getButton (const juce::String& title) { return dynamic_cast<juce::Button&> (getInBand (title)); }

    void press (const juce::String& button)
    {
        auto& found = getButton (button);
        Mouse mouse (found);
        mouse.click (found.getLocalBounds().getCentre());
        dispatchPendingMessages();
    }

    SharedNotes shared;
    ListenerNotes& notes = shared.start (false).notes;
    Song::Ptr song = createSong(); // 120 BPM, 4/4
    ProjectContext context { getEngineContext() };
    CommandRegistry registry;
    ui::CommandBridge commands { registry };
    ui::KeyDispatcher keys { commands, ui::getUsLayout() };
    ui::Playlist playlist { commands, context };
    TestWindow window;
    ui::ListenerNotesLane& lane = find<ui::ListenerNotesLane>();
    ui::ListenerNotesHeader& header = find<ui::ListenerNotesHeader>();
    ui::ListenerNoteBand& band = find<ui::ListenerNoteBand>();
    juce::StringArray askedToDelete;
    std::function<void (bool)> answerToDelete;
};
} // namespace phazite::test
