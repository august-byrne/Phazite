// SPDX-License-Identifier: AGPL-3.0-or-later
// Mixer depth (roadmap step 2.9; src/model/mixer/MixerModel.h): a send knob for every return, which its first turn makes;
// where a channel's sound goes, the master or a bus; a device's sidechain by its ID, as its menu picks it; each channel's
// CPU load; what links the channels; and a strip's send knobs and output button.
#include "SongCheck.h"
#include "TestDeviceValues.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "devices/dynamics/Compressor.h"
#include "model/arrangement/PlaylistValues.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/Schema.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "ui/devices/SidechainMenus.h"
#include "ui/mixer/ChannelStrip.h"
#include "ui/mixer/StripParts.h"

namespace
{
// An open project with Kick, Bass and Keys, a bus folder Drums around Kick, and two returns, Reverb and Delay.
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

        reverb = phazite::addReturnTrack (s, "Reverb", nullptr);
        delay = phazite::addReturnTrack (s, "Delay", nullptr);
        REQUIRE (reverb.isValid());
        REQUIRE (delay.isValid());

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

// The choices greyed, each with why: "Kick (its sound goes into Drums)".
juce::StringArray whyNotsOf (const std::vector<phazite::OutputChoice>& choices)
{
    juce::StringArray names;

    for (const auto& choice : choices)
        if (choice.whyNot.isNotEmpty())
            names.add (choice.name + " (" + choice.whyNot + ")");

    return names;
}
} // namespace

TEST_CASE ("A send knob for every return: no send until its first turn, which makes one as one undo step")
{
    Mix mix;
    const auto targets = phazite::getSendTargets (mix.context, mix.keys);
    REQUIRE (targets.size() == 2);
    CHECK (targets[0].name == juce::String ("Reverb"));
    CHECK (targets[1].name == juce::String ("Delay"));
    CHECK_FALSE (targets[0].send.has_value());

    auto level = phazite::getSendLevelTo (mix.context, mix.keys, mix.reverb);
    CHECK (level.isValid());
    CHECK_FALSE (level.exists());
    CHECK (level.getValue() == doctest::Approx (0.0f));
    CHECK (level.getRange().end == doctest::Approx (1.0f));

    // A press without a drag makes nothing.
    level.beginGesture();
    level.endGesture();
    CHECK (phazite::getSends (*mix.song, mix.keys).empty());
    CHECK_FALSE (phazite::canUndo (*mix.song));

    // The first turn makes the send, after the fader, at the level turned to: one step.
    level.beginGesture();
    level.setValue (0.3f);
    level.setValue (0.6f);
    level.endGesture();
    REQUIRE (phazite::getSends (*mix.song, mix.keys).size() == 1);
    CHECK (level.exists());
    CHECK (level.getValue() == doctest::Approx (0.6f));
    CHECK_FALSE (phazite::isPreFader (*mix.song, phazite::getSends (*mix.song, mix.keys)[0]));
    CHECK (mix.describeUndo() == juce::String ("Undo Send to Reverb"));

    const auto withSend = phazite::getSendTargets (mix.context, mix.keys);
    REQUIRE (withSend[0].send.has_value());
    CHECK (withSend[0].send->returnName == juce::String ("Reverb"));

    // Later turns change its level.
    level.setValue (0.4f);
    CHECK (mix.describeUndo() == juce::String ("Undo Change Send Level"));

    phazite::undo (*mix.song);
    phazite::undo (*mix.song);
    CHECK (phazite::getSends (*mix.song, mix.keys).empty());
    CHECK_FALSE (level.exists());
    CHECK (level.isValid()); // a turn makes it again

    // A value set outside a drag (a key press) makes it too.
    level.setValue (0.5f);
    CHECK (phazite::getSends (*mix.song, mix.keys).size() == 1);
    CHECK (mix.describeUndo() == juce::String ("Undo Send to Reverb"));

    // A return sends to the others, not to itself, nor to one whose sound comes back to it; a bus sends as a track does, a
    // plain folder not at all.
    phazite::getSendLevelTo (mix.context, mix.delay, mix.reverb).setValue (0.5f);
    const auto fromReverb = phazite::getSendTargets (mix.context, mix.reverb);
    CHECK (fromReverb.empty());
    CHECK_FALSE (phazite::getSendLevelTo (mix.context, mix.reverb, mix.delay).isValid());
    CHECK (phazite::getSendTargets (mix.context, mix.drums).size() == 2);
    phazite::setMixedAsBus (mix.context, mix.drums, false);
    CHECK (phazite::getSendTargets (mix.context, mix.drums).empty());
    CHECK_FALSE (phazite::getSendLevelTo (mix.context, mix.drums, mix.reverb).isValid());
}

TEST_CASE ("Where a channel's sound goes: the master, a bus, which the track goes into as a folder, or a track, from where it is")
{
    Mix mix;
    phazite::test::UndoCheck undo (*mix.song);
    const auto choicesOf = [&mix] (phazite::TrackID id) { return namesOf (phazite::getOutputChoices (mix.context, id)); };
    const auto outputOf = [&mix] (phazite::TrackID id) { return phazite::getChannel (mix.context, id)->output; };

    // The master, the buses, then every track; a return chooses too, and a track inside a bus can't take the bus's sound.
    CHECK (choicesOf (mix.bass) == juce::StringArray { "Master*", "Drums", "Kick", "Keys" });
    CHECK (choicesOf (mix.kick) == juce::StringArray { "Master", "Drums*", "Bass", "Keys" });
    CHECK (choicesOf (mix.drums) == juce::StringArray { "Master*", "Kick", "Bass", "Keys" });
    CHECK (choicesOf (mix.reverb) == juce::StringArray { "Master*", "Drums", "Kick", "Bass", "Keys" });
    CHECK (whyNotsOf (phazite::getOutputChoices (mix.context, mix.drums)) == juce::StringArray { "Kick (its sound goes into Drums)" });
    CHECK (whyNotsOf (phazite::getOutputChoices (mix.context, mix.bass)).isEmpty());
    CHECK (phazite::canChooseOutput (mix.context, mix.reverb));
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

    // Into a track: its saved output, where it is; the track says what plays into it, and can't play back into the bass.
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.bass, mix.keys); });
    CHECK_FALSE (phazite::getParentFolder (*mix.song, mix.bass).isValid());
    CHECK (phazite::getOutput (*mix.song, mix.bass) == mix.keys);
    CHECK (outputOf (mix.bass) == juce::String ("Keys"));
    CHECK (phazite::getChannel (mix.context, mix.keys)->playingIn == juce::StringArray { "Bass" });
    CHECK (choicesOf (mix.bass) == juce::StringArray { "Master", "Drums", "Kick", "Keys*" });
    CHECK (whyNotsOf (phazite::getOutputChoices (mix.context, mix.keys)) == juce::StringArray { "Bass (its sound goes into Keys)" });
    undo.check ("refused", [&mix] { phazite::setOutput (mix.context, mix.keys, mix.bass); });
    CHECK_FALSE (phazite::getOutput (*mix.song, mix.keys).isValid());
    CHECK_FALSE (phazite::setSavedOutput (*mix.song, mix.keys, mix.bass));
    CHECK_FALSE (phazite::setSavedOutput (*mix.song, mix.keys, mix.reverb)); // a return takes in only what sends to it
    CHECK_FALSE (phazite::setSavedOutput (*mix.song, mix.keys, mix.keys));

    // A track in a bus into another track: it stays in the bus's folder, its sound into the track; back into its bus, the
    // saved output goes.
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.kick, mix.keys); });
    CHECK (phazite::getParentFolder (*mix.song, mix.kick) == mix.drums);
    CHECK (phazite::getOutput (*mix.song, mix.kick) == mix.keys);
    CHECK (phazite::getChannel (mix.context, mix.keys)->playingIn == juce::StringArray { "Kick", "Bass" });
    CHECK_FALSE (phazite::feeds (mix.context, mix.kick, mix.drums));
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.kick, mix.drums); });
    CHECK (phazite::getOutput (*mix.song, mix.kick) == mix.drums);
    CHECK (phazite::getParentFolder (*mix.song, mix.kick) == mix.drums);

    // A return into a bus, and to the master again: its saved output alone.
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.reverb, mix.drums); });
    CHECK (phazite::getOutput (*mix.song, mix.reverb) == mix.drums);
    CHECK (outputOf (mix.reverb) == juce::String ("Drums"));
    CHECK (phazite::feeds (mix.context, mix.reverb, mix.drums));
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.reverb, {}); });
    CHECK_FALSE (phazite::getOutput (*mix.song, mix.reverb).isValid());

    // A plain folder isn't a bus: not among the choices, and choosing it changes nothing.
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.bass, {}); });
    undo.check ("Plain Folder", [&mix] { phazite::setMixedAsBus (mix.context, mix.drums, false); });
    CHECK (choicesOf (mix.bass) == juce::StringArray { "Master*", "Kick", "Keys" });
    phazite::setOutput (mix.context, mix.bass, mix.drums);
    CHECK_FALSE (phazite::getParentFolder (*mix.song, mix.bass).isValid());

    undo.walkBackAndForth();
}

TEST_CASE ("A saved output goes with the channel it names, and with a bus made plain; a duplicate keeps it, and copies it to a copy")
{
    Mix mix;
    phazite::test::UndoCheck undo (*mix.song);
    auto& song = *mix.song;

    // Bass into Keys, the reverb into Drums.
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.bass, mix.keys); });
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.reverb, mix.drums); });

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
    phazite::getSendLevelTo (mix.context, mix.drums, mix.delay).setValue (0.5f);
    REQUIRE (phazite::getSends (song, mix.drums).size() == 1);
    undo.check ("Plain Folder", [&mix] { phazite::setMixedAsBus (mix.context, mix.drums, false); });
    CHECK_FALSE (phazite::getOutput (song, mix.reverb).isValid());
    CHECK (phazite::getSends (song, mix.drums).empty());
    CHECK (phazite::getSendTargets (mix.context, mix.drums).empty());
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
    CHECK_FALSE (phazite::getSendLevelTo (mix.context, mix.drums, mix.reverb).isValid());
    CHECK_FALSE (phazite::addSend (song, mix.drums, mix.reverb, false).isValid()); // refused before it writes anything
    CHECK (phazite::getSendTargets (mix.context, mix.drums).size() == 1);          // the delay's
    undo.check ("Change Output", [&mix] { phazite::setOutput (mix.context, mix.reverb, {}); });
    undo.check ("Send to Reverb", [&mix] { phazite::getSendLevelTo (mix.context, mix.drums, mix.reverb).setValue (0.5f); });
    REQUIRE (phazite::getSends (song, mix.drums).size() == 1);
    CHECK (whyNotsOf (phazite::getOutputChoices (mix.context, mix.reverb))
           == juce::StringArray { "Drums (its sound goes into Reverb)", "Kick (its sound goes into Reverb)" });
    undo.check ("refused", [&mix] { phazite::setOutput (mix.context, mix.reverb, mix.kick); });
    CHECK_FALSE (phazite::getOutput (song, mix.reverb).isValid());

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
    // kept heard only because what is kept passes through it plays what comes into it, not its own sound, and shows neither
    // soloed nor silenced, as a bus holding a soloed track does.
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

    // The reverb into Pad, Kick soloed: Pad passes the reverb, its own sound cut; Bass and Keys silenced.
    REQUIRE (phazite::setSavedOutput (song, mix.reverb, pad));
    phazite::toggleSolo (mix.context, mix.kick);
    CHECK (state (pad) == heard);
    CHECK (cut (pad));
    CHECK (state (mix.bass) == silenced);
    CHECK (state (mix.keys) == silenced);
    CHECK_FALSE (cut (mix.drums)); // a bus has no sound of its own to cut
    phazite::toggleSolo (mix.context, mix.kick);

    // Pad soloed: everything that comes into it, Keys and Bass and the reverb, heard, with their own sound (and what sends
    // into the reverb, as the player plays a soloed return: EnginePlaybackTests.cpp).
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

TEST_CASE ("A bus sends to returns as a track does, and + Send on a bus makes a return it sends to")
{
    Mix mix;
    phazite::test::UndoCheck undo (*mix.song);
    auto& song = *mix.song;

    const auto targets = phazite::getSendTargets (mix.context, mix.drums);
    REQUIRE (targets.size() == 2);
    CHECK (targets[0].name == juce::String ("Reverb"));
    undo.check ("Send to Reverb", [&mix] { phazite::getSendLevelTo (mix.context, mix.drums, mix.reverb).setValue (0.5f); });
    REQUIRE (phazite::getSends (song, mix.drums).size() == 1);
    CHECK (phazite::getChannel (mix.context, mix.reverb)->senders == juce::StringArray { "Drums" });
    CHECK (phazite::feeds (mix.context, mix.drums, mix.reverb));

    undo.checkSeveral ("Add Send", [&mix] { phazite::addSendToNewReturn (mix.context, mix.drums); });
    CHECK (phazite::getSends (song, mix.drums).size() == 2);
    CHECK (phazite::getReturns (mix.context).size() == 3);

    // Duplicated, the copy sends as the bus does; the bus deleted, its sends go with it.
    std::vector<phazite::TrackID> copies;
    undo.checkSeveral ("Duplicate", [&] { copies = phazite::duplicateTracks (song, { mix.drums }, nullptr); });
    REQUIRE (! copies.empty());
    CHECK (phazite::getSends (song, copies[0]).size() == 2);
    undo.checkSeveral ("Delete", [&] { phazite::deleteTracks (song, { mix.drums }, nullptr); });
    CHECK (phazite::getChannel (mix.context, mix.reverb)->senders.size() == 1); // the copy's

    // A plain folder sends nothing.
    phazite::setMixedAsBus (mix.context, copies[0], false);
    CHECK (phazite::getSendTargets (mix.context, copies[0]).empty());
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

    phazite::getSendLevelTo (mix.context, mix.keys, mix.reverb).setValue (0.5f);
    const auto send = phazite::getSendTargets (mix.context, mix.keys)[0].send;
    REQUIRE (send.has_value());

    const auto connections = phazite::getConnections (mix.context);
    using Kind = phazite::Connection::Kind;
    const auto has = [&connections] (const phazite::Connection& c)
    { return std::find (connections.begin(), connections.end(), c) != connections.end(); };

    CHECK (has ({ Kind::output, mix.kick, mix.drums, {} }));
    CHECK (has ({ Kind::output, mix.drums, {}, {} }));
    CHECK (has ({ Kind::output, mix.bass, {}, {} }));
    CHECK (has ({ Kind::output, mix.reverb, {}, {} }));
    CHECK (has ({ Kind::send, mix.keys, mix.reverb, send->id }));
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

TEST_CASE ("A strip shows a row for each send it has, made from the menu of the returns there are, dragged for its level")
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
    CHECK (rowOf ("Delay") == nullptr);

    // Reverb chosen in the menu: a send after the fader, one undo step, and its row.
    const auto offered = [&mix, &strip]
    {
        std::vector<juce::PopupMenu::Item> items;
        auto menu = phazite::ui::strip::makeNewSendMenu (mix.context, mix.keys, strip);

        for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
            if (! it.getItem().isSeparator && ! it.getItem().isSectionHeader)
                items.push_back (it.getItem());

        return items;
    };

    auto items = offered();
    REQUIRE (items.size() == 4); // the two returns, and a new one, with an effect or empty
    CHECK (items[0].text == juce::String ("Reverb"));
    CHECK (items[1].text == juce::String ("Delay"));
    items[0].action();
    REQUIRE (phazite::getSends (*mix.song, mix.keys).size() == 1);
    const auto send = phazite::getSends (*mix.song, mix.keys)[0];
    CHECK (phazite::getSendTarget (*mix.song, send) == mix.reverb);
    CHECK (mix.describeUndo() == juce::String ("Undo Add Send"));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return rowOf ("Reverb") != nullptr; }));
    CHECK (rowOf ("Delay") == nullptr);
    items = offered();
    REQUIRE (items.size() == 3); // Reverb is offered no more
    CHECK (items[0].text == juce::String ("Delay"));

    // Its row dragged: the level moves, as one step.
    auto* row = rowOf ("Reverb");
    CHECK (row->isEnabled());
    const auto before = phazite::getSendLevel (mix.context, send).getValue();
    phazite::test::Mouse mouse (*row);
    const auto centre = row->getLocalBounds().getCentre();
    mouse.press (centre);
    mouse.dragTo (centre + juce::Point<int> (10, 0));
    mouse.dragTo (centre + juce::Point<int> (25, 0));
    mouse.release();
    CHECK (phazite::getSendLevel (mix.context, send).getValue() > before);
    CHECK (mix.describeUndo() == juce::String ("Undo Change Send Level"));

    // The output's row says where the sound goes, and follows a change of it.
    auto* output = dynamic_cast<juce::TextButton*> (phazite::test::findComponentWithTitle (strip, "Output"));
    REQUIRE (output != nullptr);
    CHECK (output->getButtonText() == juce::String ("Master"));
    CHECK (output->isEnabled());

    phazite::setOutput (mix.context, mix.keys, mix.drums);
    CHECK (phazite::test::dispatchMessagesUntil ([output] { return output->getButtonText() == juce::String ("Drums"); }));
}

TEST_CASE ("A strip keeps a send's row while other sends come and go, and the row goes with its send or its return")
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

    // A send more: a row for it, and Reverb's the same one, over Delay's and the new one's.
    const auto chorus = phazite::addReturnTrack (*mix.song, "Chorus", nullptr);
    REQUIRE (chorus.isValid());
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
