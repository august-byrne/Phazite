// SPDX-License-Identifier: AGPL-3.0-or-later
// Routing (src/model/mixer/MixerModel.h, internal/SoundLoops.h; src/ui/mixer/RoutingMenus.h): a send from any channel to any
// other, chosen from either end; where a channel's sound goes, the master, a bus, a track or nowhere; no sound that comes back
// to where it began; what a solo keeps heard; a device's sidechain by its ID, as its menu picks it; each channel's CPU load;
// what links the channels; the menus that choose all this, and a strip's send knobs and output button.
#include "SongCheck.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestSong.h"
#include "TestTracks.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "devices/dynamics/Compressor.h"
#include "model/arrangement/PlaylistValues.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/internal/Automation.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SendsValue.h"
#include "model/base/internal/SongValues.h"
#include "model/base/internal/TracksValue.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/internal/DrumKit.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/mixer/internal/SoundLoops.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/versions/internal/ApplySong.h"
#include "player/mixer/PlayedLevels.h"
#include "player/transport/RecordingModel.h"
#include "ui/devices/SidechainMenus.h"
#include "ui/input/CommandBridge.h"
#include "ui/mixer/ChannelStrip.h"
#include "ui/mixer/RoutingMenus.h"
#include "ui/mixer/StripRows.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>
#include <functional>
#include <set>
#include <utility>
#include <vector>

namespace
{
// An open project with Kick, Bass and Keys, a bus folder Drums around Kick, and two tracks to send to, Reverb and Delay.
struct Mix
{
    Mix()
    {
        auto& s = *song;
        const auto tracks = phazite::ensureTracks (s, 3);
        kick = tracks[0];
        bass = tracks[1];
        keys = tracks[2];
        phazite::setTrackName (s, kick, "Kick");
        phazite::setTrackName (s, bass, "Bass");
        phazite::setTrackName (s, keys, "Keys");

        drums = phazite::groupIntoFolder (s, { kick }, nullptr);
        REQUIRE (drums.isValid());
        phazite::setTrackName (s, drums, "Drums");

        reverb = phazite::test::addTrackNamed (s, "Reverb");
        delay = phazite::test::addTrackNamed (s, "Delay");

        // A compressor on the bass, which can listen to the kick.
        compressor = addCompressor (bass);

        s.getHistory().clear();
        setSong (context, song.get());
    }

    ~Mix() { setSong (context, nullptr); }

    juce::String describeUndo() const { return phazite::describeUndo (song.get()); }

    phazite::DeviceID addCompressor (phazite::TrackID track)
    {
        const auto added = phazite::test::addOwnDevice (*song, track, phazite::devices::Compressor::typeID);
        REQUIRE (added.isValid());
        return added;
    }

    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::TrackID kick, bass, keys, reverb, delay, drums;
    phazite::DeviceID compressor;
};

juce::StringArray namesOf (const std::vector<phazite::OutputChoice>& choices)
{
    juce::StringArray names;

    for (const auto& choice : choices)
        names.add (choice.name + (choice.chosen ? "*" : ""));

    return names;
}

// A connection's choices, each connected one with a star.
juce::StringArray namesOf (const std::vector<phazite::ConnectionChoice>& choices)
{
    juce::StringArray names;

    for (const auto& choice : choices)
        names.add (choice.name + (choice.connected ? "*" : ""));

    return names;
}

// The choices greyed, each with why: "Kick (its sound goes into Drums)".
template <typename Choice>
juce::StringArray whyNotsOf (const std::vector<Choice>& choices)
{
    juce::StringArray names;

    for (const auto& choice : choices)
        if (choice.whyNot.isNotEmpty())
            names.add (choice.name + " (" + choice.whyNot + ")");

    return names;
}

// A menu's items but its separators and headers, and the one of a text (the start of it): nullptr for none.
std::vector<juce::PopupMenu::Item> itemsOf (const juce::PopupMenu& menu)
{
    std::vector<juce::PopupMenu::Item> items;

    for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
        if (! it.getItem().isSeparator && ! it.getItem().isSectionHeader)
            items.push_back (it.getItem());

    return items;
}

const juce::PopupMenu::Item* findItem (const std::vector<juce::PopupMenu::Item>& items, const juce::String& text)
{
    for (const auto& item : items)
        if (item.text.startsWith (text))
            return &item;

    return nullptr;
}

juce::StringArray textsOf (const std::vector<juce::PopupMenu::Item>& items)
{
    juce::StringArray texts;

    for (const auto& item : items)
        texts.add (item.text + (item.isTicked ? "*" : "") + (item.isEnabled ? "" : " -"));

    return texts;
}

phazite::DeviceType findType (const phazite::ProjectContext& context, const char* typeID)
{
    for (const auto& type : phazite::getDeviceTypes (context))
        if (type.identity.identifier == juce::String (typeID))
            return type;

    FAIL ("no device of type " << typeID);
    return {};
}
} // namespace

TEST_CASE ("A channel can send to any track or bus but itself, those sent to already first, as one undo step, once to each")
{
    Mix mix;
    phazite::test::UndoCheck undo (*mix.song);
    const auto choices = [&mix] (phazite::TrackID from) { return namesOf (phazite::getSendChoices (mix.context, from)); };

    // Nothing sent anywhere: every other track and bus, in the song's order.
    CHECK (choices (mix.keys) == juce::StringArray { "Drums", "Kick", "Bass", "Reverb", "Delay" });
    CHECK (choices (mix.drums) == juce::StringArray { "Kick", "Bass", "Keys", "Reverb", "Delay" });
    CHECK (whyNotsOf (phazite::getSendChoices (mix.context, mix.drums)) == juce::StringArray { "Kick (its sound goes into Drums)" });

    undo.check ("Add Send", [&mix] { phazite::addSendTo (mix.context, mix.keys, mix.reverb); });
    REQUIRE (phazite::getSends (*mix.song, mix.keys).size() == 1);
    const auto send = phazite::getSends (mix.context, mix.keys).front();
    CHECK (send.to == mix.reverb);
    CHECK (send.name == juce::String ("Reverb"));
    CHECK_FALSE (send.preFader);
    CHECK (phazite::getSendLevel (*mix.song, send.id) == doctest::Approx (-6.0f));
    CHECK (mix.describeUndo() == juce::String ("Undo Add Send"));

    // Sent to by one, it comes first for the others; chosen again, no second send.
    CHECK (choices (mix.bass) == juce::StringArray { "Reverb", "Drums", "Kick", "Keys", "Delay" });
    CHECK (choices (mix.keys) == juce::StringArray { "Reverb*", "Drums", "Kick", "Bass", "Delay" });
    const auto steps = undo.getNumSteps();
    undo.check ("Add Send", [&mix] { phazite::addSendTo (mix.context, mix.keys, mix.reverb); });
    CHECK (undo.getNumSteps() == steps);

    // The reverb's sound can't go back into the keys, by a send or an output; nor by way of the delay.
    CHECK (whyNotsOf (phazite::getSendChoices (mix.context, mix.reverb)) == juce::StringArray { "Keys (its sound goes into Reverb)" });
    CHECK (whyNotsOf (phazite::getOutputChoices (mix.context, mix.reverb)) == juce::StringArray { "Keys (its sound goes into Reverb)" });
    undo.check ("refused", [&mix] { phazite::addSendTo (mix.context, mix.reverb, mix.keys); });
    CHECK (phazite::getSends (*mix.song, mix.reverb).empty());
    undo.check ("Add Send", [&mix] { phazite::addSendTo (mix.context, mix.reverb, mix.delay); });
    CHECK (whyNotsOf (phazite::getSendChoices (mix.context, mix.delay))
           == juce::StringArray { "Reverb (its sound goes into Delay)", "Keys (its sound goes into Delay)" });

    // Into a bus, and into a track in it.
    undo.check ("Add Send", [&mix] { phazite::addSendTo (mix.context, mix.keys, mix.drums); });
    undo.check ("Add Send", [&mix] { phazite::addSendTo (mix.context, mix.bass, mix.kick); });
    CHECK (phazite::feeds (mix.context, mix.keys, mix.drums));
    CHECK (phazite::feeds (mix.context, mix.bass, mix.kick));

    // A plain folder has no sound to send, and none can be sent to it: the send into the bus goes as it is made plain.
    undo.check ("Plain Folder", [&mix] { phazite::setMixedAsBus (mix.context, mix.drums, false); });
    CHECK (phazite::getSendChoices (mix.context, mix.drums).empty());
    CHECK_FALSE (choices (mix.bass).contains ("Drums"));
    CHECK (phazite::getSends (*mix.song, mix.keys).size() == 1);
    CHECK (phazite::getSends (*mix.song, mix.bass).size() == 1); // into Kick, a track, still
    CHECK_FALSE (phazite::addSend (*mix.song, mix.keys, mix.drums, false).isValid());
    CHECK_FALSE (phazite::addSend (*mix.song, mix.drums, mix.reverb, false).isValid());
    phazite::undo (*mix.song);
    CHECK (phazite::getSends (*mix.song, mix.keys).size() == 2);
    phazite::redo (*mix.song);
    phazite::test::checkSong (*mix.song);

    undo.walkBackAndForth();
}

TEST_CASE ("Whom a channel can take in, from its own end: each other one, those that come in ticked, with why not one its sound goes into")
{
    Mix mix;
    phazite::test::UndoCheck undo (*mix.song);
    const auto choices = [&mix] (phazite::TrackID to) { return namesOf (phazite::getSourceChoices (mix.context, to)); };
    CHECK (choices (mix.reverb) == juce::StringArray { "Drums", "Kick", "Bass", "Keys", "Delay" });

    undo.check ("Add Send", [&mix] { phazite::addSendTo (mix.context, mix.keys, mix.reverb); });
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.bass, mix.reverb); });
    CHECK (choices (mix.reverb) == juce::StringArray { "Drums", "Kick", "Bass*", "Keys*", "Delay" });
    CHECK (whyNotsOf (phazite::getSourceChoices (mix.context, mix.reverb))
           == juce::StringArray { "Bass (it plays into Reverb by its output)" });
    CHECK (whyNotsOf (phazite::getSourceChoices (mix.context, mix.keys)) == juce::StringArray { "Reverb (its sound comes from Keys)" });

    // A bus's own track comes in by its output.
    CHECK (choices (mix.drums) == juce::StringArray { "Kick*", "Bass", "Keys", "Reverb", "Delay" });
    CHECK (whyNotsOf (phazite::getSourceChoices (mix.context, mix.drums))
           == juce::StringArray { "Kick (it plays into Drums by its output)" });

    // By its output and a send at once: the send can be taken away.
    undo.check ("Add Send", [&mix] { phazite::addSendTo (mix.context, mix.bass, mix.reverb); });
    CHECK (whyNotsOf (phazite::getSourceChoices (mix.context, mix.reverb)).isEmpty());
    phazite::test::checkSong (*mix.song);
    undo.walkBackAndForth();
}

TEST_CASE ("No output: the channel stays where it is, plays nowhere of its own, and goes back to where it was or anywhere else")
{
    Mix mix;
    phazite::test::UndoCheck undo (*mix.song);
    auto& song = *mix.song;
    const auto choicesOf = [&mix] (phazite::TrackID id) { return namesOf (phazite::getOutputChoices (mix.context, id)); };
    undo.check ("Add Send", [&mix] { phazite::addSendTo (mix.context, mix.kick, mix.reverb); });

    // Kick, in the Drums bus.
    undo.check ("Change Output", [&mix] { phazite::setNoOutput (mix.context, mix.kick); });
    CHECK (mix.describeUndo() == juce::String ("Undo Change Output"));
    CHECK (phazite::getParentFolder (song, mix.kick) == mix.drums);
    CHECK_FALSE (phazite::getOutput (song, mix.kick).isValid());
    CHECK_FALSE (phazite::feeds (mix.context, mix.kick, mix.drums));
    CHECK (phazite::feeds (mix.context, mix.kick, mix.reverb));
    CHECK_FALSE (phazite::getChannel (mix.context, mix.kick)->hasOutput);
    CHECK (phazite::getChannel (mix.context, mix.kick)->output.isEmpty());
    CHECK (choicesOf (mix.kick) == juce::StringArray { "Master", "Drums", "Bass", "Keys", "Reverb", "Delay", "No Output*" });
    const auto connections = phazite::getConnections (mix.context);
    CHECK (std::none_of (connections.begin(), connections.end(),
                         [&mix] (const auto& each) { return each.from == mix.kick && each.kind == phazite::Connection::Kind::output; }));

    // Chosen again, nothing.
    const auto steps = undo.getNumSteps();
    undo.check ("Change Output", [&mix] { phazite::setNoOutput (mix.context, mix.kick); });
    CHECK (undo.getNumSteps() == steps);

    // Its bus can send it its own sound back now: none of it comes out by the bus.
    CHECK (phazite::getWhyNotSend (song, mix.drums, mix.kick).isEmpty());

    // Back into its bus; none again, then the master, which takes it out of the bus; none, then a track.
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.kick, mix.drums); });
    CHECK (phazite::getOutput (song, mix.kick) == mix.drums);
    CHECK (phazite::getChannel (mix.context, mix.kick)->hasOutput);
    undo.check ("Change Output", [&mix] { phazite::setNoOutput (mix.context, mix.kick); });
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.kick, {}); });
    CHECK_FALSE (phazite::getParentFolder (song, mix.kick).isValid());
    CHECK (phazite::getChannel (mix.context, mix.kick)->hasOutput);
    CHECK (choicesOf (mix.kick)[0] == "Master*");
    undo.check ("Change Output", [&mix] { phazite::setNoOutput (mix.context, mix.kick); });
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.kick, mix.keys); });
    CHECK (phazite::getOutput (song, mix.kick) == mix.keys);
    CHECK (phazite::getChannel (mix.context, mix.kick)->hasOutput);

    // From a track, none takes the output away; a duplicate has none either.
    undo.check ("Change Output", [&mix] { phazite::setNoOutput (mix.context, mix.kick); });
    std::vector<phazite::TrackID> copies;
    undo.checkSeveral ("Duplicate", [&] { copies = phazite::duplicateTracks (song, { mix.kick }, nullptr); });
    REQUIRE (copies.size() == 1);
    CHECK (phazite::hasNoOutput (song, copies[0]));

    // A bus can have none; made plain, it has no sound to say so of. And a track grouped into a new bus plays into it.
    undo.check ("Change Output", [&mix] { phazite::setNoOutput (mix.context, mix.drums); });
    CHECK (phazite::hasNoOutput (song, mix.drums));
    undo.check ("Plain Folder", [&mix] { phazite::setMixedAsBus (mix.context, mix.drums, false); });
    CHECK_FALSE (phazite::hasNoOutput (song, mix.drums));
    phazite::TrackID bus;
    undo.checkSeveral ("Group", [&] { bus = phazite::groupIntoFolder (song, { mix.kick }, nullptr); });
    CHECK (phazite::getOutput (song, mix.kick) == bus);
    phazite::test::checkSong (song);
    undo.walkBackAndForth();
}

TEST_CASE ("Where a channel's sound goes: the master, a bus, which the track goes into as a folder, or a track, from where it is")
{
    Mix mix;
    phazite::test::UndoCheck undo (*mix.song);
    const auto choicesOf = [&mix] (phazite::TrackID id) { return namesOf (phazite::getOutputChoices (mix.context, id)); };
    const auto outputOf = [&mix] (phazite::TrackID id) { return phazite::getChannel (mix.context, id)->output; };

    // The master, the buses, every track, then none; and a track inside a bus can't take the bus's sound.
    CHECK (choicesOf (mix.bass) == juce::StringArray { "Master*", "Drums", "Kick", "Keys", "Reverb", "Delay", "No Output" });
    CHECK (choicesOf (mix.kick) == juce::StringArray { "Master", "Drums*", "Bass", "Keys", "Reverb", "Delay", "No Output" });
    CHECK (choicesOf (mix.drums) == juce::StringArray { "Master*", "Kick", "Bass", "Keys", "Reverb", "Delay", "No Output" });
    CHECK (whyNotsOf (phazite::getOutputChoices (mix.context, mix.drums)) == juce::StringArray { "Kick (its sound goes into Drums)" });
    CHECK (whyNotsOf (phazite::getOutputChoices (mix.context, mix.bass)).isEmpty());
    CHECK (phazite::canChooseOutput (mix.context, mix.bass));

    // Into a bus: into its folder.
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.bass, mix.drums); });
    CHECK (phazite::getParentFolder (*mix.song, mix.bass) == mix.drums);
    CHECK (mix.describeUndo() == juce::String ("Undo Change Output"));
    CHECK (outputOf (mix.bass) == juce::String ("Drums"));

    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.bass, {}); });
    CHECK_FALSE (phazite::getParentFolder (*mix.song, mix.bass).isValid());
    CHECK (outputOf (mix.bass).isEmpty());

    // Choosing what is chosen already changes nothing.
    const auto steps = undo.getNumSteps();
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.bass, {}); });
    CHECK (undo.getNumSteps() == steps);

    // Into a track: its saved output, where it is; the track says what comes into it, and can't play back into the bass.
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.bass, mix.keys); });
    CHECK_FALSE (phazite::getParentFolder (*mix.song, mix.bass).isValid());
    CHECK (phazite::getOutput (*mix.song, mix.bass) == mix.keys);
    CHECK (outputOf (mix.bass) == juce::String ("Keys"));
    REQUIRE (phazite::getFeeders (mix.context, mix.keys).size() == 1);
    CHECK (phazite::getFeeders (mix.context, mix.keys)[0].from == mix.bass);
    CHECK (choicesOf (mix.bass) == juce::StringArray { "Master", "Drums", "Kick", "Keys*", "Reverb", "Delay", "No Output" });
    CHECK (whyNotsOf (phazite::getOutputChoices (mix.context, mix.keys)) == juce::StringArray { "Bass (its sound goes into Keys)" });
    undo.check ("refused", [&mix] { phazite::setOutput (mix.context, mix.keys, mix.bass); });
    CHECK_FALSE (phazite::getOutput (*mix.song, mix.keys).isValid());
    CHECK_FALSE (phazite::setSavedOutput (*mix.song, mix.keys, mix.bass));
    CHECK_FALSE (phazite::setSavedOutput (*mix.song, mix.keys, mix.keys));

    // A track in a bus into another track: it stays in the bus's folder, its sound into the track; back into its bus, the
    // saved output goes.
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.kick, mix.keys); });
    CHECK (phazite::getParentFolder (*mix.song, mix.kick) == mix.drums);
    CHECK (phazite::getOutput (*mix.song, mix.kick) == mix.keys);
    CHECK (phazite::getFeeders (mix.context, mix.keys).size() == 2);
    CHECK_FALSE (phazite::feeds (mix.context, mix.kick, mix.drums));
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.kick, mix.drums); });
    CHECK (phazite::getOutput (*mix.song, mix.kick) == mix.drums);
    CHECK (phazite::getParentFolder (*mix.song, mix.kick) == mix.drums);

    // A plain folder isn't a bus: not among the choices, and choosing it changes nothing.
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.bass, {}); });
    undo.check ("Plain Folder", [&mix] { phazite::setMixedAsBus (mix.context, mix.drums, false); });
    CHECK (choicesOf (mix.bass) == juce::StringArray { "Master*", "Kick", "Keys", "Reverb", "Delay", "No Output" });
    phazite::setOutput (mix.context, mix.bass, mix.drums);
    CHECK_FALSE (phazite::getParentFolder (*mix.song, mix.bass).isValid());

    undo.walkBackAndForth();
}

TEST_CASE ("A saved output goes with the channel it names, and with a bus made plain; a duplicate keeps it, and copies it to a copy")
{
    Mix mix;
    phazite::test::UndoCheck undo (*mix.song);
    auto& song = *mix.song;

    // Bass into Keys, the reverb into Drums from where it is (a saved output, as a file can hold one: the menu moves it in).
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.bass, mix.keys); });
    undo.check ("Change Output",
                [&]
                {
                    const phazite::UndoStep step (song, "Change Output");
                    REQUIRE (phazite::setSavedOutput (song, mix.reverb, mix.drums));
                });

    // Duplicated alone, the bass's copy plays into Keys too; duplicated with Keys, into the copy of Keys.
    std::vector<phazite::TrackID> copies;
    undo.checkSeveral ("Duplicate", [&] { copies = phazite::duplicateTracks (song, { mix.bass }, nullptr); });
    REQUIRE (copies.size() == 1);
    CHECK (phazite::getOutput (song, copies[0]) == mix.keys);
    undo.checkSeveral ("Duplicate", [&] { copies = phazite::duplicateTracks (song, { mix.bass, mix.keys }, nullptr); });
    REQUIRE (copies.size() == 2);
    CHECK (phazite::getOutput (song, copies[0]) == copies[1]);
    CHECK (phazite::getOutput (song, mix.bass) == mix.keys);

    // Drums made plain: what played into it goes to the master, and its sends go.
    phazite::addSendTo (mix.context, mix.drums, mix.delay);
    REQUIRE (phazite::getSends (song, mix.drums).size() == 1);
    undo.check ("Plain Folder", [&mix] { phazite::setMixedAsBus (mix.context, mix.drums, false); });
    CHECK_FALSE (phazite::getOutput (song, mix.reverb).isValid());
    CHECK (phazite::getSends (song, mix.drums).empty());
    phazite::undo (song);
    CHECK (phazite::getOutput (song, mix.reverb) == mix.drums);
    CHECK (phazite::getSends (song, mix.drums).size() == 1);

    // Keys deleted: what played into it goes where it is.
    undo.checkSeveral ("Delete", [&] { phazite::deleteTracks (song, { mix.keys }, nullptr); });
    CHECK_FALSE (phazite::getOutput (song, mix.bass).isValid());
    CHECK (phazite::getOutput (song, copies[0]) == copies[1]);

    // Drums deleted: the reverb plays to the master.
    undo.checkSeveral ("Delete", [&] { phazite::deleteTracks (song, { mix.drums }, nullptr); });
    CHECK_FALSE (phazite::getOutput (song, mix.reverb).isValid());

    undo.walkBackAndForth();
}

TEST_CASE ("A sender duplicated together with what it sends to sends its copy to that one's copy, at its level, in the one step")
{
    Mix mix;
    auto& song = *mix.song;
    phazite::addSendTo (mix.context, mix.keys, mix.reverb);
    phazite::addSendTo (mix.context, mix.keys, mix.delay);
    phazite::addSendTo (mix.context, mix.reverb, mix.delay);
    const auto original = phazite::getSends (song, mix.keys);
    REQUIRE (original.size() == 2);

    {
        const phazite::UndoStep step (song, "Level");
        phazite::setSendLevel (song, original[0], -3.0f);
        phazite::setPreFader (song, original[0], true);
    }

    phazite::test::UndoCheck undo (song);
    std::vector<phazite::TrackID> copies;

    // Selected apart, in either order: Keys' copy into the reverb's copy, and both into the one delay, which wasn't copied.
    for (const auto& together : { std::vector { mix.keys, mix.reverb }, std::vector { mix.reverb, mix.keys } })
    {
        undo.checkSeveral ("Duplicate", [&] { copies = phazite::duplicateTracks (song, together, nullptr); });
        REQUIRE (copies.size() == 2);
        const auto keysFirst = together.front() == mix.keys;
        const auto keys = copies[keysFirst ? 0 : 1], reverb = copies[keysFirst ? 1 : 0];
        const auto sends = phazite::getSendValues (song, keys);
        REQUIRE (sends.size() == 2);
        CHECK (sends[0].to == reverb);
        CHECK (sends[0].level == doctest::Approx (-3.0f));
        CHECK (sends[0].preFader);
        CHECK (sends[1].to == mix.delay);
        const auto fromReverb = phazite::getSendValues (song, reverb);
        REQUIRE (fromReverb.size() == 1);
        CHECK (fromReverb[0].to == mix.delay);
    }

    CHECK (phazite::getSendTarget (song, original[0]) == mix.reverb);
    phazite::test::checkSong (song);
    undo.walkBackAndForth();
}

TEST_CASE ("No sound comes back to where it began: a folder moved, a send and a sidechain that would close a loop")
{
    Mix mix;
    phazite::test::UndoCheck undo (*mix.song);
    auto& song = *mix.song;

    // Drums into Keys; then Keys moved into Drums would play into Drums, which plays into Keys: Drums's saved output goes, in
    // the same step.
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.drums, mix.keys); });
    REQUIRE (phazite::getOutput (song, mix.drums) == mix.keys);
    undo.checkSeveral ("Move", [&] { phazite::moveTrackIntoFolder (song, mix.keys, mix.drums); });
    CHECK (phazite::getOutput (song, mix.keys) == mix.drums);
    CHECK_FALSE (phazite::getOutput (song, mix.drums).isValid());
    phazite::undo (song);
    CHECK (phazite::getOutput (song, mix.drums) == mix.keys);
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.drums, {}); });

    // The reverb into Kick, which plays into Drums: Drums can't send to the reverb; and the other way round, with Drums sending
    // to the reverb, the reverb can't play into Kick.
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.reverb, mix.kick); });
    CHECK_FALSE (phazite::addSend (song, mix.drums, mix.reverb, false).isValid()); // refused before it writes anything
    CHECK (whyNotsOf (phazite::getSendChoices (mix.context, mix.drums))
           == juce::StringArray { "Kick (its sound goes into Drums)", "Reverb (its sound goes into Drums)" });
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.reverb, {}); });
    undo.check ("Add Send", [&mix] { phazite::addSendTo (mix.context, mix.drums, mix.reverb); });
    REQUIRE (phazite::getSends (song, mix.drums).size() == 1);
    CHECK (whyNotsOf (phazite::getOutputChoices (mix.context, mix.reverb))
           == juce::StringArray { "Drums (its sound goes into Reverb)", "Kick (its sound goes into Reverb)" });
    undo.check ("refused", [&mix] { phazite::setOutput (mix.context, mix.reverb, mix.kick); });
    CHECK_FALSE (phazite::getOutput (song, mix.reverb).isValid());

    // The reverb moved into Drums, which sends to it, would play into what feeds it: the send goes, in the same step, with its
    // automation, and comes back with its Undo.
    const auto level = phazite::ParameterRef { phazite::getSends (song, mix.drums)[0], phazite::schema::sendLevelParameter };
    undo.check ("Add Point",
                [&]
                {
                    const phazite::UndoStep step (song, "Add Point");
                    phazite::addPoint (song, level, { phazite::BeatPosition(), 0.5f });
                });
    undo.checkSeveral ("Move", [&] { phazite::moveTrackIntoFolder (song, mix.reverb, mix.drums); });
    CHECK (phazite::getOutput (song, mix.reverb) == mix.drums);
    CHECK (phazite::getSends (song, mix.drums).empty());
    CHECK_FALSE (phazite::getCurveValue (song, level).has_value());
    phazite::test::checkSong (song);
    phazite::undo (song);
    CHECK (phazite::getSends (song, mix.drums).size() == 1);
    CHECK (phazite::getCurveValue (song, level).has_value());

    // The bass's compressor listens to the kick: the bass into Kick would bring the kick's sound back to it, so that sidechain
    // goes, in the same step, and comes back with its Undo.
    phazite::setSidechainSource (mix.context, mix.compressor, mix.kick);
    REQUIRE (phazite::getSidechainSource (mix.context, mix.compressor) == mix.kick);
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.bass, mix.kick); });
    CHECK (phazite::getOutput (song, mix.bass) == mix.kick);
    CHECK_FALSE (phazite::getSidechainSource (mix.context, mix.compressor).isValid());
    phazite::undo (song);
    CHECK (phazite::getSidechainSource (mix.context, mix.compressor) == mix.kick);

    // The kick into the bass, whose compressor listens to it, is no loop: the sidechain stays.
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.kick, mix.bass); });
    CHECK (phazite::getSidechainSource (mix.context, mix.compressor) == mix.kick);

    undo.walkBackAndForth();
}

TEST_CASE ("Whatever routing a file or a merge holds, what closes its loops goes by one rule, and no loop is left")
{
    // Songs of ten channels, two of them buses with tracks in them, their outputs and sends drawn at random with no rule at
    // all, as no edit makes them (written into the values). What is found to close a loop taken away, no channel's sound
    // reaches it again, which a walk of its own finds; and the same is found of the same song however its maps were filled.
    juce::Random random (20261222);
    auto loops = 0;

    for (int round = 0; round < 300; ++round)
    {
        CAPTURE (round);
        phazite::SongTracks tracks;
        std::vector<phazite::TrackID> order;

        for (std::uint64_t i = 1; i <= 10; ++i)
        {
            phazite::TrackValue value;
            value.id = phazite::TrackID::fromRaw (i);
            value.fader = phazite::DeviceID::fromRaw (100 + i);
            value.kind = i == 1 || i == 4 ? phazite::TrackValue::Kind::folder : phazite::TrackValue::Kind::track;
            value.parent = phazite::TrackID::fromRaw (i == 2 || i == 3 ? 1 : i == 5 ? 4 : 0);

            if (const auto drawn = random.nextInt (3); drawn == 0)
                value.output = phazite::TrackID::fromRaw ((std::uint64_t) (1 + random.nextInt (10)));
            else if (drawn == 1 && random.nextInt (4) == 0)
                value.noOutput = true;

            tracks = phazite::withTrack (tracks, value);
            order.push_back (value.id);
        }

        std::vector<phazite::SendValue> drawnSends;
        const auto numSends = random.nextInt (12);

        for (int i = 0; i < numSends; ++i)
        {
            const auto from = (std::uint64_t) (1 + random.nextInt (10));
            const auto to = (std::uint64_t) (1 + random.nextInt (10));
            drawnSends.push_back ({ .id = phazite::DeviceID::fromRaw ((std::uint64_t) (1000 + i)),
                                    .from = phazite::TrackID::fromRaw (from),
                                    .to = phazite::TrackID::fromRaw (to) });
        }

        phazite::SongSends sends;

        for (const auto& send : drawnSends)
            sends = phazite::withSend (sends, send);

        const auto found = phazite::findSoundLoopsIn (tracks, order, {}, sends);
        loops += (int) (found.outputs.size() + found.sends.size());
        auto left = tracks;
        auto leftSends = sends;

        for (const auto id : found.outputs)
        {
            auto value = *left.find (id);
            value.setOutput ({});
            left = phazite::withTrack (left, value);
        }

        for (const auto id : found.sends)
            leftSends = phazite::withoutSend (leftSends, id);

        // Followed from each channel by outputs and sends, by depth, the channel is never met again.
        for (const auto start : order)
        {
            std::set<std::uint64_t> met;
            std::vector<phazite::TrackID> next;
            const auto goOn = [&] (phazite::TrackID from)
            {
                if (const auto output = phazite::findOutput (left, *left.find (from)); output.isValid())
                    next.push_back (output);

                if (const auto* list = leftSends.tracks.find (from.getRaw()))
                    for (const auto id : *list)
                        next.push_back (leftSends.find (id)->to);
            };
            goOn (start);

            while (! next.empty())
            {
                const auto at = next.back();
                next.pop_back();

                if (met.insert (at.getRaw()).second)
                    goOn (at);
            }

            CHECK_FALSE (met.contains (start.getRaw()));
        }

        // No send taken away that needn't be: put back alone, each closes a loop again.
        for (const auto id : found.sends)
        {
            const auto again = phazite::findSoundLoopsIn (left, order, {}, phazite::withSend (leftSends, *sends.find (id)));
            CHECK (again.outputs.size() + again.sends.size() >= 1);
        }

        CHECK (phazite::findSoundLoopsIn (left, order, {}, leftSends).outputs.empty());
        CHECK (phazite::findSoundLoopsIn (left, order, {}, leftSends).sends.empty());
    }

    CHECK (loops > 100); // the songs drawn have loops
}

TEST_CASE ("Two lines of a song whose changes together close a loop merge without one, and an unknown order of edits gives the same")
{
    // One line makes the reverb send to the delay, the other the delay to the reverb; one moves Bass into Drums, the other
    // makes Drums send to Bass. A merge holds all four until what closes a loop goes (ApplySong.h:
    // removeBrokenReferences()).
    for (const auto reversed : { false, true })
    {
        CAPTURE (reversed);
        Mix mix;
        auto& song = *mix.song;

        {
            const phazite::UndoStep step (song, "Merge");
            auto& values = *song.getValues();
            const std::vector<std::pair<phazite::TrackID, phazite::TrackID>> pairs { { mix.reverb, mix.delay },
                                                                                     { mix.delay, mix.reverb },
                                                                                     { mix.drums, mix.bass } };
            std::vector<phazite::SendValue> sends;

            for (const auto& [from, to] : pairs)
                sends.push_back ({ .id = phazite::DeviceID::fromRaw (song.makeID()), .from = from, .to = to });

            if (reversed)
                std::reverse (sends.begin(), sends.end());

            for (const auto& send : sends)
                values.setSend (song, send);

            phazite::setTrackPlace (song, mix.bass, mix.drums, -1);
            phazite::removeBrokenReferences (song);
        }

        phazite::test::checkSong (song);
        CHECK (phazite::getSends (song, mix.reverb).size() == 1); // the first in the song's order stays
        CHECK (phazite::getSends (song, mix.delay).empty());
        CHECK (phazite::getSends (song, mix.drums).empty());
        CHECK (phazite::getOutput (song, mix.bass) == mix.drums);
    }
}

TEST_CASE ("Master chosen for a track in a bus that plays into it keeps the bus's output, the track out of the bus, in one step")
{
    // Kick in Drums plays into Keys, and Drums into Kick. Master for Kick takes it out of Drums; Drums still plays into
    // Kick (it fell back into Drums for a moment, a loop, which dropped Drums's output).
    Mix mix;
    phazite::test::UndoCheck undo (*mix.song);
    auto& song = *mix.song;
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.kick, mix.keys); });
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.drums, mix.kick); });
    REQUIRE (phazite::getOutput (song, mix.drums) == mix.kick);

    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.kick, {}); });
    CHECK_FALSE (phazite::getParentFolder (song, mix.kick).isValid());
    CHECK_FALSE (phazite::getOutput (song, mix.kick).isValid());
    CHECK (phazite::getOutput (song, mix.drums) == mix.kick);

    // Its Undo, one step, puts it all back.
    phazite::undo (song);
    CHECK (phazite::getParentFolder (song, mix.kick) == mix.drums);
    CHECK (phazite::getOutput (song, mix.kick) == mix.keys);
    CHECK (phazite::getOutput (song, mix.drums) == mix.kick);
    phazite::redo (song);

    undo.walkBackAndForth();
}

TEST_CASE ("New Bus from the Selected Tracks puts them into the bus with their saved outputs dropped, in its one step")
{
    // Bass into Keys; Bass and Keys grouped into a new bus: Bass plays into the bus, not Keys, and Undo
    // gives its output back. From the output menu's command as from the model's function.
    Mix mix;
    phazite::test::UndoCheck undo (*mix.song);
    auto& song = *mix.song;
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.bass, mix.keys); });

    phazite::TrackID bus;
    undo.checkSeveral ("Group", [&] { bus = phazite::groupIntoFolder (song, { mix.bass, mix.keys }, nullptr); });
    REQUIRE (bus.isValid());
    CHECK (phazite::getParentFolder (song, mix.bass) == bus);
    CHECK (phazite::getOutput (song, mix.bass) == bus);
    CHECK (phazite::getChannel (mix.context, mix.bass)->output == phazite::getTrackName (song, bus));
    phazite::undo (song);
    CHECK (phazite::getOutput (song, mix.bass) == mix.keys);
    CHECK_FALSE (phazite::getParentFolder (song, mix.bass).isValid());

    // The command, as the output menu's New Bus from the Selected Tracks runs it on the selected track.
    phazite::CommandRegistry registry;
    phazite::addTrackCommands (registry, getSelection (mix.context));
    getSelection (mix.context).selectOnly (mix.bass);
    REQUIRE (registry.invoke ("track.groupIntoFolder"));
    CHECK (phazite::getParentFolder (song, mix.bass).isValid());
    CHECK (phazite::getOutput (song, mix.bass) == phazite::getParentFolder (song, mix.bass));
    phazite::undo (song);
    CHECK (phazite::getOutput (song, mix.bass) == mix.keys);

    undo.walkBackAndForth();
}

TEST_CASE ("Several tracks moved at once, into a folder, out of one or in another order, drop only the outputs that must go")
{
    // Bass into Keys, the reverb into Kick, Drums (around Kick) into Keys.
    Mix mix;
    phazite::test::UndoCheck undo (*mix.song);
    auto& song = *mix.song;
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.bass, mix.keys); });
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.reverb, mix.kick); });
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.drums, mix.keys); });

    // Reordered: no output goes.
    undo.checkSeveral ("Move", [&] { phazite::moveTracksAfter (song, { mix.keys, mix.bass }, {}); });
    CHECK (phazite::getOutput (song, mix.bass) == mix.keys);
    CHECK (phazite::getOutput (song, mix.reverb) == mix.kick);
    CHECK (phazite::getOutput (song, mix.drums) == mix.keys);

    // Bass and Keys into Drums: Keys would play into Drums, which plays into Keys, so Drums's output goes; Bass's stays.
    undo.checkSeveral ("Move", [&] { phazite::moveTracksTo (song, { mix.bass, mix.keys }, mix.drums, phazite::TrackDrop::into); });
    CHECK (phazite::getParentFolder (song, mix.keys) == mix.drums);
    CHECK (phazite::getParentFolder (song, mix.bass) == mix.drums);
    CHECK (phazite::getOutput (song, mix.bass) == mix.keys);
    CHECK (phazite::getOutput (song, mix.reverb) == mix.kick);
    CHECK_FALSE (phazite::getOutput (song, mix.drums).isValid());

    // Kick, Bass and Keys out of Drums, to the top: none goes.
    undo.checkSeveral ("Move", [&] { phazite::moveTracksAfter (song, { mix.kick, mix.bass, mix.keys }, {}); });
    CHECK_FALSE (phazite::getParentFolder (song, mix.kick).isValid());
    CHECK (phazite::getOutput (song, mix.bass) == mix.keys);
    CHECK (phazite::getOutput (song, mix.reverb) == mix.kick);
    phazite::test::checkSong (song);

    undo.walkBackAndForth();
}

TEST_CASE ("A solo keeps what carries it heard with what comes into it alone, and soloing a channel keeps all that comes into it")
{
    // Bass into Keys into Pad, and the reverb into Pad too: a channel
    // kept heard only because what is kept passes through it, by an output or a send, plays what comes into it, not its own
    // sound, and shows neither soloed nor silenced, as a bus holding a soloed track does.
    Mix mix;
    auto& song = *mix.song;
    const auto pad = phazite::insertTrack (song, mix.keys, nullptr);
    phazite::setTrackName (song, pad, "Pad");
    REQUIRE (phazite::setSavedOutput (song, mix.bass, mix.keys));
    REQUIRE (phazite::setSavedOutput (song, mix.keys, pad));
    const auto state = [&mix] (phazite::TrackID id) { return *phazite::getMuteSolo (mix.context, id); };
    const auto cut = [&song] (phazite::TrackID id) { return phazite::isOwnSoundCutBySolo (song, id); };
    const phazite::MuteSolo heard {}, silenced { .silencedBySolo = true }, soloed { .soloed = true };

    // Nothing soloed: nothing cut.
    CHECK_FALSE (cut (mix.keys));
    CHECK_FALSE (cut (pad));

    // Bass soloed: Keys and Pad carry it, their own sound cut; Kick silenced; Drums, the bus around it, too.
    phazite::toggleSolo (mix.context, mix.bass);
    CHECK (state (mix.bass) == soloed);
    CHECK (state (mix.keys) == heard);
    CHECK (state (pad) == heard);
    CHECK (state (mix.kick) == silenced);
    CHECK_FALSE (cut (mix.bass));
    CHECK (cut (mix.keys));
    CHECK (cut (pad));
    phazite::toggleSolo (mix.context, mix.bass);

    // Keys soloed: Bass, which plays into it, heard, its own sound and Keys's too; Pad carries them.
    phazite::toggleSolo (mix.context, mix.keys);
    CHECK (state (mix.bass) == heard);
    CHECK_FALSE (cut (mix.bass));
    CHECK_FALSE (cut (mix.keys));
    CHECK (cut (pad));
    CHECK (state (mix.kick) == silenced);
    phazite::toggleSolo (mix.context, mix.keys);

    // The reverb into Pad, Kick soloed: nothing of Kick's reaches either, so both are silenced, as any other track.
    REQUIRE (phazite::setSavedOutput (song, mix.reverb, pad));
    phazite::toggleSolo (mix.context, mix.kick);
    CHECK (state (mix.reverb) == silenced);
    CHECK (state (pad) == silenced);
    CHECK (state (mix.bass) == silenced);
    CHECK (state (mix.keys) == silenced);
    CHECK (state (mix.drums) == heard);
    CHECK_FALSE (cut (mix.drums)); // a bus has no sound of its own to cut

    // Kick sending to the reverb, its sound goes on through it and Pad: both kept, carrying it alone.
    REQUIRE (phazite::addSend (song, mix.kick, mix.reverb, false).isValid());
    CHECK (state (mix.reverb) == heard);
    CHECK (cut (mix.reverb));
    CHECK (state (pad) == heard);
    CHECK (cut (pad));
    CHECK (state (mix.delay) == silenced);
    phazite::toggleSolo (mix.context, mix.kick);

    // The bus soloed, the same: what its track sends is the bus's sound too.
    phazite::toggleSolo (mix.context, mix.drums);
    CHECK (state (mix.kick) == heard);
    CHECK (state (mix.reverb) == heard);
    CHECK (cut (pad));
    phazite::toggleSolo (mix.context, mix.drums);

    // Kick without an output is still heard through what it sends to; its bus, which holds it, shows no silence, but what the
    // bus plays into does: Kick's sound never gets there.
    REQUIRE (phazite::setSavedOutputNone (song, mix.kick));
    REQUIRE (phazite::setSavedOutput (song, mix.drums, mix.delay));
    phazite::toggleSolo (mix.context, mix.kick);
    CHECK (state (mix.reverb) == heard);
    CHECK (state (mix.drums) == heard);
    CHECK (state (mix.delay) == silenced);
    CHECK_FALSE (cut (mix.delay));
    phazite::toggleSolo (mix.context, mix.kick);
    REQUIRE (phazite::setSavedOutput (song, mix.drums, {}));
    REQUIRE (phazite::setSavedOutput (song, mix.kick, {}));

    // Pad soloed: everything that comes into it, Keys and Bass and the reverb, heard, with their own sound (and what sends
    // into the reverb, as the player plays it: EnginePlaybackTests.cpp).
    phazite::toggleSolo (mix.context, pad);
    CHECK_FALSE (cut (pad));
    CHECK_FALSE (cut (mix.keys));
    CHECK (state (mix.keys) == heard);
    CHECK (state (mix.bass) == heard);
    CHECK (state (mix.reverb) == heard);
    CHECK (state (mix.kick) == silenced);
    phazite::toggleSolo (mix.context, pad);

    // Mutes under Bass's solo: Keys muted, Bass is too, by what it plays into, and Pad carries silence, still not dimmed.
    phazite::toggleSolo (mix.context, mix.bass);
    phazite::toggleMute (mix.context, mix.keys);
    CHECK (state (mix.keys) == phazite::MuteSolo { .muted = true });
    CHECK (phazite::isTrackMuted (song, mix.bass, true));
    CHECK (state (pad) == heard);
    phazite::toggleMute (mix.context, mix.keys);
    phazite::toggleMute (mix.context, pad);
    CHECK (state (pad) == phazite::MuteSolo { .muted = true });
    CHECK (phazite::isTrackMuted (song, mix.keys, true));
    phazite::toggleMute (mix.context, pad);
    phazite::toggleMute (mix.context, mix.bass);
    CHECK (state (mix.bass) == phazite::MuteSolo { .muted = true, .soloed = true });
    CHECK (state (mix.keys) == heard);
    CHECK (cut (mix.keys));
}

TEST_CASE ("A bus sends as a track does, to a new track too, and its sends go with it and with what it sends to")
{
    Mix mix;
    phazite::test::UndoCheck undo (*mix.song);
    auto& song = *mix.song;
    undo.check ("Add Send", [&mix] { phazite::addSendTo (mix.context, mix.drums, mix.reverb); });
    REQUIRE (phazite::getSends (song, mix.drums).size() == 1);
    REQUIRE (phazite::getFeeders (mix.context, mix.reverb).size() == 1);
    CHECK (phazite::getFeeders (mix.context, mix.reverb)[0].name == juce::String ("Drums"));
    CHECK (phazite::feeds (mix.context, mix.drums, mix.reverb));

    phazite::TrackID created;
    undo.check ("Add Send", [&] { created = phazite::addSendToNewTrack (mix.context, mix.drums); });
    CHECK (phazite::getSends (song, mix.drums).size() == 2);
    CHECK (phazite::getMixerChannels (mix.context).back() == created);
    CHECK_FALSE (mix.context.getSongSelection().isSelected (created)); // what sends stays the one in hand

    // An empty track alone, the last, selected.
    phazite::TrackID added;
    undo.check ("Add Track", [&] { added = phazite::addTrackAtEnd (mix.context, false); });
    CHECK (mix.describeUndo() == juce::String ("Undo Add Track"));
    CHECK (phazite::getMixerChannels (mix.context).back() == added);
    CHECK (mix.context.getSongSelection().isSelected (added));

    // Duplicated, the copy sends as the bus does; the bus deleted, its sends go with it.
    std::vector<phazite::TrackID> copies;
    undo.checkSeveral ("Duplicate", [&] { copies = phazite::duplicateTracks (song, { mix.drums }, nullptr); });
    REQUIRE (! copies.empty());
    CHECK (phazite::getSends (song, copies[0]).size() == 2);
    undo.checkSeveral ("Delete", [&] { phazite::deleteTracks (song, { mix.drums }, nullptr); });
    CHECK (phazite::getFeeders (mix.context, mix.reverb).size() == 1); // the copy's

    // What it sends to deleted, the send to it goes.
    undo.checkSeveral ("Delete", [&] { phazite::deleteTracks (song, { created }, nullptr); });
    CHECK (phazite::getSends (song, copies[0]).size() == 1);

    // A plain folder sends nothing.
    undo.check ("Plain Folder", [&] { phazite::setMixedAsBus (mix.context, copies[0], false); });
    CHECK (phazite::getSends (song, copies[0]).empty());

    undo.walkBackAndForth();
}

TEST_CASE ("A device's sidechain by its ID, and what links the channels: outputs, sends and sidechains")
{
    Mix mix;
    const auto compressor = mix.compressor;
    CHECK (phazite::hasSidechain (mix.context, compressor));
    CHECK_FALSE (phazite::getSidechainSource (mix.context, compressor).isValid());

    const auto choices = phazite::getSidechainChoices (mix.context, compressor);
    CHECK (std::any_of (choices.begin(), choices.end(), [&mix] (const auto& c) { return c.track == mix.kick; }));
    CHECK (std::none_of (choices.begin(), choices.end(), [&mix] (const auto& c) { return c.track == mix.bass; }));

    phazite::setSidechainSource (mix.context, compressor, mix.kick);
    CHECK (phazite::getSidechainSource (mix.context, compressor) == mix.kick);
    CHECK (mix.describeUndo() == juce::String ("Undo Sidechain from Kick"));

    phazite::addSendTo (mix.context, mix.keys, mix.reverb);
    const auto send = phazite::getSends (mix.context, mix.keys).front().id;

    const auto connections = phazite::getConnections (mix.context);
    using Kind = phazite::Connection::Kind;
    const auto has = [&connections] (const phazite::Connection& c)
    { return std::find (connections.begin(), connections.end(), c) != connections.end(); };

    CHECK (has ({ Kind::output, mix.kick, mix.drums, {} }));
    CHECK (has ({ Kind::output, mix.drums, {}, {} }));
    CHECK (has ({ Kind::output, mix.bass, {}, {} }));
    CHECK (has ({ Kind::output, mix.reverb, {}, {} }));
    CHECK (has ({ Kind::send, mix.keys, mix.reverb, send }));
    CHECK (has ({ Kind::sidechain, mix.kick, mix.bass, compressor }));

    phazite::setSidechainSource (mix.context, compressor, {});
    CHECK_FALSE (phazite::getSidechainSource (mix.context, compressor).isValid());
    CHECK (mix.describeUndo() == juce::String ("Undo Turn Sidechain Off"));

    // How much CPU a channel's devices take: nothing while nothing plays, and never more than all of it.
    for (const auto track : { mix.kick, mix.bass, mix.drums })
    {
        const auto load = phazite::getCpuLoad (mix.context, track);
        CHECK (load >= 0.0f);
        CHECK (load <= 1.0f);
    }

    CHECK (phazite::getCpuLoad (mix.context, {}) == doctest::Approx (0.0f));
}

TEST_CASE ("A strip shows a row for each send it has, made from the send's menu, dragged for its level, and says where the sound goes")
{
    Mix mix;
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::ChannelStrip strip { commands, mix.context };
    phazite::test::TestWindow window { strip, phazite::ui::ChannelStrip::width, 800 };
    strip.setTrack (mix.keys);
    phazite::test::dispatchPendingMessages();
    const auto rowOf = [&strip] (const juce::String& name)
    { return dynamic_cast<juce::Slider*> (phazite::test::findComponentWithTitle (strip, "Send to " + name)); };
    CHECK (rowOf ("Reverb") == nullptr); // no send yet

    // Reverb chosen in the menu of its "+": a send after the fader, one undo step, and its row.
    const auto items = itemsOf (phazite::ui::makeSendMenu (mix.context, mix.keys, strip));
    const auto* reverb = findItem (items, "Reverb");
    REQUIRE (reverb != nullptr);
    reverb->action();
    REQUIRE (phazite::getSends (*mix.song, mix.keys).size() == 1);
    const auto send = phazite::getSends (*mix.song, mix.keys)[0];
    CHECK (phazite::getSendTarget (*mix.song, send) == mix.reverb);
    CHECK (mix.describeUndo() == juce::String ("Undo Add Send"));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return rowOf ("Reverb") != nullptr; }));
    CHECK (rowOf ("Delay") == nullptr);

    // Its row dragged sideways: the level moves, as one step.
    auto* row = rowOf ("Reverb");
    CHECK (row->isEnabled());
    CHECK (row->getValue() == doctest::Approx (phazite::decibelsToFaderPosition (-6.0f)));
    phazite::test::Mouse mouse (*row);
    const auto centre = row->getLocalBounds().getCentre();
    mouse.press (centre);
    mouse.dragTo (centre + juce::Point<int> (10, 0));
    mouse.dragTo (centre + juce::Point<int> (25, 0));
    mouse.release();
    CHECK (phazite::getSendLevel (mix.context, send).getValue() > phazite::decibelsToFaderPosition (-6.0f));
    CHECK (mix.describeUndo() == juce::String ("Undo Change Send Level"));

    // The output's row says where the sound goes, and follows a change of it.
    auto* output = dynamic_cast<juce::TextButton*> (phazite::test::findComponentWithTitle (strip, "Output"));
    REQUIRE (output != nullptr);
    CHECK (output->getButtonText() == juce::String ("Master"));
    CHECK (output->isEnabled());
    phazite::setOutput (mix.context, mix.keys, mix.drums);
    CHECK (phazite::test::dispatchMessagesUntil ([output] { return output->getButtonText() == juce::String ("Drums"); }));
    phazite::setNoOutput (mix.context, mix.keys);
    CHECK (phazite::test::dispatchMessagesUntil ([output] { return output->getButtonText() == juce::String ("No Output"); }));
}

TEST_CASE ("A strip keeps a send's row while other sends come and go, and the row goes with its send or what it goes to")
{
    Mix mix;
    phazite::addSendTo (mix.context, mix.keys, mix.reverb);
    phazite::addSendTo (mix.context, mix.keys, mix.delay);
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::ChannelStrip strip { commands, mix.context };
    phazite::test::TestWindow window { strip, phazite::ui::ChannelStrip::width, 800 };
    strip.setTrack (mix.keys);
    phazite::test::dispatchPendingMessages();

    const juce::Component::SafePointer<juce::Component> reverbRow (phazite::test::findComponentWithTitle (strip, "Send to Reverb"));
    REQUIRE (reverbRow != nullptr);
    const auto rowOf = [&strip] (const juce::String& name) { return phazite::test::findComponentWithTitle (strip, "Send to " + name); };

    // A send more: a row for it, and Reverb's the same one, over Delay's and the new one's, in the order they were made.
    const auto chorus = phazite::test::addTrackNamed (*mix.song, "Chorus");
    phazite::addSendTo (mix.context, mix.keys, chorus);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return rowOf ("Chorus") != nullptr; }));
    CHECK (rowOf ("Reverb") == reverbRow.getComponent());
    CHECK (rowOf ("Reverb")->getY() < rowOf ("Delay")->getY());
    CHECK (rowOf ("Delay")->getY() < rowOf ("Chorus")->getY());

    // Delay gone: its row goes, Reverb's stays.
    phazite::deleteTracks (*mix.song, { mix.delay }, nullptr);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return rowOf ("Delay") == nullptr; }));
    CHECK (rowOf ("Reverb") == reverbRow.getComponent());
    CHECK (rowOf ("Chorus") != nullptr);

    // Another channel's rows are its own.
    strip.setTrack (mix.bass);
    phazite::test::dispatchPendingMessages();
    CHECK (reverbRow == nullptr);
    CHECK (rowOf ("Reverb") == nullptr);
}

TEST_CASE ("The sidechain's menu lists None and every other track, greys one that would make a loop with why, and picks one")
{
    Mix mix;
    const auto compressor = mix.compressor;

    // The keys' sound comes from the bass, through a compressor on the keys that listens to it.
    const auto onKeys = mix.addCompressor (mix.keys);
    phazite::setSidechainSource (mix.context, onKeys, mix.bass);

    const auto itemsOf = [] (juce::PopupMenu& menu)
    {
        std::vector<juce::PopupMenu::Item> items;

        for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
            if (! it.getItem().isSeparator)
                items.push_back (it.getItem());

        return items;
    };

    // The drums' bus too, which mixes the kick.
    juce::Component over;
    auto menu = phazite::ui::makeSidechainMenu (over, mix.context, compressor);
    auto items = itemsOf (menu);
    REQUIRE (items.size() == 6);
    CHECK (items[0].text == juce::String ("None (its own sound)"));
    CHECK (items[0].isTicked);
    CHECK (items[1].text == juce::String ("Drums"));
    CHECK (items[1].isEnabled);
    CHECK (items[2].text == juce::String ("Kick"));
    CHECK (items[3].text == juce::String ("Keys (its sound comes from Bass)"));
    CHECK_FALSE (items[3].isEnabled);
    CHECK (items[4].text == juce::String ("Reverb"));

    // Kick: one step, the compressor ducking, and its slot in the mixer shows where it listens.
    items[2].action();
    CHECK (mix.describeUndo() == juce::String ("Undo Sidechain from Kick"));
    CHECK (phazite::getValueSetByHand (*mix.song, { mix.compressor, "mode" })
           == doctest::Approx ((float) phazite::devices::Compressor::Mode::duck)); // ducking, in its Duck mode
    const auto slots = phazite::getEffects (mix.context, mix.bass);
    REQUIRE (slots.size() == 1);
    CHECK (slots[0].hasSidechain);
    CHECK (slots[0].sidechain.name == juce::String ("Kick"));

    // Duck Under, from the track's menu: the keys can't (their sound comes from the bass); Kick adds a second compressor.
    auto duck = phazite::ui::makeDuckUnderMenu (over, mix.context, mix.bass);
    auto ducks = itemsOf (duck);
    REQUIRE (ducks.size() == 5);
    CHECK (ducks[0].text == juce::String ("Drums"));
    CHECK_FALSE (ducks[2].isEnabled);
    ducks[1].action();
    CHECK (mix.describeUndo() == juce::String ("Undo Duck Bass Under Kick"));
    CHECK (phazite::getEffects (mix.context, mix.bass).size() == 2);
}

TEST_CASE ("The send menu: a new track, empty or with an effect, then each channel, ticked where it sends, greyed where it can't")
{
    Mix mix;
    juce::Component target;
    phazite::addSendTo (mix.context, mix.keys, mix.reverb);
    phazite::setOutput (mix.context, mix.bass, mix.keys);

    auto items = itemsOf (phazite::ui::makeSendMenu (mix.context, mix.keys, target));
    CHECK (textsOf (items)
           == juce::StringArray { "New Track", "New Track with an Effect", "Reverb*", "Drums", "Kick", "Bass (its sound goes into Keys) -",
                                  "Delay" });

    // Ticked, chosen again: nothing. Another: a send to it.
    items[2].action();
    CHECK (phazite::getSends (*mix.song, mix.keys).size() == 1);
    items[6].action();
    CHECK (mix.describeUndo() == juce::String ("Undo Add Send"));
    CHECK (phazite::getSends (mix.context, mix.keys).back().to == mix.delay);

    // A new track, last.
    items[0].action();
    CHECK (phazite::getSends (mix.context, mix.keys).back().to == phazite::getMixerChannels (mix.context).back());

    // With an effect: the effects alone; the one chosen named the track, and plays alone on it.
    REQUIRE (items[1].subMenu != nullptr);
    std::vector<juce::PopupMenu::Item> effects;
    const std::function<void (const juce::PopupMenu&)> gather = [&] (const juce::PopupMenu& menu)
    {
        for (const auto& item : itemsOf (menu))
        {
            if (item.subMenu != nullptr)
                gather (*item.subMenu);
            else
                effects.push_back (item);
        }
    };
    gather (*items[1].subMenu);
    CHECK (findItem (effects, "Synth") == nullptr);
    const auto* motion = findItem (effects, "Motion");
    REQUIRE (motion != nullptr);
    motion->action();
    CHECK (mix.describeUndo() == juce::String ("Undo Add Motion Send"));
    const auto made = phazite::getMixerChannels (mix.context).back();
    CHECK (phazite::getTrackName (*mix.song, made) == juce::String ("Motion"));
    REQUIRE (phazite::getEffects (mix.context, made).size() == 1);
    CHECK (phazite::getMix (*mix.song, phazite::getEffects (mix.context, made)[0].id) == doctest::Approx (1.0f));

    // A plain folder has none.
    phazite::setMixedAsBus (mix.context, mix.drums, false);
    CHECK (phazite::ui::makeSendMenu (mix.context, mix.drums, target).getNumItems() == 0);
}

TEST_CASE ("The input menu: an instrument, an audio input, another track, each greyed with why where it can't be, and Remove")
{
    Mix mix;
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    juce::Component target;
    const auto menuOf = [&] (phazite::TrackID track)
    { return itemsOf (phazite::ui::makeInputMenu (mix.context, commands, track, target)); };

    // An empty track takes any. Another track, chosen here, sends to it; chosen again, it doesn't.
    auto items = menuOf (mix.reverb);
    CHECK (textsOf (items) == juce::StringArray { "Instrument", "Audio Input", "Another Track" });
    auto sources = itemsOf (*items[2].subMenu);
    CHECK (textsOf (sources) == juce::StringArray { "Drums", "Kick", "Bass", "Keys", "Delay" });
    sources[3].action();
    CHECK (mix.describeUndo() == juce::String ("Undo Add Send"));
    CHECK (phazite::getSends (mix.context, mix.keys).front().to == mix.reverb);
    sources[3].action();
    CHECK (mix.describeUndo() == juce::String ("Undo Remove Send"));
    CHECK (phazite::getSends (mix.context, mix.keys).empty());

    // One that comes in by its output is ticked and can't be unticked here; one the track's sound goes into can't come in.
    phazite::setOutput (mix.context, mix.bass, mix.reverb);
    phazite::addSendTo (mix.context, mix.reverb, mix.delay);
    sources = itemsOf (*menuOf (mix.reverb)[2].subMenu);
    CHECK (textsOf (sources)
           == juce::StringArray { "Drums", "Kick", "Bass (it plays into Reverb by its output)* -", "Keys",
                                  "Delay (its sound comes from Reverb) -" });

    // The audio inputs, by the arm switch's own list: none, without an audio device, but the choice of none.
    const auto inputs = itemsOf (*items[1].subMenu);
    REQUIRE_FALSE (inputs.empty());
    CHECK (inputs.back().text == juce::String ("No input"));
    CHECK (inputs.back().isTicked);

    // With an instrument: no audio is recorded there, and it can be removed.
    phazite::chooseInstrument (mix.context, mix.keys, findType (mix.context, "phaziteSynth"));
    items = menuOf (mix.keys);
    CHECK (textsOf (items)
           == juce::StringArray { "Instrument", "Audio Input (the track holds notes or an instrument) -", "Another Track",
                                  "Show Synth in Devices", "Remove Synth" });
    items[4].action();
    CHECK (mix.describeUndo() == juce::String ("Undo Remove Synth"));
    CHECK_FALSE (phazite::getInstrument (mix.context, mix.keys).has_value());

    // A track of audio takes no instrument.
    const auto sound = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Drums.wav");
    REQUIRE (phazite::test::addAudioClip (*mix.song, mix.keys, "Drums", sound, 0.0, 1.0).isValid());
    CHECK (textsOf (menuOf (mix.keys))[0] == "Instrument (the track holds audio) -");

    // A bus takes in the others at once, beside its own tracks, which come in by where they are; each with its colour's dot.
    items = menuOf (mix.drums);
    CHECK (textsOf (items) == juce::StringArray { "Kick (it plays into Drums by its output)* -", "Bass", "Keys", "Reverb", "Delay" });
    CHECK (std::all_of (items.begin(), items.end(), [] (const juce::PopupMenu::Item& item) { return item.image != nullptr; }));
    items[1].action();
    CHECK (mix.describeUndo() == juce::String ("Undo Add Send"));
    CHECK (textsOf (menuOf (mix.drums))[1] == "Bass*");
    menuOf (mix.drums)[1].action();
    CHECK (phazite::getSends (mix.context, mix.bass).empty());

    // A plain folder has no sound for any to come into.
    phazite::setMixedAsBus (mix.context, mix.drums, false);
    CHECK (menuOf (mix.drums).empty());
}

TEST_CASE ("A track in a menu has its colour's dot before its name, and its tick beside that where it is chosen")
{
    // The dot was drawn in the tick's place: the track a sidechain listens to showed no tick in its menu.
    const phazite::test::AppFontLook look;
    juce::Component over;
    juce::Image images[2];

    for (const auto ticked : { false, true })
    {
        const auto item =
            phazite::ui::makeTrackItem (over, "Kick", phazite::TrackColourKey::vermilion, {}, ticked, std::function<void()>());
        auto& image = images[ticked ? 1 : 0];
        image = juce::Image (juce::Image::ARGB, 160, 24, true, juce::SoftwareImageType());
        juce::Graphics g (image);
        look.get().drawPopupMenuItemWithOptions (g, image.getBounds(), false, item, juce::PopupMenu::Options());
    }

    // The two differ in the item's left margin alone, where the tick is; the dot and the name are there in both.
    auto inMargin = 0, beside = 0, drawn = 0;

    for (int y = 0; y < images[0].getHeight(); ++y)
        for (int x = 0; x < images[0].getWidth(); ++x)
        {
            const auto differs = images[0].getPixelAt (x, y) != images[1].getPixelAt (x, y);
            (x < phazite::ui::Popup::itemInset + phazite::ui::Popup::itemTextInset ? inMargin : beside) += differs ? 1 : 0;
            drawn += images[0].getPixelAt (x, y).getAlpha() > 0 ? 1 : 0;
        }

    CHECK (inMargin > 10);
    CHECK (beside == 0);
    CHECK (drawn > 50);
}

TEST_CASE ("What comes into a channel, in a few words")
{
    Mix mix;
    auto& song = *mix.song;
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::strip::InputButton button { mix.context, commands };
    const auto describe = [&mix, &button] (phazite::TrackID track)
    {
        button.show (phazite::ui::strip::readChannelInput (mix.context, track, phazite::getChannel (mix.context, track)));
        return (button.getMark() == phazite::ui::strip::InputButton::Mark::add ? juce::String ("asks: ") : juce::String())
               + button.getButtonText();
    };

    CHECK (describe (mix.keys) == juce::String ("asks: + Input"));
    CHECK (describe (mix.drums) == juce::String ("1 track"));

    phazite::chooseInstrument (mix.context, mix.keys, findType (mix.context, "phaziteSynth"));
    CHECK (describe (mix.keys) == juce::String ("Synth"));
    phazite::addSendTo (mix.context, mix.bass, mix.keys);
    CHECK (describe (mix.keys) == juce::String ("Synth + 1 in"));

    // A channel that comes in by its output and a send counts once.
    phazite::addSendTo (mix.context, mix.keys, mix.reverb);
    CHECK (describe (mix.reverb) == juce::String ("From 1 track"));
    phazite::setOutput (mix.context, mix.keys, mix.reverb);
    CHECK (describe (mix.reverb) == juce::String ("From 1 track"));
    phazite::addSendTo (mix.context, mix.drums, mix.reverb);
    CHECK (describe (mix.reverb) == juce::String ("From 2 tracks"));

    // Audio: the input chosen, else its clips.
    const auto sound = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Drums.wav");
    REQUIRE (phazite::test::addAudioClip (song, mix.delay, "Drums", sound, 0.0, 1.0).isValid());
    CHECK (describe (mix.delay) == juce::String ("Audio"));
    phazite::setTrackInput (mix.context, mix.delay, "1");
    CHECK (describe (mix.delay) == juce::String ("In 1"));

    // A folder counts the tracks in it, however deep, and what others send to its bus; an empty one says so.
    phazite::moveTrackIntoFolder (song, mix.bass, mix.drums);
    CHECK (describe (mix.drums) == juce::String ("2 tracks"));
    phazite::addSendTo (mix.context, mix.delay, mix.drums);
    CHECK (describe (mix.drums) == juce::String ("2 tracks + 1 in"));
    const auto empty = phazite::insertFolder (song, {}, nullptr);
    CHECK (describe (empty) == juce::String ("No tracks"));

    // A drum pad's own track is fed by the sampler that plays it.
    phazite::chooseInstrument (mix.context, mix.kick, findType (mix.context, "phaziteDrums"));
    const auto pad = phazite::givePadItsOwnTrack (song, phazite::getInstrument (song, mix.kick), 38);
    REQUIRE (pad.isValid());
    CHECK (describe (pad) == juce::String ("Pad of Kick"));
}

TEST_CASE ("The output menu: the master, the buses, the tracks, a new bus, and last no output")
{
    Mix mix;
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::addTrackCommands (registry, getSelection (mix.context));
    juce::Component target;
    auto items = itemsOf (phazite::ui::makeOutputMenu (mix.context, commands, mix.kick, target));
    CHECK (textsOf (items)
           == juce::StringArray { "Master", "Drums (bus)*", "Bass", "Keys", "Reverb", "Delay", "New Bus from the Selected Tracks",
                                  "No Output (heard only through its sends)" });
    items[7].action();
    CHECK (phazite::hasNoOutput (*mix.song, mix.kick));
    CHECK (textsOf (itemsOf (phazite::ui::makeOutputMenu (mix.context, commands, mix.kick, target)))[7]
           == "No Output (heard only through its sends)*");
    items[1].action();
    CHECK (phazite::getOutput (*mix.song, mix.kick) == mix.drums);
}
