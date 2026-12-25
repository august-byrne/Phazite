// SPDX-License-Identifier: AGPL-3.0-or-later
// What editing tells and asks of what plays a song goes through the song alone (model/base/Song.h), so that a song is
// edited, and tested, without a player. The songs here have no playback session, engine or audio device, but where a case
// says so: a stand-in is where a session would set its own, and notes what it is told.
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "devices/reverb/Reverb.h"
#include "devices/sampler/Sampler.h"
#include "engine/audio/AudioFile.h"
#include "engine/core/Engine.h"
#include "engine/core/Plan.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/ClipRenders.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/AutomationValues.h"
#include "model/automation/internal/Automation.h"
#include "model/base/Beats.h"
#include "model/base/IDs.h"
#include "model/base/ParameterRef.h"
#include "model/base/Song.h"
#include "model/base/WholeFile.h"
#include "model/base/internal/AutomationPasses.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/ParameterHandle.h"
#include "model/devices/internal/ParameterHandle.h"
#include "model/devices/internal/Parameters.h"
#include "model/devices/internal/SamplerSound.h"
#include "model/midi/MidiLinkValues.h"
#include "model/midi/internal/MidiLinks.h"
#include "model/mixer/internal/Mixer.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "player/engine/internal/EngineContext.h"
#include "player/playback/internal/AutomationWriter.h"
#include "player/playback/internal/PlaybackHost.h"
#include "player/playback/internal/PlaybackSession.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace
{
using phazite::ParameterRef;

// The automation being written by hand as editing sees it (AutomationPasses.h), set on a song for as long as it lives: it
// writes nothing, and notes what it is told, in order: what, the parameter, its value set by hand then, and the step a
// change would go into then ("in a drag" for a gesture's, "in a step" for another, nothing outside any).
class ToldPasses final : public phazite::AutomationPasses
{
public:
    explicit ToldPasses (phazite::Song& s)
        : song (s)
    {
        song.setAutomationPasses (this);
    }

    ~ToldPasses() override { song.setAutomationPasses (nullptr); }

    // What it was told since this was last asked.
    juce::String takeTold() { return std::exchange (told, {}).joinIntoString ("; "); }

    // The parameters given new names, and whether the song had their curves by the new ones when it was told.
    struct Renamed
    {
        ParameterRef from {}, to {};
        bool hadCurve = false;
    };

    std::vector<Renamed> renamed;

    std::optional<ParameterRef> written; // the one it says a pass writes

    void controlGrabbed (const ParameterRef& parameter) override { tell ("grabbed", parameter); }
    void controllerTurned (const ParameterRef& parameter) override { tell ("turned", parameter); }
    void letGo (const ParameterRef& parameter) override { tell ("let go", parameter); }
    void letGoUnchanged (const ParameterRef& parameter) override { tell ("let go unchanged", parameter); }
    void grabTakenBack (const ParameterRef& parameter) override { tell ("taken back", parameter); }

    void parameterRenamed (const ParameterRef& from, const ParameterRef& to) override
    {
        renamed.push_back ({ from, to, phazite::hasPoints (song, to) });
    }

    bool isWriting (const ParameterRef& parameter) const override { return written == parameter; }
    bool isPassUnderWay() const override { return written.has_value(); }

private:
    phazite::Song& song;
    juce::StringArray told;

    void tell (const char* what, const ParameterRef& parameter)
    {
        juce::String text (what);
        text << " " << parameter.parameter << " " << juce::String (phazite::getValueSetByHand (song, parameter), 2);

        if (phazite::Gesture::isInProgress (song))
            text << " in a drag";
        else if (phazite::isChangeInStep (song))
            text << " in a step";

        told.add (text);
    }

    JUCE_DECLARE_NON_COPYABLE (ToldPasses)
};

// A song's values set by hand as what plays it hears them: how many were set among many at once, and how many alone.
class ValuesHeard final : private phazite::Song::ParameterListener
{
public:
    explicit ValuesHeard (phazite::Song& s)
        : song (s)
    {
        song.addParameterListener (this);
    }

    ~ValuesHeard() override { song.removeParameterListener (this); }

    int amongMany = 0, alone = 0;

private:
    phazite::Song& song;

    void valueSetByHand (const ParameterRef&, float, bool) override
    {
        if (song.isSettingManyValues())
            ++amongMany;
        else
            ++alone;
    }

    JUCE_DECLARE_NON_COPYABLE (ValuesHeard)
};

// Hears that the files a song plays changed (Song.h: PlayedFilesListener), where its session would, for as long as it lives:
// at each telling it notes what the test looks for then.
class FilesHeard final : private phazite::Song::PlayedFilesListener
{
public:
    FilesHeard (phazite::Song& s, std::function<juce::String()> whatToNote)
        : song (s),
          look (std::move (whatToNote))
    {
        song.addPlayedFilesListener (this);
    }

    ~FilesHeard() override { song.removePlayedFilesListener (this); }

    // What it noted since this was last asked, once for each telling.
    juce::String takeNoted() { return std::exchange (noted, {}).joinIntoString ("; "); }

private:
    phazite::Song& song;
    std::function<juce::String()> look;
    juce::StringArray noted;

    void playedFilesChanged() override { noted.add (look()); }

    JUCE_DECLARE_NON_COPYABLE (FilesHeard)
};

// A reverb at the end of a song's first track, as a step of its own; its ID.
phazite::DeviceID addReverb (phazite::Song& song)
{
    const phazite::UndoStep step (song, "Add Reverb");
    return phazite::test::addOwnDevice (song, phazite::getTrackIDs (song)[0], phazite::devices::Reverb::typeID);
}

void linkController (phazite::Song& song, phazite::MidiController controller, const ParameterRef& parameter)
{
    const phazite::UndoStep step (song, "Link");
    phazite::linkMidiController (song, controller, parameter);
}

void addOnePoint (phazite::Song& song, const ParameterRef& parameter, float position)
{
    const phazite::UndoStep step (song, "Add Point");
    phazite::addPoint (song, parameter, { phazite::BeatPosition::fromBeats (4.0), position, 0.0f });
}

// A song's first track put in a folder, which is a bus, as every new folder is.
phazite::TrackID groupFirstTrack (phazite::Song& song)
{
    const phazite::UndoStep step (song, "Group");
    return phazite::groupIntoFolder (song, { phazite::getTrackIDs (song)[0] }, nullptr);
}

// A channel's volume, by the fader (or a plain folder's VCA) that sets it now.
ParameterRef getVolumeOf (const phazite::Song& song, phazite::TrackID channel)
{
    return { phazite::getFader (song, channel), phazite::getVolumeParameterID (song, channel) };
}

// The steps Undo would take back, oldest first.
juce::String getStepNames (const phazite::Song& song)
{
    return phazite::getHistorySteps (song).done.joinIntoString ("; ");
}

// An audio clip on a song's first track that plays a sound of half a second backwards: from Phazite's render of the file
// given, which is written here, and the render not made yet.
phazite::ClipID addReversedClip (phazite::Song& song, const juce::File& file, double startSeconds)
{
    const phazite::UndoStep step (song, "Add Clip");
    const auto clip = phazite::test::addAudioClip (song, phazite::getTrackIDs (song)[0], "Reversed", phazite::test::writeSound (file, 0.5),
                                                   startSeconds, 0.5);
    phazite::setClipReversed (song, clip, true);
    return clip;
}

// The path of the file that a track's first audio region plays in the plan the engine has now, or nothing while it plays none.
juce::String getPathPlayed (phazite::TrackID track)
{
    const auto* plan = phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine().getPlan();
    REQUIRE (plan != nullptr);

    for (const auto& strip : plan->strips)
        if (strip.id == (std::int64_t) track.getRaw() && ! strip.audio.empty())
            return strip.audio.front().file->getOrigin().upToFirstOccurrenceOf ("|", false, false);

    return {};
}
} // namespace

//==============================================================================
TEST_CASE ("A control's drag tells the song's passes in its step: grabbed once it has begun, let go of before it is kept, taken "
           "back before it is rolled back")
{
    auto song = phazite::createSong();
    const auto reverb = addReverb (*song);
    song->getHistory().clear();
    ToldPasses passes (*song);
    auto size = phazite::makeParameterHandle (*song, { reverb, "size" });
    auto width = phazite::makeParameterHandle (*song, { reverb, "width" });

    size.beginGesture();
    CHECK (passes.takeTold() == "grabbed size 0.50 in a drag");
    size.setValue (0.8f); // told to the song's parameter listeners, as every value set by hand is
    CHECK (passes.takeTold().isEmpty());
    size.endGesture();
    CHECK (passes.takeTold() == "let go size 0.80 in a drag");
    CHECK (getStepNames (*song) == "Change Size");

    size.beginGesture();
    size.setValue (0.2f);
    passes.takeTold();
    size.cancelGesture();
    CHECK (passes.takeTold() == "taken back size 0.20 in a drag");
    CHECK (size.getValue() == doctest::Approx (0.8f));
    CHECK (getStepNames (*song) == "Change Size");

    // One within another's step, as a dot that moves two parameters.
    size.beginGesture();
    width.beginGesture();
    width.endGesture();
    size.endGesture();
    CHECK (passes.takeTold()
           == "grabbed size 0.80 in a drag; grabbed width 1.00 in a drag; let go width 1.00 in a drag; let go size 0.80 in a drag");

    // A value set alone, by a key or a typed text, grabs nothing.
    size.setValue (0.5f);
    CHECK (passes.takeTold().isEmpty());
}

TEST_CASE ("A MIDI controller's burst tells the song's passes of each parameter once, and lets go of it in the burst's step")
{
    auto song = phazite::createSong();
    const auto reverb = addReverb (*song);
    const phazite::MidiController knob { 1, 21 }, other { 1, 22 };
    linkController (*song, knob, { reverb, "size" });
    linkController (*song, other, { reverb, "width" });
    song->getHistory().clear();
    ToldPasses passes (*song);
    phazite::MidiLinker linker (*song);

    // Turned before its first value is set, as a control is grabbed before it moves.
    linker.take (knob, 127);
    linker.take (knob, 0);
    linker.take (other, 0);
    CHECK (passes.takeTold() == "turned size 0.50 in a step; turned width 1.00 in a step");
    linker.endBurst();
    CHECK (passes.takeTold() == "let go size 0.00 in a step; let go width 0.00 in a step");
    CHECK (getStepNames (*song) == "Change Size");

    // One that sets what is set already makes no step, and is let go of outside any.
    linker.take (knob, 0);
    linker.endBurst();
    CHECK (passes.takeTold() == "turned size 0.00 in a step; let go unchanged size 0.00");
    CHECK (getStepNames (*song) == "Change Size");
}

TEST_CASE ("A control grabbed during a MIDI controller's burst: the burst is let go of in its own step first, or in the drag's if it "
           "changed nothing")
{
    auto song = phazite::createSong();
    const auto reverb = addReverb (*song);
    const phazite::MidiController knob { 1, 21 };
    linkController (*song, knob, { reverb, "size" });
    song->getHistory().clear();
    ToldPasses passes (*song);
    phazite::MidiLinker linker (*song);
    auto width = phazite::makeParameterHandle (*song, { reverb, "width" });

    linker.take (knob, 127);
    passes.takeTold();
    width.beginGesture();
    CHECK (passes.takeTold() == "let go size 1.00 in a step; grabbed width 1.00 in a drag");

    // The knob moved during the drag sets its value in the drag's step, as another control the drag moves, and is no burst.
    linker.take (knob, 0);
    CHECK (passes.takeTold().isEmpty());
    CHECK (phazite::getValueSetByHand (*song, { reverb, "size" }) == doctest::Approx (0.0f));
    width.endGesture();
    CHECK (passes.takeTold() == "let go width 1.00 in a drag");
    CHECK (getStepNames (*song) == "Change Size; Change Width");

    // A burst that changed nothing has no step to let go in once a drag has begun, but the drag's.
    linker.take (knob, 0);
    width.beginGesture();
    linker.endBurst();
    width.endGesture();
    CHECK (passes.takeTold()
           == "turned size 0.00 in a step; grabbed width 1.00 in a drag; let go size 0.00 in a drag; let go width 1.00 in a drag");
}

TEST_CASE ("A folder made a plain folder and a bus again tells the song's passes its volume's new name, once its curve has it")
{
    auto song = phazite::createSong();
    const auto folder = groupFirstTrack (*song);
    const auto bus = getVolumeOf (*song, folder);
    addOnePoint (*song, bus, 0.5f);
    ToldPasses passes (*song);

    phazite::setMixedAsBus (*song, folder, false);
    const auto plain = getVolumeOf (*song, folder);
    REQUIRE (plain != bus);
    REQUIRE (passes.renamed.size() == 1);
    CHECK (passes.renamed[0].from == bus);
    CHECK (passes.renamed[0].to == plain);
    CHECK (passes.renamed[0].hadCurve);

    phazite::setMixedAsBus (*song, folder, true);
    const auto again = getVolumeOf (*song, folder);
    REQUIRE (again != plain);
    REQUIRE (passes.renamed.size() == 2);
    CHECK (passes.renamed[1].from == plain);
    CHECK (passes.renamed[1].to == again);
    CHECK (passes.renamed[1].hadCurve);
    CHECK (passes.takeTold().isEmpty()); // no control was grabbed
}

TEST_CASE ("A value set by hand moves its parameter's one point, but while the song's passes write the parameter")
{
    auto song = phazite::createSong();
    const auto reverb = addReverb (*song);
    const ParameterRef size { reverb, "size" };
    addOnePoint (*song, size, 0.5f);
    ToldPasses passes (*song);
    auto handle = phazite::makeParameterHandle (*song, size);

    const auto checkPoint = [&song, &size] (float position)
    {
        const auto points = phazite::getPoints (*song, size);
        REQUIRE (points.size() == 1);
        CHECK (points[0].position == doctest::Approx (position));
    };

    handle.setValue (0.8f);
    checkPoint (0.8f);

    passes.written = size;
    handle.setValue (0.2f);
    checkPoint (0.8f);
    CHECK (handle.getValue() == doctest::Approx (0.2f));

    passes.written = ParameterRef { reverb, "width" }; // another's
    handle.setValue (0.3f);
    checkPoint (0.3f);
}

TEST_CASE ("A song that nothing plays takes the same edits, step for step, as one whose passes are told of them")
{
    // Every kind of edit that tells or asks them: a drag kept and one taken back, on a curve of one point; a burst, and one
    // that changes nothing; and a folder with its volume automated made a plain folder and a bus again.
    const auto edit = [] (phazite::Song& song)
    {
        const auto reverb = addReverb (song);
        const ParameterRef size { reverb, "size" };
        addOnePoint (song, size, 0.5f);
        auto handle = phazite::makeParameterHandle (song, size);
        handle.beginGesture();
        handle.setValue (0.8f);
        handle.endGesture();
        handle.beginGesture();
        handle.setValue (0.2f);
        handle.cancelGesture();

        const phazite::MidiController knob { 1, 21 };
        linkController (song, knob, { reverb, "width" });
        phazite::MidiLinker linker (song);
        linker.take (knob, 30);
        linker.endBurst();
        linker.take (knob, 30);
        linker.endBurst();

        const auto folder = groupFirstTrack (song);
        addOnePoint (song, getVolumeOf (song, folder), 0.5f);
        phazite::setMixedAsBus (song, folder, false);
        phazite::setMixedAsBus (song, folder, true);
    };

    auto heard = phazite::createSong(), alone = phazite::createSong();
    ToldPasses passes (*heard);
    edit (*heard);
    edit (*alone);
    CHECK (passes.takeTold().isNotEmpty());
    CHECK (passes.renamed.size() == 2);
    REQUIRE (alone->getAutomationPasses() == nullptr);

    using phazite::test::SongPart;
    using phazite::test::writeSong;
    const auto differences =
        phazite::test::describeSongDifferences (writeSong (*heard, SongPart::whole), writeSong (*alone, SongPart::whole));
    CHECK (differences.joinIntoString ("\n") == "");
    CHECK (getStepNames (*heard) == getStepNames (*alone));
}

TEST_CASE ("An open song's passes are its session's automation writer: set as the song opens, taken off as it closes")
{
    auto first = phazite::createSong(), second = phazite::createSong();
    CHECK (first->getAutomationPasses() == nullptr);
    phazite::ProjectContext context { phazite::test::getEngineContext() };

    // Opened, another in its place, and the first again.
    phazite::setSong (context, first.get());
    REQUIRE (phazite::getSession (context) != nullptr);
    CHECK (first->getAutomationPasses() == &phazite::getSession (context)->getWriter());

    phazite::setSong (context, second.get());
    CHECK (first->getAutomationPasses() == nullptr);
    CHECK (second->getAutomationPasses() == &phazite::getSession (context)->getWriter());

    phazite::setSong (context, first.get());
    CHECK (first->getAutomationPasses() == &phazite::getSession (context)->getWriter());
    CHECK (second->getAutomationPasses() == nullptr);

    phazite::setSong (context, nullptr);
    CHECK (first->getAutomationPasses() == nullptr);
}

TEST_CASE ("A sound put on a sampler sets its values as many at once, which what hears them reads on the song; a control sets one")
{
    auto song = phazite::createSong();
    phazite::DeviceID sampler;

    {
        const phazite::UndoStep step (*song, "Add Sampler");
        sampler = phazite::test::setOwnInstrument (*song, phazite::getTrackIDs (*song)[0], phazite::devices::Sampler::typeID);
    }

    ValuesHeard heard (*song);
    CHECK_FALSE (song->isSettingManyValues());
    phazite::setFactorySample (*song, sampler, 1); // with its root key, its markers and its loop
    CHECK (heard.amongMany > 1);
    CHECK (heard.alone == 0);
    CHECK_FALSE (song->isSettingManyValues());

    phazite::makeParameterHandle (*song, { sampler, "fine" }).setValue (12.0f);
    CHECK (heard.alone == 1);

    // Within one another, they are one until the outer ends.
    {
        const phazite::Song::ManyValuesSetByHand outer (*song);

        {
            const phazite::Song::ManyValuesSetByHand inner (*song);
            CHECK (song->isSettingManyValues());
        }

        CHECK (song->isSettingManyValues());
    }

    CHECK_FALSE (song->isSettingManyValues());
}

TEST_CASE ("A song tells of renders newly made for its clips once, with all of them in their places, before the call that made them "
           "returns; of none made, nothing")
{
    phazite::test::TemporaryFolder temp;
    auto song = phazite::createSong();
    song->setCacheFolder (temp.folder.getChildFile ("Cache"));
    const std::vector<phazite::ClipID> clips { addReversedClip (*song, temp.folder.getChildFile ("First.wav"), 0.0),
                                               addReversedClip (*song, temp.folder.getChildFile ("Second.wav"), 1.0) };
    const auto countRenders = [&song, &clips]
    {
        const auto there = std::count_if (clips.begin(), clips.end(),
                                          [&song] (phazite::ClipID clip) { return phazite::getPlayedFile (*song, clip).existsAsFile(); });
        return juce::String ((int) there) + " there";
    };

    REQUIRE (countRenders() == "0 there");
    FilesHeard heard (*song, countRenders);
    REQUIRE (phazite::renderMissingClipAudio (*song));
    CHECK (heard.takeNoted() == "2 there");

    REQUIRE (phazite::renderMissingClipAudio (*song));
    CHECK (heard.takeNoted().isEmpty());
}

TEST_CASE ("An open song's session hears of a render made for a clip: the engine has a plan that plays it before the call that made "
           "it returns; a song that has closed tells nobody")
{
    phazite::test::TemporaryFolder temp;
    auto song = phazite::createSong();
    song->setCacheFolder (temp.folder.getChildFile ("Cache"));
    const auto track = phazite::getTrackIDs (*song)[0];
    const auto clip = addReversedClip (*song, temp.folder.getChildFile ("Tone.wav"), 0.0);
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::setSong (context, song.get());

    // With no turn of the message loop between, in which a plan posted, or the context's own renders, would come.
    CHECK (getPathPlayed (track).isEmpty());
    REQUIRE (phazite::renderMissingClipAudio (*song));
    CHECK (getPathPlayed (track) == phazite::getPlayedFile (*song, clip).getFullPathName());

    phazite::setSong (context, nullptr);
    song->tellPlayedFilesChanged(); // its session took itself off as it went, and isn't called
}

TEST_CASE ("A song tells that its project moved once it finds its files in the new folder, and again as the project goes back, where "
           "it can't be saved there")
{
    phazite::test::TemporaryFolder temp;
    juce::String error;
    const auto project = phazite::Project::create (temp.folder.getChildFile ("Unsaved"), "Untitled", error);
    INFO (error.toStdString());
    REQUIRE (project != nullptr);
    auto& song = project->getSong();
    FilesHeard heard (song,
                      [&project, &song]
                      {
                          CHECK (song.getFile() == project->getFile());
                          CHECK (song.getCacheFolder() == project->getCacheFolder());
                          return song.getFile().getFileName();
                      });

    // Whether it moved, once its copy, made in the background, has ended.
    const auto projects = temp.folder.getChildFile ("Projects");
    const auto moveTo = [&project, &projects] (const juce::String& name)
    {
        std::optional<juce::Result> moved;
        const auto copying = project->moveTo (projects, name, [&moved] (const juce::Result& result) { moved = result; });
        REQUIRE (phazite::test::dispatchMessagesUntil ([&moved] { return moved.has_value(); }));
        return moved->wasOk();
    };

    {
        const phazite::WholeFileHook full ([&projects] (const juce::File& written) { return ! written.isAChildOf (projects); });
        CHECK_FALSE (moveTo ("Full"));
    }

    CHECK (heard.takeNoted() == "Full.phazite; Untitled.phazite");
    CHECK (moveTo ("Beat"));
    CHECK (heard.takeNoted() == "Beat.phazite");
}
