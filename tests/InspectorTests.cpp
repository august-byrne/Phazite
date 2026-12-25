// SPDX-License-Identifier: AGPL-3.0-or-later
// The inspector (src/ui/mixer/Inspector.h; roadmap step 2.5), driven as the user would: the properties of what is
// selected (a track, clips, notes, automation points, a section), and the song's with nothing selected; changed from its
// rows, each one undo step, several items at once.
#include "AppScreen.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestSong.h"
#include "TestTracks.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "devices/dynamics/Compressor.h"
#include "model/arrangement/AudioClipModel.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/SongSelection.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Selection.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/AutomationModel.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/WholeState.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Freeze.h"
#include "model/mixer/internal/Mixer.h"
#include "model/notes/NotesModel.h"
#include "model/notes/internal/Notes.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/TempoModel.h"
#include "model/transport/TransportModel.h"
#include "player/transport/RecordingModel.h"
#include "ui/components/Controls.h"
#include "ui/components/FrozenButton.h"
#include "ui/components/PowerSwitch.h"
#include "ui/components/TrackSwitch.h"
#include "ui/components/ViewTitle.h"
#include "ui/components/WheelBurst.h"
#include "ui/input/CommandBridge.h"
#include "ui/mixer/ChannelStrip.h"
#include "ui/mixer/DeviceSlots.h"
#include "ui/mixer/Inspector.h"
#include "ui/mixer/MixerView.h"
#include "ui/mixer/RoutingMenus.h"
#include "ui/mixer/StripParts.h"
#include "ui/mixer/StripRows.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/TrackHue.h"
#include "ui/timeline/SongPlaceText.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace
{
using phazite::BeatPosition;
using phazite::TrackID;

// An open project with two tracks, and the inspector in a window.
struct Screen
{
    Screen()
    {
        phazite::ensureTracks (*song, 2);
        setSong (context, song.get());
        song->getHistory().clear();
        phazite::test::dispatchPendingMessages();
    }

    ~Screen() { setSong (context, nullptr); }

    TrackID track (int index) const { return phazite::getTrackIDs (*song)[(size_t) index]; }

    // A label's, a button's or the title's text anywhere in the inspector.
    bool shows (const juce::String& text)
    {
        const auto labels = phazite::test::findAll<juce::Label> (inspector);
        const auto buttons = phazite::test::findAll<juce::TextButton> (inspector);
        const auto titles = phazite::test::findAll<phazite::ui::ViewTitle> (inspector);
        return std::any_of (labels.begin(), labels.end(), [&text] (juce::Label* label) { return label->getText() == text; })
               || std::any_of (buttons.begin(), buttons.end(),
                               [&text] (juce::TextButton* button) { return button->getButtonText() == text; })
               || std::any_of (titles.begin(), titles.end(), [&text] (phazite::ui::ViewTitle* title) { return title->getName() == text; });
    }

    phazite::Song::Ptr song = phazite::createSong(); // 120 BPM, 4/4
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::Inspector inspector { commands, context };
    phazite::test::TestWindow window { inspector, 300, 900 };
};

// Every component in a view, each held so as to tell whether it is still there.
std::vector<juce::Component::SafePointer<juce::Component>> holdEverything (juce::Component& view)
{
    std::vector<juce::Component::SafePointer<juce::Component>> held;

    for (auto* each : phazite::test::findAll<juce::Component> (view))
        held.emplace_back (each);

    return held;
}

// How many components in a view weren't there when they were held: made since (one made where another went counts too).
int countMade (const std::vector<juce::Component::SafePointer<juce::Component>>& held, juce::Component& view)
{
    auto made = 0;

    for (auto* each : phazite::test::findAll<juce::Component> (view))
        if (std::none_of (held.begin(), held.end(), [each] (const auto& one) { return one.getComponent() == each; }))
            ++made;

    return made;
}
} // namespace

TEST_CASE ("With nothing selected the inspector shows the song; a selected track shows its properties, which change it")
{
    Screen screen;
    auto& selection = screen.context.getSongSelection();
    selection.clear();
    phazite::test::dispatchPendingMessages();
    CHECK (screen.inspector.getShown() == juce::String ("Song"));
    CHECK (screen.shows ("120 BPM"));
    CHECK (screen.shows ("4/4"));
    CHECK (screen.shows ("C major")); // the key the chord lane's chords are in

    // While the tempo changes along the song, how far it goes.
    phazite::addTempoChange (screen.context, phazite::BeatPosition::fromBeats (16.0), 90.0);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.shows ("90 to 120 BPM"));
    phazite::removeTempoChanges (screen.context);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.shows ("120 BPM"));

    // And while its time signature changes, each it has, once.
    phazite::addTimeSignatureChange (screen.context, phazite::BeatPosition::fromBeats (16.0), { 3, 4 });
    phazite::addTimeSignatureChange (screen.context, phazite::BeatPosition::fromBeats (22.0), { 4, 4 });
    phazite::test::dispatchPendingMessages();
    CHECK (screen.shows ("4/4 and 3/4"));
    phazite::addTimeSignatureChange (screen.context, phazite::BeatPosition::fromBeats (30.0), { 7, 8 });
    phazite::test::dispatchPendingMessages();
    CHECK (screen.shows ("4/4, 3/4 and 7/8"));

    selection.selectOnly (screen.track (1));
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.inspector.getShown() == juce::String ("Track"));
    CHECK (screen.shows ("Track"));
    CHECK (screen.shows ("Master"));                                                       // where its sound goes
    CHECK (phazite::test::findComponentWithTitle (screen.inspector, "Volume") != nullptr); // its fader
    CHECK (phazite::test::findComponentWithTitle (screen.inspector, "Automation mode") != nullptr);
    phazite::test::checkChildrenApart (screen.inspector);

    // Typing a name and Enter renames it, as one undo step.
    auto editors = phazite::test::findAll<juce::TextEditor> (screen.inspector);
    REQUIRE (editors.size() == 1);
    editors.getFirst()->setText ("Bass", juce::dontSendNotification);
    REQUIRE (editors.getFirst()->onReturnKey != nullptr);
    editors.getFirst()->onReturnKey();
    CHECK (phazite::getTrackRow (screen.context, screen.track (1))->name == juce::String ("Bass"));
    CHECK (phazite::describeUndo (screen.song.get()).isNotEmpty());

    // The volume fader is the track's.
    auto* volume = dynamic_cast<juce::Slider*> (phazite::test::findComponentWithTitle (screen.inspector, "Volume"));
    REQUIRE (volume != nullptr);
    volume->setValue (0.2, juce::sendNotificationSync);
    CHECK (phazite::getVolume (screen.context, screen.track (1)).getValue() == doctest::Approx (0.2f).epsilon (0.01));
}

TEST_CASE ("The inspector shows a selected track's colour as its mark beside the title, as a track's header has it")
{
    phazite::ui::LookAndFeel lookAndFeel;
    Screen screen;
    screen.window.setLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [&screen] { screen.window.setLookAndFeel (nullptr); } };
    phazite::setTrackColours (screen.context, { screen.track (0) }, phazite::TrackColourKey::vermilion);
    screen.context.getSongSelection().selectOnly (screen.track (0));
    phazite::test::dispatchPendingMessages();

    for (const auto theme : { phazite::ui::ThemeName::dark, phazite::ui::ThemeName::porcelainLight, phazite::ui::ThemeName::slateDark })
    {
        CAPTURE (static_cast<int> (theme));
        lookAndFeel.setTheme (theme);
        screen.window.sendLookAndFeelChange();
        const auto image = screen.inspector.createComponentSnapshot (screen.inspector.getLocalBounds(), true, 1.0f);
        const auto middle = phazite::ui::SideBar::titleHeight / 2;
        const auto markX = phazite::ui::SideBar::titleInset + phazite::ui::TrackStrip::width / 2; // over the rows' names
        CHECK (image.getPixelAt (markX, middle) == phazite::ui::getTrackHue (phazite::TrackColourKey::vermilion, theme));
        CHECK (image.getPixelAt (markX, 1) == lookAndFeel.getPalette().surface);  // inset from the title row's top
        CHECK (image.getPixelAt (1, middle) == lookAndFeel.getPalette().surface); // not at the panel's very edge
    }

    // It is a button: a click offers other colours, as a click on a header's mark in the playlist does. A clip's colour is its
    // track's, so its mark is only drawn.
    const auto mark = [&screen] { return phazite::test::findComponentWithTitle (screen.inspector, "Color"); };
    REQUIRE (mark() != nullptr);
    CHECK (mark()->isVisible());
    phazite::test::Mouse mouse (*mark());
    mouse.click ({ phazite::ui::SideBar::titleInset + 1, mark()->getHeight() / 2 });
    CHECK (phazite::test::isMenuShown());
    juce::PopupMenu::dismissAllActiveMenus();
    phazite::test::dispatchPendingMessages();
    screen.context.getSongSelection().selectOnly (phazite::addMidiClipAt (screen.context, screen.track (0), BeatPosition()));
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.inspector.getShown() == juce::String ("Clip"));
    REQUIRE (mark() != nullptr);
    CHECK_FALSE (mark()->isVisible());
}

TEST_CASE ("The inspector says which track a track plays into, and what plays into the one selected")
{
    Screen screen;
    phazite::setTrackName (*screen.song, screen.track (0), "Fed");
    phazite::setTrackName (*screen.song, screen.track (1), "Lead");
    phazite::setOutput (screen.context, screen.track (1), screen.track (0));
    auto& selection = screen.context.getSongSelection();

    selection.selectOnly (screen.track (1));
    phazite::test::dispatchPendingMessages();
    CHECK (screen.shows ("Fed")); // where its sound goes

    selection.selectOnly (screen.track (0));
    phazite::test::dispatchPendingMessages();
    CHECK (screen.shows ("From 1 track")); // what comes in, in its strip's words
    auto* input = phazite::test::findAll<phazite::ui::strip::InputButton> (screen.inspector).getFirst();
    REQUIRE (input != nullptr);
    CHECK (input->getTooltip().contains ("Lead"));
    CHECK (screen.shows ("Master"));
}

TEST_CASE ("A selected clip shows its place, length and whether it plays; a section shows its own properties")
{
    Screen screen;

    // A bar-long MIDI clip at the second bar (beat 4 in 4/4), selected as it is made.
    const auto clip = phazite::addMidiClipAt (screen.context, screen.track (0), BeatPosition::fromBeats (4.0));
    REQUIRE (clip.isValid());
    screen.context.getSongSelection().selectOnly (clip);
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.inspector.getShown() == juce::String ("Clip"));
    CHECK (screen.shows ("2.1.1")); // as the transport bar and the rulers count
    CHECK (screen.shows ("1 bar"));
    CHECK (screen.shows ("MIDI clip on Track 1"));                                                     // what it is, and where
    CHECK_FALSE (phazite::test::findComponentWithTitle (screen.inspector, "Fade shape")->isVisible()); // MIDI clips don't fade

    // Its key in the title, lit as it plays: a click mutes it through Mute, one undo step, and the key goes out; Undo plays it
    // again.
    phazite::addSelectionCommands (screen.registry, getSelection (screen.context), getRangeSelection (screen.context), &screen.context);
    auto* plays = dynamic_cast<juce::Button*> (phazite::test::findComponentWithTitle (screen.inspector, "Plays"));
    REQUIRE (plays != nullptr);
    CHECK (plays->findParentComponentOfClass<phazite::ui::ViewTitle>() != nullptr);
    CHECK (plays->getToggleState());
    {
        phazite::test::UndoCheck undo (*screen.song);
        undo.check ("Mute the clip in the inspector",
                    [&]
                    {
                        phazite::test::Mouse mouse (*plays);
                        mouse.click (plays->getLocalBounds().getCentre());
                    });
        CHECK (undo.getNumSteps() == 1);
    }
    CHECK (phazite::getClip (screen.context, clip)->muted);
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (plays->getToggleState());
    phazite::test::checkChildrenApart (screen.inspector);

    // Its name: none of its own, so the field is empty over its track's; one typed is its own, which the playlist shows over
    // it, as one undo step (2026-11-07).
    auto* name = dynamic_cast<juce::TextEditor*> (phazite::test::findComponentWithTitle (screen.inspector, "Name"));
    REQUIRE (name != nullptr);
    CHECK (name->getText().isEmpty());
    CHECK (name->getTextToShowWhenEmpty() == phazite::getTrackRow (screen.context, screen.track (0))->name + " (the track's)");
    name->setText ("Intro keys", juce::dontSendNotification);
    REQUIRE (name->onReturnKey != nullptr);
    name->onReturnKey();
    CHECK (phazite::getClip (screen.context, clip)->name == juce::String ("Intro keys"));
    CHECK_FALSE (phazite::getClip (screen.context, clip)->namedAfterTrack);
    CHECK (phazite::describeUndo (screen.song.get()) == juce::String ("Undo Rename Clip"));

    // Leaving the field as it shows changes nothing.
    phazite::test::dispatchPendingMessages();
    name->grabKeyboardFocus();
    REQUIRE (name->hasKeyboardFocus (false));
    juce::Component::unfocusAllComponents();
    CHECK (phazite::getClip (screen.context, clip)->name == juce::String ("Intro keys"));
    CHECK (phazite::describeUndo (screen.song.get()) == juce::String ("Undo Rename Clip"));

    // A section: its own page.
    const auto section = phazite::addSectionAt (screen.context, BeatPosition::fromBeats (8.0));
    REQUIRE (section.isValid());
    screen.context.getSongSelection().selectOnly (section);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.inspector.getShown() == juce::String ("Section"));
    CHECK (screen.shows ("3.1.1"));
}

namespace
{
// A field of the inspector, by its title, stepped with the arrow keys or typed into, as the user would.
juce::Slider& findField (Screen& screen, const juce::String& title)
{
    auto* field = dynamic_cast<juce::Slider*> (phazite::test::findComponentWithTitle (screen.inspector, title));
    REQUIRE (field != nullptr);
    return *field;
}

void step (juce::Slider& field, bool up)
{
    field.keyPressed (juce::KeyPress (up ? juce::KeyPress::upKey : juce::KeyPress::downKey));
    phazite::test::dispatchPendingMessages();
}

void type (juce::Slider& field, const juce::String& text)
{
    auto* box = phazite::test::findAll<juce::Label> (field).getFirst();
    REQUIRE (box != nullptr);
    box->setText (text, juce::sendNotificationSync); // as Enter leaves the field's text box
    phazite::test::dispatchPendingMessages();
}
} // namespace

TEST_CASE ("Selected notes show the range of their values, which a step changes for each and typing sets, as one undo step")
{
    Screen screen;
    using phazite::BeatDuration;
    const auto clip = phazite::addMidiClipAt (screen.context, screen.track (0), BeatPosition());
    const auto c4 = phazite::addNote (screen.context, clip, 60, BeatPosition(), BeatDuration::fromBeats (1.0), 64);
    const auto e4 = phazite::addNote (screen.context, clip, 64, BeatPosition::fromBeats (1.0), BeatDuration::fromBeats (0.5), 100);
    screen.song->getHistory().clear();
    auto& selection = screen.context.getSongSelection();
    selection.setNoteClips ({ clip });
    selection.selectNotes ({ c4, e4 });
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.inspector.getShown() == juce::String ("Notes"));
    CHECK (screen.shows ("2 notes"));
    CHECK (screen.shows ("C4 to E4"));
    CHECK (screen.shows ("64 to 100"));
    phazite::test::checkChildrenApart (screen.inspector);

    const auto noteOf = [&screen] (phazite::NoteRef ref) { return *phazite::getNote (screen.context, ref); };

    // A step up: each note one louder, as one undo step.
    step (findField (screen, "Velocity"), true);
    CHECK (noteOf (c4).velocity == 65);
    CHECK (noteOf (e4).velocity == 101);
    CHECK (phazite::describeUndo (screen.song.get()) == juce::String ("Undo Change Velocity"));
    CHECK (screen.shows ("65 to 101"));

    // Dragged up, each by as much, as one undo step that takes all of the drag back.
    {
        auto& velocity = findField (screen, "Velocity");
        phazite::test::Mouse mouse (velocity);
        const auto centre = velocity.getLocalBounds().getCentre();
        mouse.press (centre);
        mouse.dragTo (centre.translated (0, -10));
        mouse.dragTo (centre.translated (0, -20));
        mouse.release();
        phazite::test::dispatchPendingMessages();
        CHECK (noteOf (c4).velocity > 65);
        CHECK (noteOf (e4).velocity - noteOf (c4).velocity == 36);
        phazite::undo (*screen.song);
        CHECK (noteOf (c4).velocity == 65);
        CHECK (noteOf (e4).velocity == 101);
        phazite::test::dispatchPendingMessages();
    }

    // Typed, every note's velocity and length become it; a pitch typed moves the lowest there, the other with it.
    type (findField (screen, "Velocity"), "90");
    CHECK (noteOf (c4).velocity == 90);
    CHECK (noteOf (e4).velocity == 90);
    type (findField (screen, "Length"), "1/16");
    CHECK (noteOf (c4).length.inBeats() == doctest::Approx (0.25));
    CHECK (noteOf (e4).length.inBeats() == doctest::Approx (0.25));
    type (findField (screen, "Pitch"), "D4");
    CHECK (noteOf (c4).pitch == 62);
    CHECK (noteOf (e4).pitch == 66);

    // Starts by a step of a sixteenth, together; and typed as a bar and a beat, the earliest there.
    step (findField (screen, "Starts"), true);
    CHECK (noteOf (c4).start.inBeats() == doctest::Approx (0.25));
    CHECK (noteOf (e4).start.inBeats() == doctest::Approx (1.25));
    type (findField (screen, "Starts"), "1.3");
    CHECK (noteOf (c4).start.inBeats() == doctest::Approx (2.0));
    CHECK (noteOf (e4).start.inBeats() == doctest::Approx (3.0));

    // Transposed together only as far as both can go: the highest stops at 127.
    phazite::changeNotes (screen.context, { c4, e4 }, phazite::NoteProperty::pitch, 100.0);
    CHECK (noteOf (e4).pitch == 127);
    CHECK (noteOf (c4).pitch == 123);

    // Typed in an octave no note has, however far: the first or the last note.
    type (findField (screen, "Pitch"), "C-999999999");
    CHECK (noteOf (c4).pitch == 0);
    CHECK (noteOf (e4).pitch == 4);
    type (findField (screen, "Pitch"), "C999999999"); // together, as a step goes: the highest stops at 127
    CHECK (noteOf (c4).pitch == 123);
    CHECK (noteOf (e4).pitch == 127);

    // Typed where they are already, the field shows the notes' pitches, not what was typed.
    type (findField (screen, "Pitch"), "G9");
    CHECK (noteOf (c4).pitch == 123);
    CHECK (screen.shows ("D#9 to G9"));
}

TEST_CASE ("Typing the lowest of several items' values sets every item to it, as any value typed does")
{
    // The field's value is the lowest item's, and JUCE's slider skips a value typed equal to its own: with velocities 64 and
    // 100, typing 64 did nothing (known bug 57).
    Screen screen;
    using phazite::BeatDuration;
    const auto clip = phazite::addMidiClipAt (screen.context, screen.track (0), BeatPosition());
    const auto c4 = phazite::addNote (screen.context, clip, 60, BeatPosition(), BeatDuration::fromBeats (1.0), 64);
    const auto e4 = phazite::addNote (screen.context, clip, 64, BeatPosition::fromBeats (1.0), BeatDuration::fromBeats (0.5), 100);
    screen.song->getHistory().clear();
    auto& selection = screen.context.getSongSelection();
    selection.setNoteClips ({ clip });
    selection.selectNotes ({ c4, e4 });
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.shows ("64 to 100"));
    const auto noteOf = [&screen] (phazite::NoteRef ref) { return *phazite::getNote (screen.context, ref); };
    phazite::test::UndoCheck undo (*screen.song);

    undo.check ("the lowest velocity typed", [&] { type (findField (screen, "Velocity"), "64"); });
    CHECK (noteOf (c4).velocity == 64);
    CHECK (noteOf (e4).velocity == 64);
    CHECK (phazite::describeUndo (screen.song.get()) == juce::String ("Undo Change Velocity"));

    undo.check ("the shortest length typed", [&] { type (findField (screen, "Length"), "1/8"); });
    CHECK (noteOf (c4).length.inBeats() == doctest::Approx (0.5));

    // And a step after it is a step, not a value typed again.
    undo.check ("a step up", [&] { step (findField (screen, "Velocity"), true); });
    CHECK (noteOf (c4).velocity == 65);
    CHECK (noteOf (e4).velocity == 65);

    // A value typed that differs from the field's in its last bits only, which JUCE's slider takes for the same (it compares
    // them approximately): set, and not left over for the next step, which then set it again instead of stepping (a reviewer,
    // 2026-11-14).
    undo.check ("the same velocity typed, but for its last bits", [&] { type (findField (screen, "Velocity"), "65.00000000000001"); });
    undo.check ("a step up after it", [&] { step (findField (screen, "Velocity"), true); });
    CHECK (noteOf (c4).velocity == 66);
    CHECK (noteOf (e4).velocity == 66);
    undo.walkBackAndForth();
}

TEST_CASE ("Selected notes' MIDI channel shows as a range, moves by a step for each within 1 to 16, and typed becomes each one's")
{
    // A new note is on channel 1; the inspector's Channel field sets the selected notes' channel, as the other fields do.
    Screen screen;
    using phazite::BeatDuration;
    const auto clip = phazite::addMidiClipAt (screen.context, screen.track (0), BeatPosition());
    const auto c4 = phazite::addNote (screen.context, clip, 60, BeatPosition(), BeatDuration::fromBeats (1.0), 64);
    const auto e4 = phazite::addNote (screen.context, clip, 64, BeatPosition::fromBeats (1.0), BeatDuration::fromBeats (0.5), 100);
    screen.song->getHistory().clear();
    auto& selection = screen.context.getSongSelection();
    selection.setNoteClips ({ clip });
    selection.selectNotes ({ c4 });
    phazite::test::dispatchPendingMessages();
    const auto noteOf = [&screen] (phazite::NoteRef ref) { return *phazite::getNote (screen.context, ref); };
    REQUIRE (noteOf (c4).channel == 1);
    phazite::test::UndoCheck undo (*screen.song);

    // One note: typed, its channel; the song keeps it.
    undo.check ("channel 10 typed", [&] { type (findField (screen, "Channel"), "10"); });
    CHECK (noteOf (c4).channel == 10);
    CHECK (phazite::describeUndo (screen.song.get()) == juce::String ("Undo Change Channel"));
    CHECK (phazite::getNoteData (*screen.song, c4)->channel == 10);

    // Both, on channels 10 and 1: shown as a range; a step up moves each, one at most to 16.
    selection.selectNotes ({ c4, e4 });
    phazite::test::dispatchPendingMessages();
    CHECK (screen.shows ("1 to 10"));
    undo.check ("a step up", [&] { step (findField (screen, "Channel"), true); });
    CHECK (noteOf (c4).channel == 11);
    CHECK (noteOf (e4).channel == 2);
    phazite::changeNotes (screen.context, { c4, e4 }, phazite::NoteProperty::channel, 10.0);
    CHECK (noteOf (c4).channel == 16);
    CHECK (noteOf (e4).channel == 12);

    // Typed, each becomes it; back to 1, the song writes none.
    undo.check ("channel 1 typed", [&] { type (findField (screen, "Channel"), "1"); });
    CHECK (noteOf (c4).channel == 1);
    CHECK (noteOf (e4).channel == 1);
    const auto saved =
        phazite::copyWholeClip (*screen.song, c4.clip).getChildWithProperty (phazite::schema::noteID, (juce::int64) c4.note.getRaw());
    REQUIRE (saved.isValid());
    CHECK_FALSE (saved.hasProperty (phazite::schema::noteChannel));
    undo.walkBackAndForth();
}

TEST_CASE ("Selected clips' starts, lengths, gain and pitch change together, and selected automation points' too")
{
    Screen screen;
    auto& selection = screen.context.getSongSelection();
    const auto first = phazite::addMidiClipAt (screen.context, screen.track (0), BeatPosition());
    const auto second = phazite::addMidiClipAt (screen.context, screen.track (1), BeatPosition::fromBeats (8.0));
    selection.selectOnly (first);
    selection.add (second);
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.inspector.getShown() == juce::String ("Clips"));
    CHECK (screen.shows ("1.1.1 to 3.1.1"));
    CHECK_FALSE (findField (screen, "Gain").isVisible()); // MIDI clips have none

    const auto clipOf = [&screen] (phazite::ClipID id) { return *phazite::getClip (screen.context, id); };
    step (findField (screen, "Starts"), true);
    CHECK (clipOf (first).range.getStart().inBeats() == doctest::Approx (1.0));
    CHECK (clipOf (second).range.getStart().inBeats() == doctest::Approx (9.0));
    type (findField (screen, "Length"), "2 bars");
    CHECK (clipOf (first).range.getLength().inBeats() == doctest::Approx (8.0));
    CHECK (clipOf (second).range.getLength().inBeats() == doctest::Approx (8.0));
    CHECK (phazite::describeUndo (screen.song.get()) == juce::String ("Undo Change Clip Length"));

    // Two points of the first track's volume, at 0 and -12 dB: their range, a step up for both, and a value typed for both.
    const auto volume = phazite::getVolume (screen.context, screen.track (0)).getRef();
    phazite::addAutomationPoint (screen.context, volume, { BeatPosition(), phazite::decibelsToFaderPosition (0.0f) });
    phazite::addAutomationPoint (screen.context, volume, { BeatPosition::fromBeats (4.0), phazite::decibelsToFaderPosition (-12.0f) });
    selection.selectAutomationPoints (volume, { 0, 1 });
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.inspector.getShown() == juce::String ("Automation"));
    CHECK (screen.shows ("2 points"));
    CHECK (screen.shows ("1.1.1 to 2.1.1"));

    const auto valueOf = [&screen, &volume] (int index)
    { return phazite::getAutomationPoints (screen.context, volume)[(size_t) index].position; };
    const auto before = valueOf (1);
    step (findField (screen, "Value"), true);
    CHECK (valueOf (1) > before);
    CHECK (valueOf (0) - valueOf (1) == doctest::Approx (phazite::decibelsToFaderPosition (0.0f) - before).epsilon (0.001));
    type (findField (screen, "Value"), "-6 dB");
    CHECK (valueOf (0) == doctest::Approx (phazite::decibelsToFaderPosition (-6.0f)));
    CHECK (valueOf (1) == doctest::Approx (phazite::decibelsToFaderPosition (-6.0f)));
    CHECK (phazite::describeUndo (screen.song.get()) == juce::String ("Undo Set Automation Value"));
}

TEST_CASE ("A value typed that is no finite number changes nothing: a clip's start and length, a point's value and place, a note's")
{
    // A reviewer, of known bug 148's fix: "inf/inf" read as a length of no number, "1e999/1" as an infinite one, and a beat of
    // four hundred digits as an infinite place, which reached the model, which passed them on. Refused by the fields, and
    // by the model's setters, which don't count on the view.
    Screen screen;
    auto& selection = screen.context.getSongSelection();
    const auto clip = phazite::addMidiClipAt (screen.context, screen.track (0), BeatPosition::fromBeats (4.0));
    const auto note =
        phazite::addNote (screen.context, clip, 60, BeatPosition::fromBeats (4.0), phazite::BeatDuration::fromBeats (1.0), 64);
    const auto clipOf = [&screen, clip] { return *phazite::getClip (screen.context, clip); };
    const auto range = clipOf().range;
    const auto manyDigits = "1 " + juce::String::repeatedString ("9", 400);

    selection.selectOnly (clip);
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.inspector.getShown() == juce::String ("Clip"));

    for (const auto& text :
         { juce::String ("inf/inf"), juce::String ("1e999/1"), juce::String ("1/0"), juce::String::repeatedString ("9", 400) })
    {
        CAPTURE (text);
        type (findField (screen, "Length"), text);
        CHECK (clipOf().range == range);
    }

    type (findField (screen, "Starts"), manyDigits); // its bar, then a beat of four hundred digits
    CHECK (clipOf().range == range);

    for (const auto value : { std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN() })
    {
        for (const auto property : { phazite::ClipProperty::start, phazite::ClipProperty::length })
        {
            phazite::setClipsTo (screen.context, { clip }, property, value);
            phazite::changeClips (screen.context, { clip }, property, value);
        }

        CHECK (clipOf().range == range);
    }

    // A point's value and place.
    const auto volume = phazite::getVolume (screen.context, screen.track (0)).getRef();
    phazite::addAutomationPoint (screen.context, volume, { BeatPosition::fromBeats (4.0), 0.5f });
    const auto point = [&screen, &volume] { return phazite::getAutomationPoints (screen.context, volume).front(); };
    selection.selectAutomationPoints (volume, { 0 });
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.inspector.getShown() == juce::String ("Automation"));
    type (findField (screen, "Position"), manyDigits);
    type (findField (screen, "Value"), "1e999");

    for (const auto value : { std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN() })
    {
        phazite::setAutomationPointPositions (screen.context, volume, { 0 }, value);
        phazite::setAutomationCurves (screen.context, volume, { 0 }, value);
        phazite::moveAutomationPoints (screen.context, volume, { 0 }, phazite::BeatDuration::fromBeats ((double) value), value);
    }

    CHECK (point().beat.inBeats() == doctest::Approx (4.0));
    CHECK (point().position == doctest::Approx (0.5f));
    CHECK (std::isfinite (point().curve));

    // A note's, typed.
    selection.setNoteClips ({ clip });
    selection.selectNotes ({ note });
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.inspector.getShown() == juce::String ("Note"));
    type (findField (screen, "Velocity"), "1e999");
    type (findField (screen, "Length"), "inf/inf");
    type (findField (screen, "Starts"), manyDigits);
    const auto after = *phazite::getNote (screen.context, note);
    CHECK (after.velocity == 64);
    CHECK (after.length.inBeats() == doctest::Approx (1.0));
    CHECK (after.start.inBeats() == doctest::Approx (4.0));
}

TEST_CASE ("In 6/8 a clip's place and length read in bars and eighths, and are typed so")
{
    Screen screen;
    phazite::setTimeSignatureAt (screen.context, {}, { 6, 8 });

    // A bar-long MIDI clip at the second bar: three quarter notes in, three long.
    const auto clip = phazite::addMidiClipAt (screen.context, screen.track (0), BeatPosition::fromBeats (3.0));
    REQUIRE (clip.isValid());
    const auto rangeOf = [&screen, clip] { return phazite::getClip (screen.context, clip)->range; };
    CHECK (rangeOf().getLength().inBeats() == doctest::Approx (3.0));
    screen.context.getSongSelection().selectOnly (clip);
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.inspector.getShown() == juce::String ("Clip"));
    CHECK (screen.shows ("2.1.1"));
    CHECK (screen.shows ("1 bar"));

    // Bar 2, beat 4: its fourth eighth, a quarter note and a half into it.
    type (findField (screen, "Starts"), "2.4");
    CHECK (rangeOf().getStart().inBeats() == doctest::Approx (4.5));
    CHECK (screen.shows ("2.4.1"));

    // A bar and two eighths: four quarter notes; a quarter note, as a note value: two eighths; three beats: three eighths.
    type (findField (screen, "Length"), "1 bar, 2 beats");
    CHECK (rangeOf().getLength().inBeats() == doctest::Approx (4.0));
    CHECK (screen.shows ("1 bar 2 beats"));
    type (findField (screen, "Length"), "1/4");
    CHECK (rangeOf().getLength().inBeats() == doctest::Approx (1.0));
    CHECK (screen.shows ("2 beats"));
    type (findField (screen, "Length"), "3");
    CHECK (rangeOf().getLength().inBeats() == doctest::Approx (1.5));
    CHECK (screen.shows ("3 beats"));

    // Stepped by an eighth, the time signature's beat, as their text counts: to bar 2, beat 5, and an eighth shorter.
    step (findField (screen, "Starts"), true);
    CHECK (rangeOf().getStart().inBeats() == doctest::Approx (5.0));
    CHECK (screen.shows ("2.5.1"));
    step (findField (screen, "Length"), false);
    CHECK (rangeOf().getLength().inBeats() == doctest::Approx (1.0));
    CHECK (screen.shows ("2 beats"));
}

TEST_CASE ("A clip's length typed back as the inspector writes it is that length again: a bar and many, with beats and without")
{
    Screen screen;
    const auto clip = phazite::addMidiClipAt (screen.context, screen.track (0), BeatPosition());
    REQUIRE (clip.isValid());
    const auto lengthOf = [&screen, clip] { return phazite::getClip (screen.context, clip)->range.getLength().inBeats(); };
    screen.context.getSongSelection().selectOnly (clip);
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.inspector.getShown() == juce::String ("Clip"));

    for (const auto beats : { 4.0, 12.0, 6.0, 14.0, 0.25, 1.5 })
    {
        const auto shown = phazite::ui::formatSongLength (phazite::getBars (screen.context), {}, phazite::BeatDuration::fromBeats (beats));
        CAPTURE (shown);
        type (findField (screen, "Length"), "1"); // a beat, so that what is typed next changes it
        REQUIRE (lengthOf() == doctest::Approx (1.0));
        type (findField (screen, "Length"), shown);
        CHECK (lengthOf() == doctest::Approx (beats));
        CHECK (screen.shows (shown));
    }
}

TEST_CASE ("The inspector fills its panel, and scrolls up and down when the panel is shorter than what it shows")
{
    Screen screen;
    screen.context.getSongSelection().selectOnly (screen.track (0));
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.inspector.getShown() == juce::String ("Track"));

    auto* viewport = phazite::test::findAll<juce::Viewport> (screen.inspector).getFirst();
    REQUIRE (viewport != nullptr);
    auto* page = viewport->getViewedComponent();
    REQUIRE (page != nullptr);
    CHECK (page->getWidth() >= 300 - viewport->getScrollBarThickness());

    // Under its title, which stays at the top as the rows scroll under it, beside the panel's buttons.
    CHECK (viewport->getY() > 0);
    CHECK (viewport->getBottom() == screen.inspector.getHeight());
    CHECK (page->getHeight() >= viewport->getHeight());
    phazite::ui::ViewTitle* title = nullptr;

    for (auto* child : screen.inspector.getChildren())
        if (auto* viewTitle = dynamic_cast<phazite::ui::ViewTitle*> (child))
            title = viewTitle;

    REQUIRE (title != nullptr);
    CHECK (title->getName().isNotEmpty()); // the track's name
    CHECK (title->getBottom() <= viewport->getY());

    // In its title's row, short of the panel's X at its right end, which the shell puts there.
    const auto row = screen.inspector.getTitleRow();
    CHECK (row.getWidth() == screen.inspector.getWidth());
    CHECK (row.contains (title->getBounds()));
    screen.inspector.setTitleRoom (40);
    CHECK (title->getRight() == screen.inspector.getWidth() - 40);
    screen.inspector.setTitleRoom (0);
    CHECK (title->getRight() == screen.inspector.getWidth() - phazite::ui::SideBar::titlePadding);

    screen.window.setSize (300, 200);
    CHECK (page->getHeight() > 200); // it scrolls
}

TEST_CASE ("The title is typed over for another name: Enter renames, Escape leaves it as it was, and both give the keys back")
{
    Screen screen;
    screen.context.getSongSelection().selectOnly (screen.track (1));
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.inspector.getShown() == juce::String ("Track"));
    auto* name = dynamic_cast<juce::TextEditor*> (phazite::test::findComponentWithTitle (screen.inspector, "Name"));
    REQUIRE (name != nullptr);

    // Clicked, it has the keys and its text is selected; typed over and Enter, the track has the name, and the keys are the
    // window's again (Space plays), the field showing no selection.
    const auto click = [name]
    {
        phazite::test::Mouse mouse (*name);
        mouse.click (name->getLocalBounds().getCentre());
        name->selectAll();
        REQUIRE (name->hasKeyboardFocus (false));
    };

    click();

    for (const auto letter : { 'l', 'e', 'a', 'd' })
        screen.window.pressKey (juce::KeyPress (letter, 0, (juce::juce_wchar) letter));

    screen.window.pressKey (juce::KeyPress (juce::KeyPress::returnKey));
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::getTrackRow (screen.context, screen.track (1))->name == juce::String ("lead"));
    CHECK (juce::Component::getCurrentlyFocusedComponent() == nullptr);
    CHECK (name->getHighlightedRegion().isEmpty());

    // Escape too, the name as it was, as in every field a value or a name is typed in (it kept what was typed until 2026-12-22).
    click();
    screen.window.pressKey (juce::KeyPress ('x', 0, 'x'));
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
    phazite::test::dispatchPendingMessages();
    CHECK (juce::Component::getCurrentlyFocusedComponent() == nullptr);
    CHECK (name->getHighlightedRegion().isEmpty());
    CHECK (name->getText() == "lead");
    CHECK (phazite::getTrackRow (screen.context, screen.track (1))->name == juce::String ("lead"));

    // Left for something else in the window, what was typed is the name.
    click();
    screen.window.pressKey (juce::KeyPress ('y', 0, 'y'));
    name->giveAwayKeyboardFocus();
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::getTrackRow (screen.context, screen.track (1))->name == juce::String ("y"));
    CHECK (screen.shows ("y")); // the title, drawn again
}

TEST_CASE ("A name typed in the inspector is the track's it was typed for as a press on another track's strip selects that one")
{
    // The strip's press selects its track before the field lets the keys go, and the page had taken the other track by the time
    // it was told: what was typed was lost (a reviewer, 2026-12-22). In the whole window, whose presses let a field go.
    phazite::test::AppScreen app;
    app.session.openAtStartup();
    auto& context = app.session.getContext();
    const auto tracks = phazite::ensureTracks (*findSong (context), 2);
    auto& mixer = app.showView<phazite::ui::MixerView> ("view.mixer");
    auto& inspector = app.showView<phazite::ui::Inspector> ("view.toggleInspector");
    context.getSongSelection().selectOnly (tracks[0]);
    phazite::test::dispatchPendingMessages();
    const auto other = phazite::getTrackRow (context, tracks[1])->name;

    auto* name = dynamic_cast<juce::TextEditor*> (phazite::test::findComponentWithTitle (inspector, "Name"));
    REQUIRE (name != nullptr);
    phazite::test::Mouse onName (*name);
    onName.click (name->getLocalBounds().getCentre());
    REQUIRE (name->hasKeyboardFocus (false));
    name->selectAll();

    for (const auto letter : { 'B', 'a', 's', 's' })
        app.window.pressKey (juce::KeyPress (letter, 0, (juce::juce_wchar) letter));

    for (auto* strip : phazite::test::findAll<phazite::ui::ChannelStrip> (mixer))
    {
        if (strip->getTrack() == tracks[1])
        {
            phazite::test::Mouse onStrip (*strip);
            onStrip.click ({ 30, 22 }); // on its name, where nothing takes the keys
            break;
        }
    }

    phazite::test::dispatchPendingMessages();
    CHECK (context.getSongSelection().isSelected (tracks[1]));
    CHECK (phazite::getTrackRow (context, tracks[0])->name == juce::String ("Bass"));
    CHECK (phazite::getTrackRow (context, tracks[1])->name == other);
    name = dynamic_cast<juce::TextEditor*> (phazite::test::findComponentWithTitle (inspector, "Name"));
    REQUIRE (name != nullptr);
    CHECK (name->getText() == other);
}

TEST_CASE ("The inspector's button for a track's lanes says what a click does, wherever they were shown or collapsed last")
{
    Screen screen;
    const auto track = screen.track (0);
    phazite::addAutomationPoint (screen.context, phazite::getVolume (screen.context, track).getRef(), { BeatPosition(), 0.5f });
    screen.context.getSongSelection().selectOnly (track);
    phazite::test::dispatchPendingMessages();
    const auto says = [&screen]
    {
        for (auto* button : phazite::test::findAll<juce::TextButton> (screen.inspector))
            if (button->isVisible() && button->getButtonText().contains ("Lane"))
                return button->getButtonText();

        return juce::String();
    };

    // As the playlist or its command shows and collapses them, which changes the song's view alone.
    for (int i = 0; i < 2; ++i)
    {
        const auto expanded = phazite::areAutomationLanesExpanded (screen.context, { track });
        CHECK (says() == juce::String (expanded ? "Collapse 1 Lane" : "Show 1 Lane"));
        phazite::toggleAutomationLanes (screen.context, { track });
        phazite::test::dispatchPendingMessages();
        CHECK (says() == juce::String (expanded ? "Show 1 Lane" : "Collapse 1 Lane"));
    }
}

TEST_CASE ("The inspector makes nothing while its panel is hidden, shows what is selected as it shows again, and a page takes more "
           "of its kind")
{
    // The threading audit, 2026-11-20: it made a whole page anew at each change of what was selected (a rubber band's at
    // each turn of the drag), with its panel closed too.
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& context = screen.session.getContext();
    REQUIRE (screen.registry.invoke ("track.add"));
    const auto track = phazite::getAllPlaylistTracks (context).back();
    std::vector<phazite::ClipID> clips;

    for (int i = 0; i < 10; ++i)
    {
        clips.push_back (phazite::addMidiClipAt (context, track, BeatPosition::fromBeats (4.0 * i)));
        REQUIRE (clips.back().isValid());
    }

    auto* inspector = phazite::test::findAll<phazite::ui::Inspector> (screen.shell).getFirst();
    REQUIRE (inspector != nullptr);
    auto& selection = context.getSongSelection();

    // Selected as a rubber band selects them, a clip more at each turn of the drag.
    const auto selectFirst = [&] (size_t count)
    {
        selection.clear();

        for (size_t i = 0; i < count; ++i)
            selection.add (clips[i]);

        phazite::test::dispatchPendingMessages();
    };

    const auto titled = [inspector] (const juce::String& text)
    {
        const auto titles = phazite::test::findAll<phazite::ui::ViewTitle> (*inspector);
        return std::any_of (titles.begin(), titles.end(), [&text] (phazite::ui::ViewTitle* title) { return title->getName() == text; });
    };

    // Its panel hidden, a hundred turns of the drag make nothing in it.
    if (! inspector->isShowing())
        REQUIRE (screen.registry.invoke ("view.toggleInspector"));

    selectFirst (1);
    REQUIRE (inspector->getShown() == juce::String ("Clip"));
    REQUIRE (screen.registry.invoke ("view.toggleInspector"));
    phazite::test::dispatchPendingMessages();
    REQUIRE_FALSE (inspector->isShowing());
    const auto before = holdEverything (*inspector);

    for (int turn = 0; turn < 100; ++turn)
        selectFirst ((size_t) (turn % 10) + 1);

    CHECK (countMade (before, *inspector) == 0);

    // Shown again, it shows the clips selected last, as it would have.
    REQUIRE (screen.registry.invoke ("view.toggleInspector"));
    phazite::test::dispatchPendingMessages();
    REQUIRE (inspector->isShowing());
    CHECK (inspector->getShown() == juce::String ("Clips"));
    CHECK (titled ("10 clips"));

    // While it shows, the page of clips takes other clips rather than being made anew (as notes' page takes other notes,
    // and automation's other points of its parameter).
    selectFirst (1);
    REQUIRE (inspector->getShown() == juce::String ("Clip"));
    const auto shown = holdEverything (*inspector);
    selectFirst (3);
    CHECK (inspector->getShown() == juce::String ("Clips"));
    CHECK (titled ("3 clips"));
    CHECK (countMade (shown, *inspector) == 0);
}

namespace
{
// Each component of an inspector as it shows: where it is, whether it is on, its title, name and tooltip, and its text, value
// or switch; in no order. What is hidden, with a row that doesn't apply, has no place and says nothing.
juce::String describeShown (phazite::ui::Inspector& inspector)
{
    juce::StringArray shown;

    for (auto* each : phazite::test::findAll<juce::Component> (inspector))
    {
        if (! each->isShowing())
            continue;

        juce::String line;
        line << inspector.getLocalArea (each, each->getLocalBounds()).toString() << (each->isEnabled() ? "" : " off") << " '"
             << each->getTitle() << "' '" << each->getName() << "'";

        if (auto* tip = dynamic_cast<juce::SettableTooltipClient*> (each))
            line << " tip '" << tip->getTooltip() << "'";

        if (auto* label = dynamic_cast<juce::Label*> (each))
            line << " label '" << label->getText() << "'";

        if (auto* button = dynamic_cast<juce::Button*> (each))
            line << " button '" << button->getButtonText() << "' " << (button->getToggleState() ? "on" : "off");

        if (auto* slider = dynamic_cast<juce::Slider*> (each))
            line << " slider " << juce::String (slider->getValue(), 6) << " '" << slider->getTextFromValue (slider->getValue()) << "'";

        if (auto* editor = dynamic_cast<juce::TextEditor*> (each))
            line << " editor '" << editor->getText() << "'";

        if (auto* box = dynamic_cast<juce::ComboBox*> (each))
            line << " box " << box->getSelectedId();

        shown.add (line);
    }

    shown.sort (false);
    return shown.joinIntoString ("\n");
}

// Whether two pictures are the same, pixel for pixel.
bool isSamePicture (const juce::Image& a, const juce::Image& b)
{
    if (a.getBounds() != b.getBounds())
        return false;

    for (int y = 0; y < a.getHeight(); ++y)
        for (int x = 0; x < a.getWidth(); ++x)
            if (a.getPixelAt (x, y) != b.getPixelAt (x, y))
                return false;

    return true;
}

// What the screen's inspector shows now is what an inspector made now shows of the same: every text, value, switch and place,
// and the picture.
void checkShownAsNew (Screen& screen)
{
    phazite::ui::Inspector fresh { screen.commands, screen.context };
    phazite::test::TestWindow freshWindow { fresh, 300, 900 };
    phazite::test::dispatchPendingMessages();
    screen.inspector.resized(); // both laid out alike: the fresh one is as its window made it
    REQUIRE (fresh.getShown() == screen.inspector.getShown());
    const auto taken = juce::StringArray::fromLines (describeShown (screen.inspector));
    const auto made = juce::StringArray::fromLines (describeShown (fresh));

    for (const auto& line : taken)
        if (! made.contains (line))
            FAIL_CHECK ("only the page that took it: " << line);

    for (const auto& line : made)
        if (! taken.contains (line))
            FAIL_CHECK ("only the page made: " << line);

    CHECK (taken.size() == made.size());
    CHECK (
        isSamePicture (screen.window.paintEverything (juce::SoftwareImageType()), freshWindow.paintEverything (juce::SoftwareImageType())));
}
} // namespace

TEST_CASE ("The inspector lists the sends a track has, kept as others come and go, each named as the track it goes to is now")
{
    Screen screen;
    const auto reverb = phazite::test::addTrackNamed (*screen.song, "Reverb");
    const auto delay = phazite::test::addTrackNamed (*screen.song, "Delay");
    REQUIRE (reverb.isValid());
    REQUIRE (delay.isValid());
    screen.context.getSongSelection().selectOnly (screen.track (0));
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.inspector.getShown() == juce::String ("Track"));

    // A track it doesn't send to has no row, as in its strip (each had a fader at nothing until 2026-12-22).
    const auto send = [&screen] (const char* title) { return phazite::test::findComponentWithTitle (screen.inspector, title); };
    CHECK (send ("Send to Reverb") == nullptr);
    CHECK (send ("Send to Delay") == nullptr);

    phazite::test::makeSend (screen.context, screen.track (0), reverb).setValue (0.5f);
    phazite::test::dispatchPendingMessages();
    const juce::Component::SafePointer<juce::Component> toReverb (send ("Send to Reverb"));
    REQUIRE (toReverb != nullptr);
    phazite::test::checkChildrenApart (screen.inspector);

    // Another send: a row for it, over the output's, and Reverb's the same one.
    phazite::test::makeSend (screen.context, screen.track (0), delay).setValue (0.5f);
    phazite::test::dispatchPendingMessages();
    REQUIRE (send ("Send to Delay") != nullptr);
    CHECK (send ("Send to Reverb") == toReverb.getComponent());
    auto* output = phazite::test::findAll<phazite::ui::strip::OutputRow> (screen.inspector).getFirst();
    REQUIRE (output != nullptr);
    CHECK (send ("Send to Delay")->getY() > toReverb->getY());
    CHECK (output->getY() > send ("Send to Delay")->getY());
    phazite::test::checkChildrenApart (screen.inspector);

    // The return renamed: its row says so, the row the same.
    phazite::setTrackName (*screen.song, reverb, "Hall");
    phazite::test::dispatchPendingMessages();
    CHECK (send ("Send to Hall") == toReverb.getComponent());
    CHECK (send ("Send to Reverb") == nullptr);
    checkShownAsNew (screen);

    // The button that adds one, beside the output, says what it does in the strip's words.
    auto* addSend = dynamic_cast<juce::Button*> (send ("Send a Copy Somewhere Else"));
    REQUIRE (addSend != nullptr);
    CHECK (addSend->getTooltip() == phazite::ui::describeNewSend());
}

TEST_CASE ("The inspector's track and section pages take another track or section, showing it as a page made for it does")
{
    Screen screen;
    auto& selection = screen.context.getSongSelection();
    const auto reverb = phazite::test::addTrackNamed (*screen.song, "Reverb");
    REQUIRE (reverb.isValid());

    // Tracks unlike each other: a name, a colour and a volume of its own, a send to the Reverb, and a bus folder, which sends
    // nothing.
    phazite::renameTrack (screen.context, screen.track (0), "Bass");
    phazite::setTrackColours (screen.context, { screen.track (0) }, phazite::TrackColourKey::orange);
    phazite::getVolume (screen.context, screen.track (0)).setValue (0.3f);
    phazite::test::makeSend (screen.context, screen.track (0), reverb).setValue (0.5f);
    const auto bass = screen.track (0), keys = screen.track (1);
    const auto folder = phazite::groupIntoFolder (*screen.song, { keys }, nullptr);
    REQUIRE (folder.isValid());
    phazite::setMixedAsBus (screen.context, folder, true);
    phazite::test::dispatchPendingMessages();

    selection.selectOnly (bass);
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.inspector.getShown() == juce::String ("Track"));

    for (const auto track : { keys, folder, reverb, bass })
    {
        CAPTURE (phazite::getTrackRow (screen.context, track)->name);
        const auto before = holdEverything (screen.inspector);
        const juce::Component::SafePointer<juce::Component> name (phazite::test::findComponentWithTitle (screen.inspector, "Name"));
        selection.selectOnly (track);
        phazite::test::dispatchPendingMessages();
        CHECK (name != nullptr); // the same page: only the rows of its sends and its effects made, where it has some
        CHECK (countMade (before, screen.inspector) <= 4);
        checkShownAsNew (screen);
    }

    // A channel without a send after one that has one: none of the rows of the sends before stays, its controls gone with
    // them; a layout after (a panel resized) touches none of them. From the track to the Reverb, and from the Reverb, once it
    // sends to the Delay, to the Delay.
    const auto takeAndResize = [&] (phazite::TrackID track)
    {
        CAPTURE (phazite::getTrackRow (screen.context, track)->name);
        selection.selectOnly (track);
        phazite::test::dispatchPendingMessages();
        screen.inspector.setBounds (0, 0, 300, 600);
        screen.inspector.setBounds (0, 0, 300, 900);
        CHECK (phazite::test::findAll<phazite::ui::strip::SendRow> (screen.inspector).isEmpty());
        checkShownAsNew (screen);
    };

    REQUIRE (phazite::test::findComponentWithTitle (screen.inspector, "Send to Reverb") != nullptr);
    takeAndResize (reverb);
    const auto delay = phazite::test::addTrackNamed (*screen.song, "Delay");
    REQUIRE (delay.isValid());
    phazite::test::makeSend (screen.context, reverb, delay).setValue (0.5f);
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::test::findComponentWithTitle (screen.inspector, "Send to Delay") != nullptr);
    takeAndResize (delay);

    // Sections.
    const auto first = phazite::addSectionAt (screen.context, BeatPosition::fromBeats (0.0));
    const auto second = phazite::addSectionAt (screen.context, BeatPosition::fromBeats (16.0));
    REQUIRE (first.isValid());
    REQUIRE (second.isValid());
    phazite::renameSection (screen.context, second, "Chorus");
    selection.selectOnly (first);
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.inspector.getShown() == juce::String ("Section"));
    const auto before = holdEverything (screen.inspector);
    selection.selectOnly (second);
    phazite::test::dispatchPendingMessages();
    CHECK (countMade (before, screen.inspector) == 0);
    CHECK (screen.shows ("Chorus"));
    checkShownAsNew (screen);
}

TEST_CASE ("Another track or section taken by the inspector's page shows from its top, as a page made for it does")
{
    Screen screen;
    auto& selection = screen.context.getSongSelection();
    screen.inspector.setBounds (0, 0, 300, 120); // short enough to scroll
    juce::Viewport* view = nullptr;

    for (auto* each : phazite::test::findAll<juce::Viewport> (screen.inspector))
        if (each->getParentComponent() == &screen.inspector)
            view = each;

    REQUIRE (view != nullptr);
    const auto first = phazite::addSectionAt (screen.context, BeatPosition::fromBeats (0.0));
    const auto second = phazite::addSectionAt (screen.context, BeatPosition::fromBeats (16.0));

    // Scrolled down on one, then the other selected.
    const auto scrollThenSelect = [&] (auto from, auto to)
    {
        selection.selectOnly (from);
        phazite::test::dispatchPendingMessages();
        view->setViewPosition (0, 40);
        REQUIRE (view->getViewPositionY() > 0);
        selection.selectOnly (to);
        phazite::test::dispatchPendingMessages();
        return view->getViewPositionY();
    };

    CHECK (scrollThenSelect (screen.track (0), screen.track (1)) == 0);
    CHECK (scrollThenSelect (first, second) == 0);
}

TEST_CASE ("A drag on the inspector's track page, or a name typed there, ends as another track is selected, as the page is made anew")
{
    Screen screen;
    auto& selection = screen.context.getSongSelection();
    selection.selectOnly (screen.track (0));
    phazite::test::dispatchPendingMessages();

    // The volume fader dragged: another track selected meanwhile makes a new page, the drag's change kept as its step.
    const juce::Component::SafePointer<juce::Component> volume (phazite::test::findComponentWithTitle (screen.inspector, "Volume"));
    REQUIRE (volume != nullptr);
    const auto before = phazite::getVolume (screen.context, screen.track (0)).getValue();
    phazite::test::Mouse mouse (screen.inspector);
    const auto centre = screen.inspector.getLocalPoint (volume.getComponent(), volume->getLocalBounds().getCentre());
    mouse.press (centre);
    mouse.dragTo (centre + juce::Point<int> (40, 0));
    const auto dragged = phazite::getVolume (screen.context, screen.track (0)).getValue();
    CHECK (dragged > before);
    selection.selectOnly (screen.track (1));
    phazite::test::dispatchPendingMessages();
    CHECK (volume == nullptr);
    mouse.release();
    CHECK (phazite::getVolume (screen.context, screen.track (0)).getValue() == doctest::Approx (dragged));
    CHECK (phazite::getVolume (screen.context, screen.track (1)).getValue() == doctest::Approx (before));
    CHECK (phazite::describeUndo (screen.song.get()).contains ("Volume"));

    // A name being typed: the same.
    auto* name = dynamic_cast<juce::TextEditor*> (phazite::test::findComponentWithTitle (screen.inspector, "Name"));
    REQUIRE (name != nullptr);
    mouse.click (screen.inspector.getLocalPoint (name, name->getLocalBounds().getCentre()));
    REQUIRE (name->hasKeyboardFocus (false));
    const juce::Component::SafePointer<juce::Component> typedIn (name);
    selection.selectOnly (screen.track (0));
    phazite::test::dispatchPendingMessages();
    CHECK (typedIn == nullptr);
    CHECK (screen.inspector.getShown() == juce::String ("Track"));
}

TEST_CASE ("While a field of the inspector's page has the keys, other items of its kind selected make a new page")
{
    // The review of the threading audit's fix, 2026-11-20: a page took the new selection while its name field had the keys,
    // so the name typed for one clip, with Enter, would have renamed the clips selected after.
    Screen screen;
    auto& selection = screen.context.getSongSelection();
    std::vector<phazite::ClipID> clips;

    for (int i = 0; i < 3; ++i)
    {
        clips.push_back (phazite::addMidiClipAt (screen.context, screen.track (0), BeatPosition::fromBeats (4.0 * i)));
        REQUIRE (clips.back().isValid());
    }

    selection.selectOnly (clips[0]);
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.inspector.getShown() == juce::String ("Clip"));
    auto* name = dynamic_cast<juce::TextEditor*> (phazite::test::findComponentWithTitle (screen.inspector, "Name"));
    REQUIRE (name != nullptr);
    phazite::test::Mouse mouse (*name);
    mouse.click (name->getLocalBounds().getCentre());
    REQUIRE (name->hasKeyboardFocus (false));
    const juce::Component::SafePointer<juce::Component> typedIn (name);

    for (const auto clip : { clips[1], clips[2] })
        selection.add (clip);

    phazite::test::dispatchPendingMessages();
    CHECK (screen.inspector.getShown() == juce::String ("Clips"));
    CHECK (typedIn == nullptr); // made anew, the field with it

    // Without the keys in it, the page of clips takes other clips.
    const auto shown = holdEverything (screen.inspector);
    selection.selectOnly (clips[1]);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.inspector.getShown() == juce::String ("Clip"));
    CHECK (countMade (shown, screen.inspector) == 0);
}

TEST_CASE ("Selected notes have the key in the inspector's title, lit while they play: a click mutes them as one undo step")
{
    Screen screen;
    using phazite::BeatDuration;
    const auto clip = phazite::addMidiClipAt (screen.context, screen.track (0), BeatPosition());
    const auto c4 = phazite::addNote (screen.context, clip, 60, BeatPosition(), BeatDuration::fromBeats (1.0), 64);
    const auto e4 = phazite::addNote (screen.context, clip, 64, BeatPosition::fromBeats (1.0), BeatDuration::fromBeats (0.5), 100);
    screen.song->getHistory().clear();
    auto& selection = screen.context.getSongSelection();
    selection.setNoteClips ({ clip });
    selection.selectNotes ({ c4, e4 });
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.inspector.getShown() == juce::String ("Notes"));
    phazite::addSelectionCommands (screen.registry, getSelection (screen.context), getRangeSelection (screen.context), &screen.context);

    auto* plays = dynamic_cast<juce::Button*> (phazite::test::findComponentWithTitle (screen.inspector, "Plays"));
    REQUIRE (plays != nullptr);
    CHECK (plays->findParentComponentOfClass<phazite::ui::ViewTitle>() != nullptr);
    CHECK (plays->getToggleState());
    CHECK (phazite::test::findComponentWithTitle (screen.inspector, "Muted") == nullptr); // no row of its own

    {
        phazite::test::UndoCheck undo (*screen.song);
        undo.check ("Mute the notes in the inspector",
                    [&]
                    {
                        phazite::test::Mouse mouse (*plays);
                        mouse.click (plays->getLocalBounds().getCentre());
                    });
        CHECK (undo.getNumSteps() == 1);
    }

    CHECK (phazite::getNote (screen.context, c4)->muted);
    CHECK (phazite::getNote (screen.context, e4)->muted);
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (plays->getToggleState());
}

namespace
{
// Does what a click on the button does, without leaving it drawn as pressed or under the pointer.
void press (juce::Button& button)
{
    REQUIRE (button.onClick != nullptr);
    button.onClick();
}

// A row of the inspector's, by its name: whether it shows, and what stands beside the name.
juce::Label* findRowName (Screen& screen, const juce::String& name)
{
    for (auto* label : phazite::test::findAll<juce::Label> (screen.inspector))
        if (label->getText() == name && label->isVisible())
            return label;

    return nullptr;
}

bool hasRow (Screen& screen, const juce::String& name)
{
    return findRowName (screen, name) != nullptr;
}
} // namespace

TEST_CASE ("A track's page has the rows that apply to it: a bus's input is what comes in beside its tracks, and a plain folder has no "
           "sound of its own")
{
    Screen screen;
    auto& selection = screen.context.getSongSelection();
    const auto track = screen.track (0);
    const auto show = [&] (TrackID shown)
    {
        selection.selectOnly (shown);
        phazite::test::dispatchPendingMessages();
        REQUIRE (screen.inspector.getShown() == juce::String ("Track"));
        phazite::test::checkChildrenApart (screen.inspector);
    };

    // An empty track: what can come in and an effect to add, as its strip offers them, in the order the sound runs.
    show (track);
    CHECK (screen.shows ("Track"));
    CHECK (screen.shows ("+ Input"));
    CHECK (screen.shows ("+ Effect"));
    const auto topOf = [&screen] (const char* name)
    {
        REQUIRE (hasRow (screen, name));
        return screen.inspector.getLocalArea (findRowName (screen, name), findRowName (screen, name)->getLocalBounds()).getY();
    };
    CHECK (topOf ("Input") < topOf ("Effects"));
    CHECK (topOf ("Effects") < topOf ("Volume"));
    CHECK (topOf ("Volume") < topOf ("Pan"));
    CHECK (topOf ("Pan") < topOf ("Output"));
    CHECK (topOf ("Output") < topOf ("Automation"));
    CHECK_FALSE (hasRow (screen, "Tracks"));

    // With an effect: its switch at the right end of its row, which turns it off.
    const auto effect = phazite::test::addOwnDevice (*screen.song, track, phazite::devices::Compressor::typeID);
    phazite::test::dispatchPendingMessages();
    auto* slots = phazite::test::findAll<phazite::ui::DeviceSlots> (screen.inspector).getFirst();
    REQUIRE (slots != nullptr);
    auto* power = phazite::test::findAll<phazite::ui::PowerSwitch> (*slots).getFirst();
    REQUIRE (power != nullptr);
    power->setToggleState (false, juce::sendNotificationSync); // as a click switches it
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (phazite::getEffects (screen.context, track).front().isOn);
    CHECK (phazite::getEffects (screen.context, track).front().id == effect);

    // A folder: a bus, which mixes its track; made plain, it has no effects, pan or output, and its volume stays.
    const auto folder = phazite::groupIntoFolder (*screen.song, { track }, nullptr);
    phazite::setMixedAsBus (screen.context, folder, true);
    show (folder);
    CHECK (screen.shows ("Bus of 1 track"));

    for (const auto* row : { "Input", "Tracks", "Effects", "Volume", "Pan", "Output" })
        CHECK (hasRow (screen, row));

    // Its own track is said at the page's top; what another sends it, in its input's row.
    CHECK (screen.shows ("+ Input"));
    phazite::addSendTo (screen.context, screen.track (2), folder);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.shows ("From 1 track"));

    const auto mixAsBus = [&screen]
    {
        for (auto* button : phazite::test::findAll<juce::TextButton> (screen.inspector))
            if (button->getButtonText() == "Mix as a Bus")
                return button;

        FAIL ("no switch for a bus");
        return static_cast<juce::TextButton*> (nullptr);
    };
    CHECK (mixAsBus()->getToggleState());
    press (*mixAsBus());
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::getChannel (screen.context, folder)->kind == phazite::ChannelKind::plainFolder);
    CHECK_FALSE (mixAsBus()->getToggleState());
    CHECK (screen.shows ("Folder of 1 track"));

    for (const auto* row : { "Input", "Effects", "Pan", "Output" })
        CHECK_FALSE (hasRow (screen, row));

    CHECK (hasRow (screen, "Volume"));
    checkShownAsNew (screen);

    // A bus with effects stays one while it has them.
    phazite::setMixedAsBus (screen.context, folder, true);
    phazite::test::addOwnDevice (*screen.song, folder, phazite::devices::Compressor::typeID);
    phazite::test::dispatchPendingMessages();
    CHECK (mixAsBus()->getToggleState());
    CHECK_FALSE (mixAsBus()->isEnabled());
}

TEST_CASE ("An armed track given notes says its input in the inspector until it is disarmed, then what its notes need")
{
    Screen screen;
    const auto track = screen.track (0);
    phazite::setTrackInput (screen.context, track, "1");
    phazite::setArmed (screen.context, track, true);
    REQUIRE (phazite::isArmed (screen.context, track));
    screen.context.getSongSelection().selectOnly (track);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.shows ("In 1"));

    {
        const phazite::UndoStep step (*screen.song, "Add Clip");
        REQUIRE (phazite::test::addMidiClip (*screen.song, track, { phazite::test::at (0.0), phazite::test::at (4.0) }).isValid());
    }

    phazite::test::dispatchPendingMessages();
    CHECK (screen.shows ("In 1"));
    phazite::setArmed (screen.context, track, false); // which changes nothing of the song
    CHECK (phazite::test::runTimersUntil ([&screen] { return screen.shows ("+ Instrument"); }));
}

TEST_CASE ("A muted track says so under its name in the inspector, one another's solo silences too, and its key is in the title")
{
    Screen screen;
    screen.context.getSongSelection().selectOnly (screen.track (0));
    phazite::test::dispatchPendingMessages();
    auto* key = phazite::test::findAll<phazite::ui::TrackSwitch> (screen.inspector).getFirst();
    REQUIRE (key != nullptr);
    CHECK (key->findParentComponentOfClass<phazite::ui::ViewTitle>() != nullptr);
    CHECK (screen.shows ("Track"));

    const auto says = [&screen] (const juce::String& text) { return phazite::test::runTimersUntil ([&] { return screen.shows (text); }); };
    phazite::toggleMute (screen.context, screen.track (0));
    CHECK (says (juce::String::fromUTF8 ("Track \xc2\xb7 Muted")));
    phazite::toggleMute (screen.context, screen.track (0));
    CHECK (says ("Track"));
    phazite::toggleSolo (screen.context, screen.track (1));
    CHECK (says (juce::String::fromUTF8 ("Track \xc2\xb7 Silent while other tracks are soloed")));
    phazite::toggleSolo (screen.context, screen.track (1));
    CHECK (says ("Track"));

    // Frozen, it says so, and has the snowflake its header has.
    phazite::test::TemporaryFolder temp;
    screen.song->setCacheFolder (temp.folder.getChildFile ("Cache"));
    auto* snowflake = phazite::test::findAll<phazite::ui::FrozenButton> (screen.inspector).getFirst();
    REQUIRE (snowflake != nullptr);
    CHECK_FALSE (snowflake->isVisible());
    phazite::freezeFromFile (*screen.song, screen.track (0), phazite::test::writeSound (temp.folder.getChildFile ("Frozen.wav"), 1.0));
    phazite::test::dispatchPendingMessages();
    CHECK (screen.shows (juce::String::fromUTF8 ("Track \xc2\xb7 Frozen")));
    CHECK (snowflake->isVisible());
    phazite::test::checkChildrenApart (screen.inspector);
    press (*snowflake);
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (snowflake->isVisible());
    CHECK (screen.shows ("Track"));
}

TEST_CASE ("The master selected shows its effects, its volume and its lanes in the inspector, and no command for tracks reaches it")
{
    phazite::test::TestSong song;
    auto& context = song.context;
    phazite::ui::CommandBridge commands { song.commands };
    phazite::ui::Inspector inspector { commands, context };
    phazite::test::TestWindow window { inspector, 300, 900 };
    const auto master = phazite::getMasterTrack (context);
    context.getSongSelection().selectOnly (master);
    phazite::test::dispatchPendingMessages();
    CHECK (inspector.getShown() == juce::String ("Track"));
    REQUIRE (phazite::getSelectedChannel (context).has_value());
    CHECK_FALSE (phazite::getSelectedChannel (context)->isValid()); // the master's, an empty ID
    CHECK (phazite::getShownChannel (context) == std::optional (TrackID()));

    const auto titles = phazite::test::findAll<phazite::ui::ViewTitle> (inspector);
    CHECK (std::any_of (titles.begin(), titles.end(), [] (phazite::ui::ViewTitle* title) { return title->getName() == "Master"; }));
    CHECK (phazite::test::findComponentWithTitle (inspector, "Name") == nullptr); // it isn't renamed

    auto* volume = dynamic_cast<juce::Slider*> (phazite::test::findComponentWithTitle (inspector, "Volume"));
    REQUIRE (volume != nullptr);
    volume->setValue (0.3, juce::sendNotificationSync);
    CHECK (phazite::getMasterVolume (context).getValue() == doctest::Approx (0.3f));

    // Its lanes, from the button under its automation's mode.
    for (auto* button : phazite::test::findAll<juce::TextButton> (inspector))
        if (button->getButtonText() == "Show Volume Lane")
            press (*button);

    phazite::test::dispatchPendingMessages();
    CHECK (phazite::getAutomationLanes (context, master).size() == 1);

    // What acts on the selected tracks is off, as the master is none of the playlist's.
    for (const auto* id : { "track.mute", "track.solo", "track.arm", "track.pin", "track.moveUp", "track.moveDown", "track.groupIntoFolder",
                            "track.ungroup", "track.collapse", "track.freeze", "track.bounceInPlace", "edit.delete", "edit.cut",
                            "edit.copy", "edit.duplicate", "automation.showLanes" })
    {
        CAPTURE (id);
        const auto* command = song.commands.find (id);
        REQUIRE (command != nullptr);
        CHECK_FALSE (phazite::CommandRegistry::isEnabled (*command));
    }

    CHECK (context.getSongSelection().isSelected (master));
}

TEST_CASE ("Several tracks share a page: their volumes and pans change by as much, or are set alike, as one undo step")
{
    Screen screen;
    const auto first = screen.track (0), second = screen.track (1);
    phazite::getVolume (screen.context, first).setValue (phazite::decibelsToFaderPosition (-6.0f));
    screen.song->getHistory().clear();
    auto& selection = screen.context.getSongSelection();
    selection.selectOnly (first);
    selection.add (second);
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.inspector.getShown() == juce::String ("Tracks"));
    CHECK (screen.shows ("2 tracks"));
    CHECK (screen.shows ("Track 1 and Track 2"));
    CHECK (screen.shows ("-6.0 dB to 0.0 dB"));
    phazite::test::checkChildrenApart (screen.inspector);
    const auto volumeOf = [&screen] (TrackID track)
    { return *phazite::getTrackProperty (screen.context, track, phazite::TrackProperty::volume); };
    phazite::test::UndoCheck undo (*screen.song);

    // A step: each as much louder, so that their balance stays.
    undo.check ("a step down", [&] { step (findField (screen, "Volume"), false); });
    CHECK (volumeOf (first) == doctest::Approx (-6.5).epsilon (0.01));
    CHECK (volumeOf (second) == doctest::Approx (-0.5).epsilon (0.02));
    CHECK (phazite::describeUndo (screen.song.get()) == juce::String ("Undo Change Volume"));
    CHECK (undo.getNumSteps() == 1);

    // Dragged, one step however far; typed, both alike.
    undo.check ("a drag",
                [&]
                {
                    auto& field = findField (screen, "Volume");
                    phazite::test::Mouse mouse (field);
                    const auto centre = field.getLocalBounds().getCentre();
                    mouse.press (centre);
                    mouse.dragTo (centre.translated (0, 10));
                    mouse.dragTo (centre.translated (0, 20));
                    mouse.release();
                    phazite::test::dispatchPendingMessages();
                });
    CHECK (undo.getNumSteps() == 2);
    CHECK (volumeOf (second) < -0.5);
    CHECK (volumeOf (second) - volumeOf (first) == doctest::Approx (6.0).epsilon (0.02));
    undo.check ("a volume typed",
                [&]
                {
                    type (findField (screen, "Volume"), "-3 dB");
                    CHECK (screen.shows ("-3.0 dB")); // at once, not as the volumes are read again
                });
    CHECK (volumeOf (first) == doctest::Approx (-3.0).epsilon (0.01));
    CHECK (volumeOf (second) == doctest::Approx (-3.0).epsilon (0.01));
    undo.check ("a pan typed", [&] { type (findField (screen, "Pan"), "30L"); });

    for (const auto track : { first, second })
        CHECK (phazite::getPan (screen.context, track).getValue() == doctest::Approx (-0.3f));

    undo.walkBackAndForth();

    // Their key mutes them all, and other tracks selected are taken by the same page.
    phazite::addTrackCommands (screen.registry, getSelection (screen.context));
    auto* key = dynamic_cast<juce::Button*> (phazite::test::findComponentWithTitle (screen.inspector, "Plays"));
    REQUIRE (key != nullptr);
    CHECK (key->getToggleState());
    press (*key);
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::getMuteSolo (screen.context, first)->muted);
    CHECK (phazite::getMuteSolo (screen.context, second)->muted);
    const auto third = phazite::addTrackAtEnd (*screen.song, false, nullptr);
    juce::Component::unfocusAllComponents(); // a page one of whose fields has the keys is made anew
    phazite::test::dispatchPendingMessages();
    const auto before = holdEverything (screen.inspector);
    selection.selectOnly (second);
    selection.add (third);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.inspector.getShown() == juce::String ("Tracks"));
    CHECK (countMade (before, screen.inspector) == 0); // the same page took them
    checkShownAsNew (screen);
}

TEST_CASE ("Several tracks' volumes show as they are after a value typed and an Undo, keep their balance in a drag past the faders' "
           "end, and turn by the wheel in one undo step")
{
    Screen screen;
    const auto first = screen.track (0), second = screen.track (1);
    phazite::getVolume (screen.context, first).setValue (phazite::decibelsToFaderPosition (-6.0f));
    screen.song->getHistory().clear();
    auto& selection = screen.context.getSongSelection();
    selection.selectOnly (first);
    selection.add (second);
    phazite::test::dispatchPendingMessages();
    // What the field says, by the inspector's next tick.
    const auto says = [&screen] (const char* text)
    {
        return phazite::test::runTimersUntil (
            [&]
            {
                auto& field = findField (screen, "Volume");
                return field.getTextFromValue (field.getValue()) == text;
            });
    };
    const auto volumeOf = [&screen] (TrackID track)
    { return *phazite::getTrackProperty (screen.context, track, phazite::TrackProperty::volume); };
    REQUIRE (says ("-6.0 dB to 0.0 dB"));

    // Typed with the keys in the field, which it keeps; and taken back.
    findField (screen, "Volume").grabKeyboardFocus();
    type (findField (screen, "Volume"), "-3 dB");
    CHECK (says ("-3.0 dB"));
    phazite::undo (*screen.song);
    phazite::test::dispatchPendingMessages();
    CHECK (says ("-6.0 dB to 0.0 dB"));

    // Dragged far past the end of the louder one's fader: both stop as that one is there, and come down as far apart as they
    // were (the drag turns at the end, as every control's does); one step, taken back whole.
    {
        auto& field = findField (screen, "Volume");
        phazite::test::Mouse mouse (field);
        const auto centre = field.getLocalBounds().getCentre();
        mouse.press (centre);
        mouse.dragTo (centre.translated (0, -100));
        mouse.dragTo (centre.translated (0, -400));
        CHECK (volumeOf (second) == doctest::Approx (6.0).epsilon (0.01));
        CHECK (volumeOf (first) == doctest::Approx (0.0).epsilon (0.01));
        mouse.dragTo (centre.translated (0, -300));
        mouse.release();
        phazite::test::dispatchPendingMessages();
        CHECK (volumeOf (second) < 5.0);
        CHECK (volumeOf (second) - volumeOf (first) == doctest::Approx (6.0).epsilon (0.01));
        phazite::undo (*screen.song);
        phazite::test::dispatchPendingMessages();
        CHECK (says ("-6.0 dB to 0.0 dB"));
    }

    // Three notches of the wheel: one step.
    phazite::test::UndoCheck undo (*screen.song);
    undo.check ("a turn of the wheel",
                [&]
                {
                    auto& field = findField (screen, "Volume");
                    phazite::test::Mouse mouse (field);

                    for (int i = 0; i < 3; ++i)
                    {
                        mouse.wheel (field.getLocalBounds().getCentre(), -(float) phazite::ui::wheelNotch);
                        phazite::test::dispatchPendingMessages();
                    }

                    phazite::ui::WheelBurst::endAll();
                });
    CHECK (volumeOf (first) == doctest::Approx (-7.5).epsilon (0.01));
    CHECK (volumeOf (second) == doctest::Approx (-1.5).epsilon (0.01));
    CHECK (undo.getNumSteps() == 1);

    // A silent track among them stays silent and keeps none of them from going down; typed, all are heard alike.
    phazite::getVolume (screen.context, second).setValue (0.0f);
    phazite::test::dispatchPendingMessages();
    CHECK (says ("-7.5 dB"));
    step (findField (screen, "Volume"), false);
    CHECK (volumeOf (first) == doctest::Approx (-8.0).epsilon (0.01));
    CHECK (volumeOf (second) <= phazite::LevelSource::silenceDb);
    type (findField (screen, "Volume"), "-10 dB");
    CHECK (volumeOf (first) == doctest::Approx (-10.0).epsilon (0.01));
    CHECK (volumeOf (second) == doctest::Approx (-10.0).epsilon (0.01));
}

TEST_CASE ("An audio clip's fades are typed in the inspector, as its gain is, and a clip says how many others play what it plays")
{
    phazite::test::TestSong song;
    auto& context = song.context;
    phazite::ui::CommandBridge commands { song.commands };
    phazite::ui::Inspector inspector { commands, context };
    phazite::test::TestWindow window { inspector, 300, 900 };
    const auto file = phazite::test::writeSound (song.getSoundsFolder().getChildFile ("Tone.wav"), 4.0);
    const auto clips = phazite::importFiles (context, { file.getFullPathName() }, song.firstTrack, BeatPosition());
    REQUIRE (clips.size() == 1);
    context.getSongSelection().selectOnly (clips[0]);
    phazite::test::dispatchPendingMessages();
    REQUIRE (inspector.getShown() == juce::String ("Clip"));

    const auto field = [&inspector] (const char* title)
    {
        auto* found = dynamic_cast<juce::Slider*> (phazite::test::findComponentWithTitle (inspector, title));
        REQUIRE (found != nullptr);
        return found;
    };
    const auto text = [] (juce::Slider& slider) { return slider.getTextFromValue (slider.getValue()); };
    CHECK (text (*field ("Fade in")) == "0 ms");
    type (*field ("Fade in"), "250");
    CHECK (phazite::getClipFadeSeconds (context, clips[0], true) == doctest::Approx (0.25));
    CHECK (text (*field ("Fade in")) == "250 ms");
    type (*field ("Fade out"), "1.5 s");
    CHECK (phazite::getClipFadeSeconds (context, clips[0], false) == doctest::Approx (1.5));
    CHECK (text (*field ("Fade out")) == "1.50 s");

    // Alone, it is no alias, and has no row for that; copied as one, it says how many others there are, and Make Unique makes
    // it its own.
    const auto labelled = [&inspector] (const juce::String& said)
    {
        const auto labels = phazite::test::findAll<juce::Label> (inspector);
        return std::any_of (labels.begin(), labels.end(),
                            [&said] (juce::Label* label) { return label->isVisible() && label->getText() == said; });
    };
    CHECK_FALSE (labelled ("Aliases"));
    const auto midi = phazite::addMidiClipAt (context, phazite::addTrackAtEnd (*findSong (context), false, nullptr), BeatPosition());
    const auto aliases = phazite::copyClips (context, { midi }, true);
    REQUIRE (aliases.size() == 1);
    context.getSongSelection().selectOnly (midi);
    phazite::test::dispatchPendingMessages();
    CHECK (labelled ("Aliases"));
    CHECK (labelled ("1 other"));
    context.getSongSelection().add (aliases[0]);
    phazite::test::dispatchPendingMessages();
    CHECK (labelled ("only these"));

    for (auto* button : phazite::test::findAll<juce::TextButton> (inspector))
        if (button->getButtonText() == "Make Unique" && button->isVisible())
            press (*button);

    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (phazite::getClip (context, midi)->linked);
    CHECK_FALSE (labelled ("Aliases"));
}

TEST_CASE ("Whether notes glide shows and switches in the inspector, as the piano roll's menu of a note switches it")
{
    phazite::test::TestSong song;
    auto& context = song.context;
    phazite::addNoteCommands (song.commands, context, [] (phazite::BeatPosition)
                              { return phazite::BeatDuration::fromBeats (0.25); }); // as the piano roll adds them
    phazite::ui::CommandBridge commands { song.commands };
    phazite::ui::Inspector inspector { commands, context };
    phazite::test::TestWindow window { inspector, 300, 900 };
    const auto clip = phazite::addMidiClipAt (context, song.firstTrack, BeatPosition());
    const auto note = phazite::addNote (context, clip, 60, BeatPosition(), phazite::BeatDuration::fromBeats (1.0), 64);
    const auto other = phazite::addNote (context, clip, 64, BeatPosition(), phazite::BeatDuration::fromBeats (1.0), 64);
    auto& selection = context.getSongSelection();
    selection.setNoteClips ({ clip });
    selection.selectNotes ({ note });
    phazite::test::dispatchPendingMessages();
    REQUIRE (inspector.getShown() == juce::String ("Note"));

    const auto button = [&inspector] (const char* name)
    {
        for (auto* each : phazite::test::findAll<juce::TextButton> (inspector))
            if (each->getButtonText() == name)
                return each;

        FAIL ("no button " << name);
        return static_cast<juce::TextButton*> (nullptr);
    };
    CHECK_FALSE (button ("Slide")->getToggleState());
    press (*button ("Slide"));
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::getNote (context, note)->slide);
    CHECK (button ("Slide")->getToggleState());
    CHECK_FALSE (button ("Portamento")->getToggleState());

    // With a note that doesn't, it isn't lit: not every one of them slides.
    selection.selectNotes ({ note, other });
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (button ("Slide")->getToggleState());
}

TEST_CASE ("The rows' names stand beside their controls, or over them in a panel too narrow for that, and nothing runs into anything")
{
    Screen screen;
    screen.context.getSongSelection().selectOnly (screen.track (0));
    phazite::test::dispatchPendingMessages();
    const auto placeOf = [&screen] (juce::Component* component)
    {
        REQUIRE (component != nullptr);
        return screen.inspector.getLocalArea (component, component->getLocalBounds());
    };

    for (const auto width : { 420, 300, 260, 180 })
    {
        CAPTURE (width);
        screen.inspector.setBounds (0, 0, width, 900);
        const auto name = placeOf (findRowName (screen, "Automation"));
        const auto control = placeOf (phazite::test::findComponentWithTitle (screen.inspector, "Automation mode"));

        if (width >= 260) // the panel's width as the window opens
        {
            CHECK (name.getRight() <= control.getX());
            CHECK (std::abs (name.getCentreY() - control.getCentreY()) <= 1);
        }
        else
        {
            CHECK (name.getBottom() <= control.getY());
        }

        CHECK (control.getRight() <= width);
        phazite::test::checkChildrenApart (screen.inspector);
    }
}

TEST_CASE ("The name stays where it is as a click on it opens its field, and its field shows only then")
{
    phazite::ui::LookAndFeel lookAndFeel;
    Screen screen;
    screen.window.setLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [&screen] { screen.window.setLookAndFeel (nullptr); } };
    screen.window.sendLookAndFeelChange();
    phazite::setTrackName (*screen.song, screen.track (0), "Hill");
    screen.context.getSongSelection().selectOnly (screen.track (0));
    phazite::test::dispatchPendingMessages();
    auto* name = dynamic_cast<juce::TextEditor*> (phazite::test::findComponentWithTitle (screen.inspector, "Name"));
    REQUIRE (name != nullptr);

    // Where the words' ink is: the leftmost and the topmost pixel near the text's colour, right of the mark.
    const auto findInk = [&]
    {
        const auto image = screen.inspector.createComponentSnapshot (screen.inspector.getTitleRow(), true, 2.0f, juce::SoftwareImageType());
        const auto text = lookAndFeel.getPalette().text;
        juce::Point<int> found { image.getWidth(), image.getHeight() };

        for (int y = 0; y < image.getHeight(); ++y)
            for (int x = 40; x < 160; ++x)
                if (const auto pixel = image.getPixelAt (x, y);
                    std::abs (pixel.getPerceivedBrightness() - text.getPerceivedBrightness()) < 0.08f)
                    found = { std::min (found.x, x), std::min (found.y, y) };

        return found;
    };

    // Under the pointer, a field's box round it says that a click types there; gone as the pointer leaves.
    const auto paintTitle = [&screen] { return screen.inspector.createComponentSnapshot (screen.inspector.getTitleRow()); };
    const auto plain = paintTitle();
    phazite::test::Mouse mouse (*name);
    mouse.moveTo (name->getLocalBounds().getCentre());
    CHECK_FALSE (isSamePicture (paintTitle(), plain));
    mouse.moveTo ({ 20, 600 });
    CHECK (isSamePicture (paintTitle(), plain));

    const auto atRest = findInk();
    REQUIRE (atRest.x < 160);
    mouse.click (name->getLocalBounds().getCentre());
    REQUIRE (name->hasKeyboardFocus (false));
    name->setHighlightedRegion ({}); // neither the wash of what is selected nor the caret is the words
    name->setCaretVisible (false);
    const auto typing = findInk();
    CHECK (std::abs (typing.x - atRest.x) <= 2); // at twice the size
    CHECK (std::abs (typing.y - atRest.y) <= 2);
}
