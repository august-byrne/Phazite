// SPDX-License-Identifier: AGPL-3.0-or-later
// DAWproject (model/project/internal/DawProject.h; docs/design/versions.md: DAWproject with versions, steps D1 and D2): a song
// written as one, in DAWproject's names (Project.xsd, version 1.0), what another DAW can't play bounced beside it, and the
// zip, from the song as it is and from an old version.
#include "SessionIdle.h"
#include "SongCheck.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestSong.h"
#include "TestTracks.h"
#include "UiTestHelpers.h"
#include "app/ProjectSession.h"
#include "devices/drums/DrumSampler.h"
#include "devices/eq/Equalizer.h"
#include "devices/sampler/Sampler.h"
#include "devices/synth/Synth.h"
#include "engine/automation/Curve.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/AutomationModel.h"
#include "model/automation/internal/Automation.h"
#include "model/base/Progress.h"
#include "model/base/WholeFile.h"
#include "model/base/internal/ElementView.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SectionsValue.h"
#include "model/base/internal/WholeState.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/internal/DrumKit.h"
#include "model/devices/internal/InstrumentPaths.h"
#include "model/engine/AudioFiles.h"
#include "model/mixer/DeviceType.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/notes/internal/Notes.h"
#include "model/project/internal/DawProject.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/project/internal/UnsavedProjects.h"
#include "model/transport/internal/Tempo.h"
#include "model/versions/VersionsModel.h"
#include "model/versions/internal/VersionHistory.h"
#include "player/devices/InstrumentLoads.h"
#include "player/devices/internal/SamplerInstruments.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/project/internal/DawProjectExport.h"
#include "services/RecentProjects.h"
#include "services/Settings.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string_view>
#include <tuple>
#include <vector>

namespace
{
using namespace phazite::test;

juce::String keepVersion (phazite::ProjectContext& context, const juce::String& name)
{
    REQUIRE (waitForVersionHistory (context));
    phazite::setVersionDraft (context, name, {});
    std::optional<juce::Result> result;
    REQUIRE (phazite::saveVersion (context, [&result] (juce::Result r) { result = r; }));
    REQUIRE (dispatchMessagesUntil ([&result] { return result.has_value(); }, versionHistoryTimeout));
    REQUIRE (result->wasOk());
    REQUIRE (waitForVersionHistory (context));
    return phazite::getLastVersion (context)->id;
}

// The element of a tag whose attribute is a value, anywhere under an element; or nullptr.
const juce::XmlElement* find (const juce::XmlElement& in, const juce::String& tag, const juce::String& attribute, const juce::String& value)
{
    for (const auto* child : in.getChildIterator())
    {
        if (child->hasTagName (tag) && child->getStringAttribute (attribute) == value)
            return child;

        if (const auto* found = find (*child, tag, attribute, value))
            return found;
    }

    return nullptr;
}

// The same in a DAWproject as Phazite read it (readDawProject()): an invalid view for none.
phazite::NodeView find (const phazite::xml::Document& in, std::string_view tag, std::string_view attribute, const juce::String& value)
{
    for (std::uint32_t i = 0; i < in.getNumNodes(); ++i)
        if (const phazite::NodeView element (in, i); element.getTypeName() == tag && element.find (attribute).text() == value)
            return element;

    return {};
}

// A project.xml's text, as its elements say it, read as readDawProject() reads one.
std::unique_ptr<phazite::xml::Document> readProjectXml (const juce::String& text)
{
    return phazite::readDawProjectText ({ text.toRawUTF8(), text.getNumBytesAsUTF8() });
}

juce::String id (const char* prefix, phazite::TrackID track)
{
    return prefix + juce::String ((juce::int64) track.getRaw());
}

// A song with what DAWproject has places for, and a track on Phazite's synth, which another DAW can't play.
struct Song
{
    TestSong s;
    phazite::TrackID bass = s.addTrack ("Bass"), lead = s.addTrack ("Lead");
    phazite::ClipID riff;
    phazite::TrackID echo;

    Song()
    {
        s.setTempo (128.0);
        s.setTimeSignature (3, 4);
        riff = s.addMidiClip (bass, 0.0, 4.0);
        s.addNote (riff, 36, 0.0, 1.0, 100);
        s.addNote (riff, 43, 2.0, 0.5, 127);
        s.setVolume (bass, -6.0f);
        s.setPan (bass, 0.5f);
        s.setInstrument (lead, phazite::devices::Synth::typeID);
        s.addNote (s.addMidiClip (lead, 4.0, 4.0), 60, 0.0, 2.0);
        echo = s.addEffectTrack (bass, phazite::devices::Equalizer::typeID, -12.0f); // an effect of Phazite's own on it, too
        s.addAutomation (s.getVolumeParameter (bass),
                         { { phazite::BeatPosition::fromBeats (0.0), phazite::decibelsToFaderPosition (0.0f) },
                           { phazite::BeatPosition::fromBeats (4.0), phazite::decibelsToFaderPosition (-12.0f) } });
        phazite::insertSection (*phazite::findSong (s.context), phazite::BeatPosition(),
                                { .name = "Intro", .length = phazite::BeatDuration::fromBeats (12.0) });
    }

    phazite::DawProjectContent describe()
    {
        auto& song = *phazite::findSong (s.context);
        song.storeDeviceStates();
        return phazite::describeDawProject (song, "Test", "A comment");
    }
};
} // namespace

TEST_CASE ("A DAWproject's channel names as its destination the track its Out plays into, and a reverb's track the bus it plays into")
{
    Song song;
    const auto keys = song.s.addTrack ("Keys");
    const auto bus = song.s.addBus ("Bus", { keys });
    phazite::setOutput (song.s.context, song.bass, keys);
    phazite::setOutput (song.s.context, song.echo, bus);
    auto content = song.describe();
    const auto destinationOf = [&content] (phazite::TrackID track)
    {
        const auto* found = find (*content.project, "Track", "id", id ("t", track));
        REQUIRE (found != nullptr);
        return found->getChildByName ("Channel")->getStringAttribute ("destination");
    };

    CHECK (destinationOf (song.bass) == id ("c", keys));
    CHECK (destinationOf (song.echo) == id ("c", bus));
    CHECK (destinationOf (keys) == id ("c", bus));
    CHECK (destinationOf (song.lead) == "cmaster");
}

TEST_CASE ("A song as a DAWproject: its tracks, clips and notes, channels and sends, tempo, markers and automation")
{
    Song song;
    auto content = song.describe();
    const auto& project = *content.project;
    CHECK (project.getTagName() == "Project");
    CHECK (project.getStringAttribute ("version") == "1.0");
    CHECK (project.getChildByName ("Application")->getStringAttribute ("name") == "Phazite");

    // The transport.
    const auto* transport = project.getChildByName ("Transport");
    REQUIRE (transport != nullptr);
    CHECK (transport->getChildByName ("Tempo")->getStringAttribute ("value") == "128");
    CHECK (transport->getChildByName ("Tempo")->getStringAttribute ("unit") == "bpm");
    CHECK (transport->getChildByName ("TimeSignature")->getIntAttribute ("numerator") == 3);
    CHECK (transport->getChildByName ("TimeSignature")->getIntAttribute ("denominator") == 4);

    // A track: its channel's volume as a linear gain, its pan from 0 to 1, where its sound goes, and its send.
    const auto* bass = find (project, "Track", "id", id ("t", song.bass));
    REQUIRE (bass != nullptr);
    CHECK (bass->getStringAttribute ("name") == "Bass");
    CHECK (bass->getStringAttribute ("contentType") == "notes");
    const auto* channel = bass->getChildByName ("Channel");
    REQUIRE (channel != nullptr);
    CHECK (channel->getStringAttribute ("role") == "regular");
    CHECK (channel->getStringAttribute ("destination") == "cmaster");
    CHECK (channel->getChildByName ("Volume")->getDoubleAttribute ("value") == doctest::Approx (0.501187).epsilon (0.0001));
    CHECK (channel->getChildByName ("Pan")->getDoubleAttribute ("value") == doctest::Approx (0.75));
    CHECK (channel->getChildByName ("Mute")->getStringAttribute ("value") == "false");
    const auto* send = find (*channel, "Send", "destination", id ("c", song.echo));
    REQUIRE (send != nullptr);
    CHECK (send->getChildByName ("Volume")->getDoubleAttribute ("value") == doctest::Approx (0.251189).epsilon (0.001));

    // Its children in the schema's order.
    juce::StringArray order;

    for (const auto* child : channel->getChildIterator())
        order.add (child->getTagName());

    CHECK (order == juce::StringArray ("Mute", "Pan", "Sends", "Volume"));

    // Its clip and notes, in beats, velocity from 0 to 1.
    const auto* lanes = find (project, "Lanes", "track", id ("t", song.bass));
    REQUIRE (lanes != nullptr);
    const auto* clip = lanes->getChildByName ("Clips")->getChildByName ("Clip");
    REQUIRE (clip != nullptr);
    CHECK (clip->getStringAttribute ("time") == "0");
    CHECK (clip->getStringAttribute ("duration") == "4");
    const auto* notes = clip->getChildByName ("Notes");
    REQUIRE (notes != nullptr);
    REQUIRE (notes->getNumChildElements() == 2);
    const auto* note = find (*notes, "Note", "key", "43");
    REQUIRE (note != nullptr);
    CHECK (note->getStringAttribute ("time") == "2");
    CHECK (note->getStringAttribute ("duration") == "0.5");
    CHECK (note->getDoubleAttribute ("vel") == doctest::Approx (1.0));

    // The fader's automation, as points on its volume: its two, and more between them along the fader's travel.
    const auto* points = find (*lanes, "Points", "id", "q" + id ("c", song.bass) + "v");
    REQUIRE (points != nullptr);
    CHECK (points->getChildByName ("Target")->getStringAttribute ("parameter") == id ("c", song.bass) + "v");
    REQUIRE (points->getNumChildElements() > 3);
    CHECK (points->getChildElement (1)->getDoubleAttribute ("value") == doctest::Approx (1.0).epsilon (0.001));
    CHECK (points->getChildElement (points->getNumChildElements() - 1)->getDoubleAttribute ("value")
           == doctest::Approx (0.251189).epsilon (0.001));

    // The section, as a marker; the master; and the metadata.
    const auto* marker = find (project, "Marker", "name", "Intro");
    REQUIRE (marker != nullptr);
    CHECK (marker->getStringAttribute ("time") == "0");
    const auto* master = find (project, "Track", "id", "tmaster");
    REQUIRE (master != nullptr);
    CHECK (master->getChildByName ("Channel")->getStringAttribute ("role") == "master");
    CHECK (content.metadata->getChildByName ("Title")->getAllSubText() == "Test");
}

TEST_CASE ("A DAWproject's markers are the song's sections, by their starts, each with its name and a colour of its own alone")
{
    // The export reads the song's sections as their value holds them (DawProjectWriter.cpp: writeMarkers(), SectionsValue.h):
    // one that found none would write no markers.
    Song song;
    auto& model = *phazite::findSong (song.s.context);

    {
        const phazite::UndoStep step (model, "Sections");
        phazite::insertSection (
            model, phazite::BeatPosition::fromBeats (28.0),
            { .name = "Outro", .length = phazite::BeatDuration::fromBeats (4.0), .colour = phazite::TrackColourKey::reddishPurple });
        phazite::insertSection (model, phazite::BeatPosition::fromBeats (12.0),
                                { .name = "Drop", .length = phazite::BeatDuration::fromBeats (16.0), .role = "drop" });
    }

    const auto content = song.describe();
    const auto* markers = find (*content.project, "Markers", "id", "markers");
    REQUIRE (markers != nullptr);
    juce::StringArray written;

    for (const auto* marker : markers->getChildIterator())
        written.add (marker->getStringAttribute ("time") + " " + marker->getStringAttribute ("name") + " "
                     + marker->getStringAttribute ("color", "none"));

    CHECK (written.joinIntoString (", ") == "0 Intro none, 12 Drop none, 28 Outro #cc79a7");
}

namespace
{
// A point of a lane as a DAWproject holds it: its time in beats, its value in the lane's unit, and whether it holds to the
// next point (else a straight line to it).
struct WrittenPoint
{
    double time = 0.0, value = 0.0;
    bool held = false;
};

std::vector<WrittenPoint> readPoints (const juce::XmlElement& points)
{
    std::vector<WrittenPoint> read;

    for (const auto* point : points.getChildWithTagNameIterator ("RealPoint"))
        read.push_back ({ point->getDoubleAttribute ("time"), point->getDoubleAttribute ("value"),
                          point->getStringAttribute ("interpolation") == "hold" });

    return read;
}

// What another DAW plays of them at a beat: the first's value before it and the last's after; a held point's value up to
// the next; else a straight line between the points either side (at two points at one beat, the later's).
double playWritten (const std::vector<WrittenPoint>& points, double beat)
{
    const auto next = std::upper_bound (points.begin(), points.end(), beat, [] (double b, const WrittenPoint& p) { return b < p.time; });

    if (next == points.begin())
        return points.front().value;

    const auto& from = *(next - 1);

    if (next == points.end() || from.held)
        return from.value;

    return from.value + (next->value - from.value) * (beat - from.time) / (next->time - from.time);
}

// A level in linear gain in decibels, below -80 dB (where nothing is heard) as -80 dB.
double toFlooredDecibels (double gain)
{
    return gain > 0.0 ? std::max (-80.0, 20.0 * std::log10 (gain)) : -80.0;
}
} // namespace

TEST_CASE ("A DAWproject's automation plays Phazite's lines in another DAW: points along each, its straight lines within 0.1 dB")
{
    // Known bug 193: the export wrote a volume lane's points as linear gain with straight lines between them, while Phazite
    // plays a straight line along the fader's travel, so another DAW played other levels between them (a line from 0 dB to
    // -24 dB was 3.1 dB louder halfway), and left bent lines out. Each line now has points along it until DAWproject's straight
    // lines stay within 0.1 dB of Phazite's (a thousandth of the range on a pan), with no more points than that takes.
    Song song;
    auto& context = song.s.context;
    const auto at = [] (double beat) { return phazite::BeatPosition::fromBeats (beat); };
    const auto level = [] (float decibels) { return phazite::decibelsToFaderPosition (decibels); };
    const auto volume = song.s.getVolumeParameter (song.bass);
    const phazite::BeatRange all { phazite::BeatPosition(), phazite::BeatDuration::fromBeats (100.0) };

    // The volume: straight, bent both ways, from silence, held and jumping at a line's end, jumping at a line's start, a jump
    // between two points at one beat, and bent nearly all the way.
    phazite::replaceAutomationPoints (context, volume, all,
                                      { { at (0.0), level (0.0f), 0.0f },
                                        { at (4.0), level (-24.0f), 0.6f },
                                        { at (6.0), level (0.0f), -0.3f },
                                        { at (8.0), 0.0f, 0.0f },
                                        { at (10.0), level (6.0f), 1.0f },
                                        { at (11.0), level (-6.0f), -1.0f },
                                        { at (12.0), level (-20.0f), 0.0f },
                                        { at (12.0), level (-3.0f), 0.95f },
                                        { at (13.0), level (-40.0f), 0.0f } });

    // The send's level from silence to 0 dB, straight; the pan bent.
    const phazite::ParameterRef send { phazite::getSends (context, song.bass).front().id, phazite::schema::sendLevelParameter };
    phazite::replaceAutomationPoints (context, send, all, { { at (0.0), 0.0f, 0.0f }, { at (8.0), level (0.0f), 0.0f } });
    const auto pan = song.s.getPanParameter (song.bass);
    phazite::replaceAutomationPoints (context, pan, all, { { at (0.0), 0.2f, 0.7f }, { at (4.0), 0.9f, -0.4f }, { at (8.0), 0.5f, 0.0f } });

    auto content = song.describe();
    const auto* lanes = find (*content.project, "Lanes", "track", id ("t", song.bass));
    REQUIRE (lanes != nullptr);

    // Each lane read back, as another DAW plays it, against Phazite's line at many places.
    const auto check = [&] (const phazite::ParameterRef& parameter, const juce::String& target, bool inDecibels, size_t mostPoints)
    {
        CAPTURE (target);
        const auto* points = find (*lanes, "Points", "id", "q" + target);
        REQUIRE (points != nullptr);
        CHECK (points->getStringAttribute ("unit") == (inDecibels ? "linear" : "normalized"));
        const auto written = readPoints (*points);
        CHECK (written.size() <= mostPoints);

        std::vector<phazite::engine::CurvePoint> phazites;

        for (const auto& point : phazite::getAutomationPoints (context, parameter))
            phazites.push_back ({ point.beat.inBeats(), point.position, point.curve });

        const phazite::engine::Curve line (phazites);
        auto furthest = 0.0;

        for (int k = 0; k < 20000; ++k)
        {
            const auto beat = 14.0 * (k + 0.371) / 20000.0;
            const auto position = line.getPositionAt (beat);
            const auto played = playWritten (written, beat);
            furthest = std::max (furthest, inDecibels ? std::abs (toFlooredDecibels (played)
                                                                  - toFlooredDecibels (juce::Decibels::decibelsToGain (
                                                                      (double) phazite::faderPositionToDecibels (position), -100.0)))
                                                      : std::abs (played - position));
        }

        CHECK (furthest <= (inDecibels ? 0.1 : 0.001) + 1.0e-6);
        return written.size();
    };

    const auto volumePoints = check (volume, id ("c", song.bass) + "v", true, 300);
    const auto sendPoints = check (send, id ("c", song.bass) + "s" + juce::String ((juce::int64) send.device.getRaw()) + "v", true, 100);
    check (pan, id ("c", song.bass) + "p", false, 100);
    MESSAGE ("volume: " << volumePoints << " points, send: " << sendPoints);

    // The send's lane names the send's volume, as its channel writes it.
    const auto* channel = find (*content.project, "Track", "id", id ("t", song.bass))->getChildByName ("Channel");
    CHECK (find (*channel, "Volume", "id", id ("c", song.bass) + "s" + juce::String ((juce::int64) send.device.getRaw()) + "v") != nullptr);
}

TEST_CASE ("A DAWproject holds a plug-in's automation: the parameters its curves automate, and each curve's points")
{
    // What an export writes of the automation it reads from the song's curves, as values (DawProjectWriter.cpp: writePlugin(),
    // its automated parameters; writeAutomation(), each curve's points): an export that found no curve would leave both out.
    // A VST3 that isn't installed here: it plays nothing, but is saved, and written, as it is.
    Song song;
    auto& model = *phazite::findSong (song.s.context);
    juce::PluginDescription description;
    description.name = "Delay";
    description.pluginFormatName = "VST3";
    description.manufacturerName = "Elsewhere";
    description.fileOrIdentifier = "C:/Plug-ins/Delay.vst3";
    const auto plugin = phazite::test::addPluginDevice (model, song.bass, description);
    REQUIRE (plugin.isValid());
    const phazite::ParameterRef feedback { plugin, "7" };
    phazite::addPoint (model, feedback, { phazite::BeatPosition::fromBeats (0.0), 0.25f, 0.0f });
    phazite::addPoint (model, feedback, { phazite::BeatPosition::fromBeats (4.0), 0.75f, 0.0f });

    const auto content = song.describe();
    const auto target = "d" + juce::String ((juce::int64) plugin.getRaw()) + "p7";
    const auto* written = find (*content.project, "Vst3Plugin", "id", "d" + juce::String ((juce::int64) plugin.getRaw()));
    REQUIRE (written != nullptr);
    const auto* parameters = written->getChildByName ("Parameters");
    REQUIRE (parameters != nullptr);
    const auto* parameter = find (*parameters, "RealParameter", "id", target);
    REQUIRE (parameter != nullptr);
    CHECK (parameter->getIntAttribute ("parameterID") == 7);

    const auto* lanes = find (*content.project, "Lanes", "track", id ("t", song.bass));
    REQUIRE (lanes != nullptr);
    const auto* points = find (*lanes, "Points", "id", "q" + target);
    REQUIRE (points != nullptr);
    CHECK (points->getChildByName ("Target")->getStringAttribute ("parameter") == target);
    const auto read = readPoints (*points);
    REQUIRE (read.size() >= 2);
    CHECK (read.front().time == doctest::Approx (0.0));
    CHECK (read.front().value == doctest::Approx (0.25));
    CHECK (read.back().time == doctest::Approx (4.0));
    CHECK (read.back().value == doctest::Approx (0.75));
}

TEST_CASE ("What another DAW can't play is bounced beside it: the track muted with its notes, its sound on an audio track")
{
    Song song;
    auto content = song.describe();
    const auto& project = *content.project;

    // Phazite's synth on Lead, and on the sent-to track: each bounced, the sent-to track's sends kept.
    REQUIRE (content.bounces.size() == 2);
    CHECK (content.bounces[0].first == song.lead);
    CHECK (content.bounces[1].first == song.echo);

    const auto* lead = find (project, "Track", "id", id ("t", song.lead));
    REQUIRE (lead != nullptr);
    CHECK (lead->getChildByName ("Channel")->getChildByName ("Mute")->getStringAttribute ("value") == "true");
    CHECK (lead->getChildByName ("Channel")->getChildByName ("Devices") == nullptr);
    const auto* bounce = find (project, "Track", "id", id ("t", song.lead) + "b");
    REQUIRE (bounce != nullptr);
    CHECK (bounce->getStringAttribute ("name") == "Lead (bounce)");
    CHECK (bounce->getStringAttribute ("contentType") == "audio");
    CHECK (find (project, "File", "path", "bounces/" + juce::String ((juce::int64) song.lead.getRaw()) + ".wav") != nullptr);
    CHECK (find (*find (project, "Lanes", "track", id ("t", song.lead)), "Note", "key", "60") != nullptr); // its notes, kept

    // The sent-to track's channel stays an effect channel, muted, its sends fed into it; its bounce plays what they sent
    // through it.
    const auto* echo = find (project, "Track", "id", id ("t", song.echo));
    REQUIRE (echo != nullptr);
    CHECK (echo->getChildByName ("Channel")->getStringAttribute ("role") == "effect");
    CHECK (echo->getChildByName ("Channel")->getChildByName ("Mute")->getStringAttribute ("value") == "true");
    const auto* echoBounce = find (project, "Track", "id", id ("t", song.echo) + "b");
    REQUIRE (echoBounce != nullptr);
    CHECK (echoBounce->getChildByName ("Channel")->getStringAttribute ("role") == "regular");
    CHECK (content.metadata->getChildByName ("Comment")->getAllSubText() == "A comment"); // nothing else left out
}

TEST_CASE ("A drum pad's own track has a channel like any track's in a DAWproject, not an effect's, though it only takes in others")
{
    TestSong s;
    auto& song = *phazite::findSong (s.context);
    const auto drums = s.addTrack ("Drums");
    const auto sampler = phazite::test::setOwnInstrument (song, drums, phazite::devices::DrumSampler::typeID);
    const auto pad = phazite::givePadItsOwnTrack (song, sampler, 36);
    REQUIRE (pad.isValid());
    REQUIRE (phazite::takesInOnly (song, pad));
    song.storeDeviceStates();
    const auto content = phazite::describeDawProject (song, "Test", {});
    const auto* track = find (*content.project, "Track", "id", id ("t", pad));
    REQUIRE (track != nullptr);
    CHECK (track->getChildByName ("Channel")->getStringAttribute ("role") == "regular");
}

TEST_CASE ("A track whose modulators or macros modulate something is bounced for its modulation; one whose modulate nothing isn't")
{
    // What the export reads of a track's modulation (DawProjectWriter.cpp: findWhyBounced(), by Modulation.h's
    // hasModulations()), built through the model, so that it holds wherever the song keeps its modulation: a track with no
    // devices whose LFO moves its volume, one whose macro moves its pan, and one with an LFO that moves nothing.
    TestSong s;
    const auto moved = s.addTrack ("Moved"), panned = s.addTrack ("Panned"), still = s.addTrack ("Still");
    s.modulate (s.addModulator (moved, phazite::ModulatorType::lfo), s.getVolumeParameter (moved), 0.5f);
    s.modulate (s.addModulator (panned, phazite::ModulatorType::macro), s.getPanParameter (panned), -0.25f);
    s.addModulator (still, phazite::ModulatorType::lfo);

    auto& song = *phazite::findSong (s.context);
    song.storeDeviceStates();
    const auto content = phazite::describeDawProject (song, "Test", {});
    REQUIRE (content.bounces.size() == 2);
    CHECK (content.bounces[0].first == moved);
    CHECK (content.bounces[1].first == panned);
    CHECK (find (*content.project, "Track", "id", id ("t", still) + "b") == nullptr);
}

TEST_CASE ("A DAWproject's audio clip plays its part of the file, and one whose part ends at 0 plays nothing, as in Phazite")
{
    // A saved end of 0 (an empty file's, or a part set to nothing) is a clip that plays nothing in Phazite, so the clip
    // another DAW reads stops where it starts: never the whole file, which only a clip without an end plays.
    Song song;
    TemporaryFolder sounds;
    const auto drums = song.s.addTrack ("Drums");
    const auto sound = writeSound (sounds.folder.getChildFile ("Loop.wav"), 1.0);
    song.s.addAudioClip (drums, sound, 0.0);
    const auto nothing = song.s.addAudioClip (drums, sound, 8.0);
    auto& s = *phazite::findSong (song.s.context);

    {
        const phazite::UndoStep step (s, "Trim");
        auto value = *phazite::getClipValue (s, nothing);
        value.start = phazite::BeatPosition::fromBeats (8.0);
        value.fileStart = 0.0;
        value.fileEnd = 0.0;
        phazite::setClip (s, value);
    }

    REQUIRE (phazite::copyWholeClip (s, nothing).hasProperty (phazite::schema::clipFileEnd)); // saved, as 0
    REQUIRE (phazite::getFilePart (*phazite::getClipValue (s, nothing)).end == 0.0);

    auto content = song.describe();
    const auto* lanes = find (*content.project, "Lanes", "track", id ("t", drums));
    REQUIRE (lanes != nullptr);
    const auto* whole = find (*lanes, "Clip", "time", "0");
    const auto* empty = find (*lanes, "Clip", "time", "8");
    REQUIRE (whole != nullptr);
    REQUIRE (empty != nullptr);

    CHECK (whole->getDoubleAttribute ("playStart") == 0.0);
    CHECK (whole->getDoubleAttribute ("playStop") == doctest::Approx (1.0));
    CHECK (whole->getDoubleAttribute ("duration") > 0.0);

    CHECK (empty->getDoubleAttribute ("playStart") == 0.0);
    CHECK (empty->getDoubleAttribute ("playStop") == empty->getDoubleAttribute ("playStart"));
    CHECK (empty->getDoubleAttribute ("duration") == 0.0);
}

TEST_CASE ("Export as DAWproject writes a zip of project.xml, metadata.xml, the clips' audio and the bounces, of a version too")
{
    Song song;
    TemporaryFolder sounds;
    const auto drums = song.s.addTrack ("Drums");
    song.s.addAudioClip (drums, writeSound (sounds.folder.getChildFile ("Loop.wav"), 1.0), 8.0);
    const auto first = keepVersion (song.s.context, "First");
    song.s.setTempo (90.0);

    phazite::CommandRegistry commands;
    phazite::addVersionCommands (commands, song.s.context, [] (std::function<void (bool)> then) { then (true); }, song.s.renders);
    const auto exportOf = [&song, &commands] (const juce::String& version)
    {
        phazite::selectVersion (song.s.context, version);
        song.s.renders.finished.clear();
        song.s.renders.wrote.clear();
        REQUIRE (commands.invoke ("version.exportDawProject"));
        REQUIRE (dispatchMessagesUntil ([&song] { return ! song.s.renders.finished.isEmpty(); }));
        INFO (song.s.renders.finished.joinIntoString ("\n").toStdString());
        REQUIRE (song.s.renders.finished[0].endsWith (": ok"));
        REQUIRE (song.s.renders.wrote.size() == 1);
        return song.s.renders.wrote[0];
    };

    // The song as it is.
    CHECK (phazite::getCurrentName (*commands.find ("version.exportDawProject")) == "Export as DAWproject...");
    const auto now = exportOf ({});
    CHECK (now.getFileName() == song.s.getProject().getFile().getFileNameWithoutExtension() + ".dawproject");
    CHECK (now.getParentDirectory().getFileName() == "Renders");

    juce::ZipFile zip (now);
    juce::StringArray entries;

    for (int i = 0; i < zip.getNumEntries(); ++i)
        entries.add (zip.getEntry (i)->filename);

    CHECK (entries.contains ("project.xml"));
    CHECK (entries.contains ("metadata.xml"));
    CHECK (entries.contains ("audio/Loop.wav"));
    CHECK (entries.contains ("bounces/" + juce::String ((juce::int64) song.lead.getRaw()) + ".wav"));

    const std::unique_ptr<juce::InputStream> projectStream (zip.createStreamForEntry (entries.indexOf ("project.xml")));
    REQUIRE (projectStream != nullptr);
    const auto project = juce::parseXML (projectStream->readEntireStreamAsString());
    REQUIRE (project != nullptr);
    CHECK (project->getChildByName ("Transport")->getChildByName ("Tempo")->getStringAttribute ("value") == "90");

    // The bounce's clip, as long as its file.
    const auto* bounceClip = find (*find (*project, "Lanes", "track", id ("t", song.lead) + "b"), "Clip", "time", "0");
    REQUIRE (bounceClip != nullptr);
    CHECK (bounceClip->getDoubleAttribute ("duration") > 4.0);
    CHECK (bounceClip->getChildByName ("Audio")->getDoubleAttribute ("duration") > 1.0);

    // An old version: its own song, named for it, its comment naming it.
    phazite::selectVersion (song.s.context, first);
    CHECK (phazite::getCurrentName (*commands.find ("version.exportDawProject")) == "Export \"First\" as DAWproject...");
    const auto old = exportOf (first);
    CHECK (old.getFileName().endsWith (" - First.dawproject"));
    juce::ZipFile oldZip (old);
    const std::unique_ptr<juce::InputStream> oldProject (oldZip.createStreamForEntry (oldZip.getIndexOfFileName ("project.xml")));
    const std::unique_ptr<juce::InputStream> oldMetadata (oldZip.createStreamForEntry (oldZip.getIndexOfFileName ("metadata.xml")));
    REQUIRE (oldProject != nullptr);
    REQUIRE (oldMetadata != nullptr);
    CHECK (juce::parseXML (oldProject->readEntireStreamAsString())
               ->getChildByName ("Transport")
               ->getChildByName ("Tempo")
               ->getStringAttribute ("value")
           == "128");
    CHECK (oldMetadata->readEntireStreamAsString().contains ("(" + first + ")"));
}

TEST_CASE ("An old version's DAWproject bounces its sampler's instrument, which the open song no longer names, loaded in the "
           "background before it renders")
{
    // The instrument taken off since, and let go of whole (nothing kept): the old version's render loads it again, in the
    // background as its plug-ins load (SamplerInstruments.h: OwnInstrumentLoads), reading nothing on the message thread.
    Song song;
    TemporaryFolder sounds;
    const auto folder = sounds.folder.getChildFile ("Tone");
    writeSound (folder.getChildFile ("tone.wav"), 2.0, 330.0, 0.5f);
    const auto instrument = folder.getChildFile ("Tone.sfz");
    REQUIRE (instrument.replaceWithText ("<region> sample=tone.wav pitch_keycenter=60\n"));

    auto& played = *phazite::findSong (song.s.context);
    const auto keys = song.s.addTrack ("Keys");
    const auto sampler = song.s.setInstrument (keys, phazite::devices::Sampler::typeID);
    const auto loadsBefore = phazite::countInstrumentLoadsAlive();
    REQUIRE (phazite::setSamplerInstrument (played, sampler, instrument));
    song.s.addNote (song.s.addMidiClip (keys, 0.0, 4.0), 60, 0.0, 3.0);
    REQUIRE (runTimersUntil ([&] { return phazite::getInstrumentInfo (played, sampler).state == phazite::InstrumentInfo::State::loaded; }));
    const auto first = keepVersion (song.s.context, "First");

    phazite::setKeptInstrumentBytes (0);
    phazite::clearSamplerInstrument (played, sampler);
    REQUIRE (runTimersUntil ([loadsBefore] { return phazite::countInstrumentLoadsAlive() == loadsBefore; }));

    std::atomic<int> readOnMessageThread { 0 }, read { 0 };
    phazite::setInstrumentReadHook (
        [&] (const juce::File&)
        {
            ++read;

            if (juce::MessageManager::existsAndIsCurrentThread())
                ++readOnMessageThread;
        });

    phazite::CommandRegistry commands;
    phazite::addVersionCommands (commands, song.s.context, [] (std::function<void (bool)> then) { then (true); }, song.s.renders);
    phazite::selectVersion (song.s.context, first);
    REQUIRE (commands.invoke ("version.exportDawProject"));
    REQUIRE (dispatchMessagesUntil ([&song] { return ! song.s.renders.finished.isEmpty(); }));
    phazite::setInstrumentReadHook (nullptr);
    phazite::setKeptInstrumentBytes (phazite::mostKeptInstrumentBytes);
    INFO (song.s.renders.finished.joinIntoString ("\n").toStdString());
    REQUIRE (song.s.renders.finished[0].endsWith (": ok"));
    REQUIRE (song.s.renders.wrote.size() == 1);

    CHECK (read.load() == 2); // the text and its recording
    CHECK (readOnMessageThread.load() == 0);

    juce::ZipFile zip (song.s.renders.wrote[0]);
    const auto entry = "bounces/" + juce::String ((juce::int64) keys.getRaw()) + ".wav";
    const auto index = zip.getIndexOfFileName (entry);
    REQUIRE (index >= 0);
    const auto unpacked = sounds.folder.getChildFile ("Unpacked");
    REQUIRE (zip.uncompressEntry (index, unpacked).wasOk());
    const std::unique_ptr<juce::AudioFormatReader> reader (phazite::getAudioFormats().createReaderFor (unpacked.getChildFile (entry)));
    REQUIRE (reader != nullptr);
    juce::AudioBuffer<float> bounce ((int) reader->numChannels, (int) reader->lengthInSamples);
    REQUIRE (reader->read (&bounce, 0, bounce.getNumSamples(), 0, true, true));
    CHECK (bounce.getMagnitude (0, 0, bounce.getNumSamples()) > 0.1f);
}

namespace
{
// What another DAW does to a DAWproject as it saves it again: its elements' ids its own ("id0" on), and its numbers to six
// decimals.
void saveAsAnotherDaw (juce::XmlElement& project)
{
    std::map<juce::String, juce::String> ids;
    const std::function<void (juce::XmlElement&)> collect = [&] (juce::XmlElement& element)
    {
        if (element.hasAttribute ("id"))
            ids.emplace (element.getStringAttribute ("id"), "id" + juce::String ((int) ids.size()));

        for (auto* child : element.getChildIterator())
            collect (*child);
    };

    const std::function<void (juce::XmlElement&)> rewrite = [&] (juce::XmlElement& element)
    {
        for (const auto* name : { "id", "destination", "track", "parameter" })
            if (const auto found = ids.find (element.getStringAttribute (name)); element.hasAttribute (name) && found != ids.end())
                element.setAttribute (name, found->second);

        for (const auto* name : { "value", "time", "duration", "vel", "playStart", "playStop" })
            if (element.hasAttribute (name) && element.getStringAttribute (name).containsOnly ("0123456789.-"))
                element.setAttribute (name, juce::String (element.getDoubleAttribute (name), 6));

        for (auto* child : element.getChildIterator())
            rewrite (*child);
    };

    collect (project);
    rewrite (project);
}

juce::String findBranch (const phazite::ProjectContext& context, const juce::String& name)
{
    for (const auto& branch : phazite::getBranches (context))
        if (branch.name == name)
            return branch.id;

    return {};
}

std::vector<int> getPitches (const phazite::Song& song, phazite::ClipID clip)
{
    std::vector<int> pitches;

    for (const auto& note : phazite::copyWholeClip (song, clip))
        if (note.hasType (phazite::schema::NOTE))
            pitches.push_back ((int) note[phazite::schema::notePitch]);

    std::sort (pitches.begin(), pitches.end());
    return pitches;
}
} // namespace

TEST_CASE ("A DAWproject opens as a new song: its tracks with their notes, audio and faders, its tempo and its markers")
{
    Song song;
    TemporaryFolder sounds;
    const auto drums = song.s.addTrack ("Drums");
    song.s.addAudioClip (drums, writeSound (sounds.folder.getChildFile ("Loop.wav"), 1.0), 8.0);
    auto content = song.describe();
    content.bounces.clear(); // what another DAW would play of Lead, not rendered here
    const auto file = sounds.folder.getChildFile ("Song.dawproject");
    REQUIRE (phazite::writeDawProject (content, {}, file).wasOk());

    const auto read = phazite::readDawProject (file);
    REQUIRE (read.project != nullptr);
    CHECK (read.fromVersion.isEmpty());
    TestSong into;
    const auto said = phazite::takeDawProject (*phazite::findSong (into.context), read);
    const auto& imported = *phazite::findSong (into.context);

    // Its tracks (the bounces Phazite added left out), in place of the new song's own, in the order they were.
    juce::StringArray names, written;
    std::map<juce::String, phazite::TrackID> tracks;

    for (const auto track : phazite::getTrackIDs (imported))
    {
        names.add (phazite::getTrackName (imported, track));
        tracks[names[names.size() - 1]] = track;
    }

    for (const auto track : phazite::getTrackIDs (*phazite::findSong (song.s.context)))
        written.add (phazite::getTrackName (*phazite::findSong (song.s.context), track));

    CHECK (names == written);
    REQUIRE (tracks.count ("Bass") == 1);
    REQUIRE (tracks.count ("Lead") == 1);
    REQUIRE (tracks.count ("Drums") == 1);
    CHECK (phazite::getChannelVolume (imported, tracks["Bass"]) == doctest::Approx (-6.0f).epsilon (0.001));
    CHECK (phazite::getChannelPan (imported, tracks["Bass"]) == doctest::Approx (0.5f));
    CHECK (phazite::test::getTrackProperty (imported, tracks["Lead"], phazite::schema::trackMute)); // muted, beside its bounce

    // Bass's notes; Drums' audio, copied out into the song's Audio folder.
    const auto riff = phazite::getClipValues (imported, tracks["Bass"]);
    REQUIRE_FALSE (riff.empty());
    CHECK (getPitches (imported, riff.front().id) == std::vector<int> { 36, 43 });
    const auto loop = phazite::getClipValues (imported, tracks["Drums"]);
    REQUIRE_FALSE (loop.empty());
    CHECK (loop.front().start.inBeats() == doctest::Approx (8.0));
    CHECK (imported.getFile().getSiblingFile ("Audio").getChildFile ("Loop.wav").existsAsFile());

    // The tempo, the time signature, the section; and what it couldn't take, said.
    CHECK (phazite::getTempo (imported) == doctest::Approx (128.0));
    CHECK (phazite::getTimeSignatureChanges (imported).front().signature.numerator == 3);
    REQUIRE (phazite::getSections (imported).size() == 1);
    CHECK (phazite::getSections (imported).front().name == "Intro");
    CHECK (said.contains ("Bass: its sends"));
    CHECK_FALSE (said.joinIntoString ("\n").containsIgnoreCase ("time signature")); // one, which it took
}

TEST_CASE ("A DAWproject opened as a new song says which tracks' outputs it didn't take: into another track, and nowhere")
{
    // They came in dry in the master, with their sends alone named.
    Song song;
    TemporaryFolder folder;
    phazite::setOutput (song.s.context, song.lead, song.bass);
    phazite::setNoOutput (song.s.context, song.bass);
    auto content = song.describe();
    content.bounces.clear();
    const auto importedFrom = [&folder, &content] (const juce::String& name)
    {
        const auto file = folder.folder.getChildFile (name);
        REQUIRE (phazite::writeDawProject (content, {}, file).wasOk());
        const auto read = phazite::readDawProject (file);
        REQUIRE (read.project != nullptr);
        TestSong into;
        return phazite::takeDawProject (*phazite::findSong (into.context), read);
    };
    auto said = importedFrom ("Song.dawproject");
    INFO (said.joinIntoString (" | ").toStdString());
    CHECK (said.contains ("Lead: its output, so it plays into the master"));
    CHECK (said.contains ("Bass: its output, so it plays into the master"));

    // The others, into the master as here, say nothing; nor does any track of a file that says of none where it goes.
    const auto count = [&said]
    { return (int) std::count_if (said.begin(), said.end(), [] (const juce::String& each) { return each.contains ("its output"); }); };
    CHECK (count() == 2);
    const std::function<void (juce::XmlElement&)> forget = [&forget] (juce::XmlElement& element)
    {
        if (element.hasTagName ("Channel"))
            element.removeAttribute ("destination");

        for (auto* child : element.getChildIterator())
            forget (*child);
    };
    forget (*content.project);
    said = importedFrom ("Says none.dawproject");
    CHECK (count() == 0);
}

TEST_CASE ("A DAWproject's clips open as the file holds them: a MIDI clip that starts into its notes, an audio clip's part and fades")
{
    // Bass's riff trimmed at its start, so that it starts a beat into its notes; a loop on Drums trimmed at both ends, so that
    // it plays a part of its file, and faded in and out. Written as a DAWproject and opened as a new song: each clip's value
    // as the file holds it, where the song's was.
    Song song;
    TemporaryFolder sounds;
    auto& from = *phazite::findSong (song.s.context);
    const auto drums = song.s.addTrack ("Drums");
    const auto loop = song.s.addAudioClip (drums, writeSound (sounds.folder.getChildFile ("Loop.wav"), 2.0), 8.0);

    {
        const phazite::UndoStep step (from, "Shape the clips");
        phazite::trimClipStart (from, song.riff, at (1.0));
        phazite::trimClipStart (from, loop, at (8.5));
        phazite::trimClipEnd (from, loop, at (11.0));
        phazite::setClipFade (from, loop, true, 0.125);
        phazite::setClipFade (from, loop, false, 0.25);
    }

    const auto riffWritten = phazite::getClipValue (from, song.riff).value();
    const auto loopWritten = phazite::getClipValue (from, loop).value();
    REQUIRE (riffWritten.offset.inBeats() == doctest::Approx (1.0));
    REQUIRE (loopWritten.fileStart > 0.0);
    REQUIRE (loopWritten.fileEnd < 2.0);

    auto content = song.describe();
    content.bounces.clear(); // what another DAW would play of Lead, not rendered here
    const auto file = sounds.folder.getChildFile ("Song.dawproject");
    REQUIRE (phazite::writeDawProject (content, {}, file).wasOk());
    const auto read = phazite::readDawProject (file);
    REQUIRE (read.project != nullptr);
    TestSong into;
    phazite::takeDawProject (*phazite::findSong (into.context), read);
    const auto& imported = *phazite::findSong (into.context);

    const auto onTrack = [&imported] (const juce::String& name)
    {
        for (const auto track : phazite::getTrackIDs (imported))
            if (phazite::getTrackName (imported, track) == name)
                return phazite::getClips (imported, track);

        return std::vector<phazite::ClipID>();
    };

    const auto riffs = onTrack ("Bass"), loops = onTrack ("Drums");
    REQUIRE (riffs.size() == 1);
    REQUIRE (loops.size() == 1);
    const auto riff = phazite::getClipValue (imported, riffs.front()).value();
    const auto played = phazite::getClipValue (imported, loops.front()).value();

    CHECK (riff.isMidi());
    CHECK (riff.start == riffWritten.start);
    CHECK (riff.length == riffWritten.length);
    CHECK (riff.offset == riffWritten.offset);
    CHECK (riff.name == riffWritten.name);
    CHECK_FALSE (riff.muted);
    CHECK (riff.link == 0);
    CHECK (getPitches (imported, riffs.front()) == std::vector<int> { 36, 43 });

    CHECK (played.isAudio());
    CHECK (played.name == loopWritten.name);
    CHECK (played.start.inBeats() == doctest::Approx (loopWritten.start.inBeats()));
    CHECK (played.fileStart == doctest::Approx (loopWritten.fileStart));
    CHECK (played.fileEnd == doctest::Approx (loopWritten.fileEnd));
    CHECK (played.fadeIn.seconds == doctest::Approx (0.125));
    CHECK (played.fadeOut.seconds == doctest::Approx (0.25));
    CHECK (played.sound.file == juce::String ("Audio/Loop.wav"));
    checkSong (imported);
}

TEST_CASE ("A note's MIDI channel goes into a DAWproject, counted from 0 there, and comes back as it was")
{
    Song song;
    TemporaryFolder sounds;
    auto& source = *phazite::findSong (song.s.context);
    const auto notes = phazite::getClipNotes (source, song.riff);
    REQUIRE (notes.size() == 2);
    phazite::setNoteChannels (source, { notes[1].getRef() }, 10); // the G, on channel 10

    auto content = song.describe();
    content.bounces.clear();
    const auto file = sounds.folder.getChildFile ("Channels.dawproject");
    REQUIRE (phazite::writeDawProject (content, {}, file).wasOk());
    const auto read = phazite::readDawProject (file);
    REQUIRE (read.project != nullptr);
    const auto g = find (*read.project, "Note", "key", "43");
    const auto c = find (*read.project, "Note", "key", "36");
    REQUIRE (g.isValid());
    REQUIRE (c.isValid());
    CHECK (g.find ("channel").whole() == 9);
    CHECK (c.find ("channel").whole() == 0);

    TestSong into;
    phazite::takeDawProject (*phazite::findSong (into.context), read);
    const auto& imported = *phazite::findSong (into.context);
    std::map<int, int> channels; // by pitch

    for (const auto track : phazite::getTrackIDs (imported))
        for (const auto clip : phazite::getClips (imported, track))
            for (const auto& note : phazite::getClipNotes (imported, clip))
                channels[note.pitch] = note.channel;

    CHECK (channels[43] == 10);
    CHECK (channels[36] == 1);
}

TEST_CASE ("A DAWproject past what the zip writer holds, 4 GB or 65,535 files, is refused before it is written, saying what to do")
{
    // Known bug 106: JUCE's zip writer keeps sizes and places in 32 bits and the count of files in 16, so such an archive came
    // out damaged and the export said it worked. The sizes as the check is given them, rather than 4 GB of audio.
    using phazite::ArchiveEntry;
    constexpr auto gigabyte = (juce::int64) 1 << 30;
    const ArchiveEntry xml { "project.xml", 1 << 20, true };

    CHECK (phazite::checkArchiveFits ({ xml, { "audio/Long.wav", 3 * gigabyte, false } }).wasOk());
    const auto tooLarge =
        phazite::checkArchiveFits ({ xml, { "audio/A.wav", 2 * gigabyte, false }, { "audio/B.wav", 2 * gigabyte, false } });
    CHECK (tooLarge.failed());
    CHECK (tooLarge.getErrorMessage().contains ("4 GB"));
    CHECK (tooLarge.getErrorMessage().contains ("Export"));

    // One entry of 4 GB, with its headers; a packed one that deflate could grow past it; and just under.
    CHECK (phazite::checkArchiveFits ({ { "audio/Huge.wav", phazite::maxArchiveBytes, false } }).failed());
    CHECK (phazite::checkArchiveFits ({ { "project.xml", phazite::maxArchiveBytes - 1000, true } }).failed());
    CHECK (phazite::checkArchiveFits ({ { "audio/Huge.wav", phazite::maxArchiveBytes - 1000, false } }).wasOk());

    // Files counted: 65,535 at most.
    std::vector<ArchiveEntry> many ((size_t) phazite::maxArchiveEntries, { "plugins/p.vstpreset", 10, true });
    CHECK (phazite::checkArchiveFits (many).wasOk());
    many.push_back ({ "plugins/q.vstpreset", 10, true });
    CHECK (phazite::checkArchiveFits (many).failed());

    // And the export checks before it writes anything: one with too many files leaves no file.
    Song song;
    auto content = song.describe();
    content.bounces.clear();

    for (int i = 0; i <= phazite::maxArchiveEntries; ++i)
        content.blobs.emplace_back ("plugins/" + juce::String (i) + ".vstpreset", juce::MemoryBlock (4, true));

    TemporaryFolder folder;
    const auto file = folder.folder.getChildFile ("Song.dawproject");
    const auto written = phazite::writeDawProject (content, {}, file);
    CHECK (written.failed());
    CHECK (written.getErrorMessage().contains (juce::String (phazite::maxArchiveEntries)));
    CHECK_FALSE (file.exists());
    CHECK (folder.folder.findChildFiles (juce::File::findFiles, true).isEmpty());
}

TEST_CASE ("A DAWproject's counts that a reader takes for ZIP64's are refused too, and a song too large is refused before it renders")
{
    // A reviewer, of known bug 106's fix: 0xFFFF entries or 0xFFFFFFFF bytes are what readers (Java's, Bitwig Studio's) take
    // for the marker of ZIP64; and the refusal came after minutes of rendering the bounces.
    using phazite::ArchiveEntry;
    std::vector<ArchiveEntry> entries ((size_t) 0xffff, { "plugins/p.vstpreset", 10, true });
    CHECK (phazite::checkArchiveFits (entries).failed());
    entries.pop_back();
    CHECK (phazite::checkArchiveFits (entries).wasOk());
    CHECK (phazite::checkArchiveFits ({ { "a.wav", 0xffffffffLL - 22 - 76 - 10, false } }).failed()); // 0xFFFFFFFF bytes in all

    // The song's bounces, as long as they render: three hours of two channels of 32 bits pass 4 GB; ten seconds don't.
    Song song;
    auto content = song.describe();
    REQUIRE_FALSE (content.bounces.empty()); // the lead's synth, which another DAW can't play
    CHECK (phazite::checkDawProjectFits (content, 10.0).wasOk());
    const auto tooLong = phazite::checkDawProjectFits (content, 3.0 * 3600.0);
    CHECK (tooLong.failed());
    CHECK (tooLong.getErrorMessage().contains ("4 GB"));

    // And the export of such a song says so at once, rendering nothing.
    song.s.addNote (song.s.addMidiClip (song.lead, 30000.0, 4.0), 60, 30000.0, 1.0); // four hours along at 120 BPM
    phazite::CommandRegistry commands;
    phazite::addVersionCommands (commands, song.s.context, [] (std::function<void (bool)> then) { then (true); }, song.s.renders);
    REQUIRE (commands.invoke ("version.exportDawProject"));
    REQUIRE (dispatchMessagesUntil ([&song] { return ! song.s.renders.finished.isEmpty(); }));
    CHECK (song.s.renders.finished[0].contains ("4 GB"));
    CHECK (song.s.renders.wrote.isEmpty());
}

namespace
{
// A zip's CRC-32 of some bytes, worked out here bit by bit, apart from the writer's table.
std::uint32_t getCrc (const void* data, size_t numBytes)
{
    std::uint32_t crc = 0xffffffffu;

    for (size_t i = 0; i < numBytes; ++i)
    {
        crc ^= static_cast<const std::uint8_t*> (data)[i];

        for (int k = 0; k < 8; ++k)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }

    return ~crc;
}

// Each entry's CRC as a zip's central directory gives it, by its path.
std::map<juce::String, std::uint32_t> readCentralCrcs (const juce::File& archive)
{
    juce::MemoryBlock bytes;
    REQUIRE (archive.loadFileAsData (bytes));
    const auto* data = static_cast<const char*> (bytes.getData());
    const auto end = bytes.getSize() - 22; // the directory's end, with no comment
    REQUIRE (juce::ByteOrder::littleEndianInt (data + end) == 0x06054b50u);
    const auto count = (int) juce::ByteOrder::littleEndianShort (data + end + 10);
    auto at = (size_t) juce::ByteOrder::littleEndianInt (data + end + 16);
    std::map<juce::String, std::uint32_t> crcs;

    for (int i = 0; i < count; ++i)
    {
        REQUIRE (juce::ByteOrder::littleEndianInt (data + at) == 0x02014b50u);
        const auto pathBytes = (size_t) juce::ByteOrder::littleEndianShort (data + at + 28);
        const auto extra =
            (size_t) juce::ByteOrder::littleEndianShort (data + at + 30) + juce::ByteOrder::littleEndianShort (data + at + 32);
        crcs[juce::String::fromUTF8 (data + at + 46, (int) pathBytes)] = juce::ByteOrder::littleEndianInt (data + at + 16);
        at += 46 + pathBytes + extra;
    }

    return crcs;
}
} // namespace

TEST_CASE ("A DAWproject's archive holds each file as it was, a part at a time, with the CRC a reader checks")
{
    // Phazite writes the zip itself (JUCE workaround W41): each file streamed in parts, its CRC and sizes written into its
    // header after it. JUCE's reader takes it back; and each entry's CRC is the one of what it holds, which Java's reader
    // (Bitwig Studio's) checks.
    Song song;
    auto content = song.describe();
    content.bounces.clear();
    TemporaryFolder folder;
    const auto sound = writeSound (folder.folder.getChildFile ("Long.wav"), 30.0); // 2.6 MB: three parts
    content.files.emplace_back ("audio/Long.wav", sound);
    content.blobs.emplace_back ("plugins/p.vstpreset", juce::MemoryBlock ("a preset", 8));

    auto parts = 0;
    phazite::setArchivePartSeam ([&parts] (const std::function<bool()>&) { ++parts; });
    const auto file = folder.folder.getChildFile ("Song.dawproject");
    const auto written = phazite::writeDawProject (content, {}, file);
    phazite::setArchivePartSeam ({});
    REQUIRE (written.wasOk());
    CHECK (parts >= 3);

    juce::ZipFile zip (file);
    const auto crcs = readCentralCrcs (file);
    REQUIRE (zip.getNumEntries() == 4);
    CHECK (crcs.size() == 4);

    juce::MemoryBlock original;
    REQUIRE (sound.loadFileAsData (original));

    for (int i = 0; i < zip.getNumEntries(); ++i)
    {
        const auto path = zip.getEntry (i)->filename;
        INFO (path.toStdString());
        const std::unique_ptr<juce::InputStream> stream (zip.createStreamForEntry (i));
        REQUIRE (stream != nullptr);
        juce::MemoryBlock held;
        stream->readIntoMemoryBlock (held);
        REQUIRE (crcs.count (path) == 1);
        CHECK (crcs.at (path) == getCrc (held.getData(), held.getSize()));

        if (path == "audio/Long.wav")
            CHECK (held == original);
        else if (path == "plugins/p.vstpreset")
            CHECK (held == juce::MemoryBlock ("a preset", 8));
        else
            CHECK (juce::parseXML (held.toString()) != nullptr);
    }

    CHECK (folder.folder.findChildFiles (juce::File::findFiles, false).size() == 2); // the sound and the archive alone
}

TEST_CASE ("A DAWproject's archive holds an empty entry packed as one: nothing, with its CRC")
{
    // The review of the archive writer: an empty text or preset handed JUCE's compressor an empty buffer, which it asserts
    // against. Packed without a write, it is an entry of nothing that a reader takes back.
    Song song;
    auto content = song.describe();
    content.bounces.clear();
    content.blobs.emplace_back ("plugins/empty.vstpreset", juce::MemoryBlock());
    TemporaryFolder folder;
    const auto file = folder.folder.getChildFile ("Song.dawproject");
    REQUIRE (phazite::writeDawProject (content, {}, file).wasOk());

    juce::ZipFile zip (file);
    const auto index = zip.getIndexOfFileName ("plugins/empty.vstpreset");
    REQUIRE (index >= 0);
    CHECK (zip.getEntry (index)->uncompressedSize == 0);
    const std::unique_ptr<juce::InputStream> stream (zip.createStreamForEntry (index));
    REQUIRE (stream != nullptr);
    CHECK (stream->readEntireStreamAsString().isEmpty());
    CHECK (readCentralCrcs (file).at ("plugins/empty.vstpreset") == 0u);
    CHECK (zip.getIndexOfFileName ("project.xml") >= 0);
}

TEST_CASE ("A DAWproject export cancelled while its archive is written stops there, and leaves neither the archive nor a part of it")
{
    // The audit of 2026-11-20: JUCE's zip writer can't be stopped, so a cancel (or the project closing) waited on the render's
    // thread for the rest of an archive that can be gigabytes. The test's seam holds the write at its first part of the file
    // until the export is cancelled.
    TemporaryFolder folder;
    const auto song = phazite::createSong();
    const auto track = phazite::ensureTracks (*song, 1)[0];
    const auto sound = writeSound (folder.folder.getChildFile ("Sounds").getChildFile ("Long.wav"), 30.0);
    REQUIRE (addAudioClip (*song, track, "Long", sound, 0.0, 30.0).isValid());
    const auto renders = folder.folder.getChildFile ("Renders");
    const auto file = renders.getChildFile ("Song.dawproject");

    std::atomic<int> parts { 0 };
    phazite::setArchivePartSeam (
        [&parts] (const std::function<bool()>& shouldStop)
        {
            if (++parts > 1)
                return;

            // Held until the export is cancelled.
            for (int waited = 0; ! shouldStop() && waited < hangTimeout; ++waited)
                juce::Thread::sleep (1);
        });

    auto finished = false;
    auto exporting =
        phazite::startDawProjectExport (*song, nullptr, file, "Song", {}, [&finished] (const juce::Result&) { finished = true; });
    REQUIRE (dispatchMessagesUntil ([&parts] { return parts.load() > 0; }));
    exporting = nullptr; // cancels it, and waits for its thread
    phazite::setArchivePartSeam ({});

    CHECK (parts.load() == 1); // the first part of the file only, of three: the write stopped there
    dispatchPendingMessages();
    CHECK_FALSE (finished);
    CHECK_FALSE (file.exists());
    CHECK (renders.findChildFiles (juce::File::findFiles, true).isEmpty());
}

TEST_CASE ("A DAWproject's long exponents are read as the numbers they are only where a number is read: a device's ID that looks "
           "like one stays")
{
    // A reviewer, of known bug 170's fix: every attribute but a name was rewritten, a VST3's device ID of 32 hexadecimal
    // digits starting "5E1234567890" among them. Each attribute is read as the file has it, and a number's exponent JUCE's
    // reader of numbers would overflow is read as the same number where it is read as one (model/base/Json.h): the tempo
    // past every double's, which is no tempo, so a new song's 120; a note's time 0.
    Song song;
    auto content = song.describe();
    content.bounces.clear();
    const juce::String deviceID ("5E123456789012345678901234567890");
    auto* plugin = content.project->createNewChildElement ("Vst3Plugin");
    plugin->setAttribute ("deviceID", deviceID);
    plugin->setAttribute ("deviceName", "1e12345678901");
    plugin->setAttribute ("time", "1e12345678901");
    content.project->getChildByName ("Transport")->getChildByName ("Tempo")->setAttribute ("value", "1e12345678901");
    auto* g = const_cast<juce::XmlElement*> (find (*content.project, "Note", "key", "43"));
    REQUIRE (g != nullptr);
    g->setAttribute ("time", "-2e-12345678901");
    TemporaryFolder folder;
    const auto file = folder.folder.getChildFile ("Song.dawproject");
    REQUIRE (phazite::writeDawProject (content, {}, file).wasOk());

    const auto read = phazite::readDawProject (file);
    REQUIRE (read.project != nullptr);
    const auto readPlugin = find (*read.project, "Vst3Plugin", "deviceID", deviceID);
    REQUIRE (readPlugin.isValid());
    CHECK (readPlugin.find ("deviceName").text() == "1e12345678901");
    CHECK (readPlugin.find ("time").text() == "1e12345678901");

    TestSong into;
    auto& imported = *phazite::findSong (into.context);
    phazite::takeDawProject (imported, read);
    CHECK (phazite::getTempo (imported) == doctest::Approx (120.0));
    std::map<int, double> starts; // by pitch, from its clip's start

    for (const auto track : phazite::getTrackIDs (imported))
        for (const auto clip : phazite::getClips (imported, track))
            for (const auto& note : phazite::getClipNotes (imported, clip))
                starts[note.pitch] = (note.start - phazite::getContentStart (imported, clip)).inBeats();

    REQUIRE (starts.count (43) == 1);
    CHECK (starts[43] == doctest::Approx (0.0));
    checkSong (imported);
}
TEST_CASE ("A DAWproject taken into the song it came from matches its tracks as the song is written, reading no text of its own")
{
    // The song's own side is read from the elements describeDawProject() made, by the readers of the file's side, so that
    // there is no reading of it that could fail (and match none of its tracks, adding each of the file's anew).
    const auto song = phazite::createSong();
    const auto tracks = phazite::ensureTracks (*song, 2);
    phazite::setTrackName (*song, tracks[0], "Bass");
    phazite::setTrackName (*song, tracks[1], "Keys");
    auto content = phazite::describeDawProject (*song, "Back", {});
    content.bounces.clear();
    TemporaryFolder folder;
    const auto file = folder.folder.getChildFile ("Back.dawproject");
    REQUIRE (phazite::writeDawProject (content, {}, file).wasOk());
    const auto read = phazite::readDawProject (file);
    REQUIRE (read.project != nullptr);

    const auto texts = phazite::xml::countOtherDocumentsRead();
    const auto said = phazite::takeDawProject (*song, read);
    CHECK (phazite::xml::countOtherDocumentsRead() == texts);
    CHECK (phazite::getTrackIDs (*song) == tracks);
    CHECK (said.isEmpty());
}

TEST_CASE ("A DAWproject carries the tempo's changes both ways: steps held, ramps straight, and bent ones in straight pieces")
{
    // From 128 BPM, a ramp down to 96 at beat 8, bent up to 140 at beat 16, held, and a step to 110 at beat 24.
    Song song;
    TemporaryFolder folder;
    auto& written = *phazite::findSong (song.s.context);
    phazite::takeTempoChanges (written,
                               { { phazite::BeatPosition(), 128.0, phazite::tempoRamp },
                                 { phazite::BeatPosition::fromBeats (8.0), 96.0, 0.3f },
                                 { phazite::BeatPosition::fromBeats (16.0), 140.0, phazite::tempoJump },
                                 { phazite::BeatPosition::fromBeats (24.0), 110.0, phazite::tempoJump } },
                               phazite::BeatPosition());
    REQUIRE (phazite::getTempoChanges (written).size() == 4);

    auto content = song.describe();
    const auto* automation = find (*content.project, "TempoAutomation", "id", "tempoAutomation");
    REQUIRE (automation != nullptr);
    CHECK (automation->getChildByName ("Target")->getStringAttribute ("parameter") == "tempo");
    CHECK (automation->getStringAttribute ("timeUnit") == "beats");

    std::map<double, std::pair<double, juce::String>> points; // by time: the tempo and how it goes on

    for (const auto* point : automation->getChildWithTagNameIterator ("RealPoint"))
        points[point->getDoubleAttribute ("time")] = { point->getDoubleAttribute ("value"), point->getStringAttribute ("interpolation") };

    CHECK (points[0.0] == std::pair (128.0, juce::String ("linear")));
    CHECK (points[8.0] == std::pair (96.0, juce::String ("linear")));
    CHECK (points[16.0] == std::pair (140.0, juce::String ("hold")));
    CHECK (points[24.0] == std::pair (110.0, juce::String ("hold")));
    CHECK (points.size() >= 4 + 15); // the bent ramp in at least 16 pieces

    // Read back into a new song: the same tempo all along it, give or take what the straight pieces leave of the bend.
    const auto file = folder.folder.getChildFile ("Tempo.dawproject");
    content.bounces.clear();
    REQUIRE (phazite::writeDawProject (content, {}, file).wasOk());
    TestSong into;
    phazite::takeDawProject (*phazite::findSong (into.context), phazite::readDawProject (file));
    const auto& imported = *phazite::findSong (into.context);

    for (auto beat = 0.0; beat < 30.0; beat += 0.25)
    {
        CAPTURE (beat);
        CHECK (phazite::getTempoAt (imported, phazite::BeatPosition::fromBeats (beat))
               == doctest::Approx (phazite::getTempoAt (written, phazite::BeatPosition::fromBeats (beat))).epsilon (0.01));
    }

    CHECK (phazite::toSeconds (imported, phazite::BeatPosition::fromBeats (30.0))
           == doctest::Approx (phazite::toSeconds (written, phazite::BeatPosition::fromBeats (30.0))).epsilon (0.001));

    // In seconds, as another DAW may write them: each point's beat from the tempos before it.
    auto inSeconds = std::make_unique<juce::XmlElement> (*content.project);
    auto* secondsAutomation = inSeconds->getChildByName ("Arrangement")->getChildByName ("TempoAutomation");
    secondsAutomation->deleteAllChildElementsWithTagName ("RealPoint");
    secondsAutomation->setAttribute ("timeUnit", "seconds");

    for (const auto& [time, bpm, ramps] : { std::tuple (0.0, 120.0, false), std::tuple (2.0, 60.0, true), std::tuple (4.0, 120.0, false) })
    {
        auto* point = secondsAutomation->createNewChildElement ("RealPoint");
        point->setAttribute ("time", time);
        point->setAttribute ("value", bpm);
        point->setAttribute ("interpolation", ramps ? "linear" : "hold");
    }

    phazite::DawProjectFile other;
    other.project = readProjectXml (inSeconds->toString());
    REQUIRE (other.project != nullptr);
    TestSong fromSeconds;
    phazite::takeDawProject (*phazite::findSong (fromSeconds.context), other);
    const auto changes = phazite::getTempoChanges (*phazite::findSong (fromSeconds.context));
    REQUIRE (changes.size() == 3);
    CHECK (changes[1].beat.inBeats() == doctest::Approx (4.0)); // two seconds at 120
    CHECK (changes[2].beat.inBeats() == doctest::Approx (7.0)); // two seconds ramping from 60 to 120, at 90 on average
    CHECK (changes[1].curve == doctest::Approx (phazite::tempoRamp));
}

namespace
{
// A time-signature point of a DAWproject, as the file's text has it.
juce::String signaturePoint (double time, const char* numerator, const char* denominator)
{
    return "<TimeSignaturePoint time=\"" + juce::String (time, 7) + "\" numerator=\"" + numerator + "\" denominator=\"" + denominator
           + "\"/>";
}

struct TakenSignatures
{
    std::vector<phazite::TimeSignatureChange> changes;
    juce::StringArray said; // what the import said of the time signatures
};

// A DAWproject's project.xml with these time-signature points (their text, in beats or in seconds) in place of its own, taken
// into a new song, which is checked whole (checkSong(): saved and opened again too): the time signatures it then holds, and
// what the import said of them. The points go in as text: a hundred thousand of them added as elements one by one would take
// as long as a list walked for each.
TakenSignatures takeSignatures (const juce::XmlElement& project, const juce::String& points, bool inSeconds = false)
{
    auto edited = std::make_unique<juce::XmlElement> (project);
    auto* arrangement = edited->getChildByName ("Arrangement");
    REQUIRE (arrangement != nullptr);
    arrangement->deleteAllChildElementsWithTagName ("TimeSignatureAutomation");
    auto* automation = arrangement->createNewChildElement ("TimeSignatureAutomation");

    if (inSeconds)
        automation->setAttribute ("timeUnit", "seconds");

    automation->createNewChildElement ("Placeholder");
    const auto text = edited->toString();
    REQUIRE (text.contains ("<Placeholder/>"));
    phazite::DawProjectFile file;
    file.project = readProjectXml (text.replace ("<Placeholder/>", points));
    REQUIRE (file.project != nullptr);

    TestSong into;
    auto& song = *phazite::findSong (into.context);
    TakenSignatures taken;

    for (const auto& line : phazite::takeDawProject (song, file))
        if (line.containsIgnoreCase ("time signature") || line.containsIgnoreCase ("time-signature"))
            taken.said.add (line);

    taken.changes = phazite::getTimeSignatureChanges (song);
    checkSong (song);
    return taken;
}
} // namespace

TEST_CASE ("A DAWproject carries the time signature's changes both ways, and one Phazite can't hold is said to be left out")
{
    // 3/4 from the start (the song's), 7/8 from beat 12 (four bars on), 4/4 from beat 15.5 (one bar of 7/8 on).
    Song song;
    TemporaryFolder folder;
    auto& written = *phazite::findSong (song.s.context);
    phazite::setTimeSignatureChanges (written, { { at (0.0), { 3, 4 } }, { at (12.0), { 7, 8 } }, { at (15.5), { 4, 4 } } });
    REQUIRE (phazite::getTimeSignatureChanges (written).size() == 3);

    auto content = song.describe();
    const auto* automation = find (*content.project, "TimeSignatureAutomation", "id", "timeSignatureAutomation");
    REQUIRE (automation != nullptr);
    CHECK (automation->getNumChildElements() == 1 + 3); // its target and its points

    // Read back into a new song: the same time signatures, from the same beats, and nothing said of them.
    const auto file = folder.folder.getChildFile ("Signatures.dawproject");
    content.bounces.clear();
    REQUIRE (phazite::writeDawProject (content, {}, file).wasOk());
    TestSong into;
    const auto said = phazite::takeDawProject (*phazite::findSong (into.context), phazite::readDawProject (file));
    const auto read = phazite::getTimeSignatureChanges (*phazite::findSong (into.context));
    const auto wrote = phazite::getTimeSignatureChanges (written);
    REQUIRE (read.size() == wrote.size());

    for (size_t i = 0; i < read.size(); ++i)
    {
        CAPTURE (i);
        CHECK (read[i].beat == wrote[i].beat);
        CHECK (read[i].signature == wrote[i].signature);
    }

    CHECK_FALSE (said.joinIntoString ("\n").containsIgnoreCase ("time signature"));
    checkSong (*phazite::findSong (into.context));

    // As another program may write them: in seconds (at the transport's 128 BPM, 1.40625 seconds are 3 beats, the start of
    // 3/4's second bar), out of order, two at one time (the later in the file kept), and three Phazite can't hold (33 beats in
    // a bar; a 32nd note's beat; a numerator that isn't a whole number), each said once, as the file writes it.
    const auto told =
        takeSignatures (*content.project,
                        signaturePoint (4.21875, "2", "4") + signaturePoint (1.40625, "5", "4") + signaturePoint (2.8125, "33", "4")
                            + signaturePoint (1.40625, "6", "8") + signaturePoint (0.9375, "5", "32") + signaturePoint (4.6875, "33", "4")
                            + signaturePoint (2.0, "3.5", "4"),
                        true);
    REQUIRE (told.changes.size() == 3);
    CHECK (told.changes[0].beat == at (0.0));
    CHECK (told.changes[0].signature == phazite::TimeSignature { 3, 4 }); // the transport's
    CHECK (told.changes[1].beat == at (3.0));
    CHECK (told.changes[1].signature == phazite::TimeSignature { 6, 8 });
    CHECK (told.changes[2].beat == at (9.0)); // two bars of 6/8 on
    CHECK (told.changes[2].signature == phazite::TimeSignature { 2, 4 });
    CHECK (told.said == juce::StringArray ("The song: the time signatures 33/4, 5/32 and 3.5/4, which Phazite can't hold"));
}

TEST_CASE (
    "A DAWproject's time-signature changes start a bar where the file has them, none closer than the shortest bar, and at most 1,000")
{
    // As Phazite's own edits leave them: a change stays with the music, the bar before it cut short where it isn't on a bar line
    // (the song's 3/4 here, three beats a bar). However close and however many, no two share the beat a project file keys one
    // by, and the song opens as it is saved (checkSong(): reopened).
    Song song;
    const auto content = song.describe();

    SUBCASE ("Two closer than the six decimals a project file keys them by: one change, the later's signature")
    {
        const auto taken = takeSignatures (*content.project, signaturePoint (6.0, "4", "4") + signaturePoint (6.0000001, "5", "4"));
        REQUIRE (taken.changes.size() == 2);
        CHECK (taken.changes[1].beat == at (6.0));
        CHECK (taken.changes[1].signature == phazite::TimeSignature { 5, 4 });
        CHECK (taken.said.isEmpty());
    }

    SUBCASE ("A hair before a bar line and a hair after one: each on the line, nothing said")
    {
        // Before the start of 3/4's second bar (beat 3); after that of 7/8's first (beat 6.5).
        const auto taken = takeSignatures (*content.project, signaturePoint (2.9999, "7", "8") + signaturePoint (6.5001, "4", "4"));
        REQUIRE (taken.changes.size() == 3);
        CHECK (taken.changes[1].beat == at (3.0));
        CHECK (taken.changes[1].signature == phazite::TimeSignature { 7, 8 });
        CHECK (taken.changes[2].beat == at (6.5));
        CHECK (taken.changes[2].signature == phazite::TimeSignature { 4, 4 });
        CHECK (taken.said.isEmpty());
    }

    SUBCASE ("One in the middle of a bar stays there with the music, the bar before it ending there")
    {
        // Beat 4 is a third of the way into the second bar (3 to 6), and beat 8.5 half way through the second of 6/8 from there.
        const auto taken = takeSignatures (*content.project, signaturePoint (4.0, "6", "8") + signaturePoint (8.5, "2", "4"));
        REQUIRE (taken.changes.size() == 3);
        CHECK (taken.changes[1].beat == at (4.0));
        CHECK (taken.changes[2].beat == at (8.5));
        const auto bars = phazite::Bars (taken.changes);
        CHECK (bars.getBarAt (at (4.0)) == 2);
        CHECK (bars.getBarAt (at (8.5)) == 4);
        CHECK (taken.said.isEmpty());
    }

    SUBCASE ("5,000 points a thousandth of a beat apart: a few changes, a sixteenth note apart at the least")
    {
        // From beat 1 on, 7/8 and 4/4 in turn: of those closer than the shortest bar, the later's signature.
        juce::MemoryOutputStream points;

        for (auto i = 0; i < 5000; ++i)
            points << signaturePoint (1.0 + i * 0.001, i % 2 == 0 ? "7" : "4", i % 2 == 0 ? "8" : "4");

        const auto taken = takeSignatures (*content.project, points.toString());
        MESSAGE ("5,000 points made " << taken.changes.size() << " changes");
        CHECK (taken.changes.size() <= 21);

        for (size_t i = 1; i < taken.changes.size(); ++i)
        {
            CAPTURE (i);
            CHECK ((taken.changes[i].beat - taken.changes[i - 1].beat).inBeats() > 0.25 - 1.0e-6);
        }

        CHECK (taken.said.isEmpty());
    }

    SUBCASE ("Past 1,000 changes, and past the 100,000 points read: the rest left out, and said")
    {
        // 4/4 from the start, then 8/8 and 4/4 in turn at every bar (each four beats long), 100,010 points in all.
        juce::MemoryOutputStream points;

        for (auto i = 0; i < 100010; ++i)
            points << signaturePoint (i * 4.0, i % 2 == 0 ? "4" : "8", i % 2 == 0 ? "4" : "8");

        const auto taken = takeSignatures (*content.project, points.toString());
        CHECK (taken.changes.size() == 1000);
        CHECK (taken.changes.back().beat == at (999 * 4.0));
        // Of the 100,000 read, the first (at the start) and 999 more taken; 99,000 past them, and 10 not read.
        CHECK (taken.said == juce::StringArray ("The song: 99010 time-signature changes past the 1,000 a song takes from a file"));
    }
}

TEST_CASE ("A DAWproject's time signature timed in seconds goes where the tempo map puts its time")
{
    // 120 BPM to beat 8, then 60: 4 seconds are beat 8, and 7 seconds beat 11, three quarters into 4/4's third bar.
    Song song;
    auto& written = *phazite::findSong (song.s.context);
    phazite::setTimeSignature (written, { 4, 4 });
    phazite::takeTempoChanges (written, { { phazite::BeatPosition(), 120.0, phazite::tempoJump }, { at (8.0), 60.0, phazite::tempoJump } },
                               phazite::BeatPosition());
    const auto content = song.describe();
    const auto taken = takeSignatures (*content.project, signaturePoint (7.0, "3", "4"), true);
    REQUIRE (taken.changes.size() == 2);
    CHECK (taken.changes[1].beat.inBeats() == doctest::Approx (11.0));
    CHECK (taken.changes[1].signature == phazite::TimeSignature { 3, 4 });
    CHECK (taken.said.isEmpty());
}

TEST_CASE ("Import DAWproject opens one from elsewhere as a new untitled project")
{
    TemporaryFolder folder;
    const auto file = folder.folder.getChildFile ("Elsewhere.dawproject");

    {
        Song song;
        auto content = song.describe();
        content.bounces.clear();
        REQUIRE (phazite::writeDawProject (content, {}, file).wasOk());
    }

    phazite::Settings settings;
    phazite::RecentProjects recent (settings);
    phazite::ProjectSession session (getEngineContext(), recent, folder.folder, folder.folder.getChildFile ("Unsaved"));
    juce::StringArray notices; // what the import left out, which without a listener would be a dialog left open
    session.onNotice = [&notices] (const juce::String& title, const juce::String& message) { notices.add (title + ": " + message); };
    session.importDawProject (file);
    dispatchPendingMessages();

    REQUIRE (session.getProject() != nullptr);
    CHECK (session.isUntitled());
    CHECK (notices.size() <= 1);
    juce::StringArray names;

    for (const auto track : phazite::getTrackIDs (session.getProject()->getSong()))
        names.add (phazite::getTrackName (session.getProject()->getSong(), track));

    CHECK (names.contains ("Bass"));
    CHECK (names.contains ("Lead"));
    CHECK (phazite::getTempo (session.getProject()->getSong()) == doctest::Approx (128.0));
    phazite::test::checkSessionIdle (session);
}

namespace
{
// So many more of the histories' reads start, and those after them wait where they start, until this lets them go or goes
// (VersionHistory::readsToStartForTests).
struct ReadsHeldAfter
{
    explicit ReadsHeldAfter (int reads) { phazite::VersionHistory::readsToStartForTests = reads; }
    ~ReadsHeldAfter() { letGo(); }
    void letGo() const { phazite::VersionHistory::readsToStartForTests = -1; }

    JUCE_DECLARE_NON_COPYABLE (ReadsHeldAfter)
};
} // namespace

TEST_CASE ("Changed in another DAW and imported back: a branch from its version with just those changes, which merges")
{
    TestSong s;
    const auto bass = s.addTrack ("Bass"), drums = s.addTrack ("Drums");
    const auto riff = s.addMidiClip (bass, 0.0, 4.0);
    s.addNote (riff, 36, 0.0, 1.0);
    s.addNote (riff, 40, 1.0 / 3.0, 0.5); // more decimals than another DAW keeps
    s.setVolume (drums, -4.5f);
    const auto first = keepVersion (s.context, "First");
    const auto keptNote = [&s, riff] (int pitch)
    {
        for (const auto& note : phazite::copyWholeClip (*phazite::findSong (s.context), riff))
            if (note.hasType (phazite::schema::NOTE) && (int) note[phazite::schema::notePitch] == pitch)
                return note.createCopy();

        return juce::ValueTree();
    };
    const auto low = keptNote (36);

    // Exported, then saved again by another DAW, which moved a note of Bass up and turned Drums down.
    auto content = phazite::describeDawProject (*phazite::findSong (s.context), "Test",
                                                "Exported by Phazite from the version \"First\" (" + first + ").");
    auto* moved = const_cast<juce::XmlElement*> (find (*find (*content.project, "Lanes", "track", id ("t", bass)), "Note", "key", "40"));
    REQUIRE (moved != nullptr);
    moved->setAttribute ("key", 41);
    auto* fader = const_cast<juce::XmlElement*> (
        find (*find (*content.project, "Track", "id", id ("t", drums)), "Volume", "id", id ("c", drums) + "v"));
    REQUIRE (fader != nullptr);
    fader->setAttribute ("value", 0.316228); // -10 dB
    saveAsAnotherDaw (*content.project);
    TemporaryFolder folder;
    const auto file = folder.folder.getChildFile ("Back.dawproject");
    REQUIRE (phazite::writeDawProject (content, {}, file).wasOk());

    const auto read = std::make_shared<phazite::DawProjectFile> (phazite::readDawProject (file));
    REQUIRE (read->fromVersion == first);
    std::optional<bool> imported;
    juce::StringArray said;
    const auto told = [&imported, &said] (bool done, const juce::StringArray& left)
    {
        imported = done;
        said = left;
    };

    // Cancelled once its branch is made (found in review, known bug 126's round): nothing left of it, and told only then.
    // The read of the switch to it held where it starts, after the commit's read and the split (readsToStartForTests): a
    // release build had read and taken in the switch before the cancel, in some runs (known bug 189).
    const auto branches = phazite::getBranches (s.context).size();
    const ReadsHeldAfter held (2);
    REQUIRE (phazite::importDawProjectAsBranch (s.context, read, s.save, told));
    CHECK_FALSE (imported.has_value());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return phazite::getBranches (s.context).size() > branches; },
                                                   phazite::test::versionHistoryTimeout));
    phazite::getVersionHistory (s.context)->cancelReading();
    held.letGo();
    REQUIRE (imported.has_value());
    CHECK_FALSE (*imported);
    REQUIRE (phazite::test::waitForVersionHistory (s.context));
    CHECK (phazite::getBranches (s.context).size() == branches);
    CHECK (phazite::getCurrentBranch (s.context)->name == "main");

    // Done to its end: told so once it is.
    imported.reset();
    REQUIRE (phazite::test::finished (s.context, [&] { return phazite::importDawProjectAsBranch (s.context, read, s.save, told); }));
    REQUIRE (imported.has_value());
    CHECK (*imported);
    CHECK (phazite::getCurrentBranch (s.context)->name == "idea-2");

    // Those two changes, and nothing else: the rest as it was, to the bit.
    const auto changes = phazite::getChangesSinceLastVersion (withChangesIn (s.context));
    juce::String listed;

    for (const auto& change : changes)
        listed << change.name << ": " << change.what << "\n";

    INFO (listed.toStdString());
    REQUIRE (changes.size() == 2);
    CHECK (changes[0].name == "Bass");
    CHECK (changes[1].name == "Drums");
    CHECK (changes[1].what == "volume");
    auto& song = *phazite::findSong (s.context);
    CHECK (phazite::getChannelVolume (song, drums) == doctest::Approx (-10.0f).epsilon (0.001));
    CHECK (getPitches (song, riff) == std::vector<int> { 36, 41 });
    CHECK (keptNote (36).isEquivalentTo (low)); // its ID and its values, as they were

    // Kept as a version there, it merges into main with those two lines and no clash.
    const auto back = keepVersion (s.context, "From another DAW");
    REQUIRE (
        phazite::test::finished (s.context, [&] { return phazite::switchBranch (s.context, findBranch (s.context, "main"), s.save); }));
    REQUIRE (phazite::test::finished (s.context, [&] { return phazite::startMerge (s.context, back); }));
    const auto lines = phazite::getMergeLines (s.context);
    REQUIRE (lines.size() == 2);
    CHECK_FALSE (lines[0].clashes);
    CHECK_FALSE (lines[1].clashes);
}

//==============================================================================
// DAWprojects as other DAWs write them. No file that another DAW wrote is in the repository (none may come from a product),
// so these are written by hand, small, from the format's public specification (github.com/bitwig/dawproject: Project.xsd,
// and its README's example, which Bitwig Studio 5.0 wrote) and shaped as the programs that write them do as far as that says:
// their elements in the same order, their units, their ids ("id0" on), six decimals, and what they add that Phazite doesn't
// read. Each audio file in them is a sound of the tests' own. The real thing is a hand check (docs/hand-checks.md).
namespace
{
// A DAWproject's zip: its project.xml, and each audio file under its path there.
juce::File writeArchive (const juce::File& file, const juce::String& projectXml,
                         const std::vector<std::pair<juce::String, juce::File>>& audio)
{
    juce::ZipFile::Builder zip;
    zip.addEntry (std::make_unique<juce::MemoryInputStream> (projectXml.toRawUTF8(), projectXml.getNumBytesAsUTF8(), true), 9,
                  "project.xml", juce::Time::getCurrentTime());
    const juce::String metadata ("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<MetaData/>\n");
    zip.addEntry (std::make_unique<juce::MemoryInputStream> (metadata.toRawUTF8(), metadata.getNumBytesAsUTF8(), true), 9, "metadata.xml",
                  juce::Time::getCurrentTime());

    for (const auto& [path, source] : audio)
        zip.addFile (source, 0, path);

    juce::FileOutputStream out (file);
    REQUIRE (out.openedOk());
    REQUIRE (zip.writeToStream (out, nullptr));
    return file;
}

// Shaped as Bitwig Studio 5 writes one, after its README's example: a track on a CLAP instrument with a clip of notes, and a
// group of a drum loop played twice, each audio clip a timeline of its own (Clips in a Clip) whose event stretches the loop,
// recorded at 170 BPM, to the project's 149 by two warps (Warps, in seconds of the file against beats).
juce::String getBitwigProject (double loopSeconds)
{
    const auto seconds = juce::String (loopSeconds, 6);
    juce::String clips;

    for (const auto* time : { "0.0", "8.0" })
        clips << "            <Clip time=\"" << time
              << "\" duration=\"8.0\" playStart=\"0.0\" loopStart=\"0.0\" loopEnd=\"8.0\" "
                 "fadeTimeUnit=\"beats\" fadeInTime=\"0.0\" fadeOutTime=\"0.0\" name=\"Drumfunk3 170bpm\">\n"
                 "              <Clips id=\"id100"
              << time[0]
              << "\">\n"
                 "                <Clip time=\"0.0\" duration=\"8.0\" contentTimeUnit=\"beats\" playStart=\"0.0\" fadeTimeUnit=\"beats\" "
                 "fadeInTime=\"0.0\" fadeOutTime=\"0.0\">\n"
                 "                  <Warps contentTimeUnit=\"seconds\" timeUnit=\"beats\" id=\"id200"
              << time[0] << "\">\n"
              << "                    <Audio algorithm=\"stretch\" channels=\"1\" duration=\"" << seconds
              << "\" sampleRate=\"44100\" id=\"id300" << time[0]
              << "\">\n"
                 "                      <File path=\"audio/Drumfunk3 170bpm.wav\"/>\n"
                 "                    </Audio>\n"
                 "                    <Warp time=\"0.0\" contentTime=\"0.0\"/>\n"
                 "                    <Warp time=\"8.0\" contentTime=\""
              << seconds
              << "\"/>\n"
                 "                  </Warps>\n"
                 "                </Clip>\n"
                 "              </Clips>\n"
                 "            </Clip>\n";

    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
           "<Project version=\"1.0\">\n"
           "  <Application name=\"Bitwig Studio\" version=\"5.0\"/>\n"
           "  <Transport>\n"
           "    <Tempo max=\"666.000000\" min=\"20.000000\" unit=\"bpm\" value=\"149.000000\" id=\"id0\" name=\"Tempo\"/>\n"
           "    <TimeSignature denominator=\"4\" numerator=\"4\" id=\"id1\"/>\n"
           "  </Transport>\n"
           "  <Structure>\n"
           "    <Track contentType=\"notes\" loaded=\"true\" id=\"id2\" name=\"Bass\" color=\"#a2eabf\">\n"
           "      <Channel audioChannels=\"2\" destination=\"id15\" role=\"regular\" solo=\"false\" id=\"id3\">\n"
           "        <Devices>\n"
           "          <ClapPlugin deviceID=\"org.surge-synth-team.surge-xt\" deviceName=\"Surge XT\" deviceRole=\"instrument\" "
           "loaded=\"true\" id=\"id7\" name=\"Surge XT\">\n"
           "            <Parameters/>\n"
           "            <Enabled value=\"true\" id=\"id8\" name=\"On/Off\"/>\n"
           "            <State path=\"plugins/d19b1f6e-bbb6-42fe-a6c9-54b41d97a05d.clap-preset\"/>\n"
           "          </ClapPlugin>\n"
           "        </Devices>\n"
           "        <Mute value=\"false\" id=\"id6\" name=\"Mute\"/>\n"
           "        <Pan max=\"1.000000\" min=\"0.000000\" unit=\"normalized\" value=\"0.500000\" id=\"id5\" name=\"Pan\"/>\n"
           "        <Volume max=\"2.000000\" min=\"0.000000\" unit=\"linear\" value=\"0.659140\" id=\"id4\" name=\"Volume\"/>\n"
           "      </Channel>\n"
           "    </Track>\n"
           "    <Track contentType=\"tracks\" loaded=\"true\" id=\"id40\" name=\"Drums\" color=\"#b53bba\">\n"
           "      <Channel audioChannels=\"2\" destination=\"id15\" role=\"submix\" solo=\"false\" id=\"id41\">\n"
           "        <Mute value=\"false\" id=\"id44\" name=\"Mute\"/>\n"
           "        <Pan max=\"1.000000\" min=\"0.000000\" unit=\"normalized\" value=\"0.500000\" id=\"id43\" name=\"Pan\"/>\n"
           "        <Volume max=\"2.000000\" min=\"0.000000\" unit=\"linear\" value=\"1.000000\" id=\"id42\" name=\"Volume\"/>\n"
           "      </Channel>\n"
           "      <Track contentType=\"audio\" loaded=\"true\" id=\"id9\" name=\"Drumloop\" color=\"#b53bba\">\n"
           "        <Channel audioChannels=\"2\" destination=\"id41\" role=\"regular\" solo=\"false\" id=\"id10\">\n"
           "          <Mute value=\"false\" id=\"id13\" name=\"Mute\"/>\n"
           "          <Pan max=\"1.000000\" min=\"0.000000\" unit=\"normalized\" value=\"0.500000\" id=\"id12\" name=\"Pan\"/>\n"
           "          <Volume max=\"2.000000\" min=\"0.000000\" unit=\"linear\" value=\"0.177125\" id=\"id11\" name=\"Volume\"/>\n"
           "        </Channel>\n"
           "      </Track>\n"
           "    </Track>\n"
           "    <Track contentType=\"audio notes\" loaded=\"true\" id=\"id14\" name=\"Master\">\n"
           "      <Channel audioChannels=\"2\" role=\"master\" solo=\"false\" id=\"id15\">\n"
           "        <Mute value=\"false\" id=\"id18\" name=\"Mute\"/>\n"
           "        <Pan max=\"1.000000\" min=\"0.000000\" unit=\"normalized\" value=\"0.500000\" id=\"id17\" name=\"Pan\"/>\n"
           "        <Volume max=\"2.000000\" min=\"0.000000\" unit=\"linear\" value=\"1.000000\" id=\"id16\" name=\"Volume\"/>\n"
           "      </Channel>\n"
           "    </Track>\n"
           "  </Structure>\n"
           "  <Arrangement id=\"id19\">\n"
           "    <Lanes timeUnit=\"beats\" id=\"id20\">\n"
           "      <Lanes track=\"id2\" id=\"id21\">\n"
           "        <Clips id=\"id22\">\n"
           "          <Clip time=\"0.0\" duration=\"8.0\" playStart=\"0.0\">\n"
           "            <Notes id=\"id23\">\n"
           "              <Note time=\"0.000000\" duration=\"0.250000\" channel=\"0\" key=\"65\" vel=\"0.787402\" rel=\"0.787402\"/>\n"
           "              <Note time=\"1.500000\" duration=\"2.500000\" channel=\"0\" key=\"53\" vel=\"0.787402\" rel=\"0.787402\"/>\n"
           "            </Notes>\n"
           "          </Clip>\n"
           "        </Clips>\n"
           "      </Lanes>\n"
           "      <Lanes track=\"id9\" id=\"id24\">\n"
           "        <Clips id=\"id25\">\n"
           + clips
           + "        </Clips>\n"
             "      </Lanes>\n"
             "      <Lanes track=\"id14\" id=\"id29\">\n"
             "        <Clips id=\"id30\"/>\n"
             "      </Lanes>\n"
             "    </Lanes>\n"
             "  </Arrangement>\n"
             "  <Scenes/>\n"
             "</Project>\n";
}

// Shaped as Studio One 6.5 writes one, as far as the specification says: an audio track whose clips hold their audio
// directly, in seconds, the same recording played by three of them; a VST3 effect on it, a send to an effect channel, and
// its volume's automation in its lane.
juce::String getStudioOneProject()
{
    juce::String clips;

    for (const auto* time : { "0.000000", "4.000000", "8.000000" })
        clips << "          <Clip time=\"" << time << "\" duration=\"4.000000\" playStart=\"0.000000\" contentTimeUnit=\"seconds\" "
              << "fadeTimeUnit=\"seconds\" fadeInTime=\"0.010000\" fadeOutTime=\"0.010000\" name=\"Vox\">\n"
              << "            <Audio algorithm=\"\" channels=\"1\" duration=\"2.000000\" sampleRate=\"44100\" id=\"id50" << time[0]
              << "\">\n"
                 "              <File path=\"Audio/Vox.wav\"/>\n"
                 "            </Audio>\n"
                 "          </Clip>\n";

    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
           "<Project version=\"1.0\">\n"
           "  <Application name=\"Studio One\" version=\"6.5.2\"/>\n"
           "  <Transport>\n"
           "    <Tempo unit=\"bpm\" value=\"120.000000\" id=\"id0\" name=\"Tempo\"/>\n"
           "    <TimeSignature numerator=\"4\" denominator=\"4\" id=\"id1\"/>\n"
           "  </Transport>\n"
           "  <Structure>\n"
           "    <Track contentType=\"audio\" loaded=\"true\" id=\"id2\" name=\"Vocals\" color=\"#e0533f\">\n"
           "      <Channel audioChannels=\"1\" destination=\"id30\" role=\"regular\" solo=\"false\" id=\"id3\">\n"
           "        <Devices>\n"
           "          <Vst3Plugin deviceID=\"72C4DB717A4D459AB97E51745D84B39D\" deviceName=\"Pro-Q 3\" deviceRole=\"audioFX\" "
           "loaded=\"true\" id=\"id8\" name=\"Pro-Q 3\">\n"
           "            <Enabled value=\"true\" id=\"id9\" name=\"On/Off\"/>\n"
           "            <State path=\"plugins/Pro-Q 3.vstpreset\"/>\n"
           "          </Vst3Plugin>\n"
           "        </Devices>\n"
           "        <Mute value=\"false\" id=\"id4\" name=\"Mute\"/>\n"
           "        <Pan unit=\"normalized\" value=\"0.500000\" min=\"0.000000\" max=\"1.000000\" id=\"id5\" name=\"Pan\"/>\n"
           "        <Sends>\n"
           "          <Send destination=\"id20\" type=\"post\" id=\"id10\">\n"
           "            <Volume unit=\"linear\" value=\"0.500000\" min=\"0.000000\" max=\"2.000000\" id=\"id11\" name=\"Send\"/>\n"
           "          </Send>\n"
           "        </Sends>\n"
           "        <Volume unit=\"linear\" value=\"0.800000\" min=\"0.000000\" max=\"2.000000\" id=\"id6\" name=\"Volume\"/>\n"
           "      </Channel>\n"
           "    </Track>\n"
           "    <Track contentType=\"audio\" loaded=\"true\" id=\"id19\" name=\"Reverb\" color=\"#3f8fe0\">\n"
           "      <Channel audioChannels=\"2\" destination=\"id30\" role=\"effect\" solo=\"false\" id=\"id20\">\n"
           "        <Devices>\n"
           "          <BuiltinDevice deviceName=\"Room Reverb\" deviceRole=\"audioFX\" loaded=\"true\" id=\"id21\" name=\"Room Reverb\">\n"
           "            <Enabled value=\"true\" id=\"id22\" name=\"On/Off\"/>\n"
           "          </BuiltinDevice>\n"
           "        </Devices>\n"
           "        <Mute value=\"false\" id=\"id23\" name=\"Mute\"/>\n"
           "        <Pan unit=\"normalized\" value=\"0.500000\" min=\"0.000000\" max=\"1.000000\" id=\"id24\" name=\"Pan\"/>\n"
           "        <Volume unit=\"linear\" value=\"1.000000\" min=\"0.000000\" max=\"2.000000\" id=\"id25\" name=\"Volume\"/>\n"
           "      </Channel>\n"
           "    </Track>\n"
           "    <Track contentType=\"audio notes\" loaded=\"true\" id=\"id29\" name=\"Main\">\n"
           "      <Channel audioChannels=\"2\" role=\"master\" solo=\"false\" id=\"id30\">\n"
           "        <Mute value=\"false\" id=\"id31\" name=\"Mute\"/>\n"
           "        <Pan unit=\"normalized\" value=\"0.500000\" min=\"0.000000\" max=\"1.000000\" id=\"id32\" name=\"Pan\"/>\n"
           "        <Volume unit=\"linear\" value=\"1.000000\" min=\"0.000000\" max=\"2.000000\" id=\"id33\" name=\"Volume\"/>\n"
           "      </Channel>\n"
           "    </Track>\n"
           "  </Structure>\n"
           "  <Arrangement id=\"id40\">\n"
           "    <Lanes timeUnit=\"beats\" id=\"id41\">\n"
           "      <Lanes track=\"id2\" id=\"id42\">\n"
           "        <Clips id=\"id43\">\n"
           + clips
           + "        </Clips>\n"
             "        <Points unit=\"linear\" id=\"id44\">\n"
             "          <Target parameter=\"id6\"/>\n"
             "          <RealPoint time=\"0.000000\" value=\"0.800000\" interpolation=\"linear\"/>\n"
             "          <RealPoint time=\"8.000000\" value=\"0.400000\" interpolation=\"linear\"/>\n"
             "        </Points>\n"
             "      </Lanes>\n"
             "    </Lanes>\n"
             "  </Arrangement>\n"
             "</Project>\n";
}

// The same project, the sound of one of its clips (by its audio's ID: id500, id504 or id508) at another path in the archive.
juce::String withAudioPath (const juce::String& projectXml, const juce::String& audioID, const juce::String& path)
{
    const auto naming = [&audioID] (const juce::String& p) { return "id=\"" + audioID + "\">\n              <File path=\"" + p + "\"/>"; };
    return projectXml.replace (naming ("Audio/Vox.wav"), naming (path));
}

juce::StringArray getAudioFiles (const phazite::Song& song)
{
    juce::StringArray names;

    for (const auto& file : song.getFile().getSiblingFile ("Audio").findChildFiles (juce::File::findFiles, true))
        names.add (file.getFileName());

    names.sort (true);
    return names;
}

phazite::TrackID findTrack (const phazite::Song& song, const juce::String& name)
{
    for (const auto track : phazite::getTrackIDs (song))
        if (phazite::getTrackName (song, track) == name)
            return track;

    return {};
}
} // namespace

TEST_CASE ("A DAWproject shaped as Bitwig Studio writes one: notes, an audio clip in a clip stretched by its warps, a group")
{
    TemporaryFolder folder;
    const auto loopSeconds = 8.0 * 60.0 / 170.0; // two bars at 170 BPM
    const auto loop = writeSound (folder.folder.getChildFile ("Loop.wav"), loopSeconds);
    const auto file = writeArchive (folder.folder.getChildFile ("Bitwig.dawproject"), getBitwigProject (loopSeconds),
                                    { { "audio/Drumfunk3 170bpm.wav", loop } });

    const auto read = phazite::readDawProject (file);
    REQUIRE (read.project != nullptr);
    TestSong into;
    auto& song = *phazite::findSong (into.context);
    const auto said = phazite::takeDawProject (song, read);
    INFO (said.joinIntoString ("\n").toStdString());
    phazite::test::checkSong (song);

    // Its tracks, the group's in it on their own; the tempo; Bass's notes.
    const auto bass = findTrack (song, "Bass"), drumloop = findTrack (song, "Drumloop");
    REQUIRE (bass.isValid());
    REQUIRE (drumloop.isValid());
    CHECK (phazite::getTempo (song) == doctest::Approx (149.0));
    const auto notes = phazite::getClipValues (song, bass);
    REQUIRE (notes.size() == 1);
    CHECK (getPitches (song, notes[0].id) == std::vector<int> { 53, 65 });

    // The loop twice, from one copy of its file, each clip at its own place and following the tempo at the loop's own, 170.
    const auto clips = phazite::getClipValues (song, drumloop);
    REQUIRE (clips.size() == 2);
    CHECK (getAudioFiles (song) == juce::StringArray ("Drumfunk3 170bpm.wav"));

    for (size_t i = 0; i < clips.size(); ++i)
    {
        CAPTURE (i);
        CHECK (clips[i].start.inBeats() == doctest::Approx (8.0 * (double) i));
        CHECK (phazite::getClipTempo (song, clips[i].id) == doctest::Approx (170.0).epsilon (0.001));
        CHECK (phazite::getClipFile (song, clips[i]).getFileName() == "Drumfunk3 170bpm.wav");
    }

    // What it left out, by track: the instrument, and the group's own channel.
    CHECK (said.joinIntoString ("\n").contains ("Bass: its devices (Surge XT)"));
    CHECK (said.joinIntoString ("\n").contains ("Drums"));
}

TEST_CASE ("A DAWproject's colours open as the palette's nearest keys, and its export writes each key's exchange colour")
{
    Song song;
    auto& model = *phazite::findSong (song.s.context);

    {
        const phazite::UndoStep step (model, "Colours");
        phazite::setTrackColour (model, song.bass, phazite::TrackColourKey::bluishGreen);
        phazite::insertSection (
            model, phazite::BeatPosition::fromBeats (12.0),
            { .name = "Hook", .length = phazite::BeatDuration::fromBeats (4.0), .colour = phazite::TrackColourKey::yellow });
    }

    // Written: each key as its exchange colour (Classic's hue, Okabe and Ito's value).
    auto content = song.describe();
    content.bounces.clear(); // what another DAW would play of Lead, not rendered here
    auto* bass = const_cast<juce::XmlElement*> (find (*content.project, "Track", "id", id ("t", song.bass)));
    REQUIRE (bass != nullptr);
    CHECK (bass->getStringAttribute ("color") == "#009e73");
    auto* hook = const_cast<juce::XmlElement*> (find (*content.project, "Marker", "name", "Hook"));
    REQUIRE (hook != nullptr);
    CHECK (hook->getStringAttribute ("color") == "#f0e442");

    // Read: a colour another DAW wrote, off the palette, as the key nearest to it, a track's and a marker's alike.
    bass->setAttribute ("color", "#ff1a1a");
    hook->setAttribute ("color", "#5ab0f0");
    TemporaryFolder folder;
    const auto file = folder.folder.getChildFile ("Colours.dawproject");
    REQUIRE (phazite::writeDawProject (content, {}, file).wasOk());
    const auto read = phazite::readDawProject (file);
    REQUIRE (read.project != nullptr);
    TestSong into;
    phazite::takeDawProject (*phazite::findSong (into.context), read);
    const auto& imported = *phazite::findSong (into.context);
    phazite::test::checkSong (imported);

    const auto bassTrack = findTrack (imported, "Bass");
    REQUIRE (bassTrack.isValid());
    const auto bassValue = phazite::findTrack (imported, bassTrack);
    REQUIRE (bassValue);
    CHECK (bassValue->colour == std::optional (phazite::TrackColourKey::vermilion));
    const auto sections = phazite::getSections (imported);
    const auto found = std::find_if (sections.begin(), sections.end(), [] (const auto& section) { return section.name == "Hook"; });
    REQUIRE (found != sections.end());
    CHECK (found->colour == phazite::TrackColourKey::skyBlue);
}

TEST_CASE ("A DAWproject's track or marker with no colour, or with one that can't be read, gets none from the file")
{
    using Key = phazite::TrackColourKey;

    // The file's tracks, and a marker for each, with its name and its colour as the file has it. A track that gets none is in the
    // colour of any new track, the palette's next after the track above it: here never the one its text would give, misread.
    struct Case
    {
        const char* name;
        const char* colour;
        Key track;
    };

    const Case cases[] {
        { "Green", "color=\"#009e73\"", Key::bluishGreen }, // read, as a control
        { "None", "", Key::yellow },
        { "See-through", "color=\"#00d55e00\"", Key::blue },
        { "Short", "color=\"#fff\"", Key::vermilion },
        { "Word", "color=\"cadetblue\"", Key::reddishPurple },
        { "Empty", "color=\"\"", Key::gray },
    };

    juce::String tracks, markers;

    for (int i = 0; i < (int) std::size (cases); ++i)
    {
        const auto& each = cases[(size_t) i];
        const auto rest = " name=\"" + juce::String (each.name) + "\" " + each.colour + "/>";
        tracks << "<Track contentType=\"notes\" id=\"id" << i << "\"" << rest;
        markers << "<Marker time=\"" << i * 16 << "\"" << rest;
    }

    phazite::DawProjectFile file;
    file.project = readProjectXml ("<Project><Structure>" + tracks + "</Structure><Arrangement><Markers>" + markers
                                   + "</Markers></Arrangement></Project>");
    REQUIRE (file.project != nullptr);
    TestSong into;
    auto& song = *phazite::findSong (into.context);
    phazite::takeDawProject (song, file);
    phazite::test::checkSong (song);

    const auto sections = phazite::getSectionsValue (song).sections; // in the order of the markers
    REQUIRE (sections.size() == std::size (cases));

    for (size_t i = 0; i < std::size (cases); ++i)
    {
        CAPTURE (cases[i].name);
        const auto track = phazite::findTrack (song, findTrack (song, cases[i].name));
        REQUIRE (track);
        CHECK (track->colour == std::optional (cases[i].track));
        CHECK (sections[i].name == cases[i].name);
        CHECK (sections[i].colour == (i == 0 ? std::optional (Key::bluishGreen) : std::nullopt)); // else its role's is shown
    }
}

TEST_CASE ("A DAWproject shaped as Studio One writes one: one copy of a recording three clips play, and what it left out")
{
    TemporaryFolder folder;
    const auto vox = writeSound (folder.folder.getChildFile ("Vox.wav"), 2.0);
    const auto file =
        writeArchive (folder.folder.getChildFile ("Studio One.dawproject"), getStudioOneProject(), { { "Audio/Vox.wav", vox } });
    const auto read = phazite::readDawProject (file);
    REQUIRE (read.project != nullptr);

    // Imported as the app imports one: a new untitled project, with what it left out told.
    phazite::Settings settings;
    phazite::RecentProjects recent (settings);
    phazite::ProjectSession session (getEngineContext(), recent, folder.folder, folder.folder.getChildFile ("Unsaved"));
    juce::StringArray notices;
    session.onNotice = [&notices] (const juce::String& title, const juce::String& message) { notices.add (title + ": " + message); };
    session.importDawProject (file);
    dispatchPendingMessages();
    REQUIRE (session.getProject() != nullptr);
    auto& song = session.getProject()->getSong();
    phazite::test::checkSong (song);

    const auto vocals = findTrack (song, "Vocals");
    REQUIRE (vocals.isValid());
    const auto clips = phazite::getClipValues (song, vocals);
    REQUIRE (clips.size() == 3);
    CHECK (getAudioFiles (song) == juce::StringArray ("Vox.wav"));

    for (const auto& clip : clips)
        CHECK (phazite::getClipFile (song, clip).getFileName() == "Vox.wav");

    REQUIRE (notices.size() == 1);
    const auto& told = notices[0];
    INFO (told.toStdString());
    CHECK (told.contains ("Vocals: its devices (Pro-Q 3)"));
    CHECK (told.contains ("Vocals: its sends"));
    CHECK (told.contains ("Vocals: its automation"));
    CHECK (told.contains ("Reverb: its devices (Room Reverb)"));
    phazite::test::checkSessionIdle (session);
}

TEST_CASE ("A DAWproject's audio unpacked beside a new project moves into its Audio folder: each clip plays its own file there, what no "
           "clip plays goes, and what couldn't come in is said")
{
    // Studio One's file, its clips each naming a file of its own: two of one name from two folders, and one whose file is gone
    // again by the time it is taken in; and a clip timed in beats, which Phazite doesn't take, its file unpacked all the same.
    TemporaryFolder folder;
    const auto low = writeSound (folder.folder.getChildFile ("Low.wav"), 2.0, 220.0);
    const auto high = writeSound (folder.folder.getChildFile ("High.wav"), 2.0, 440.0);
    const auto timedInBeats =
        juce::String ("          <Clip time=\"12.000000\" duration=\"4.000000\" playStart=\"0.000000\" name=\"Hum\">\n"
                      "            <Audio duration=\"2.000000\" id=\"id60\">\n"
                      "              <File path=\"Audio/Hum.wav\"/>\n"
                      "            </Audio>\n"
                      "          </Clip>\n");
    const auto projectXml =
        withAudioPath (withAudioPath (getStudioOneProject(), "id504", "Audio/Take 2/Vox.wav"), "id508", "Audio/Gone.wav")
            .replace ("        </Clips>\n", timedInBeats + "        </Clips>\n");
    const auto file =
        writeArchive (folder.folder.getChildFile ("Elsewhere.dawproject"), projectXml,
                      { { "Audio/Vox.wav", low }, { "Audio/Take 2/Vox.wav", high }, { "Audio/Gone.wav", low }, { "Audio/Hum.wav", high } });
    const auto read = phazite::readDawProject (file);
    REQUIRE (read.project != nullptr);
    const auto beside = folder.folder.getChildFile ("Unpacked");
    const auto unpacked = phazite::unpackDawProjectAudio (read, beside);
    REQUIRE (unpacked.files.size() == 4);
    REQUIRE (unpacked.files.at ("Audio/Gone.wav").deleteFile());

    // Into a new project whose Audio folder has a file of one's name already.
    juce::StringArray said;
    juce::String error;
    const auto project = phazite::Project::create (folder.folder, "New", error,
                                                   [&read, &unpacked, &said] (phazite::Song& song)
                                                   {
                                                       const auto there = song.getFile().getSiblingFile ("Audio").getChildFile ("Vox.wav");
                                                       CHECK (there.create().wasOk());
                                                       CHECK (there.replaceWithText ("there before"));
                                                       said = phazite::importDawProjectAsNew (song, read, unpacked);
                                                   });
    INFO (error.toStdString());
    REQUIRE (project != nullptr);
    const auto& song = project->getSong();
    phazite::test::checkSong (song);

    const auto vocals = findTrack (song, "Vocals");
    REQUIRE (vocals.isValid());
    const auto clips = phazite::getClipValues (song, vocals);
    REQUIRE (clips.size() == 2);
    const auto audio = project->getAudioFolder();

    for (size_t i = 0; i < clips.size(); ++i)
    {
        CAPTURE (i);
        const auto plays = phazite::getClipFile (song, clips[i]);
        CHECK (plays.getParentDirectory() == audio);
        CHECK (plays.hasIdenticalContentTo (i == 0 ? low : high));
    }

    // Beside those two, the file that was there, as it was; and nothing left where they were unpacked.
    CHECK (getAudioFiles (song).size() == 3);
    CHECK (audio.getChildFile ("Vox.wav").loadFileAsString() == "there before");
    CHECK (beside.findChildFiles (juce::File::findFiles, true).isEmpty());

    const auto told = said.joinIntoString ("\n");
    INFO (told.toStdString());
    CHECK (told.contains ("Vocals: audio clips whose files aren't in it"));
    CHECK (told.contains ("Vocals: audio clips timed in beats without warps"));
}

TEST_CASE ("A sound a DAWproject holds in two folders under one name is one file of the new project's, which the clips of both play")
{
    TemporaryFolder folder;
    const auto vox = writeSound (folder.folder.getChildFile ("Vox.wav"), 2.0);
    const auto file = writeArchive (folder.folder.getChildFile ("Twice.dawproject"),
                                    withAudioPath (getStudioOneProject(), "id504", "Audio/Take 2/Vox.wav"),
                                    { { "Audio/Vox.wav", vox }, { "Audio/Take 2/Vox.wav", vox } });
    const auto read = phazite::readDawProject (file);
    REQUIRE (read.project != nullptr);
    const auto beside = folder.folder.getChildFile ("Unpacked");
    const auto unpacked = phazite::unpackDawProjectAudio (read, beside);
    REQUIRE (unpacked.files.size() == 2);
    REQUIRE (unpacked.made.size() == 1);

    juce::StringArray said;
    juce::String error;
    const auto project = phazite::Project::create (folder.folder, "New", error, [&read, &unpacked, &said] (phazite::Song& song)
                                                   { said = phazite::importDawProjectAsNew (song, read, unpacked); });
    INFO (error.toStdString());
    REQUIRE (project != nullptr);
    const auto& song = project->getSong();
    phazite::test::checkSong (song);

    const auto clips = phazite::getClipValues (song, findTrack (song, "Vocals"));
    CHECK (clips.size() == 3);
    const auto plays = project->getAudioFolder().getChildFile ("Vox.wav");

    for (const auto& clip : clips)
        CHECK (phazite::getClipFile (song, clip) == plays);

    CHECK (plays.hasIdenticalContentTo (vox));
    CHECK (getAudioFiles (song) == juce::StringArray ("Vox.wav"));
    CHECK (beside.findChildFiles (juce::File::findFiles, true).isEmpty());

    const auto told = said.joinIntoString ("\n");
    INFO (told.toStdString());
    CHECK_FALSE (told.contains ("whose files aren't in it"));
}

TEST_CASE ("A track another DAW's DAWproject names as Phazite names a bounce opens as a track, alone or beside one of its name")
{
    // Phazite leaves out only the bounces its own export added, each beside the track it plays (the test of a DAWproject that
    // opens as a new song): a track of another DAW's file is the song's, whatever its name.
    TemporaryFolder folder;
    const auto vox = writeSound (folder.folder.getChildFile ("Vox.wav"), 2.0);

    const auto importNames = [&folder, &vox] (const juce::String& fileName, const juce::String& projectXml)
    {
        const auto file = writeArchive (folder.folder.getChildFile (fileName), projectXml, { { "Audio/Vox.wav", vox } });
        const auto read = phazite::readDawProject (file);
        REQUIRE (read.project != nullptr);
        TestSong into;
        const auto& imported = *phazite::findSong (into.context);
        phazite::takeDawProject (*phazite::findSong (into.context), read);
        juce::StringArray names;

        for (const auto track : phazite::getTrackIDs (imported))
            names.add (phazite::getTrackName (imported, track));

        return names;
    };

    const auto alone = importNames ("Alone.dawproject", getStudioOneProject().replace ("name=\"Vocals\"", "name=\"Vocals (bounce)\""));
    INFO (alone.joinIntoString (", ").toStdString());
    CHECK (alone.contains ("Vocals (bounce)"));
    CHECK (alone.contains ("Reverb"));

    const auto beside = importNames ("Beside.dawproject", getStudioOneProject().replace ("name=\"Reverb\"", "name=\"Vocals (bounce)\""));
    INFO (beside.joinIntoString (", ").toStdString());
    CHECK (beside.contains ("Vocals"));
    CHECK (beside.contains ("Vocals (bounce)"));
}

TEST_CASE ("A version's DAWproject saved again by another DAW comes back without the bounces Phazite added, its ids kept or not")
{
    // The other DAW names itself as the application that wrote the file, and keeps the comment that names the version; one
    // makes its elements' ids its own too. Either way the bounce beside Lead is Phazite's, never a track of the song's: as a
    // new song and as a branch from its version, the song's tracks come back, none twice.
    for (const auto idsOfItsOwn : { false, true })
    {
        INFO ("the other DAW's own ids: " << idsOfItsOwn);
        TestSong s;
        const auto bass = s.addTrack ("Bass"), lead = s.addTrack ("Lead");
        s.addNote (s.addMidiClip (bass, 0.0, 4.0), 36, 0.0, 1.0);
        s.setInstrument (lead, phazite::devices::Synth::typeID); // which another DAW can't play: bounced
        s.addNote (s.addMidiClip (lead, 0.0, 4.0), 60, 0.0, 2.0);
        const auto first = keepVersion (s.context, "First");

        const auto namesOf = [] (const phazite::Song& song)
        {
            juce::StringArray names;

            for (const auto track : phazite::getTrackIDs (song))
                names.add (phazite::getTrackName (song, track));

            return names;
        };

        auto& exported = *phazite::findSong (s.context);
        const auto written = namesOf (exported);
        exported.storeDeviceStates();
        auto content = phazite::describeDawProject (exported, "Test", "Exported by Phazite from the version \"First\" (" + first + ").");
        content.bounces.clear(); // what another DAW would play of Lead, not rendered here
        REQUIRE (find (*content.project, "Track", "name", "Lead (bounce)") != nullptr);
        auto* application = content.project->getChildByName ("Application");
        REQUIRE (application != nullptr);
        application->setAttribute ("name", "Another DAW");

        if (idsOfItsOwn)
            saveAsAnotherDaw (*content.project);

        TemporaryFolder folder;
        const auto file = folder.folder.getChildFile ("Back.dawproject");
        REQUIRE (phazite::writeDawProject (content, {}, file).wasOk());
        const auto read = std::make_shared<phazite::DawProjectFile> (phazite::readDawProject (file));
        REQUIRE (read->project != nullptr);
        REQUIRE (read->fromVersion == first);

        // As a new song: the song's tracks, no bounce among them.
        {
            TestSong into;
            phazite::takeDawProject (*phazite::findSong (into.context), *read);
            const auto names = namesOf (*phazite::findSong (into.context));
            INFO (names.joinIntoString (", ").toStdString());
            CHECK (names == written);
        }

        // As a branch from its version: the same tracks, none added, so nothing plays twice.
        std::optional<bool> imported;
        const auto told = [&imported] (bool done, const juce::StringArray&) { imported = done; };
        REQUIRE (phazite::test::finished (s.context, [&] { return phazite::importDawProjectAsBranch (s.context, read, s.save, told); }));
        REQUIRE (imported.has_value());
        CHECK (*imported);
        CHECK (phazite::getCurrentBranch (s.context)->name != "main");
        const auto names = namesOf (*phazite::findSong (s.context));
        INFO (names.joinIntoString (", ").toStdString());
        CHECK (names == written);
    }
}

TEST_CASE ("A DAWproject with a note a million beats along, or audio from past where a file can end, opens within a song's ranges")
{
    TemporaryFolder folder;
    const auto loopSeconds = 8.0 * 60.0 / 170.0;
    const auto sound = writeSound (folder.folder.getChildFile ("Sound.wav"), loopSeconds);
    juce::File file;

    SUBCASE ("A note far past its clip's end: the clip that grows to hold it is no longer than a clip can be")
    {
        const auto text = getBitwigProject (loopSeconds).replace ("<Note time=\"1.500000\"", "<Note time=\"1e15\"");
        REQUIRE (text.contains ("1e15"));
        file = writeArchive (folder.folder.getChildFile ("Far note.dawproject"), text, { { "audio/Drumfunk3 170bpm.wav", sound } });
    }

    SUBCASE ("Audio played from past the last second a file can have: its end is that second")
    {
        const auto text = getStudioOneProject().replace ("playStart=\"0.000000\"", "playStart=\"1e15\"");
        REQUIRE (text.contains ("1e15"));
        file = writeArchive (folder.folder.getChildFile ("Far audio.dawproject"), text, { { "Audio/Vox.wav", sound } });
    }

    const auto read = phazite::readDawProject (file);
    REQUIRE (read.project != nullptr);
    TestSong into;
    auto& song = *phazite::findSong (into.context);
    phazite::takeDawProject (song, read);
    phazite::test::checkSong (song);
}

TEST_CASE ("A DAWproject imported back unpacks its audio off the message thread, and one cancelled leaves none of it")
{
    // The second review of known bug 126: the import unpacked every audio file on the message thread, inside the window's
    // hold, which couldn't paint nor be cancelled meanwhile. Now it unpacks on the history's thread, with progress; a
    // cancelled import takes back what it unpacked, and a finished one what nothing plays.
    TestSong s;
    const auto drums = s.addTrack ("Drums");
    s.addAudioClip (drums, writeSound (s.getSoundsFolder().getChildFile ("Loop.wav"), 1.0), 8.0);
    const auto first = keepVersion (s.context, "First");
    auto content = phazite::describeDawProject (*phazite::findSong (s.context), "Test",
                                                "Exported by Phazite from the version \"First\" (" + first + ").");
    TemporaryFolder folder;
    const auto file = folder.folder.getChildFile ("Back.dawproject");
    REQUIRE (phazite::writeDawProject (content, {}, file).wasOk());
    const auto read = std::make_shared<phazite::DawProjectFile> (phazite::readDawProject (file));

    // The project's own copy gone, so that the import unpacks one (which the song names).
    const auto audio = s.getProject().getAudioFolder();
    const auto own = audio.findChildFiles (juce::File::findFiles, false, "*.wav");
    REQUIRE (own.size() == 1);
    REQUIRE (own[0].deleteFile());
    const auto bytes = phazite::countBytesUnpackedOnMessageThread();
    std::optional<bool> imported;
    const auto told = [&imported] (bool done, const juce::StringArray&) { imported = done; };

    // Cancelled once its branch is made, its audio unpacked by then: none of it left.
    // The switch's read held where it starts, as above.
    const auto branches = phazite::getBranches (s.context).size();
    const ReadsHeldAfter held (2);
    REQUIRE (phazite::importDawProjectAsBranch (s.context, read, s.save, told));
    REQUIRE (dispatchMessagesUntil ([&] { return phazite::getBranches (s.context).size() > branches; }, versionHistoryTimeout));
    phazite::getVersionHistory (s.context)->cancelReading();
    held.letGo();
    REQUIRE (waitForVersionHistory (s.context));
    REQUIRE (imported.has_value());
    CHECK_FALSE (*imported);
    CHECK (audio.findChildFiles (juce::File::findFiles, false, "*.wav").isEmpty());

    // Finished: the file the song plays there, unpacked on the history's thread.
    imported.reset();
    REQUIRE (finished (s.context, [&] { return phazite::importDawProjectAsBranch (s.context, read, s.save, told); }));
    CHECK (*imported);
    CHECK (audio.findChildFiles (juce::File::findFiles, false, "*.wav").size() == 1);
    CHECK (phazite::countBytesUnpackedOnMessageThread() == bytes);
}

TEST_CASE ("A DAWproject imported back that unpacks a sound file where the song played one has the next plan play it as it is now "
           "(known bug 198)")
{
    // The song's own copy of its loop gone (deleted from outside Phazite), and the song imported back: the import unpacks the
    // loop at its path, free again, as a file of its own, and the next plan, made for whatever reason (here none: before the
    // import's switch), asks the disk about the song's files again and plays the loop as it is now, though a second hasn't
    // passed (Phazite's clock held) and the track's clips didn't change. Before, the track's audio was kept as first read,
    // and the plan's check asserted that it differed from the disk.
    const HeldClock clock;
    TestSong s;
    const auto drums = s.addTrack ("Drums");
    s.addAudioClip (drums, writeSound (s.getSoundsFolder().getChildFile ("Loop.wav"), 1.0), 8.0);
    const auto first = keepVersion (s.context, "First");
    auto content = phazite::describeDawProject (*phazite::findSong (s.context), "Test",
                                                "Exported by Phazite from the version \"First\" (" + first + ").");
    TemporaryFolder folder;
    const auto file = folder.folder.getChildFile ("Back.dawproject");
    REQUIRE (phazite::writeDawProject (content, {}, file).wasOk());
    const auto read = std::make_shared<phazite::DawProjectFile> (phazite::readDawProject (file));

    const auto own = s.getProject().getAudioFolder().findChildFiles (juce::File::findFiles, false, "*.wav");
    REQUIRE (own.size() == 1);
    REQUIRE (own[0].deleteFile());
    std::optional<bool> imported;
    const auto told = [&imported] (bool done, const juce::StringArray&) { imported = done; };

    // Unpacked, its switch held where it starts: the loop at its path again.
    const auto branches = phazite::getBranches (s.context).size();
    const ReadsHeldAfter held (2);
    REQUIRE (phazite::importDawProjectAsBranch (s.context, read, s.save, told));
    REQUIRE (dispatchMessagesUntil ([&] { return phazite::getBranches (s.context).size() > branches; }, versionHistoryTimeout));
    REQUIRE (own[0].existsAsFile());

    // A plan: the loop asked about again, as the import told the players, and played as it is.
    auto* session = phazite::findSession (*phazite::findSong (s.context));
    REQUIRE (session != nullptr);
    const auto asked = phazite::SongPlayer::countFilesAsked();
    session->update();
    CHECK (phazite::SongPlayer::countFilesAsked() - asked == 1);

    held.letGo();
    REQUIRE (waitForVersionHistory (s.context));
    REQUIRE (imported.has_value());
    CHECK (*imported);
}

TEST_CASE ("Import DAWproject unpacks its audio before the open project closes: cancelled, that project stays open as it was")
{
    // The third review of known bug 126: the open project closed first and the audio was unpacked after, so Cancel left
    // nothing open. Now it unpacks into a staging folder (locked, beside the new projects) first, and closes the open project
    // (asking about its changes) only once that is done; cancelled, nothing changed, and nothing of it left.
    TemporaryFolder folder;
    const auto file = folder.folder.getChildFile ("Elsewhere.dawproject");

    {
        TestSong s;
        const auto drums = s.addTrack ("Drums");
        s.addAudioClip (drums, writeSound (s.getSoundsFolder().getChildFile ("Loop.wav"), 1.0), 4.0);
        auto content = phazite::describeDawProject (*phazite::findSong (s.context), "Elsewhere", "From elsewhere");
        content.bounces.clear();
        REQUIRE (phazite::writeDawProject (content, {}, file).wasOk());
    }

    juce::File open;

    {
        juce::String error;
        const auto made = phazite::Project::create (folder.folder, "Open", error);
        REQUIRE (made != nullptr);
        open = made->getFile();
    }

    const auto unsaved = folder.folder.getChildFile ("Unsaved");
    phazite::Settings settings;
    phazite::RecentProjects recent (settings);
    phazite::ProjectSession session (getEngineContext(), recent, folder.folder, unsaved);
    phazite::test::TestProgressHost host;
    phazite::CommandRegistry registry;
    session.addCommands (registry, host);
    session.setAutoSave (false);
    session.openProject (open);
    REQUIRE (session.getProject() != nullptr);
    auto asked = 0;
    session.askToSave =
        [&asked] (const juce::File&, const juce::String&, std::function<void (phazite::ProjectSession::UnsavedChanges)> answer)
    {
        ++asked;
        answer (phazite::ProjectSession::UnsavedChanges::discard);
    };

    // Cancelled while it unpacks: the open project as it was, no question asked, no staging folder left.
    session.importDawProject (file);
    REQUIRE (host.shown != nullptr); // the unpack's window
    host.shown = nullptr;            // its Cancel
    dispatchPendingMessages();
    REQUIRE (session.getProject() != nullptr);
    CHECK (session.getProject()->getFile() == open);
    CHECK (asked == 0);
    CHECK (unsaved.findChildFiles (juce::File::findDirectories, false).isEmpty());
    phazite::test::checkSessionIdle (session);

    // To its end: unpacked first, then the open project closes, then the new one is made with the audio.
    session.importDawProject (file);
    REQUIRE (
        dispatchMessagesUntil ([&session, &open] { return session.getProject() != nullptr && session.getProject()->getFile() != open; }));
    CHECK (session.isUntitled());
    CHECK (session.getProject()->getAudioFolder().findChildFiles (juce::File::findFiles, false, "*.wav").size() == 1);
    phazite::test::checkSessionIdle (session);
}

TEST_CASE ("A staging folder an import left as Phazite crashed is deleted at the next start, and one in use is left alone")
{
    // The third review of known bug 126: the import's staging folder sits beside the new projects', locked as theirs are.
    TemporaryFolder folder;
    const auto unsaved = folder.folder.getChildFile ("Unsaved");
    REQUIRE (unsaved.createDirectory());

    // In use: locked, left alone by another Phazite starting.
    auto staging = phazite::UnsavedFolder::create (unsaved);
    REQUIRE (staging != nullptr);
    REQUIRE (staging->getFolder().getChildFile ("Loop.wav").replaceWithText ("unpacking"));
    CHECK (phazite::UnsavedFolder::findProjectToRestore (unsaved) == juce::File());
    CHECK (staging->getFolder().isDirectory());

    // Left by a crash (its lock gone with the process): it holds no project, so it is deleted, never offered back.
    const auto left = unsaved.getChildFile ("Left by a crash");
    REQUIRE (left.createDirectory());
    REQUIRE (left.getChildFile ("Loop.wav").replaceWithText ("half unpacked"));
    CHECK (phazite::UnsavedFolder::findProjectToRestore (unsaved) == juce::File());
    CHECK_FALSE (left.exists());
}

TEST_CASE ("An archive's entry named as Windows names a device is unpacked under another name, on every system")
{
    // The third review of known bug 126: an entry "CON.wav" passed createLegalFileName(), and no file of it can be made on
    // Windows; a project goes from one system to another, so it is renamed everywhere.
    CHECK (phazite::isReservedFileName ("CON"));
    CHECK (phazite::isReservedFileName ("nul.wav"));
    CHECK (phazite::isReservedFileName ("COM1 .flac"));
    CHECK (phazite::isReservedFileName (juce::String::fromUTF8 ("LPT\xc2\xb9")));
    CHECK_FALSE (phazite::isReservedFileName ("Console"));
    CHECK_FALSE (phazite::isReservedFileName ("COM10"));
    CHECK (phazite::makeUsableFileName ("CON") == "CON_");
    CHECK (phazite::makeUsableFileName ("con.backup") == "con_.backup");
    CHECK (phazite::makeUsableFileName (".. ") == "__"); // Windows drops trailing spaces: ".." there, the folder above
    CHECK (phazite::makeUsableFileName ("Loop. ") == "Loop");
    CHECK (phazite::makeUsableFileName ("~Lead") == "_Lead"); // the home folder of a user named Lead, elsewhere than on Windows
    CHECK (phazite::makeUsableFileName ("~") == "_");
    CHECK (phazite::makeUsableFileName ("Lead ~2") == "Lead ~2");

    TemporaryFolder folder;
    const auto archive = folder.folder.getChildFile ("Devices.dawproject");

    {
        juce::ZipFile::Builder builder;
        const juce::MemoryBlock sound ("riff", 4);

        for (const auto* name : { "audio/CON.wav", "audio/nul.flac", "audio/Kick.wav" })
            builder.addEntry (std::make_unique<juce::MemoryInputStream> (sound, true), 0, name, juce::Time (2026, 0, 1, 0, 0));

        juce::FileOutputStream out (archive);
        REQUIRE (builder.writeToStream (out, nullptr));
    }

    phazite::DawProjectFile in;
    in.file = archive;
    in.project = readProjectXml (R"(<Project><Audio><File path="audio/CON.wav"/></Audio><Audio><File path="audio/nul.flac"/></Audio>)"
                                 R"(<Audio><File path="audio/Kick.wav"/></Audio></Project>)");
    REQUIRE (in.project != nullptr);
    const auto audio = folder.folder.getChildFile ("Audio");
    const auto unpacked = phazite::unpackDawProjectAudio (in, audio);
    REQUIRE (unpacked.files.size() == 3);
    CHECK (unpacked.files.at ("audio/CON.wav").getFileName() == "CON_.wav");
    CHECK (unpacked.files.at ("audio/nul.flac").getFileName() == "nul_.flac");
    CHECK (unpacked.files.at ("audio/Kick.wav").getFileName() == "Kick.wav");
}

TEST_CASE ("A DAWproject's track that holds notes and audio opens as two tracks: its notes on one, its audio on one beside it")
{
    // Known bug 235: audio and notes don't share a track in Phazite, and the import put both of a file's track on one.
    // Studio One's file, its Vocals given a clip of notes beside its three of audio.
    TemporaryFolder folder;
    const auto vox = writeSound (folder.folder.getChildFile ("Vox.wav"), 2.0);
    const auto notes = juce::String ("          <Clip time=\"12.000000\" duration=\"4.000000\" playStart=\"0.000000\" name=\"Hum\">\n"
                                     "            <Notes id=\"id60\"><Note time=\"0.000000\" duration=\"1.000000\" key=\"60\" vel=\"0.8\"/>"
                                     "</Notes>\n"
                                     "          </Clip>\n");
    const auto projectXml = getStudioOneProject().replace ("        </Clips>\n", notes + "        </Clips>\n");
    REQUIRE (projectXml.contains ("name=\"Hum\""));
    const auto file = writeArchive (folder.folder.getChildFile ("Both.dawproject"), projectXml, { { "Audio/Vox.wav", vox } });
    const auto read = phazite::readDawProject (file);
    REQUIRE (read.project != nullptr);

    TestSong into;
    auto& song = *phazite::findSong (into.context);
    phazite::takeDawProject (song, read);
    phazite::test::checkSong (song);

    const auto vocals = findTrack (song, "Vocals"), audio = findTrack (song, "Vocals (audio)");
    REQUIRE (vocals.isValid());
    REQUIRE (audio.isValid());

    const auto tracks = phazite::getTrackIDs (song);
    CHECK (std::find (tracks.begin(), tracks.end(), audio) == std::find (tracks.begin(), tracks.end(), vocals) + 1); // beside it

    const auto vocalClips = phazite::getClipValues (song, vocals), audioClips = phazite::getClipValues (song, audio);
    REQUIRE (vocalClips.size() == 1);
    CHECK (vocalClips[0].isMidi());
    CHECK (phazite::getClipNotes (song, vocalClips[0].id).size() == 1);
    REQUIRE (audioClips.size() == 3);

    for (const auto& clip : audioClips)
        CHECK (clip.isAudio());

    // The track's color, output and fader, both.
    CHECK (phazite::getTrackColour (song, audio, 0) == phazite::getTrackColour (song, vocals, 0));
    CHECK (phazite::getOutput (song, audio) == phazite::getOutput (song, vocals));
    CHECK (phazite::getChannelVolume (song, audio) == doctest::Approx (phazite::getChannelVolume (song, vocals)));
    CHECK (phazite::getChannelVolume (song, audio) == doctest::Approx (juce::Decibels::gainToDecibels (0.8f)).epsilon (0.001));
    CHECK (phazite::getChannelPan (song, audio) == doctest::Approx (phazite::getChannelPan (song, vocals)));

    CHECK (phazite::canTrackHold (song, vocals, true));
    CHECK (phazite::canTrackHold (song, audio, false));
}

TEST_CASE ("A clip goes on a track only where the track can hold it: audio and notes never share one")
{
    // Known bug 235: addClip() now asks canTrackHold() itself.
    auto songPtr = phazite::createSong();
    auto& song = *songPtr;
    TemporaryFolder folder;
    const auto sound = writeSound (folder.folder.getChildFile ("Hit.wav"), 0.5);
    const auto track = phazite::getTrackIDs (song)[0];

    auto midi = phazite::makeMidiClip (song, "Notes", { phazite::BeatPosition(), phazite::BeatPosition::fromBeats (4.0) });
    midi.track = track;
    REQUIRE (phazite::addClip (song, midi).isValid());

    auto audio = phazite::makeAudioClip (song, "Hit", sound, phazite::BeatPosition::fromBeats (4.0), { 0.0, 0.5 });
    audio.track = track;
    CHECK_FALSE (phazite::addClip (song, audio).isValid());
    CHECK (phazite::getClipValues (song, track).size() == 1);
}

TEST_CASE ("A DAWproject from Phazite's export tells its bounces by their ids, and by their names only where another DAW gave ids")
{
    // Known bug 278: a track of the user's own named "X (bounce)" beside a track named "X" was taken for a bounce of the
    // export's and left out. Where the file kept the export's ids, the id decides both ways: a track with a plain id is the
    // song's, whatever its name, and one with the bounce's id ("t12b") is a bounce, renamed or not. Where another DAW gave ids
    // of its own, the names decide.
    TestSong s;
    const auto bass = s.addTrack ("Bass"), ours = s.addTrack ("Bass (bounce)"), lead = s.addTrack ("Lead");
    s.addNote (s.addMidiClip (bass, 0.0, 4.0), 36, 0.0, 1.0);
    s.addNote (s.addMidiClip (ours, 0.0, 4.0), 48, 0.0, 1.0);
    phazite::setChannelVolume (*phazite::findSong (s.context), ours, -6.0f);
    s.setInstrument (lead, phazite::devices::Synth::typeID); // which another DAW can't play: bounced
    s.addNote (s.addMidiClip (lead, 0.0, 4.0), 60, 0.0, 2.0);
    const auto first = keepVersion (s.context, "First");

    auto& exported = *phazite::findSong (s.context);
    exported.storeDeviceStates();

    const auto namesOf = [] (const phazite::Song& song)
    {
        juce::StringArray names;

        for (const auto track : phazite::getTrackIDs (song))
            names.add (phazite::getTrackName (song, track));

        return names;
    };

    const auto written = namesOf (exported);
    REQUIRE (written.contains ("Bass (bounce)"));
    auto withoutOurs = written;
    withoutOurs.removeString ("Bass (bounce)");

    const auto importNew = [&] (const std::function<void (juce::XmlElement&)>& change)
    {
        auto content = phazite::describeDawProject (exported, "Test", "Exported by Phazite from the version \"First\" (" + first + ").");
        content.bounces.clear(); // what another DAW would play of Lead, not rendered here
        change (*content.project);
        TemporaryFolder folder;
        const auto file = folder.folder.getChildFile ("Back.dawproject");
        REQUIRE (phazite::writeDawProject (content, {}, file).wasOk());
        const auto read = phazite::readDawProject (file);
        REQUIRE (read.project != nullptr);
        auto into = std::make_unique<TestSong>();
        phazite::takeDawProject (*phazite::findSong (into->context), read);
        return into;
    };

    // Its ids kept: the user's "Bass (bounce)" comes back with its notes and its fader; Lead's bounce doesn't.
    {
        const auto into = importNew ([] (juce::XmlElement&) {});
        const auto& song = *phazite::findSong (into->context);
        const auto names = namesOf (song);
        INFO (names.joinIntoString (", ").toStdString());
        CHECK (names == written);
        const auto back = findTrack (song, "Bass (bounce)");
        REQUIRE (back.isValid());
        const auto clips = phazite::getClipValues (song, back);
        REQUIRE (clips.size() == 1);
        CHECK (phazite::getClipNotes (song, clips[0].id).size() == 1);
        CHECK (phazite::getChannelVolume (song, back) == doctest::Approx (-6.0f).epsilon (0.001));
    }

    // Its ids kept, and the bounce renamed in the other DAW: still the export's bounce, by its id.
    {
        const auto into = importNew (
            [&] (juce::XmlElement& project)
            {
                auto* structure = project.getChildByName ("Structure");
                REQUIRE (structure != nullptr);
                auto renamed = 0;

                for (auto* track : structure->getChildIterator())
                {
                    if (track->getStringAttribute ("name") == "Lead (bounce)")
                    {
                        track->setAttribute ("name", "Lead printed");
                        ++renamed;
                    }
                }

                REQUIRE (renamed == 1);
            });
        const auto names = namesOf (*phazite::findSong (into->context));
        INFO (names.joinIntoString (", ").toStdString());
        CHECK (names == written);
    }

    // Its ids kept, and a track the other DAW added with an id of its own: each track's id decides for it, so one foreign
    // id leaves the rest as they were (the user's "Bass (bounce)" is the song's, Lead's bounce is a bounce), and the new one
    // comes in.
    {
        const auto into = importNew (
            [&] (juce::XmlElement& project)
            {
                auto* structure = project.getChildByName ("Structure");
                REQUIRE (structure != nullptr);
                const auto* bassTrack = structure->getChildByAttribute ("name", "Bass");
                REQUIRE (bassTrack != nullptr);
                auto* added = new juce::XmlElement (*bassTrack);
                added->setAttribute ("id", "track-from-elsewhere");
                added->setAttribute ("name", "Pad");

                if (auto* channel = added->getChildByName ("Channel"))
                    channel->setAttribute ("id", "channel-from-elsewhere");

                structure->insertChildElement (added, 0);
            });
        const auto names = namesOf (*phazite::findSong (into->context));
        INFO (names.joinIntoString (", ").toStdString());
        CHECK (names.contains ("Pad"));
        CHECK (names.contains ("Bass (bounce)"));
        CHECK_FALSE (names.contains ("Lead (bounce)"));
        CHECK (names.size() == written.size() + 1);
    }

    // Ids of another DAW's: the names decide, as nothing else can, and the user's "Bass (bounce)" beside Bass reads as a
    // bounce too.
    {
        const auto into = importNew ([] (juce::XmlElement& project) { saveAsAnotherDaw (project); });
        const auto names = namesOf (*phazite::findSong (into->context));
        INFO (names.joinIntoString (", ").toStdString());
        CHECK (names == withoutOurs);
    }
}
