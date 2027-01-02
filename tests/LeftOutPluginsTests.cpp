// SPDX-License-Identifier: AGPL-3.0-or-later
// An export tells which plug-ins the song plays without (src/player/project/internal/LeftOutPlugins.h): those that aren't
// installed, didn't load or are off, each with the track it is on, where the export would have heard it and only there.
#include "SandboxedPlugins.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "devices/delay/Delay.h"
#include "devices/drums/DrumSampler.h"
#include "devices/dynamics/Compressor.h"
#include "devices/synth/Synth.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/internal/DrumKit.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Containers.h"
#include "model/mixer/internal/Freeze.h"
#include "model/mixer/internal/Mixer.h"
#include "model/mixer/internal/Sidechain.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "player/project/Export.h"
#include "player/project/internal/Export.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

using phazite::DeviceID;
using phazite::ExportPart;
using phazite::ExportReport;
using phazite::ExportSettings;
using phazite::TrackID;
using phazite::test::at;
using phazite::test::TestSong;

namespace
{
// A plug-in that isn't installed here.
juce::PluginDescription describeMissing (const juce::String& name, bool isInstrument = false)
{
    juce::PluginDescription description;
    description.name = name;
    description.manufacturerName = "Elsewhere";
    description.pluginFormatName = "VST3";
    description.fileOrIdentifier = "C:/Plugins/" + name + ".vst3";
    description.uniqueId = 1234;
    description.isInstrument = isInstrument;
    return description;
}

// Three tracks that each play a note for two bars on Phazite's synth, and what an export of them tells.
struct Song
{
    Song()
    {
        song.rename (song.firstTrack, "Lead");
        tracks = { song.firstTrack, song.addTrack ("Bass"), song.addTrack ("Keys") };

        for (const auto track : tracks)
        {
            song.setInstrument (track, phazite::devices::Synth::typeID);
            song.addNote (song.addMidiClip (track, 0.0, 8.0), 60, 0.0, 1.0);
        }
    }

    phazite::Song& get() const { return *phazite::findSong (song.context); }

    DeviceID add (TrackID channel, const juce::PluginDescription& plugin)
    {
        const phazite::UndoStep step (get(), "Add Plug-in");
        const auto device = phazite::test::addPluginDevice (get(), channel, plugin);
        REQUIRE (device.isValid());
        return device;
    }

    DeviceID addMissing (TrackID channel, const juce::String& name) { return add (channel, describeMissing (name)); }

    // What an export tells, as the settings say.
    juce::StringArray getNotices (const ExportSettings& settings = {})
    {
        std::optional<ExportReport> report;
        const auto file = folder.folder.getChildFile (settings.stems ? "Stems" : "Song.wav");
        const auto running = phazite::startExport (get(), file, settings, [&report] (const ExportReport& r) { report = r; });
        REQUIRE (phazite::test::dispatchMessagesUntil ([&report] { return report.has_value(); }));
        REQUIRE (report->result.wasOk());
        file.deleteRecursively();
        return report->notices;
    }

    phazite::test::TemporaryFolder folder;
    TestSong song;
    std::vector<TrackID> tracks;
};

constexpr const char* notInstalledEnd = " isn't installed on this computer, so the song plays without it.";

ExportSettings stems (std::optional<ExportPart> part = std::nullopt)
{
    ExportSettings settings;
    settings.stems = true;
    settings.part = part;
    return settings;
}
} // namespace

TEST_CASE ("An export names each plug-in that isn't installed with its track, and says nothing where none is missing")
{
    Song s;
    CHECK (s.getNotices().isEmpty());

    s.addMissing (s.tracks[0], "Serum");
    CHECK (s.getNotices() == juce::StringArray { juce::String ("Serum (on Lead)") + notInstalledEnd });
    CHECK (s.getNotices (stems()) == juce::StringArray { juce::String ("Serum (on Lead)") + notInstalledEnd });

    // Twice on one track, it is named once; on two, with both; on more, with how many.
    s.addMissing (s.tracks[0], "Serum");
    CHECK (s.getNotices() == juce::StringArray { juce::String ("Serum (on Lead)") + notInstalledEnd });
    s.addMissing (s.tracks[1], "Serum");
    CHECK (s.getNotices() == juce::StringArray { juce::String ("Serum (on Lead and Bass)") + notInstalledEnd });
    s.addMissing (s.tracks[2], "Serum");
    CHECK (s.getNotices() == juce::StringArray { juce::String ("Serum (on 3 tracks)") + notInstalledEnd });
}

TEST_CASE ("An export that plays without several plug-ins names three of them and says how many more there are")
{
    Song s;
    s.addMissing (s.tracks[0], "Serum");
    s.addMissing (s.tracks[1], "Echo");
    CHECK (
        s.getNotices()
        == juce::StringArray { "Serum (on Lead) and Echo (on Bass) aren't installed on this computer, so the song plays without them." });

    for (const auto* name : { "Wide", "Dusty", "Punch" })
        s.addMissing (s.tracks[2], name);

    CHECK (s.getNotices()
           == juce::StringArray { "Serum (on Lead), Echo (on Bass), Wide (on Keys) and 2 more aren't installed on this computer, so the "
                                  "song plays without them." });
}

TEST_CASE ("An export says nothing of a missing plug-in that it wouldn't have heard")
{
    struct Case
    {
        const char* name;
        std::function<void (Song&, DeviceID)> change;
        bool isTold = false;
        bool isInstrument = false;
    };

    const auto mute = [] (Song& s, int track) { phazite::setTrackMuted (s.get(), s.tracks[(size_t) track], true); };
    const auto solo = [] (Song& s, int track) { phazite::setTrackSoloed (s.get(), s.tracks[(size_t) track], true); };
    const auto send = [] (Song& s, int from, int to, bool beforeFader)
    { REQUIRE (phazite::addSend (s.get(), s.tracks[(size_t) from], s.tracks[(size_t) to], beforeFader).isValid()); };

    // A compressor on the bass that the lead turns down.
    const auto listen = [] (Song& s)
    {
        const auto compressor = phazite::test::addOwnDevice (s.get(), s.tracks[1], phazite::devices::Compressor::typeID);
        phazite::setSidechainSource (s.get(), compressor, s.tracks[0]);
        return compressor;
    };

    const std::vector<Case> cases {
        { "as it is", [] (Song&, DeviceID) {}, true },
        { "the plug-in off", [] (Song& s, DeviceID plugin) { phazite::setDeviceOn (s.get(), plugin, false); } },
        { "its track muted", [&] (Song& s, DeviceID) { mute (s, 0); } },
        { "its clips muted", [] (Song& s, DeviceID) { phazite::toggleClipsMuted (s.get(), phazite::getClips (s.get(), s.tracks[0])); } },
        { "another track soloed", [&] (Song& s, DeviceID) { solo (s, 1); } },
        { "its track soloed", [&] (Song& s, DeviceID) { solo (s, 0); }, true },

        // A mute stops what a track sends after its fader, and neither what it sends before it nor what a sidechain hears.
        { "its track muted, which sends after its fader",
          [&] (Song& s, DeviceID)
          {
              send (s, 0, 1, false);
              mute (s, 0);
          } },
        { "its track muted, which sends before its fader",
          [&] (Song& s, DeviceID)
          {
              send (s, 0, 1, true);
              mute (s, 0);
          },
          true },
        { "its track and the one it sends to muted",
          [&] (Song& s, DeviceID)
          {
              send (s, 0, 1, true);
              mute (s, 0);
              mute (s, 1);
          } },
        { "its track muted, which a sidechain listens to",
          [&] (Song& s, DeviceID)
          {
              listen (s);
              mute (s, 0);
          },
          true },
        { "its track muted, which a sidechain listens to whose device is off",
          [&] (Song& s, DeviceID)
          {
              phazite::setDeviceOn (s.get(), listen (s), false);
              mute (s, 0);
          } },
        { "its bus muted, which sends before its fader",
          [&] (Song& s, DeviceID)
          {
              const auto bus = s.song.addBus ("Group", { s.tracks[0] });
              REQUIRE (phazite::addSend (s.get(), bus, s.tracks[1], true).isValid());
              phazite::setTrackMuted (s.get(), bus, true);
          },
          true },
        { "its bus and its track muted, which sends before its fader",
          [&] (Song& s, DeviceID)
          {
              const auto bus = s.song.addBus ("Group", { s.tracks[0] });
              REQUIRE (phazite::addSend (s.get(), bus, s.tracks[1], true).isValid());
              phazite::setTrackMuted (s.get(), bus, true);
              mute (s, 0);
          } },

        // A folder that isn't a bus silences what is in it too, before it comes to the bus they are all in.
        { "its folder in a muted bus that sends before its fader",
          [] (Song& s, DeviceID)
          {
              const auto folder = s.song.addBus ("Folder", { s.tracks[0] }), bus = s.song.addBus ("Group", { folder });
              phazite::makePlainFolder (s.get(), folder);
              REQUIRE (phazite::addSend (s.get(), bus, s.tracks[1], true).isValid());
              phazite::setTrackMuted (s.get(), bus, true);
          },
          true },
        { "its folder muted, in a muted bus that sends before its fader",
          [] (Song& s, DeviceID)
          {
              const auto folder = s.song.addBus ("Folder", { s.tracks[0] }), bus = s.song.addBus ("Group", { folder });
              phazite::makePlainFolder (s.get(), folder);
              REQUIRE (phazite::addSend (s.get(), bus, s.tracks[1], true).isValid());
              phazite::setTrackMuted (s.get(), bus, true);
              phazite::setTrackMuted (s.get(), folder, true);
          } },

        // Another track's solo silences it, but for what it sends to that one; and one that carries a soloed one's sound plays
        // that, through its effects, and nothing of its own.
        { "a track soloed that it sends to",
          [&] (Song& s, DeviceID)
          {
              send (s, 0, 1, false);
              solo (s, 1);
          },
          true },
        { "a track soloed, and it sends to another",
          [&] (Song& s, DeviceID)
          {
              send (s, 0, 2, true);
              solo (s, 1);
          } },
        { "a track soloed, and it sends to one that carries the soloed one's sound",
          [&] (Song& s, DeviceID)
          {
              send (s, 1, 2, false);
              send (s, 0, 2, true);
              solo (s, 1);
          } },
        { "a track soloed that it sends to before its fader, and it muted",
          [&] (Song& s, DeviceID)
          {
              send (s, 0, 1, true);
              mute (s, 0);
              solo (s, 1);
          } },
        { "its track soloed and muted, which sends before its fader",
          [&] (Song& s, DeviceID)
          {
              send (s, 0, 1, true);
              solo (s, 0);
              mute (s, 0);
          },
          true },
        { "a track soloed that sends to it",
          [&] (Song& s, DeviceID)
          {
              send (s, 1, 0, false);
              solo (s, 1);
          },
          true },
        { "a track soloed that sends to it, and the plug-in an instrument",
          [&] (Song& s, DeviceID)
          {
              send (s, 1, 0, false);
              solo (s, 1);
          },
          false, true },
        { "an instrument", [] (Song&, DeviceID) {}, true, true },
        { "its container off",
          [] (Song& s, DeviceID plugin) { phazite::setDeviceOn (s.get(), phazite::groupIntoContainer (s.get(), { plugin }), false); } },
        { "its chain muted",
          [] (Song& s, DeviceID plugin)
          {
              const auto container = phazite::groupIntoContainer (s.get(), { plugin });
              phazite::setChainMuted (s.get(), phazite::getChains (s.get(), container)[0], true);
          } },
        { "in a container that plays",
          [] (Song& s, DeviceID plugin) { REQUIRE (phazite::groupIntoContainer (s.get(), { plugin }).isValid()); }, true },
        { "its track frozen",
          [] (Song& s, DeviceID)
          {
              const auto sound = phazite::test::writeSound (s.folder.folder.getChildFile ("Frozen.wav"), 4.0);
              phazite::freezeFromFile (s.get(), s.tracks[0], sound);
              REQUIRE (phazite::getFrozenTracks (s.get()).size() == 1);
          } },
    };

    for (const auto& each : cases)
    {
        const std::string name = each.name;
        CAPTURE (name);
        Song s;
        const auto plugin = s.add (s.tracks[0], describeMissing ("Serum", each.isInstrument));

        {
            const phazite::UndoStep step (s.get(), "Change");
            each.change (s, plugin);
        }

        CHECK (s.getNotices().size() == (each.isTold ? 1 : 0));
    }
}

TEST_CASE ("An export tells of a missing plug-in on a drum pad's own track, but where that or its sampler's track is muted")
{
    Song s;
    const auto drums = s.tracks[0];
    const auto sampler = phazite::test::setOwnInstrument (s.get(), drums, phazite::devices::DrumSampler::typeID);
    s.song.addNote (phazite::getClips (s.get(), drums)[0], 36, 1.0, 1.0);
    const auto pad = phazite::givePadItsOwnTrack (s.get(), sampler, 36);
    REQUIRE (pad.isValid());
    phazite::setTrackName (s.get(), pad, "Kick");
    s.addMissing (pad, "Serum");
    const juce::StringArray told { juce::String ("Serum (on Kick)") + notInstalledEnd };
    CHECK (s.getNotices() == told);

    for (const auto track : { drums, pad })
    {
        phazite::setTrackMuted (s.get(), track, true);
        CHECK (s.getNotices().isEmpty());
        phazite::setTrackMuted (s.get(), track, false);
        CHECK (s.getNotices() == told);
    }
}

TEST_CASE ("An export tells of a missing plug-in by where its track plays, a part's as the whole song's")
{
    Song s;
    const auto late = s.song.addTrack ("Late"), idle = s.song.addTrack ("Idle");
    s.song.setInstrument (late, phazite::devices::Synth::typeID);
    s.song.addNote (s.song.addMidiClip (late, 40.0, 8.0), 60, 40.0, 1.0);
    s.addMissing (late, "Serum");
    s.addMissing (idle, "Echo"); // on a track with no clips

    const auto getFor = [&s] (double start, double end, bool loops)
    {
        ExportSettings settings;
        settings.part = ExportPart { { at (start), at (end) }, loops };
        return s.getNotices (settings);
    };

    const juce::StringArray told { juce::String ("Serum (on Late)") + notInstalledEnd };
    CHECK (s.getNotices() == told);
    CHECK (getFor (0.0, 8.0, false).isEmpty());
    CHECK (getFor (40.0, 48.0, false) == told);
    CHECK (getFor (40.0, 48.0, true) == told);
    CHECK (getFor (32.0, 40.0, false).isEmpty());
}

TEST_CASE ("An export tells of a missing plug-in on what its tracks' sound goes through: a bus, a track sent to, and the master for a song")
{
    // On the master: heard in the song, and in none of its stems, which are taken before it.
    {
        Song s;
        s.addMissing (phazite::getMasterID (s.get()), "Loud");
        CHECK (s.getNotices() == juce::StringArray { juce::String ("Loud (on Master)") + notInstalledEnd });
        CHECK (s.getNotices (stems()).isEmpty());

        // And in what goes to a share link, which is the song, with its stems beside it.
        auto link = stems();
        link.format = phazite::ExportSettings::Format::opus;
        link.sampleRate = phazite::opusSampleRate;
        CHECK (s.getNotices (link) == s.getNotices());
    }

    // On a track that only what is sent to it plays, and not once nothing is.
    {
        Song s;
        const auto sentTo = s.song.addEffectTrack (s.tracks[0], phazite::devices::Delay::typeID);
        s.song.rename (sentTo, "Space");
        s.addMissing (sentTo, "Echo");
        CHECK (s.getNotices() == juce::StringArray { juce::String ("Echo (on Space)") + notInstalledEnd });
        phazite::setTrackMuted (s.get(), sentTo, true);
        CHECK (s.getNotices().isEmpty());
    }

    // On a bus, and on a track in it, which reaches the master through it.
    {
        Song s;
        const auto bus = s.song.addBus ("Group", { s.tracks[0], s.tracks[1] });
        s.addMissing (bus, "Glue");
        s.addMissing (s.tracks[0], "Serum");
        const auto notices = s.getNotices();
        REQUIRE (notices.size() == 1);
        CHECK (notices[0].contains ("Glue (on Group)"));
        CHECK (notices[0].contains ("Serum (on Lead)"));
        CHECK (s.getNotices (stems()) == notices);
        phazite::setTrackMuted (s.get(), bus, true);
        CHECK (s.getNotices().isEmpty());
    }
}

TEST_CASE ("An export tells of a plug-in that didn't load, and of those that are off after a crash, each in a sentence of its own")
{
    phazite::test::SandboxedPlugins sandboxed;

    {
        Song s;
        s.song.addEffect (s.tracks[1], "PhaziteTestCrashLoading"); // its helper crashes as it loads
        s.addMissing (s.tracks[0], "Serum");
        CHECK (s.getNotices()
               == juce::StringArray { juce::String ("Serum (on Lead)") + notInstalledEnd,
                                      "Test Crash Loading (on Bass) didn't load, so the song plays without it." });
    }

    // Plug-ins kept off, as a project opens without them after a crash: all of them, the missing one too.
    auto& host = phazite::test::SandboxedPlugins::getHost();
    host.setLoadsPlugins (false);
    const juce::ScopeGuard after { [&host] { host.setLoadsPlugins (true); } };
    Song s;
    s.add (s.tracks[0], phazite::test::TestPlugins::getDescription (phazite::test::TestPlugins::Kind::effect));
    s.addMissing (s.tracks[1], "Echo");
    CHECK (s.getNotices()
           == juce::StringArray { "Plug-ins are off after Phazite closed unexpectedly, so the song plays without Test Effect (on Lead) "
                                  "and Echo (on Bass)." });
}

TEST_CASE ("An export of a song that no session plays tells which plug-ins it plays without too")
{
    const auto song = phazite::createSong();
    const auto track = phazite::ensureTracks (*song, 1)[0];
    phazite::test::TemporaryFolder folder;
    const auto sound = phazite::test::writeSound (folder.folder.getChildFile ("Tone.wav"), 1.0);
    REQUIRE (phazite::test::addAudioClip (*song, track, "Tone", sound, 0.0, 1.0).isValid());

    {
        const phazite::UndoStep step (*song, "Add Plug-in");
        phazite::test::addPluginDevice (*song, track, describeMissing ("Echo"));
    }

    std::optional<ExportReport> report;
    const auto running =
        phazite::startBackgroundExport (*song, phazite::test::SandboxedPlugins::getHost(), folder.folder.getChildFile ("Song.wav"), {},
                                        [&report] (const ExportReport& r) { report = r; });
    REQUIRE (phazite::test::dispatchMessagesUntil ([&report] { return report.has_value(); }));
    REQUIRE (report->result.wasOk());
    REQUIRE (report->notices.size() == 1);
    CHECK (report->notices[0].startsWith ("Echo (on "));
}
