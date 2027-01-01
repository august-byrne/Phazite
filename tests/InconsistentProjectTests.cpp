// SPDX-License-Identifier: AGPL-3.0-or-later
// Projects and presets that parse but don't hold together, as a file from someone else could be: each opens into a song
// that passes the consistency check (SongCheck.h), with what didn't hold left out or brought within its range
// (model/project/internal/SongLoader.h: makeDocumentConsistent()), or is refused. And the limits on what a DAWproject unpacks.
#include "GoldenFiles.h"
#include "SongCheck.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "TestSongOwn.h"
#include "TestSongTrees.h"
#include "TestTracks.h"
#include "TreeForm.h"
#include "UndoCheck.h"
#include "devices/drums/DrumSampler.h"
#include "devices/dynamics/Compressor.h"
#include "devices/eq/Equalizer.h"
#include "devices/modulation/Modulators.h"
#include "devices/synth/Synth.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/internal/Automation.h"
#include "model/base/WholeFile.h"
#include "model/base/internal/ChordLaneValue.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/ElementSink.h"
#include "model/base/internal/ModulationValue.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SectionsValue.h"
#include "model/base/internal/SendsValue.h"
#include "model/base/internal/SongText.h"
#include "model/base/internal/SongValues.h"
#include "model/base/internal/TempoMapValue.h"
#include "model/base/internal/WholeState.h"
#include "model/base/internal/XmlReader.h"
#include "model/chords/internal/Chords.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/internal/DeviceFiles.h"
#include "model/devices/internal/DrumKit.h"
#include "model/midi/internal/MidiLinks.h"
#include "model/mixer/internal/Containers.h"
#include "model/mixer/internal/Mixer.h"
#include "model/mixer/internal/Sidechain.h"
#include "model/modulation/internal/Modulation.h"
#include "model/notes/internal/Notes.h"
#include "model/presets/PresetModel.h"
#include "model/presets/internal/Presets.h"
#include "model/project/internal/DawProject.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Tempo.h"
#include "model/versions/internal/SongPieces.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace
{
using namespace phazite::test;
namespace schema = phazite::schema;

// A project with something of everything a file names: tracks with an instrument, a drum sampler with a pad's sound file,
// a compressor ducking under a track, MIDI and audio clips, automation, written to its file; and that file opened again,
// edited first as someone else's program might have written it.
struct Edited
{
    TestSong s;
    phazite::TrackID lead, drums, audio;
    phazite::DeviceID synth, sampler;
    TemporaryFolder temporary;
    juce::File file = temporary.folder.getChildFile ("Edited").getChildFile ("Edited.phazite");

    Edited()
    {
        lead = s.addTrack ("Lead");
        synth = s.setInstrument (lead, phazite::devices::Synth::typeID);
        const auto clip = s.addMidiClip (lead, 0.0, 4.0);
        s.addNote (clip, 60, 0.0, 1.0);
        drums = s.addTrack ("Drums");
        sampler = s.setInstrument (drums, phazite::devices::DrumSampler::typeID);
        audio = s.addTrack ("Audio");
        s.addAudioClip (audio, writeSound (s.getSoundsFolder().getChildFile ("Loop.wav"), 0.25), 4.0);
        s.addAutomation (s.getVolumeParameter (lead), { { at (0.0), 0.5f }, { at (4.0), 0.8f } });
        REQUIRE (phazite::duckUnder (*phazite::findSong (s.context), lead, drums).isValid());
        REQUIRE (s.getProject().save().wasOk());
    }

    // The project's file, edited, written into a folder of its own with the project's Audio folder, and opened.
    std::unique_ptr<phazite::Project> open (const std::function<void (juce::XmlElement&)>& edit)
    {
        auto xml = juce::parseXML (s.getProject().getFile());
        REQUIRE (xml != nullptr);
        edit (*xml);
        file.getParentDirectory().createDirectory();
        s.getProject().getAudioFolder().copyDirectoryTo (file.getSiblingFile ("Audio"));
        REQUIRE (file.replaceWithText (xml->toString()));

        juce::String error;
        auto project = phazite::Project::open (file, false, error);

        if (project != nullptr)
            checkSong (project->getSong());

        return project;
    }

    static juce::XmlElement* findTrack (juce::XmlElement& song, const juce::String& name)
    {
        juce::XmlElement* found = nullptr;
        const std::function<void (juce::XmlElement&)> visit = [&] (juce::XmlElement& element)
        {
            for (auto* child : element.getChildIterator())
            {
                if (child->hasTagName ("TRACK") && child->getStringAttribute ("name") == name)
                    found = child;

                visit (*child);
            }
        };

        visit (song);
        REQUIRE (found != nullptr);
        return found;
    }
};

std::vector<juce::ValueTree> findAll (const juce::ValueTree& tree, const juce::Identifier& type)
{
    std::vector<juce::ValueTree> found;
    const std::function<void (const juce::ValueTree&)> visit = [&] (const juce::ValueTree& element)
    {
        for (const auto& child : element)
        {
            if (child.hasType (type))
                found.push_back (child);

            visit (child);
        }
    };

    visit (tree);
    return found;
}
} // namespace

TEST_CASE ("The project as it was saved passes the consistency check, as the golden representative project does")
{
    Edited edited;
    REQUIRE (edited.open ([] (juce::XmlElement&) {}) != nullptr);

    TemporaryFolder temporary;
    const auto file = temporary.folder.getChildFile ("Representative.phazite");
    REQUIRE (getGoldenFolder().getChildFile ("projects/representative.xml").copyFileTo (file));
    juce::String error;
    const auto project = phazite::Project::open (file, false, error);
    REQUIRE (project != nullptr);
    checkSong (project->getSong());
}

TEST_CASE ("A track's volume beyond any fader's opens at the top of its range, and one that is no number at 0 dB")
{
    Edited edited;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            Edited::findTrack (song, "Lead")->setAttribute ("volume", "150");
            Edited::findTrack (song, "Drums")->setAttribute ("volume", "nan");
            Edited::findTrack (song, "Drums")->setAttribute ("pan", "-7");
        });
    REQUIRE (project != nullptr);
    auto& song = project->getSong();
    CHECK (phazite::getChannelVolume (song, edited.lead) == doctest::Approx (phazite::highestVolume));
    CHECK (phazite::getChannelVolume (song, edited.drums) == doctest::Approx (0.0f));
    CHECK (phazite::getChannelPan (song, edited.drums) == doctest::Approx (-1.0f));
}

TEST_CASE ("A note's and a controller's MIDI channel open within 1 to 16, one in it as it was")
{
    // Channel 0 opens on 1, 40 on 16, one that is no number on 1, and 9 as it is; the first channel written as none, as a
    // clip's value writes it (model/base/internal/ClipNotesValue.h).
    Edited edited;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            auto* clip = Edited::findTrack (song, "Lead")->getChildByName ("CLIP");
            REQUIRE (clip != nullptr);
            auto* note = clip->getChildByName ("NOTE");
            REQUIRE (note != nullptr);
            note->setAttribute ("channel", "40");

            for (const auto& [channel, value] : { std::pair ("0", 1), std::pair ("nan", 2), std::pair ("9", 3) })
            {
                auto* control = clip->createNewChildElement ("CONTROL");
                control->setAttribute ("kind", "controller");
                control->setAttribute ("number", 1);
                control->setAttribute ("beat", 0.5);
                control->setAttribute ("value", value);
                control->setAttribute ("channel", channel);
            }
        });
    REQUIRE (project != nullptr);
    const auto notes = findAll (phazite::test::copyWholeSong (project->getSong()), schema::NOTE);
    REQUIRE (notes.size() == 1);
    CHECK ((int) notes[0][schema::noteChannel] == 16);

    std::map<int, juce::var> channels; // by value
    for (const auto& control : findAll (phazite::test::copyWholeSong (project->getSong()), schema::CONTROL))
        channels[(int) control[schema::controlValue]] = control[schema::controlChannel];

    REQUIRE (channels.size() == 3);
    CHECK (channels[1].isVoid());
    CHECK (channels[2].isVoid());
    CHECK ((int) channels[3] == 9);
}

TEST_CASE ("A note that lacks a pitch, a start, a length or a velocity opens with the one its description gives")
{
    // A file from others can hold a note without a property Phazite always writes. In the tree such a note stayed
    // without it, and read as 0; a clip's notes are a value now (model/base/internal/ClipNotesValue.h), which always holds
    // each, so the note opens with what the description gives for a value that is no number: a velocity of 100, a
    // pitch of 60, a length of a beat, a start at its clip's own. CI's fuzzer found a velocity of 0 written back.
    for (const auto* missing : { "pitch", "start", "length", "velocity" })
    {
        CAPTURE (missing);
        Edited edited;
        const auto project = edited.open (
            [missing] (juce::XmlElement& song)
            {
                auto* clip = Edited::findTrack (song, "Lead")->getChildByName ("CLIP");
                REQUIRE (clip != nullptr);
                auto* note = clip->getChildByName ("NOTE");
                REQUIRE (note != nullptr);
                REQUIRE (note->hasAttribute (missing));
                note->removeAttribute (missing);
            });
        REQUIRE (project != nullptr);
        checkSong (project->getSong());

        const auto notes = findAll (phazite::test::copyWholeSong (project->getSong()), schema::NOTE);
        REQUIRE_FALSE (notes.empty());
        const auto& note = notes[0];
        const juce::String name (missing);
        const auto expected = name == "pitch" ? 60.0 : name == "start" ? 0.0 : name == "length" ? 1.0 : 100.0;
        REQUIRE (note.hasProperty (juce::Identifier (name)));
        CHECK ((double) note[juce::Identifier (name)] == doctest::Approx (expected));
    }
}

TEST_CASE ("A clip that lacks a number its description gives a range, or holds one that is no number, opens with the one its "
           "description gives")
{
    // A file from others can hold a clip without a property Phazite writes, or with one that is no number (which the loader
    // takes away where its description gives no fallback). The song holds its clips as values (model/base/internal/
    // ClipsValue.h: ClipValue), which always hold each, so the clip opens with what its description gives (Schema.h): a
    // start at 0, a MIDI clip 4 beats long, its take the first; else none (an offset, a part of its file, a tempo, a pitch, a
    // gain, fades and their bends, takes of 0). Phazite writes a property only while it isn't its default (ClipsValue.h:
    // writeClipElement()), so where the clips saved hold one at its default, the clip is first given a value that is written
    // (give), and the file is required to hold it before it is taken away.
    struct Case
    {
        const char* property;
        bool audio;
        double expected;
        std::function<void (phazite::ClipValue&)> give = nullptr; // none for a property always written
    };

    const auto read = [] (const phazite::ClipValue& clip, const juce::String& name)
    {
        const std::map<juce::String, double> numbers { { "start", clip.start.inBeats() },
                                                       { "length", clip.length.inBeats() },
                                                       { "offset", clip.offset.inBeats() },
                                                       { "fileStart", clip.fileStart },
                                                       { "fileEnd", clip.fileEnd },
                                                       { "tempo", clip.sound.tempo },
                                                       { "pitch", (double) clip.sound.pitch },
                                                       { "gain", (double) clip.gain },
                                                       { "fadeIn", clip.fadeIn.seconds },
                                                       { "fadeOut", clip.fadeOut.seconds },
                                                       { "fadeInBend", (double) clip.fadeIn.bend },
                                                       { "fadeOutBend", (double) clip.fadeOut.bend },
                                                       { "takes", (double) clip.takes },
                                                       { "take", (double) clip.take },
                                                       { "takeLength", clip.takeLength } };

        return numbers.at (name);
    };

    const auto takes = [] (phazite::ClipValue& clip)
    {
        clip.takes = 3;
        clip.take = 2;
        clip.takeLength = 0.05;
    };

    const std::vector<Case> cases {
        { "start", false, 0.0 },
        { "length", false, 4.0 },
        { "offset", false, 0.0, [] (phazite::ClipValue& clip) { clip.offset = phazite::BeatDuration::fromBeats (1.0); } },
        { "start", true, 0.0 },
        { "fileStart", true, 0.0 },
        { "fileEnd", true, 0.0 },
        { "tempo", true, 0.0, [] (phazite::ClipValue& clip) { clip.sound.tempo = 120.0; } },
        { "pitch", true, 0.0, [] (phazite::ClipValue& clip) { clip.sound.pitch = 2.0f; } },
        { "gain", true, 0.0, [] (phazite::ClipValue& clip) { clip.gain = -3.0f; } },
        { "fadeIn", true, 0.0, [] (phazite::ClipValue& clip) { clip.fadeIn.seconds = 0.05; } },
        { "fadeOut", true, 0.0, [] (phazite::ClipValue& clip) { clip.fadeOut.seconds = 0.05; } },
        { "fadeInBend", true, 0.0, [] (phazite::ClipValue& clip) { clip.fadeIn.bend = 0.5f; } },
        { "fadeOutBend", true, 0.0, [] (phazite::ClipValue& clip) { clip.fadeOut.bend = 0.5f; } },
        { "takes", true, 0.0, takes },
        { "take", true, 1.0, takes },
        { "takeLength", true, 0.0, takes },
    };

    for (const auto& each : cases)
    {
        for (const auto noNumber : { false, true })
        {
            CAPTURE (each.property);
            CAPTURE (noNumber);
            Edited edited;

            if (each.give != nullptr)
            {
                auto& song = *phazite::findSong (edited.s.context);
                const auto clips = phazite::getClips (song, each.audio ? edited.audio : edited.lead);
                REQUIRE (clips.size() == 1);
                auto value = phazite::getClipValue (song, clips.front()).value();
                each.give (value);

                {
                    const phazite::UndoStep step (song, "Give");
                    phazite::setClip (song, value);
                }

                REQUIRE (edited.s.getProject().save().wasOk());
            }

            const auto project = edited.open (
                [&each, noNumber] (juce::XmlElement& song)
                {
                    auto* clip = Edited::findTrack (song, each.audio ? "Audio" : "Lead")->getChildByName ("CLIP");
                    REQUIRE (clip != nullptr);

                    if (noNumber)
                    {
                        clip->setAttribute (each.property, "not a number");
                    }
                    else
                    {
                        REQUIRE (clip->hasAttribute (each.property)); // so that taking it away takes something
                        clip->removeAttribute (each.property);
                    }
                });
            REQUIRE (project != nullptr);
            checkSong (project->getSong());

            const auto clips = phazite::getClips (project->getSong(), each.audio ? edited.audio : edited.lead);
            REQUIRE (clips.size() == 1);
            const auto clip = phazite::getClipValue (project->getSong(), clips.front());
            REQUIRE (clip.has_value());
            CHECK (read (*clip, each.property) == doctest::Approx (each.expected));
        }
    }
}

TEST_CASE ("A clip where no track holds clips, and a note outside a MIDI clip, are left out")
{
    Edited edited;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            auto* clip = Edited::findTrack (song, "Lead")->getChildByName ("CLIP");
            REQUIRE (clip != nullptr);
            song.getChildByName ("TRACKS")->addChildElement (new juce::XmlElement (*clip)); // on no track
            song.getChildByName ("MASTER")->addChildElement (new juce::XmlElement (*clip)); // on the master
            Edited::findTrack (song, "Drums")->addChildElement (new juce::XmlElement (*clip->getChildByName ("NOTE")));
        });
    REQUIRE (project != nullptr);
    CHECK (findAll (phazite::test::copyWholeSong (project->getSong()), schema::CLIP).size()
           == 2); // the MIDI clip and the audio clip, each once
    CHECK (findAll (phazite::test::copyWholeSong (project->getSong()), schema::NOTE).size() == 1);
}

TEST_CASE ("A clip on a folder is left out, as only a track holds clips; a kind Phazite doesn't know opens as a track, with its clips")
{
    Edited edited;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            auto* clip = Edited::findTrack (song, "Lead")->getChildByName ("CLIP");
            REQUIRE (clip != nullptr);
            Edited::findTrack (song, "Audio")->setAttribute ("kind", "shelf"); // with its audio clip
            auto* folder = song.getChildByName ("TRACKS")->createNewChildElement ("TRACK");
            folder->setAttribute ("id", "777780");
            folder->setAttribute ("kind", "folder");
            folder->addChildElement (new juce::XmlElement (*clip));
        });
    REQUIRE (project != nullptr);
    const auto whole = phazite::test::copyWholeSong (project->getSong()); // kept: the clips' parents are its elements
    const auto clips = findAll (whole, schema::CLIP);
    REQUIRE (clips.size() == 2); // the lead's MIDI clip and the audio track's: none on the folder
    CHECK (clips.front().getParent()[schema::trackName].toString() == juce::String ("Lead"));
    CHECK (clips.back().getParent()[schema::trackName].toString() == juce::String ("Audio"));
    CHECK (clips.back().getParent()[schema::trackKind].toString() == juce::String (schema::trackIsTrack));
}

TEST_CASE ("A clip anywhere but on a track, in an element Phazite doesn't know too, is left out of the song")
{
    // The loader takes a CLIP out of every element it knows that holds none (a device here), but leaves the insides of an
    // element of a kind it doesn't know as they are (SongLoader.h, makeDocumentConsistent()): the song reads each track's clips alone,
    // and what it doesn't know goes.
    Edited edited;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            auto* lead = Edited::findTrack (song, "Lead");
            auto* clip = lead->getChildByName ("CLIP");
            REQUIRE (clip != nullptr);
            auto* device = lead->getChildByName ("DEVICE");
            REQUIRE (device != nullptr);
            // In an element Phazite knows; on a track, in one it doesn't; on the song, the same.
            device->addChildElement (new juce::XmlElement (*clip));
            lead->createNewChildElement ("FUTURE")->addChildElement (new juce::XmlElement (*clip));
            song.createNewChildElement ("ELSEWHERE")->addChildElement (new juce::XmlElement (*clip));
        });
    REQUIRE (project != nullptr); // open() checks the song: no CLIP in its tree
    auto& song = project->getSong();
    CHECK (findAll (phazite::test::copyWholeSong (song), schema::CLIP).size() == 2); // each clip on its track alone
    CHECK (phazite::getAllClips (song).size() == 2);                                 // the MIDI clip and the audio clip, each once
    CHECK (phazite::getClips (song, edited.lead).size() == 1);

    // What Phazite doesn't know goes as the song opens, with the clip in it: on a track (named, roadmap step S5.20, the tracks'
    // switch: a track is a value, which holds its own fields alone) and at the song's root (the song's own: SongOwnArea.h).
    CHECK_FALSE (phazite::test::copyTrack (song, edited.lead).getChildWithName ("FUTURE").isValid());
    CHECK_FALSE (phazite::test::copyWholeSong (song).getChildWithName ("ELSEWHERE").isValid());
}

TEST_CASE ("A clip whose properties don't hold together opens as the clips' own edits keep one, and is the same opened again")
{
    // Each property within its range, as the loader keeps it, but not with the others: a file's end before its start, a MIDI
    // clip shorter than the shortest, a take past its count of takes, a take without takes. The song takes each in as the
    // clips' setters keep a value (ClipsValue.h: keepWithinClip()), so what it holds is a clip's value, which a save writes
    // and an open reads back as it was.
    struct Case
    {
        const char* what;
        bool audio;
        std::function<void (juce::XmlElement& clip)> edit;
        std::function<void (const phazite::ClipValue&)> check;
    };

    const std::vector<Case> cases {
        { "a file's end before its start", true,
          [] (juce::XmlElement& clip)
          {
              clip.setAttribute ("fileStart", 0.2);
              clip.setAttribute ("fileEnd", 0.1);
          },
          [] (const phazite::ClipValue& clip)
          {
              CHECK (clip.fileStart == doctest::Approx (0.2));
              CHECK (clip.fileEnd == doctest::Approx (0.2));
          } },
        { "a MIDI clip shorter than the shortest", false, [] (juce::XmlElement& clip) { clip.setAttribute ("length", 0.001); },
          [] (const phazite::ClipValue& clip) { CHECK (clip.length.inBeats() == doctest::Approx (phazite::shortestClipBeats)); } },
        { "a take past its count", true,
          [] (juce::XmlElement& clip)
          {
              clip.setAttribute ("takes", 3);
              clip.setAttribute ("take", 7);
              clip.setAttribute ("takeLength", 0.05);
          },
          [] (const phazite::ClipValue& clip)
          {
              CHECK (clip.takes == 3);
              CHECK (clip.take == 3);
          } },
        { "a take without takes", true, [] (juce::XmlElement& clip) { clip.setAttribute ("take", 2); },
          [] (const phazite::ClipValue& clip)
          {
              CHECK (clip.takes == 0);
              CHECK (clip.take == 1);
          } },
    };

    for (const auto& each : cases)
    {
        CAPTURE (each.what);
        Edited edited;
        const auto track = each.audio ? edited.audio : edited.lead;
        const auto read = [track] (phazite::Project& project)
        {
            const auto clips = phazite::getClips (project.getSong(), track);
            REQUIRE (clips.size() == 1);
            return phazite::getClipValue (project.getSong(), clips.front()).value();
        };

        auto project = edited.open (
            [&each] (juce::XmlElement& song)
            {
                auto* clip = Edited::findTrack (song, each.audio ? "Audio" : "Lead")->getChildByName ("CLIP");
                REQUIRE (clip != nullptr);
                each.edit (*clip);
            });
        REQUIRE (project != nullptr);
        const auto opened = read (*project);
        CHECK (phazite::keepWithinClip (opened) == opened);
        each.check (opened);

        // Saved, and opened again: the same.
        REQUIRE (project->save().wasOk());
        project = nullptr;
        juce::String error;
        const auto again = phazite::Project::open (edited.file, false, error);
        REQUIRE (again != nullptr);
        checkSong (again->getSong());
        CHECK (read (*again) == opened);
    }
}

TEST_CASE ("Two tracks with one ID both open, each with an ID of its own")
{
    Edited edited;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            auto* drums = Edited::findTrack (song, "Drums");
            drums->setAttribute ("id", Edited::findTrack (song, "Lead")->getStringAttribute ("id"));
        });
    REQUIRE (project != nullptr);
    CHECK (phazite::getTrackIDs (project->getSong()).size() == phazite::getTrackIDs (*phazite::findSong (edited.s.context)).size());
}

TEST_CASE ("A number where no item's ID is, too large to count on from, leaves the song counting from its own IDs")
{
    // The fuzzer's finding, with many rounds (the nightly run, 2026-11-15): "id" on the TRACKS element, which holds none,
    // was counted as the song's largest ID, and the next item made got one past any the song can count on from.
    Edited edited;
    const auto project =
        edited.open ([] (juce::XmlElement& song) { song.getChildByName ("TRACKS")->setAttribute ("id", "-9223372036854775808"); });
    REQUIRE (project != nullptr);
    const auto made = project->getSong().makeID();
    CHECK (made > 0);
    CHECK (made < phazite::schema::maxID);
}

TEST_CASE ("The loader's checks alone leave the song's count of IDs past every ID it counts, as the song counts them")
{
    // "link", "fader" and "vca" on a note, which another program's file may put there, hold no ID: the song counted them as
    // IDs (Schema.h: findLargestID()) and makeConsistent() didn't, and left the count below one until its callers counted
    // again. Now neither does.
    auto made = phazite::createSong();
    const auto track = phazite::ensureTracks (*made, 1).front();
    const auto clip = addMidiClip (*made, track, { at (0.0), at (4.0) }, "Notes");
    addMidiNote (*made, clip, 60, at (0.0), lasting (1.0), 100);

    juce::MemoryOutputStream text;
    phazite::writeProjectText (text, phazite::test::copyWholeSong (*made));
    auto xml = juce::parseXML (text.toString());
    REQUIRE (xml != nullptr);
    xml->setAttribute ("nextID", "10");
    auto* note = xml->getChildByName ("TRACKS")->getChildByName ("TRACK")->getChildByName ("CLIP")->getChildByName ("NOTE");
    REQUIRE (note != nullptr);
    note->setAttribute ("link", "900000");

    auto file = juce::ValueTree::fromXml (*xml);
    phazite::makeConsistent (file);
    const auto counted = phazite::readID (file[schema::nextID]);
    CHECK (phazite::findNextID (file) <= counted); // past all it holds
    CHECK (counted < 900000);
}

TEST_CASE ("An ID too near the last a song can give opens given anew, and what is added after it is still there at the next opening")
{
    // A track's ID just below schema::maxID: counted on from, the song's next ID was maxID itself, so that every item made
    // after it opened had an ID past what a song can hold, given anew at the next opening, with what named it (the send to a
    // track, the lane and curve of a fader) left out. Now a song whose IDs reach schema::renumberMark is given every ID at
    // or past maxCountedID anew, once, what named it (here the compressor ducking under the drums) naming the new one; any
    // other keeps its IDs, those Phazite makes after it opened too, however its tracks and devices are ordered.
    struct Case
    {
        std::uint64_t id;
        bool givenAnew;
    };

    for (const auto [id, givenAnew] :
         { Case { phazite::schema::maxID - 1, true }, Case { phazite::schema::renumberMark, true },
           Case { phazite::schema::renumberMark - 1000000, false }, Case { phazite::schema::maxCountedID + 5, false },
           Case { phazite::schema::maxCountedID - 1, false } })
    {
        INFO (juce::String ((juce::int64) id));
        Edited edited;
        auto project = edited.open (
            [id] (juce::XmlElement& song)
            {
                auto* key = Edited::findTrack (song, "Drums");
                const auto old = key->getStringAttribute ("id");
                key->setAttribute ("id", juce::String ((juce::int64) id));
                auto ducked = 0;
                const std::function<void (juce::XmlElement&)> rename = [&] (juce::XmlElement& element)
                {
                    for (auto* child : element.getChildIterator())
                    {
                        if (child->getStringAttribute ("sidechain") == old)
                        {
                            child->setAttribute ("sidechain", juce::String ((juce::int64) id));
                            ++ducked;
                        }

                        rename (*child);
                    }
                };

                rename (song);
                REQUIRE (ducked == 1);
            });
        REQUIRE (project != nullptr);
        auto& song = project->getSong();
        const auto next = phazite::getNextID (song);
        CHECK (next < phazite::schema::renumberMark);

        if (givenAnew)
            CHECK (next < phazite::schema::maxCountedID); // counted on from below 2^61, the file's own IDs being small
        else
            CHECK (next == id + 1);

        // Stamped with its new numbering where its IDs were given anew (Schema.h: idNumbering), else not.
        CHECK (phazite::test::copyWholeSong (song).hasProperty (schema::idNumbering) == givenAnew);

        // By their names, as the IDs given anew aren't known here.
        const auto findNamed = [] (const phazite::Song& s, const juce::String& name)
        {
            for (const auto each : phazite::getTrackIDs (s))
                if (phazite::getTrackName (s, each) == name)
                    return each;

            return phazite::TrackID();
        };

        const auto findKey = [&findNamed] (const phazite::Song& s) { return findNamed (s, "Drums"); };

        const auto findDucker = [] (const phazite::Song& s)
        {
            const auto devices = findAll (phazite::test::copyWholeSong (s), schema::DEVICE);
            const auto found = std::find_if (devices.begin(), devices.end(),
                                             [] (const juce::ValueTree& device) { return device.hasProperty (schema::deviceSidechain); });
            return found != devices.end() ? phazite::readID ((*found)[schema::deviceSidechain]) : 0;
        };

        REQUIRE (findKey (song).isValid());
        CHECK (findDucker (song) == findKey (song).getRaw());
        CHECK ((findKey (song).getRaw() == id) == ! givenAnew);

        // Added after it opened: a track with a send to a new track and its volume's lane and automation; then the tracks
        // reordered and a device added to an earlier track, so that the order of the song's elements isn't the order its
        // IDs were made in.
        const auto track = phazite::addTrackAtEnd (song, false, nullptr);
        phazite::setTrackName (song, track, "Added");
        const auto sentTo = phazite::test::addTrackNamed (song, "Sent To");
        REQUIRE (phazite::addSend (song, track, sentTo, false).isValid());
        const phazite::ParameterRef volume { phazite::getFader (song, track), phazite::getVolumeParameterID (song, track) };
        phazite::showLane (song, track, volume);
        REQUIRE (phazite::addPoint (song, volume, { at (1.0), 0.5f }) >= 0);
        phazite::moveTracksAfter (song, { findNamed (song, "Lead") }, track);
        phazite::test::addOwnDevice (song, findNamed (song, "Audio"), phazite::devices::Compressor::typeID);
        REQUIRE (project->save().wasOk());

        // Opened again, twice: all of it there, and each save the same as the one made before it opened.
        const auto file = project->getFile();
        project = nullptr;
        auto previous = file.loadFileAsString();

        for (int opening = 0; opening < 2; ++opening)
        {
            juce::String error;
            const auto reopened = phazite::Project::open (file, false, error);
            REQUIRE (reopened != nullptr);
            auto& again = reopened->getSong();
            checkSong (again);
            const auto added = findNamed (again, "Added"), sentToAgain = findNamed (again, "Sent To");
            REQUIRE (added.isValid());
            REQUIRE (sentToAgain.isValid());
            const auto sends = phazite::getSendValues (again, added);
            REQUIRE (sends.size() == 1);
            CHECK (sends.front().to == sentToAgain);
            CHECK (findAll (phazite::test::copyTrack (again, added), schema::LANE).size() == 1);
            const phazite::ParameterRef volumeAgain { phazite::getFader (again, added), phazite::getVolumeParameterID (again, added) };
            CHECK (phazite::getPoints (again, volumeAgain).size() == 1);
            CHECK (findDucker (again) == findKey (again).getRaw());
            CHECK (phazite::getNextID (again) < phazite::schema::maxID);

            REQUIRE (reopened->save().wasOk());
            const auto text = file.loadFileAsString();
            CHECK (text == previous);
            previous = text;
        }
    }
}

namespace
{
// What the song holds of a track as its element, written whole (TestTracks.h), a track's by its name.
juce::ValueTree findNamedTrack (const phazite::Song& song, const juce::String& name)
{
    for (const auto& track : findAll (phazite::test::copyWholeSong (song), schema::TRACK))
        if (track[schema::trackName].toString() == name)
            return track;

    return {};
}
} // namespace

TEST_CASE ("Aliased clips whose notes' IDs are given anew as the song opens still follow each other")
{
    // The lead's clip and an alias of it, their alias group and their notes' IDs past schema::renumberMark: each note given
    // the same new ID in both clips, as an edit of a note of one finds its twin in the other by its ID.
    Edited edited;
    const auto mark = (juce::int64) phazite::schema::renumberMark;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            auto* clip = Edited::findTrack (song, "Lead")->getChildByName ("CLIP");
            REQUIRE (clip != nullptr);
            clip->setAttribute ("link", juce::String (mark + 50));

            for (auto* note : clip->getChildWithTagNameIterator ("NOTE"))
                note->setAttribute ("id", juce::String (mark + 7));

            auto* alias = new juce::XmlElement (*clip);
            alias->setAttribute ("id", juce::String (mark + 60));
            alias->setAttribute ("start", "8");
            Edited::findTrack (song, "Lead")->addChildElement (alias);
        });
    REQUIRE (project != nullptr);
    auto& song = project->getSong();
    const auto clips =
        phazite::getClipValues (song, phazite::TrackID::fromRaw (phazite::readID (findNamedTrack (song, "Lead")[schema::trackID])));
    REQUIRE (clips.size() == 2);
    CHECK (clips[0].link == clips[1].link);
    CHECK (clips[0].link < phazite::schema::maxCountedID); // given anew, from below 2^61

    const auto first = clips[0].id;
    const auto second = clips[1].id;
    const auto notes = phazite::getClipNotes (song, first);
    REQUIRE (notes.size() == 1);
    REQUIRE (phazite::getClipNotes (song, second).size() == 1);
    CHECK (phazite::getClipNotes (song, second).front().id == notes.front().id);

    // An edit of the one, the other the same.
    phazite::moveNote (song, notes.front().getRef(), notes.front().start, 72);
    CHECK (phazite::getClipNotes (song, second).front().pitch == 72);
}

TEST_CASE ("A track given a new ID as the song opens isn't frozen, as another track's frozen file can have its new name")
{
    // Frozen files are named by their tracks' IDs (model/mixer/internal/Freeze.h): a track given a new ID would play the file
    // of the track that had that ID. Two frozen tracks with one ID, and two whose IDs reach schema::renumberMark, each with a
    // frozen file of every ID the song would give anew.
    for (const auto pastTheMark : { false, true })
    {
        INFO (juce::String (pastTheMark ? "past the mark" : "an ID twice"));
        Edited edited;
        const auto project = edited.open (
            [&edited, pastTheMark] (juce::XmlElement& song)
            {
                auto* lead = Edited::findTrack (song, "Lead");
                auto* drums = Edited::findTrack (song, "Drums");
                const auto mark = (juce::int64) phazite::schema::renumberMark;

                if (pastTheMark)
                {
                    lead->setAttribute ("id", juce::String (mark + 1));
                    drums->setAttribute ("id", juce::String (mark + 2));
                }
                else
                {
                    drums->setAttribute ("id", lead->getStringAttribute ("id"));
                }

                lead->setAttribute ("frozen", "1");
                drums->setAttribute ("frozen", "1");

                // The files: of the IDs the song holds, and of every one it could give anew.
                const auto cache = phazite::Project::getCacheFolder (edited.file);
                REQUIRE (cache.createDirectory());

                for (juce::int64 id = 1; id < 500; ++id)
                    REQUIRE (cache.getChildFile ("Frozen " + juce::String (id) + ".wav").replaceWithText ("RIFF"));
            });
        REQUIRE (project != nullptr);
        auto& song = project->getSong();
        const auto lead = findNamedTrack (song, "Lead"), drums = findNamedTrack (song, "Drums");

        if (pastTheMark)
        {
            CHECK_FALSE ((bool) lead[schema::trackFrozen]);
            CHECK_FALSE ((bool) drums[schema::trackFrozen]);
        }
        else
        {
            CHECK ((bool) lead[schema::trackFrozen]); // the first keeps its ID, and its file
            CHECK_FALSE ((bool) drums[schema::trackFrozen]);
        }
    }
}

TEST_CASE ("A name of no item, past the IDs a song counts on from, is left out as the song's IDs are given anew")
{
    // The compressor's sidechain names 2^61, which no item holds, in a song given its IDs anew from just below 2^61: the
    // drums, past 2^61, get 2^61 itself, and the sidechain mustn't follow them there.
    Edited edited;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            const auto counted = (juce::int64) phazite::schema::maxCountedID;
            auto* drums = Edited::findTrack (song, "Drums");
            const auto old = drums->getStringAttribute ("id");
            Edited::findTrack (song, "Lead")->setAttribute ("id", juce::String (counted - 1));
            drums->setAttribute ("id", juce::String (counted + 3));
            Edited::findTrack (song, "Audio")->setAttribute ("id", juce::String ((juce::int64) phazite::schema::renumberMark));
            song.setAttribute ("nextID", "1");
            auto renamed = 0;
            const std::function<void (juce::XmlElement&)> rename = [&] (juce::XmlElement& element)
            {
                for (auto* child : element.getChildIterator())
                {
                    if (child->getStringAttribute ("sidechain") == old)
                    {
                        child->setAttribute ("sidechain", juce::String (counted));
                        ++renamed;
                    }

                    rename (*child);
                }
            };

            rename (song);
            REQUIRE (renamed == 1);
        });
    REQUIRE (project != nullptr);
    auto& song = project->getSong();
    CHECK (phazite::readID (findNamedTrack (song, "Drums")[schema::trackID]) == phazite::schema::maxCountedID);

    for (const auto& device : findAll (phazite::test::copyWholeSong (song), schema::DEVICE))
        CHECK_FALSE (device.hasProperty (schema::deviceSidechain));
}

TEST_CASE ("A file with an ID just below the mark opens as it is, and what its session made is given anew once, at the next opening")
{
    // The one way across the mark, accepted (Schema.h: renumberMark): the drums' ID just below it, so that the song's next
    // ID is the mark itself and all the session makes is past it. The next opening gives it anew, once; the song keeps it all.
    Edited edited;
    const auto mark = (juce::int64) phazite::schema::renumberMark;
    auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            auto* drums = Edited::findTrack (song, "Drums");
            const auto old = drums->getStringAttribute ("id");
            drums->setAttribute ("id", juce::String (mark - 1));
            auto renamed = 0;
            const std::function<void (juce::XmlElement&)> rename = [&] (juce::XmlElement& element)
            {
                for (auto* child : element.getChildIterator())
                {
                    if (child->getStringAttribute ("sidechain") == old)
                    {
                        child->setAttribute ("sidechain", juce::String (mark - 1));
                        ++renamed;
                    }

                    rename (*child);
                }
            };

            rename (song);
            REQUIRE (renamed == 1);
        });
    REQUIRE (project != nullptr);
    auto& song = project->getSong();
    CHECK (phazite::readID (findNamedTrack (song, "Drums")[schema::trackID]) == (std::uint64_t) (mark - 1)); // as it is
    CHECK (phazite::getNextID (song) == phazite::schema::renumberMark);
    CHECK_FALSE (phazite::test::copyWholeSong (song).hasProperty (schema::idNumbering)); // nothing given anew yet

    // Made in the session, past the mark: a track with a send to a new track, and its volume's lane and automation.
    const auto track = phazite::addTrackAtEnd (song, false, nullptr);
    phazite::setTrackName (song, track, "Added");
    const auto sentTo = phazite::test::addTrackNamed (song, "Sent To");
    REQUIRE (phazite::addSend (song, track, sentTo, false).isValid());
    const phazite::ParameterRef volume { phazite::getFader (song, track), phazite::getVolumeParameterID (song, track) };
    phazite::showLane (song, track, volume);
    REQUIRE (phazite::addPoint (song, volume, { at (1.0), 0.5f }) >= 0);
    CHECK (track.getRaw() >= phazite::schema::renumberMark);
    REQUIRE (project->save().wasOk());
    const auto file = project->getFile();
    project = nullptr;

    // Opened and closed without a save, as often as it is: given anew the same way, with the same stamp each time
    // (Schema.h: idNumbering), so that what was kept of it in one session matches it in the next.
    const auto openUnsaved = [&file]
    {
        juce::String error;
        const auto opened = phazite::Project::open (file, false, error);
        REQUIRE (opened != nullptr);
        return std::make_pair (phazite::test::copyWholeSong (opened->getSong())[schema::idNumbering].toString(),
                               phazite::readID (findNamedTrack (opened->getSong(), "Added")[schema::trackID]));
    };

    const auto unsaved = openUnsaved();
    CHECK (unsaved == openUnsaved());
    juce::String afterFirst;

    for (int opening = 0; opening < 2; ++opening)
    {
        juce::String error;
        const auto reopened = phazite::Project::open (file, false, error);
        REQUIRE (reopened != nullptr);
        auto& again = reopened->getSong();
        checkSong (again);

        // Stamped with its new numbering at the opening that gave its IDs anew, and the same at every opening after.
        const auto stampNow = phazite::test::copyWholeSong (again)[schema::idNumbering].toString();
        CHECK (stampNow.length() == phazite::schema::idNumberingDigits);
        CHECK (stampNow.containsOnly ("0123456789abcdef"));
        CHECK (stampNow == unsaved.first);

        // Given anew, once: every ID at or past 2^61, the drums' and the session's, from below 2^61.
        const auto drums = findNamedTrack (again, "Drums"), added = findNamedTrack (again, "Added"),
                   sentToAgain = findNamedTrack (again, "Sent To");
        REQUIRE (drums.isValid());
        REQUIRE (added.isValid());
        REQUIRE (sentToAgain.isValid());
        CHECK (phazite::readID (drums[schema::trackID]) < phazite::schema::maxCountedID);
        CHECK (phazite::readID (added[schema::trackID]) < phazite::schema::maxCountedID);
        CHECK (phazite::readID (added[schema::trackID]) == unsaved.second); // as at the openings without a save
        CHECK (phazite::getNextID (again) < phazite::schema::maxCountedID);

        // All of it there, what named each naming it.
        const auto addedID = phazite::TrackID::fromRaw (phazite::readID (added[schema::trackID]));
        const auto sends = phazite::getSendValues (again, addedID);
        REQUIRE (sends.size() == 1);
        CHECK (sends.front().to.getRaw() == phazite::readID (sentToAgain[schema::trackID]));
        CHECK (findAll (added, schema::LANE).size() == 1);
        const phazite::ParameterRef volumeAgain { phazite::getFader (again, addedID), phazite::getVolumeParameterID (again, addedID) };
        CHECK (phazite::getPoints (again, volumeAgain).size() == 1);
        const auto devices = findAll (phazite::test::copyWholeSong (again), schema::DEVICE);
        CHECK (std::any_of (devices.begin(), devices.end(), [&drums] (const juce::ValueTree& device)
                            { return phazite::readID (device[schema::deviceSidechain]) == phazite::readID (drums[schema::trackID]); }));

        // And the same at every opening after the first.
        REQUIRE (reopened->save().wasOk());
        const auto text = file.loadFileAsString();

        if (opening == 0)
            afterFirst = text;
        else
            CHECK (text == afterFirst);
    }
}

namespace
{
// Every attribute that holds or names an ID, of an element and those in it, whose value is one text, set to another.
int renameValues (juce::XmlElement& element, const juce::String from,
                  const juce::String& to) // from by value: it may be one of the attributes renamed
{
    static const juce::StringArray naming { "id", "fader", "vca", "link", "device", "sidechain", "to" };
    auto renamed = 0;

    for (int i = 0; i < element.getNumAttributes(); ++i)
        if (naming.contains (element.getAttributeName (i)) && element.getAttributeValue (i) == from)
        {
            element.setAttribute (element.getAttributeName (i), to);
            ++renamed;
        }

    for (auto* child : element.getChildIterator())
        renamed += renameValues (*child, from, to);

    return renamed;
}
} // namespace

TEST_CASE ("A song's numbering that isn't 16 lowercase hexadecimal digits is left out as the file opens, and one that is stays")
{
    // Schema.h: idNumbering. Text of any other form names no numbering: too short, too long, a capital letter, not hex.
    Edited edited;
    const auto name = schema::idNumbering.toString();

    for (const auto* wrong : { "0123456789abcde", "0123456789abcdef0", "0123456789aBcdef", "0123456789abcdeg", "" })
    {
        INFO (wrong);
        const auto project = edited.open ([&] (juce::XmlElement& song) { song.setAttribute (name, wrong); });
        REQUIRE (project != nullptr);
        CHECK_FALSE (phazite::test::copyWholeSong (project->getSong()).hasProperty (schema::idNumbering));
    }

    const auto project = edited.open ([&] (juce::XmlElement& song) { song.setAttribute (name, "0123456789abcdef"); });
    REQUIRE (project != nullptr);
    CHECK (phazite::test::copyWholeSong (project->getSong())[schema::idNumbering].toString() == "0123456789abcdef");
}

TEST_CASE ("An ID past 2^61 inside an element Phazite doesn't know neither raises the song's count nor gives its IDs anew")
{
    // The loader keeps such an element as it is and gives nothing in it anew, so the song mustn't count it either: counted,
    // it made the song give its IDs anew at every opening, or put its next ID at maxID, and every commit of it refused.
    for (const auto id : { phazite::schema::maxID - 1, phazite::schema::renumberMark, phazite::schema::maxCountedID + 5 })
    {
        INFO (juce::String ((juce::int64) id));
        Edited edited;
        auto project = edited.open (
            [id] (juce::XmlElement& song)
            {
                auto* future = song.createNewChildElement ("FUTURE");
                future->createNewChildElement ("TRACK")->setAttribute ("id", juce::String ((juce::int64) id));
            });
        REQUIRE (project != nullptr);
        auto& song = project->getSong();
        CHECK (phazite::getNextID (song) < phazite::schema::maxCountedID);
        CHECK (phazite::readID (findNamedTrack (song, "Lead")[schema::trackID]) == edited.lead.getRaw()); // nothing given anew

        const auto track = phazite::addTrackAtEnd (song, false, nullptr);
        phazite::setTrackName (song, track, "Added");
        REQUIRE (project->save().wasOk());
        const auto file = project->getFile();
        project = nullptr;
        auto previous = file.loadFileAsString();

        for (int opening = 0; opening < 2; ++opening)
        {
            juce::String error;
            const auto reopened = phazite::Project::open (file, false, error);
            REQUIRE (reopened != nullptr);
            checkSong (reopened->getSong());
            CHECK (findNamedTrack (reopened->getSong(), "Added").isValid());
            const auto future = phazite::test::copyWholeSong (reopened->getSong()).getChildWithName ("FUTURE");
            CHECK_FALSE (future.isValid()); // dropped as the song opened (SongOwnArea.h), uncounted
            REQUIRE (reopened->save().wasOk());
            const auto text = file.loadFileAsString();
            CHECK (text == previous);
            previous = text;
        }
    }
}

TEST_CASE ("IDs given anew as the song opens are counted on from past what a name of a deleted device still names")
{
    // A curve of a device deleted stays in the file and goes as the song opens. A song given its IDs anew, its saved count
    // past 2^61 left out, counted on from the largest ID it holds below 2^61: the synth, past the mark, got the ID the
    // curve names, and the deleted device's automation played on the synth.
    Edited edited;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            const auto mark = (juce::int64) phazite::schema::renumberMark;
            auto* synth = Edited::findTrack (song, "Lead")->getChildByName ("DEVICE");
            REQUIRE (synth != nullptr);
            REQUIRE (renameValues (song, synth->getStringAttribute ("id"), juce::String (mark)) >= 1);
            song.setAttribute ("nextID", juce::String (mark));

            // The largest ID it holds now below 2^61, and a curve of the deleted device that had the next one.
            juce::int64 largest = 0;
            const std::function<void (const juce::XmlElement&)> find = [&] (const juce::XmlElement& element)
            {
                for (const auto* name : { "id", "fader", "vca", "link" })
                    if (const auto value = element.getStringAttribute (name).getLargeIntValue();
                        value < (juce::int64) phazite::schema::maxCountedID)
                        largest = std::max (largest, value);

                for (const auto* child : element.getChildIterator())
                    find (*child);
            };

            find (song);
            auto* curve = song.getChildByName ("AUTOMATION")->createNewChildElement ("CURVE");
            curve->setAttribute ("device", juce::String (largest + 1));
            curve->setAttribute ("parameter", "cutoff");
            auto* point = curve->createNewChildElement ("POINT");
            point->setAttribute ("beat", "0");
            point->setAttribute ("value", "1000");
        });
    REQUIRE (project != nullptr);
    auto& song = project->getSong();
    const auto lead = phazite::TrackID::fromRaw (phazite::readID (findNamedTrack (song, "Lead")[schema::trackID]));
    REQUIRE_FALSE (phazite::getDevices (song, lead).empty());
    const auto synth = phazite::test::copyDevice (song, phazite::getDevices (song, lead).front());
    REQUIRE (synth.hasType (schema::DEVICE));

    for (const auto& curve : phazite::getCurveKeys (song))
        CHECK (curve.device.getRaw() != phazite::readID (synth[schema::deviceID]));
}

TEST_CASE ("Every merge waiting goes from a song given its IDs anew as it opens")
{
    Edited edited;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            Edited::findTrack (song, "Audio")->setAttribute ("id", juce::String ((juce::int64) phazite::schema::renumberMark));

            for (int i = 0; i < 2; ++i)
                song.createNewChildElement ("MERGING")->setAttribute ("chosen", "1");
        });
    REQUIRE (project != nullptr);
    CHECK_FALSE (phazite::test::hasWaitingMerge (project->getSong()));
}

TEST_CASE ("A macro, and the master's fader and VCA, past the mark, are given anew, the master volume's curve following")
{
    // The master holds its fader's and its VCA's IDs as a track does; and a macro is an item. (A curve of a macro's value,
    // which the UI doesn't make, is given its new ID as its device alone, and so goes: SongLoader.cpp, keepRenumberedNames().)
    Edited edited;
    auto& made = *phazite::findSong (edited.s.context);
    const auto macro = phazite::addMacro (made, edited.lead, "Macro");
    REQUIRE (macro.isValid());
    const auto master = phazite::getMasterID (made);
    REQUIRE (
        phazite::addPoint (made, { phazite::getFader (made, master), phazite::getVolumeParameterID (made, master) }, { at (1.0), 0.5f })
        >= 0);
    REQUIRE (edited.s.getProject().save().wasOk());

    const auto project = edited.open (
        [macro] (juce::XmlElement& song)
        {
            const auto markHere = (juce::int64) phazite::schema::renumberMark;
            const auto macroID = juce::String ((juce::int64) macro.getRaw());
            REQUIRE (renameValues (song, macroID, juce::String (markHere + 3)) == 1);

            auto* masterElement = song.getChildByName ("TRACKS")->getChildByName ("MASTER");

            if (masterElement == nullptr)
                masterElement = song.getChildByName ("MASTER");

            REQUIRE (masterElement != nullptr);
            REQUIRE (renameValues (song, masterElement->getStringAttribute ("fader"), juce::String (markHere + 10)) >= 2);
            masterElement->setAttribute ("vca", juce::String (markHere + 11));
        });
    REQUIRE (project != nullptr);
    auto& song = project->getSong();

    // The macro, given anew (as the song's whole state writes it).
    const auto leadID = phazite::readID (findNamedTrack (song, "Lead")[schema::trackID]);
    juce::ValueTree lead;

    for (const auto& track : findAll (phazite::test::copyWholeSong (song), schema::TRACK))
        if (phazite::readID (track[schema::trackID]) == leadID)
            lead = track;

    const auto macros = findAll (lead, schema::MACRO);
    REQUIRE (macros.size() == 1);
    const auto newMacro = phazite::readID (macros.front()[schema::modulatorID]);
    CHECK (newMacro < phazite::schema::maxCountedID);

    // The master's fader and VCA, given anew, its volume's curve following.
    const auto masterID = phazite::getMasterID (song);
    const auto masterState = phazite::test::copyTrack (song, masterID);
    const auto fader = phazite::DeviceID::fromRaw (phazite::readID (masterState[schema::channelFader])); // not its VCA
    CHECK (fader.getRaw() < phazite::schema::maxCountedID);
    CHECK (phazite::readID (masterState[schema::channelVCA]) < phazite::schema::maxCountedID);
    CHECK (phazite::getPoints (song, { fader, phazite::schema::masterVolume }).size() == 1);
}

TEST_CASE ("A device of a type Phazite hasn't is left out, with what names it")
{
    Edited edited;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            auto* device = Edited::findTrack (song, "Lead")->getChildByName ("DEVICE");
            REQUIRE (device != nullptr);
            device->setAttribute ("type", "someoneElsesSynth");
        });
    REQUIRE (project != nullptr);
    CHECK_FALSE (phazite::test::hasDevice (project->getSong(), edited.synth));
}

TEST_CASE ("A tempo of zero opens at the slowest tempo, one that is no number at 120 BPM, and a time signature of 0/3 at a real one")
{
    Edited edited;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            auto* map = song.getChildByName ("TEMPOMAP");
            REQUIRE (map != nullptr);
            map->getChildByName ("TEMPO")->setAttribute ("bpm", "0");
            auto* second = new juce::XmlElement ("TEMPO");
            second->setAttribute ("beat", "8");
            second->setAttribute ("bpm", "inf");
            map->addChildElement (second);
            map->getChildByName ("TIMESIGNATURE")->setAttribute ("numerator", "0");
            map->getChildByName ("TIMESIGNATURE")->setAttribute ("denominator", "3");
        });
    REQUIRE (project != nullptr);
    auto& song = project->getSong();
    CHECK (phazite::getTempo (song) == doctest::Approx (20.0));
    const auto signature = phazite::getTimeSignature (song);
    CHECK (signature.numerator == 1);
    CHECK (signature.denominator == 4);
}

namespace
{
// A song's tempo map as its value holds it (TempoMapValue.h), each entry as text: a tempo's beat, bpm and curve, a time
// signature's beat, numerator and denominator.
std::vector<juce::String> describeTempoMap (const phazite::Song& song)
{
    std::vector<juce::String> entries;
    const auto& map = phazite::getTempoMapValue (song);

    for (const auto& tempo : map.tempos)
        entries.push_back ("tempo " + juce::String (tempo.beat.inBeats(), 2) + " " + juce::String (tempo.bpm, 2) + " "
                           + juce::String (tempo.curve, 2));

    for (const auto& signature : map.signatures)
        entries.push_back ("signature " + juce::String (signature.beat.inBeats(), 2) + " " + juce::String (signature.numerator) + "/"
                           + juce::String (signature.denominator));

    return entries;
}
} // namespace

TEST_CASE ("A damaged tempo map opens as a whole value, each entry as its description reads it, saved and opened again the same")
{
    // The song takes in its file's tempo map as it opens (SongState.h, readSongElements(): TempoMapValue.h, readHeldTempoMap()): an
    // entry without a bpm or a beat, with a number that is none, a map with no entry, one without a time signature, and what
    // Phazite doesn't know on the map and its entries. Each opens holding together (the check, in Edited::open()), holds what its
    // description reads, and is the same once saved and opened again, its TEMPOMAP written tempos first, then time signatures,
    // without what Phazite doesn't know.
    struct Case
    {
        const char* about;
        std::function<void (juce::XmlElement&)> edit;
        std::vector<juce::String> expected;
    };

    const auto mapOf = [] (juce::XmlElement& song) -> juce::XmlElement&
    {
        auto* map = song.getChildByName ("TEMPOMAP");
        REQUIRE (map != nullptr);
        return *map;
    };

    const Case cases[] = {
        { "a tempo without a bpm",
          [&mapOf] (juce::XmlElement& song)
          {
              auto* tempo = mapOf (song).createNewChildElement ("TEMPO");
              tempo->setAttribute ("beat", "8");
          },
          { "tempo 0.00 120.00 1.00", "tempo 8.00 120.00 1.00", "signature 0.00 4/4" } },
        { "a tempo without a beat",
          [&mapOf] (juce::XmlElement& song)
          {
              auto* tempo = mapOf (song).getChildByName ("TEMPO");
              tempo->removeAttribute ("beat");
              tempo->setAttribute ("bpm", "100");
          },
          { "tempo 0.00 100.00 1.00", "signature 0.00 4/4" } },
        { "a bpm that is no number",
          [&mapOf] (juce::XmlElement& song) { mapOf (song).getChildByName ("TEMPO")->setAttribute ("bpm", "fast"); },
          { "tempo 0.00 120.00 1.00", "signature 0.00 4/4" } },
        { "a map with no entry",
          [&mapOf] (juce::XmlElement& song) { mapOf (song).deleteAllChildElements(); },
          { "tempo 0.00 120.00 1.00", "signature 0.00 4/4" } },
        { "a map without a time signature",
          [&mapOf] (juce::XmlElement& song)
          {
              auto& map = mapOf (song);
              map.getChildByName ("TEMPO")->setAttribute ("bpm", "90");
              map.removeChildElement (map.getChildByName ("TIMESIGNATURE"), true);
          },
          { "tempo 0.00 90.00 1.00", "signature 0.00 4/4" } },
        { "what Phazite doesn't know, and a time signature before a tempo",
          [&mapOf] (juce::XmlElement& song)
          {
              auto& map = mapOf (song);
              map.setAttribute ("colour", "red");
              map.getChildByName ("TEMPO")->setAttribute ("swing", "0.2");
              map.createNewChildElement ("LINE");
              auto* signature = new juce::XmlElement ("TIMESIGNATURE");
              signature->setAttribute ("beat", "16");
              signature->setAttribute ("numerator", "3");
              signature->setAttribute ("denominator", "4");
              map.prependChildElement (signature);
          },
          { "tempo 0.00 120.00 1.00", "signature 0.00 4/4", "signature 16.00 3/4" } },
    };

    for (const auto& each : cases)
    {
        INFO (juce::String (each.about));
        Edited edited;
        const auto project = edited.open (each.edit);
        REQUIRE (project != nullptr);
        CHECK (describeTempoMap (project->getSong()) == each.expected);

        const auto map = phazite::test::copyWholeSong (project->getSong()).getChildWithName (schema::TEMPOMAP);
        CHECK (map.getNumProperties() == 0);

        for (const auto& child : map)
        {
            CHECK ((child.hasType (schema::TEMPO) || child.hasType (schema::TIMESIGNATURE)));
            CHECK_FALSE (child.hasProperty ("swing"));
        }

        REQUIRE (project->save().wasOk());
        juce::String error;
        const auto again = phazite::Project::open (edited.file, false, error);
        REQUIRE_MESSAGE (again != nullptr, error.toStdString());
        checkSong (again->getSong());
        CHECK (describeTempoMap (again->getSong()) == each.expected);
        CHECK (phazite::test::copyWholeSong (again->getSong()).getChildWithName (schema::TEMPOMAP).isEquivalentTo (map));
    }
}

TEST_CASE ("A damaged chord lane opens as a whole value, each entry as its description reads it, saved and opened again the same")
{
    // The song takes in its file's chord lane as it opens (SongState.h, readSongElements(): ChordLaneValue.h, readHeldChordLane()): a
    // chord without a start, a length or a degree, numbers that are none or outside their ranges, a key without a root, keys
    // before chords, an empty lane, and what Phazite doesn't know on the lane and its entries. Each opens holding together (the
    // check, in Edited::open()), holds what its description reads, and is the same once saved and opened again, its CHORDLANE
    // written chords first, then keys, without what Phazite doesn't know. An empty lane stays a lane.
    struct Case
    {
        const char* about;
        const char* lane;
        std::vector<juce::String> expected;
    };

    const auto describe = [] (const phazite::Song& song)
    {
        std::vector<juce::String> lines;

        if (! phazite::hasChordLane (song))
            return lines;

        lines.push_back ("lane");
        const auto lane = phazite::getChordLaneValue (song);

        for (const auto& chord : lane.chords)
            lines.push_back ("chord " + juce::String (chord.start.inBeats(), 2) + " " + juce::String (chord.length.inBeats(), 2) + " "
                             + juce::String (chord.degree) + " " + juce::String (chord.accidental) + " " + juce::String (chord.inversion)
                             + " " + chord.type);

        for (const auto& key : lane.keys)
            lines.push_back ("key " + juce::String (key.start.inBeats(), 2) + " " + juce::String (key.root) + " " + key.scale);

        return lines;
    };

    const Case cases[] = {
        { "a chord without a start, a length or a degree",
          R"(<CHORDLANE><CHORD type="major"/></CHORDLANE>)",
          { "lane", "chord 0.00 4.00 1 0 0 major" } },
        { "numbers that are none, and beyond their ranges",
          R"(<CHORDLANE><CHORD start="8" length="fast" degree="12" accidental="-3" inversion="40" type="minor"/></CHORDLANE>)",
          { "lane", "chord 8.00 4.00 7 -1 16 minor" } },
        { "a key without a root, and keys before chords",
          R"(<CHORDLANE><CHORDKEY start="0" keyRoot="2" keyScale="minor"/><CHORDKEY start="8" keyScale="major"/>)"
          R"(<CHORD start="0" length="8" degree="1" type="minor"/></CHORDLANE>)",
          { "lane", "chord 0.00 8.00 1 0 0 minor", "key 0.00 2 minor", "key 8.00 -1 major" } },
        { "an empty lane", R"(<CHORDLANE/>)", { "lane" } },
        { "what Phazite doesn't know",
          R"(<CHORDLANE colour="red"><LINE/><CHORD start="4" length="4" degree="5" type="major" swing="0.2"/></CHORDLANE>)",
          { "lane", "chord 4.00 4.00 5 0 0 major" } },
    };

    for (const auto& each : cases)
    {
        INFO (juce::String (each.about));
        Edited edited;
        const auto project = edited.open (
            [&each] (juce::XmlElement& song)
            {
                auto lane = juce::parseXML (each.lane);
                REQUIRE (lane != nullptr);
                song.addChildElement (lane.release());
            });
        REQUIRE (project != nullptr);
        CHECK (describe (project->getSong()) == each.expected);

        const auto lane = phazite::test::copyWholeSong (project->getSong()).getChildWithName (schema::CHORDLANE);
        REQUIRE (lane.isValid());
        CHECK (lane.getNumProperties() == 0);
        auto keys = false;

        for (const auto& child : lane)
        {
            CHECK ((child.hasType (schema::CHORD) || child.hasType (schema::CHORDKEY)));
            CHECK_FALSE (child.hasProperty ("swing"));
            CHECK_FALSE ((keys && child.hasType (schema::CHORD))); // chords first, then keys
            keys = keys || child.hasType (schema::CHORDKEY);
        }

        REQUIRE (project->save().wasOk());
        juce::String error;
        const auto again = phazite::Project::open (edited.file, false, error);
        REQUIRE_MESSAGE (again != nullptr, error.toStdString());
        checkSong (again->getSong());
        CHECK (describe (again->getSong()) == each.expected);
        CHECK (phazite::test::copyWholeSong (again->getSong()).getChildWithName (schema::CHORDLANE).isEquivalentTo (lane));
    }
}

TEST_CASE ("A chord lane whose chords overlap opens with its chords apart, as the lane's writers leave them, saved and opened again "
           "the same")
{
    // The song takes in its file's chord lane with its chords apart (ChordLaneValue.h: readHeldChordLane(), keepChordsApart()):
    // a chord reaches no further than the next one's start, one that would then have no length goes, and one without a
    // length (4 beats long, its description's fallback) before another ends where the other starts. Of two at one start the
    // loader has kept the first already (makeConsistent(): no two elements with one key). The chords that stay keep the
    // file's order. Each opens holding
    // together (the check, in Edited::open(), which asks that chords don't overlap) and is the same once saved and opened
    // again.
    struct Case
    {
        const char* about;
        const char* lane;
        std::vector<juce::String> expected;
    };

    const auto describe = [] (const phazite::Song& song)
    {
        std::vector<juce::String> lines;

        for (const auto& chord : phazite::getChordLaneValue (song).chords)
            lines.push_back (juce::String (chord.start.inBeats(), 2) + " " + juce::String (chord.length.inBeats(), 2) + " " + chord.type);

        return lines;
    };

    const Case cases[] = {
        { "chords that overlap",
          R"(<CHORDLANE><CHORD start="0" length="8" type="major"/><CHORD start="4" length="4" type="minor"/></CHORDLANE>)",
          { "0.00 4.00 major", "4.00 4.00 minor" } },
        { "a chord without a length before another",
          R"(<CHORDLANE><CHORD start="0" type="major"/><CHORD start="2" length="4" type="minor"/></CHORDLANE>)",
          { "0.00 2.00 major", "2.00 4.00 minor" } },
        { "a chord without a length after another, in the file's order",
          R"(<CHORDLANE><CHORD start="4" length="4" type="minor"/><CHORD start="2" type="major"/></CHORDLANE>)",
          { "4.00 4.00 minor", "2.00 2.00 major" } },
        { "two chords at one start: the first, as the loader keeps it (no two of a lane's chords with one start)",
          R"(<CHORDLANE><CHORD start="0" length="4" type="major"/><CHORD start="0" length="2" type="minor"/></CHORDLANE>)",
          { "0.00 4.00 major" } },
        { "a chord that would be left no length by the next one's start",
          R"(<CHORDLANE><CHORD start="0" length="4" type="major"/><CHORD start="0.0000009" length="2" type="minor"/></CHORDLANE>)",
          { "0.00 2.00 minor" } },
        { "a chord over two others",
          R"(<CHORDLANE><CHORD start="0" length="16" type="major"/><CHORD start="4" length="2" type="minor"/>)"
          R"(<CHORD start="8" length="4" type="major"/></CHORDLANE>)",
          { "0.00 4.00 major", "4.00 2.00 minor", "8.00 4.00 major" } },
        { "chords that touch",
          R"(<CHORDLANE><CHORD start="0" length="4" type="major"/><CHORD start="4" length="4" type="minor"/></CHORDLANE>)",
          { "0.00 4.00 major", "4.00 4.00 minor" } },
    };

    for (const auto& each : cases)
    {
        INFO (juce::String (each.about));
        Edited edited;
        const auto project = edited.open (
            [&each] (juce::XmlElement& song)
            {
                auto lane = juce::parseXML (each.lane);
                REQUIRE (lane != nullptr);
                song.addChildElement (lane.release());
            });
        REQUIRE (project != nullptr);
        CHECK (describe (project->getSong()) == each.expected);
        CHECK (phazite::holdsChordsApart (phazite::getChordLaneValue (project->getSong())));
        const auto lane = phazite::test::copyWholeSong (project->getSong()).getChildWithName (schema::CHORDLANE);

        REQUIRE (project->save().wasOk());
        const auto firstSave = edited.file.loadFileAsString();
        juce::String error;
        const auto again = phazite::Project::open (edited.file, false, error);
        REQUIRE_MESSAGE (again != nullptr, error.toStdString());
        checkSong (again->getSong());
        CHECK (describe (again->getSong()) == each.expected);
        CHECK (phazite::test::copyWholeSong (again->getSong()).getChildWithName (schema::CHORDLANE).isEquivalentTo (lane));
        REQUIRE (again->save().wasOk());
        CHECK (edited.file.loadFileAsString() == firstSave);
    }
}

TEST_CASE ("A number written as text reads as the same number wherever the song reads it: a project saved, opened and saved again "
           "is the same file")
{
    // The loader read "1e-321" as that subnormal and the readers of the song's values read the text Phazite writes for it
    // ("9.98012604599318e-322") as 0 (juce::String::getDoubleValue()), so the second save wrote "0" (the fuzzer found it for
    // the tempo map). Every reader of an element's number into a value reads text as the loader does (SongText.h:
    // readValueNumber()). Each text below in a MIDI clip's start, its note's start, a controller's value's position, an
    // audio clip's warp marker's time and an automation point's beat. What each reads as, the loader's rule: a number's text
    // as that number ("1e-321" as that subnormal where the library reads one, " 4 " trimmed as 4); what is no finite number
    // as each property's fallback, 0 for all of these: "1e-400" (too near 0 for a double: out of range, as infinity), "0x10"
    // and "4abc" (not a number and nothing else: none), "nan" and "inf" (no finite number).
    using phazite::readValueNumber;
    CHECK (readValueNumber (juce::var ("1e-321")).value_or (0.0) > 0.0);
    CHECK (std::isinf (readValueNumber (juce::var ("1e-400")).value_or (0.0)));
    CHECK_FALSE (readValueNumber (juce::var ("0x10")).has_value());
    CHECK (juce::exactlyEqual (readValueNumber (juce::var (" 4 ")).value_or (0.0), 4.0));
    CHECK_FALSE (readValueNumber (juce::var ("4abc")).has_value());
    CHECK (std::isnan (readValueNumber (juce::var ("nan")).value_or (0.0)));
    CHECK (std::isinf (readValueNumber (juce::var ("inf")).value_or (0.0)));

    // The numbers of the song's values, as its whole copy writes them (from the values, as doubles).
    const auto readNumbers = [] (const phazite::Song& song)
    {
        const auto whole = phazite::test::copyWholeSong (song);
        std::vector<double> numbers;
        const auto first = [&whole] (const juce::Identifier& type, const juce::Identifier& parentType, const juce::String& kind)
        {
            for (const auto& element : findAll (whole, type))
                if (element.getParent().hasType (parentType)
                    && (kind.isEmpty() || element.getParent()[schema::clipKind].toString() == kind))
                    return element;

            return juce::ValueTree();
        };

        for (const auto& clip : findAll (whole, schema::CLIP))
            if (clip[schema::clipKind].toString() == schema::clipIsMidi)
                numbers.push_back ((double) clip[schema::clipStart]);

        numbers.push_back ((double) first (schema::NOTE, schema::CLIP, {})[schema::noteStart]);
        numbers.push_back ((double) first (schema::CONTROL, schema::CLIP, {})[schema::controlBeat]);
        numbers.push_back ((double) first (schema::WARP, schema::CLIP, schema::clipIsAudio)[schema::warpTime]);
        // A curve's points as whole state writes them from the song's values: read as the song's values
        // read one.
        numbers.push_back (readValueNumber (first (schema::POINT, schema::CURVE, {})[schema::pointBeat]).value_or (-1.0));
        return numbers;
    };

    const char* const names[] = { "the MIDI clip's start", "the note's start", "the controller's value's position",
                                  "the warp marker's time", "the automation point's beat" };

    for (const auto* text : { "1e-321", "1e-400", "0x10", " 4 ", "4abc", "nan", "inf" })
    {
        const auto quoted = juce::String ("the text \"") + text + "\"";
        INFO (quoted);
        const auto read = readValueNumber (juce::var (text));
        const auto expected = read.has_value() && std::isfinite (*read) ? *read : 0.0;

        Edited edited;
        const auto project = edited.open (
            [text] (juce::XmlElement& song)
            {
                auto* midi = Edited::findTrack (song, "Lead")->getChildByName ("CLIP");
                REQUIRE (midi != nullptr);
                midi->setAttribute ("start", text);
                midi->getChildByName ("NOTE")->setAttribute ("start", text);
                auto* control = midi->createNewChildElement ("CONTROL");
                control->setAttribute ("kind", schema::controlIsController);
                control->setAttribute ("number", 1);
                control->setAttribute ("beat", text);
                control->setAttribute ("value", 64);

                auto* sound = Edited::findTrack (song, "Audio")->getChildByName ("CLIP");
                REQUIRE (sound != nullptr);
                auto* warp = sound->createNewChildElement ("WARP");
                warp->setAttribute ("time", text);
                warp->setAttribute ("playsAt", 0);

                auto* automation = song.getChildByName ("AUTOMATION");
                REQUIRE (automation != nullptr);
                automation->getChildByName ("CURVE")->getChildByName ("POINT")->setAttribute ("beat", text);
            });
        REQUIRE (project != nullptr);

        const auto numbers = readNumbers (project->getSong());
        REQUIRE (numbers.size() == 5);

        for (size_t i = 0; i < numbers.size(); ++i)
            CHECK_MESSAGE (juce::exactlyEqual (numbers[i], expected), juce::String (names[i]) << " reads as " << numbers[i]);

        REQUIRE (project->save().wasOk());
        const auto firstSave = edited.file.loadFileAsString();

        juce::String error;
        const auto again = phazite::Project::open (edited.file, false, error);
        REQUIRE_MESSAGE (again != nullptr, error.toStdString());
        checkSong (again->getSong());

        const auto reopened = readNumbers (again->getSong());
        REQUIRE (reopened.size() == 5);

        for (size_t i = 0; i < reopened.size(); ++i)
            CHECK_MESSAGE (juce::exactlyEqual (reopened[i], expected), juce::String (names[i])
                                                                           << " reads as " << reopened[i] << " opened again");

        REQUIRE (again->save().wasOk());
        CHECK (edited.file.loadFileAsString() == firstSave);
    }

    // The tempo map as its lenient reader reads one (TempoMapValue.h: readTempoMapValue(), which keeps nothing within a range):
    // the same number for the same text.
    for (const auto* text : { "1e-321", "1e-400", "0x10", " 4 ", "4abc", "nan", "inf" })
    {
        const auto quoted = juce::String ("the text \"") + text + "\"";
        INFO (quoted);
        const auto read = readValueNumber (juce::var (text));
        juce::ValueTree map (schema::TEMPOMAP);
        map.appendChild (juce::ValueTree (schema::TEMPO, { { schema::mapBeat, 0.0 }, { schema::bpm, 120.0 } }), nullptr);
        map.appendChild (juce::ValueTree (schema::TEMPO, { { schema::mapBeat, text }, { schema::bpm, 130.0 } }), nullptr);
        const auto tempos = phazite::readTempoMapValue (map).tempos;
        REQUIRE (tempos.size() == 2);
        CHECK (juce::exactlyEqual (tempos.back().beat.inBeats(), read.has_value() && std::isfinite (*read) ? *read : 0.0));
    }
}

TEST_CASE ("A chord's start and a key change's written as text read as the same number as the loader reads them: a project saved, "
           "opened and saved again is the same file")
{
    // As the other areas' numbers above: the chord lane's conversion reads a number's text as the loader does (SongText.h:
    // readValueNumber()), so that "1e-321" stays that subnormal through two saves, and what is no finite number reads as the
    // start's fallback, 0.
    using phazite::readValueNumber;

    for (const auto* text : { "1e-321", "1e-400", "0x10", " 4 ", "4abc", "nan", "inf" })
    {
        const auto quoted = juce::String ("the text \"") + text + "\"";
        INFO (quoted);
        const auto read = readValueNumber (juce::var (text));
        const auto expected = read.has_value() && std::isfinite (*read) ? *read : 0.0;

        Edited edited;
        const auto project = edited.open (
            [text] (juce::XmlElement& song)
            {
                auto* lane = song.createNewChildElement ("CHORDLANE");
                auto* chord = lane->createNewChildElement ("CHORD");
                chord->setAttribute ("start", text);
                chord->setAttribute ("length", 2);
                chord->setAttribute ("degree", 1);
                chord->setAttribute ("type", "major");
                auto* key = lane->createNewChildElement ("CHORDKEY");
                key->setAttribute ("start", text);
                key->setAttribute ("keyRoot", 2);
                key->setAttribute ("keyScale", "minor");
            });
        REQUIRE (project != nullptr);

        const auto starts = [] (const phazite::Song& song)
        {
            const auto lane = phazite::getChordLaneValue (song);
            REQUIRE (lane.chords.size() == 1);
            REQUIRE (lane.keys.size() == 1);
            return std::pair (lane.chords[0].start.inBeats(), lane.keys[0].start.inBeats());
        };

        CHECK (juce::exactlyEqual (starts (project->getSong()).first, expected));
        CHECK (juce::exactlyEqual (starts (project->getSong()).second, expected));
        REQUIRE (project->save().wasOk());
        const auto firstSave = edited.file.loadFileAsString();

        juce::String error;
        const auto again = phazite::Project::open (edited.file, false, error);
        REQUIRE_MESSAGE (again != nullptr, error.toStdString());
        checkSong (again->getSong());
        CHECK (juce::exactlyEqual (starts (again->getSong()).first, expected));
        CHECK (juce::exactlyEqual (starts (again->getSong()).second, expected));
        REQUIRE (again->save().wasOk());
        CHECK (edited.file.loadFileAsString() == firstSave);

        // And as a lane is read where no loader read it first (ChordLaneValue.h: as the song holds one, a version's or a
        // merge's), the same number for the same text.
        juce::ValueTree lane (schema::CHORDLANE);
        lane.appendChild (juce::ValueTree (schema::CHORD, { { schema::chordStart, text }, { schema::chordLength, 2.0 } }), nullptr);

        const auto value = phazite::readHeldChordLane (lane);
        REQUIRE (value.chords.size() == 1);
        CHECK (juce::exactlyEqual (value.chords[0].start.inBeats(), expected));
    }
}

TEST_CASE (
    "A sound file on a network share, or leaving the project with .., is looked for in its Audio folder; another computer's full path "
    "stays, and one from the home folder, ~/, within it; one out of it is looked for in the Audio folder too")
{
    Edited edited;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            auto* clip = Edited::findTrack (song, "Audio")->getChildByName ("CLIP");
            REQUIRE (clip != nullptr);
            clip->setAttribute ("file", "C:/Users/someone/Music/Kick.wav");
            auto* copy = new juce::XmlElement (*clip);
            copy->setAttribute ("id", "999990");
            copy->setAttribute ("file", "\\\\fuzz.invalid\\share\\Snare.wav");
            Edited::findTrack (song, "Audio")->addChildElement (copy);
            auto* outside = new juce::XmlElement (*clip);
            outside->setAttribute ("id", "999991");
            outside->setAttribute ("file", "../../../Hat.wav");
            Edited::findTrack (song, "Audio")->addChildElement (outside);

            // From the user's home folder, as Phazite writes a file there it couldn't copy in; and one out of it, which no
            // Phazite writes (a path from the home folder is judged by where it leads: WholeFile.h, readSongPath()).
            auto* fromHome = new juce::XmlElement (*clip);
            fromHome->setAttribute ("id", "999992");
            fromHome->setAttribute ("file", "~/Music/Ride.wav");
            Edited::findTrack (song, "Audio")->addChildElement (fromHome);
            auto* outOfHome = new juce::XmlElement (*clip);
            outOfHome->setAttribute ("id", "999993");
            outOfHome->setAttribute ("file", "~/../../Elsewhere/Tom.wav");
            Edited::findTrack (song, "Audio")->addChildElement (outOfHome);

            auto* sounds = Edited::findTrack (song, "Drums")->getChildByName ("DEVICE")->getChildByName ("SOUNDS");

            if (sounds == nullptr)
                sounds = Edited::findTrack (song, "Drums")->getChildByName ("DEVICE")->createNewChildElement ("SOUNDS");

            sounds->setAttribute ("pad36SoundFile", "/home/someone/Clap.wav");
            sounds->setAttribute ("pad38SoundFile", "~/Samples/Snap.wav");
        });
    REQUIRE (project != nullptr);
    juce::StringArray files;

    for (const auto& clip : findAll (phazite::test::copyWholeSong (project->getSong()), schema::CLIP))
        if (clip[schema::clipKind].toString() == schema::clipIsAudio)
            files.add (clip[schema::clipFile].toString());

    files.sort (false);
    INFO (files.joinIntoString (", "));
    CHECK (files
           == juce::StringArray { "Audio/Hat.wav", "Audio/Snare.wav", "Audio/Tom.wav", "C:/Users/someone/Music/Kick.wav",
                                  "~/Music/Ride.wav" });
    const auto sounds = findAll (phazite::test::copyWholeSong (project->getSong()), schema::SOUNDS).front();
    CHECK (sounds["pad36SoundFile"].toString() == "/home/someone/Clap.wav");
    CHECK (sounds["pad38SoundFile"].toString() == "~/Samples/Snap.wav");
}

TEST_CASE ("A path that leads out of where it starts, or to a root, a share or a drive, is judged by where it leads: a sound "
           "file's is looked for in the Audio folder, a preset's isn't taken, and a plug-in's names no file")
{
    // Spellings that must name no file: "~///server/share", which starts with "~" and of which juce::File::getChildFile()
    // makes the home folder's child "\\server\share" on Windows; "~/a/../../../..///server/share" from a home folder of three
    // pieces, as JUCE's removeEllipsis() takes a drive or a root away with a ".." (JUCE workaround W66); and
    // "C:/..///server/share" as a full path. The stand-in
    // home folder's depth is known, so that the climbs match it, fall one short and go one further.
    phazite::test::TemporaryFolder temp;
    const auto home = temp.folder.getChildFile ("Home");
    REQUIRE (home.createDirectory().wasOk());
    const phazite::HomeFolderForTests standIn (home);
    juce::StringArray homePieces;
    homePieces.addTokens (home.getFullPathName(), "/\\", {});
    homePieces.removeEmptyStrings();

    const auto climb = [] (int count)
    {
        juce::String up;

        for (int i = 0; i < count; ++i)
            up << "../";

        return up;
    };

    const auto reach = homePieces.size() + 1; // past "a" and each piece of the home folder's: its root
    juce::StringArray froms { "~///server/share/",     "~/\\\\server\\share\\", "~//server/share/",      "~/C:/Windows/", "~/1:/",
                              "C:/..///server/share/", "/..///server/share/",   "//?/UNC/server/share/", "//./pipe/" };

    for (const auto count : { reach - 1, reach, reach + 1 })
        froms.add ("~/a/" + climb (count) + "/server/share/");

    froms.add ("~/a/" + climb (reach) + "D:/");

    for (const auto& from : froms)
    {
        INFO (from.toStdString());

        if (from.startsWithChar ('~'))
        {
            CHECK_FALSE (phazite::isHomePath (from + "Kick.wav"));
            CHECK (phazite::isBrokenHomePath (from + "Kick.wav"));
        }

        CHECK (phazite::readSongPath (from + "Kick.wav") == juce::File());
        CHECK_FALSE (phazite::isWholePath (from + "Kick.wav"));

        // A preset's sound so named: not taken, and not looked at.
        CHECK_FALSE (phazite::isSoundFileToTake (phazite::schema::samplerSampleFile, from + "Kick.wav"));
        CHECK (phazite::getWhySoundNotTaken (phazite::schema::samplerSampleFile, from + "Kick.wav").isNotEmpty());
        CHECK (phazite::findSoundFileToTake (phazite::schema::samplerSampleFile, from + "Kick.wav") == juce::File());

        Edited edited;
        const auto project = edited.open (
            [&from] (juce::XmlElement& song)
            {
                auto* audio = Edited::findTrack (song, "Audio");
                auto* clip = audio->getChildByName ("CLIP");
                REQUIRE (clip != nullptr);
                clip->setAttribute ("file", from + "Kick.wav");

                auto* device = audio->createNewChildElement ("DEVICE");
                device->setAttribute ("id", "999980");
                device->setAttribute ("type", "plugin");
                device->setAttribute ("format", "VST3");
                device->setAttribute ("name", "Shared");
                device->setAttribute ("manufacturer", "Someone");
                device->setAttribute ("identifier", from + "Shared.vst3");
                device->setAttribute ("uid", "0");

                auto* drums = Edited::findTrack (song, "Drums")->getChildByName ("DEVICE");
                auto* sounds = drums->getChildByName ("SOUNDS");

                if (sounds == nullptr)
                    sounds = drums->createNewChildElement ("SOUNDS");

                sounds->setAttribute ("pad36SoundFile", from + "Clap.wav");
            });
        REQUIRE (project != nullptr);
        const auto& song = project->getSong();
        const auto whole = phazite::test::copyWholeSong (song);

        // The sound files by their names in the Audio folder, missing until located.
        const auto clips = findAll (whole, schema::CLIP);
        CHECK (std::any_of (clips.begin(), clips.end(),
                            [] (const juce::ValueTree& c) { return c[schema::clipFile].toString() == "Audio/Kick.wav"; }));
        CHECK (findAll (whole, schema::SOUNDS).front()["pad36SoundFile"].toString() == "Audio/Clap.wav");

        // The plug-in's identifier as it was, which names no file: none is made of it, a share's least of all.
        const auto* shared = phazite::findDevice (song, phazite::DeviceID::fromRaw (999980));
        REQUIRE (shared != nullptr);
        CHECK (shared->plugin.identifier == from + "Shared.vst3");
        CHECK (phazite::readSongPath (shared->plugin.identifier) == juce::File());
    }
}

TEST_CASE ("A curve, a lane and a sidechain of what the song hasn't are left out, and a point's value comes within its parameter's range")
{
    Edited edited;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            auto* automation = song.getChildByName ("AUTOMATION");
            REQUIRE (automation != nullptr);
            auto* curve = automation->getFirstChildElement();
            auto* gone = new juce::XmlElement (*curve);
            gone->setAttribute ("device", "777777");
            automation->addChildElement (gone);
            curve->getFirstChildElement()->setAttribute ("value", "12");

            const std::function<void (juce::XmlElement&)> visit = [&] (juce::XmlElement& element)
            {
                for (auto* child : element.getChildIterator())
                {
                    if (child->hasTagName ("DEVICE") && child->hasAttribute ("sidechain"))
                        child->setAttribute ("sidechain", "888888");

                    visit (*child);
                }
            };

            visit (song);
        });
    REQUIRE (project != nullptr);
    const auto curves = findAll (phazite::test::copyWholeSong (project->getSong()), schema::CURVE); // wherever they are
    REQUIRE (curves.size() == 1);
    REQUIRE (curves.front().getNumChildren() > 0);
    CHECK ((float) curves.front().getChild (0)[schema::pointValue] == doctest::Approx (1.0f));
}

TEST_CASE ("Two curves of one parameter, its device's ID written two ways, open as one, the first")
{
    // "14" and "0014" name one device (readID()): the lane would show the first while the engine played the last.
    Edited edited;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            auto* automation = song.getChildByName ("AUTOMATION");
            REQUIRE (automation != nullptr);
            REQUIRE (automation->getNumChildElements() == 1);
            auto* curve = automation->getFirstChildElement();
            auto* again = new juce::XmlElement (*curve);
            again->setAttribute ("device", "00" + curve->getStringAttribute ("device"));

            for (auto* point : again->getChildIterator())
                point->setAttribute ("value", "0.25");

            automation->addChildElement (again);
        });
    REQUIRE (project != nullptr);
    const auto curves = findAll (phazite::test::copyWholeSong (project->getSong()), schema::CURVE);
    REQUIRE (curves.size() == 1);
    REQUIRE (curves.front().getNumChildren() == 2);
    CHECK ((float) curves.front().getChild (0)[schema::pointValue] == doctest::Approx (0.5f));
    CHECK ((float) curves.front().getChild (1)[schema::pointValue] == doctest::Approx (0.8f));
}

TEST_CASE ("A curve's child Phazite doesn't know goes as the song opens, so that its first point is the first its edits find")
{
    // The readers count a curve's points, and the edits its children: with the child kept, the lane's first point was the
    // child to a drag or a delete.
    Edited edited;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            auto* automation = song.getChildByName ("AUTOMATION");
            REQUIRE (automation != nullptr);
            auto* curve = automation->getFirstChildElement();
            REQUIRE (curve != nullptr);
            auto* shape = new juce::XmlElement ("SHAPE");
            shape->setAttribute ("kind", "spline");
            curve->insertChildElement (shape, 0);
        });
    REQUIRE (project != nullptr);
    auto& song = project->getSong();

    const auto curves = findAll (phazite::test::copyWholeSong (song), schema::CURVE);
    REQUIRE (curves.size() == 1);
    REQUIRE (curves.front().getNumChildren() == 2);
    CHECK (curves.front().getChild (0).hasType (schema::POINT));
    CHECK (curves.front().getChild (1).hasType (schema::POINT));

    const auto keys = phazite::getCurveKeys (song);
    REQUIRE (keys.size() == 1);
    const auto parameter = keys.front();
    REQUIRE (phazite::getPoints (song, parameter).size() == 2);

    phazite::test::UndoCheck undo (song);
    const auto inStep = [&undo, &song] (const char* name, const std::function<void()>& edit)
    {
        undo.check (name,
                    [&]
                    {
                        const phazite::UndoStep step (song, name);
                        edit();
                    });
    };

    inStep ("Move Point", [&] { phazite::movePoints (song, parameter, { 0 }, phazite::BeatDuration::fromBeats (1.0), 0.1f); });
    auto points = phazite::getPoints (song, parameter);
    REQUIRE (points.size() == 2);
    CHECK (points[0].beat.inBeats() == doctest::Approx (1.0));
    CHECK (points[0].position == doctest::Approx (0.6f));
    CHECK (points[1].beat.inBeats() == doctest::Approx (4.0));
    CHECK (points[1].position == doctest::Approx (0.8f));

    inStep ("Delete Point", [&] { phazite::deletePoints (song, parameter, { 0 }); });
    points = phazite::getPoints (song, parameter);
    REQUIRE (points.size() == 1);
    CHECK (points[0].beat.inBeats() == doctest::Approx (4.0));
    CHECK (points[0].position == doctest::Approx (0.8f));
    undo.walkBackAndForth();
}

TEST_CASE ("Of two curves of one parameter, the first with a point stays as the song opens")
{
    enum class First
    {
        whole,
        withoutPositions,
        withoutPoints
    };

    for (const auto what : { First::whole, First::withoutPositions, First::withoutPoints })
    {
        INFO ((int) what);
        Edited edited;
        const auto project = edited.open (
            [what] (juce::XmlElement& song)
            {
                auto* automation = song.getChildByName ("AUTOMATION");
                REQUIRE (automation != nullptr);
                REQUIRE (automation->getNumChildElements() == 1);
                auto* first = automation->getFirstChildElement();
                auto* second = new juce::XmlElement (*first);
                automation->addChildElement (second);
                second->getFirstChildElement()->setAttribute ("value", 0.25);

                if (what == First::withoutPositions)
                    for (auto* point : first->getChildIterator())
                        point->removeAttribute ("value");

                if (what == First::withoutPoints)
                    first->deleteAllChildElements();
            });
        REQUIRE (project != nullptr);
        const auto curves = findAll (phazite::test::copyWholeSong (project->getSong()), schema::CURVE);
        REQUIRE (curves.size() == 1);
        REQUIRE (curves.front().getNumChildren() == 2);
        CHECK ((float) curves.front().getChild (0)[schema::pointValue] == doctest::Approx (what == First::whole ? 0.5f : 0.25f));
    }
}

TEST_CASE ("A point without a position, or with one that is no number, is left out, and a curve left without points goes")
{
    // A point at 0 would be silence on a volume's lane: one that says no position is no point. Nor is an element Phazite
    // doesn't know, and a curve without points is no curve.
    const auto openWith = [] (const std::function<void (juce::XmlElement & curve)>& edit)
    {
        Edited edited;
        const auto project = edited.open (
            [&edit] (juce::XmlElement& song)
            {
                auto* automation = song.getChildByName ("AUTOMATION");
                REQUIRE (automation != nullptr);
                REQUIRE (automation->getNumChildElements() == 1);
                edit (*automation->getFirstChildElement());
            });
        REQUIRE (project != nullptr);
        return findAll (phazite::test::copyWholeSong (project->getSong()), schema::CURVE); // as its file would hold them
    };

    SUBCASE ("A point without a position")
    {
        const auto curves = openWith ([] (juce::XmlElement& curve) { curve.getFirstChildElement()->removeAttribute ("value"); });
        REQUIRE (curves.size() == 1);
        REQUIRE (curves.front().getNumChildren() == 1);
        CHECK ((float) curves.front().getChild (0)[schema::pointValue] == doctest::Approx (0.8f));
    }

    SUBCASE ("A point whose position is no number")
    {
        const auto curves = openWith ([] (juce::XmlElement& curve) { curve.getFirstChildElement()->setAttribute ("value", "loud"); });
        REQUIRE (curves.size() == 1);
        REQUIRE (curves.front().getNumChildren() == 1);
        CHECK ((float) curves.front().getChild (0)[schema::pointValue] == doctest::Approx (0.8f));
    }

    SUBCASE ("A curve left without points goes")
    {
        const auto curves = openWith (
            [] (juce::XmlElement& curve)
            {
                for (auto* point : curve.getChildIterator())
                    point->setAttribute ("value", "nan");
            });
        CHECK (curves.empty());
    }

    SUBCASE ("A curve holding only what Phazite doesn't know goes")
    {
        const auto curves = openWith (
            [] (juce::XmlElement& curve)
            {
                curve.deleteAllChildElements();
                curve.createNewChildElement ("SHAPE")->setAttribute ("kind", "spline");
            });
        CHECK (curves.empty());
    }
}

TEST_CASE ("A device on a drum sampler's track listening to one of its own pads' tracks opens without that sidechain")
{
    // Known bug 164: the model refuses such a sidechain (its sound would come round to itself: Sidechain.h, isFedBy()), but
    // makeConsistent() left one a file brought. The lead's compressor ducking under the drums, which is no loop, stays.
    Edited edited;
    auto& song = *phazite::findSong (edited.s.context);
    const auto pad = phazite::givePadItsOwnTrack (song, edited.sampler, 36);
    REQUIRE (pad.isValid());
    const auto glue = edited.s.addEffect (edited.drums, phazite::devices::Compressor::typeID);
    const auto sources = phazite::getSidechainSources (song, glue);
    CHECK (std::find (sources.begin(), sources.end(), pad) == sources.end());
    REQUIRE (edited.s.getProject().save().wasOk());

    const auto project = edited.open (
        [&] (juce::XmlElement& xml)
        {
            const std::function<void (juce::XmlElement&)> visit = [&] (juce::XmlElement& element)
            {
                for (auto* child : element.getChildIterator())
                {
                    if (child->hasTagName ("DEVICE") && child->getStringAttribute ("id") == juce::String ((juce::int64) glue.getRaw()))
                        child->setAttribute ("sidechain", juce::String ((juce::int64) pad.getRaw()));

                    visit (*child);
                }
            };

            visit (xml);
        });
    REQUIRE (project != nullptr);
    CHECK_FALSE (phazite::getSidechainSource (project->getSong(), glue).isValid());
    const auto devices = findAll (phazite::test::copyWholeSong (project->getSong()), schema::DEVICE);
    CHECK (std::any_of (devices.begin(), devices.end(),
                        [] (const juce::ValueTree& device) { return device.hasProperty (schema::deviceSidechain); }));
}

TEST_CASE ("A saved output naming what can't take it opens without it, and of outputs closing a loop of sound the first in the "
           "song's order goes")
{
    // Lead into Drums and Drums into Lead, a loop: Lead's, first in the song, goes, and Drums plays into Lead, which the
    // lead's compressor ducking under the drums is no loop with, so it stays. The reverb into a track the song hasn't, and a
    // folder made plain with none (0), which has no sound: neither. None on the delay stays.
    Edited edited;
    const auto reverb = edited.s.addEffectTrack (edited.lead, phazite::devices::Equalizer::typeID);
    const auto delay = edited.s.addEffectTrack (edited.lead, phazite::devices::Equalizer::typeID);
    const auto odd = edited.s.addTrack ("Odd");
    const auto folder = edited.s.addBus ("Folder", { edited.audio });

    {
        auto& saved = *phazite::findSong (edited.s.context);
        const phazite::UndoStep step (saved, "Plain Folder");
        phazite::setMixedAsBus (saved, folder, false);
    }

    REQUIRE (edited.s.getProject().save().wasOk());
    const auto idOf = [] (phazite::TrackID track) { return juce::String ((juce::int64) track.getRaw()); };
    const auto project = edited.open (
        [&] (juce::XmlElement& xml)
        {
            const std::function<void (juce::XmlElement&)> visit = [&] (juce::XmlElement& element)
            {
                for (auto* child : element.getChildIterator())
                {
                    if (child->hasTagName ("TRACK"))
                    {
                        const auto id = child->getStringAttribute ("id");

                        if (id == idOf (edited.lead))
                            child->setAttribute ("output", idOf (edited.drums));
                        else if (id == idOf (edited.drums))
                            child->setAttribute ("output", idOf (edited.lead));
                        else if (id == idOf (edited.audio))
                            child->setAttribute ("output", idOf (reverb));
                        else if (id == idOf (reverb))
                            child->setAttribute ("output", "987654321");
                        else if (id == idOf (folder))
                            child->setAttribute ("output", "0");
                        else if (id == idOf (delay))
                            child->setAttribute ("output", "0");
                        else if (id == idOf (odd))
                            child->setAttribute ("output", "00"); // neither an ID nor 0 as a song writes it
                    }

                    visit (*child);
                }
            };

            visit (xml);
        });
    REQUIRE (project != nullptr);
    const auto& song = project->getSong();
    CHECK_FALSE (phazite::getOutput (song, edited.lead).isValid());
    CHECK (phazite::getOutput (song, edited.drums) == edited.lead);
    CHECK_FALSE (phazite::hasNoOutput (song, edited.drums));
    CHECK (phazite::getOutput (song, edited.audio) == reverb);
    CHECK_FALSE (phazite::getOutput (song, reverb).isValid());
    CHECK (phazite::hasNoOutput (song, delay));
    CHECK_FALSE (phazite::hasNoOutput (song, odd));
    const auto heldFolder = phazite::findTrack (song, folder);
    REQUIRE (heldFolder);
    CHECK_FALSE (heldFolder->output.isValid());
    CHECK_FALSE (heldFolder->noOutput);
    const auto devices = findAll (phazite::test::copyWholeSong (song), schema::DEVICE);
    CHECK (std::any_of (devices.begin(), devices.end(),
                        [] (const juce::ValueTree& device) { return device.hasProperty (schema::deviceSidechain); }));
}

TEST_CASE ("Two tracks, each a pad of the drum sampler on the other, open with the second one's pad gone, which no edit makes")
{
    // A loop with no output and no send in it: the engine refused it, but nothing let go of it, and what follows where sound
    // goes met it.
    Edited edited;
    const auto one = edited.s.addTrack ("One"), other = edited.s.addTrack ("Other");
    const auto first = edited.s.setInstrument (one, phazite::devices::DrumSampler::typeID);
    const auto second = edited.s.setInstrument (other, phazite::devices::DrumSampler::typeID);
    REQUIRE (edited.s.getProject().save().wasOk());
    const auto project = edited.open (
        [&] (juce::XmlElement& xml)
        {
            for (auto* track : xml.getChildByName ("TRACKS")->getChildIterator())
            {
                for (const auto& [on, sampler] : { std::pair (one, second), std::pair (other, first) })
                {
                    if (track->getStringAttribute ("id") == juce::String ((juce::int64) on.getRaw()))
                    {
                        track->setAttribute ("padDevice", juce::String ((juce::int64) sampler.getRaw()));
                        track->setAttribute ("pad", 36);
                    }
                }
            }
        });
    REQUIRE (project != nullptr);
    const auto& song = project->getSong();
    CHECK (phazite::getTrackPad (song, one).has_value()); // the first in the song's order stays
    CHECK_FALSE (phazite::getTrackPad (song, other).has_value());
    phazite::test::checkSong (song);
}

TEST_CASE ("A second list of tracks or a second master goes as the song opens, and so does what names something in it")
{
    // Until 2026-12-24 the list went after the names were looked through, so that a pad's track named the drum sampler that had
    // gone with it, until the next opening (the nightly run's fuzzer); and a second master stayed, its automation mode read for
    // the first's.
    for (const juce::String second : { "TRACKS", "MASTER" })
    {
        INFO (second);
        Edited e;
        const auto project = e.open (
            [&second] (juce::XmlElement& song)
            {
                auto* added = song.createNewChildElement (second);
                auto* channel = second == "TRACKS" ? added->createNewChildElement ("TRACK") : added;
                channel->setAttribute ("id", 9000);
                channel->setAttribute ("fader", 9001);
                channel->setAttribute ("automationMode", "latch");

                if (second == "TRACKS")
                {
                    channel->setAttribute ("kind", "track");
                    channel->setAttribute ("name", "Second");
                }

                auto* sampler = channel->createNewChildElement ("DEVICE");
                sampler->setAttribute ("id", 9002);
                sampler->setAttribute ("type", phazite::devices::DrumSampler::typeID);

                auto* lead = Edited::findTrack (*song.getChildByName ("TRACKS"), "Lead");
                lead->setAttribute ("padDevice", 9002);
                lead->setAttribute ("pad", 38);
            });
        REQUIRE (project != nullptr); // checked as it opened
        const auto& song = project->getSong();
        CHECK (phazite::getTrackIDs (song) == phazite::getTrackIDs (e.s.getProject().getSong()));
        CHECK (phazite::getMasterID (song) == phazite::getMasterID (e.s.getProject().getSong()));
        CHECK (phazite::getAutomationMode (song, phazite::getMasterID (song)) == phazite::AutomationMode::read);
        CHECK_FALSE (phazite::getTrackPad (song, e.lead).has_value());
    }
}

TEST_CASE ("What a controller's kind doesn't take is kept within it as the song opens: a pitch wheel's number, a mod wheel past 127")
{
    // Until 2026-12-24 the song held the number, and its whole copy, which never writes it, didn't (the nightly run's fuzzer);
    // and a controller's value up to a pitch wheel's highest, which played as 129 times what a wheel gives turned up whole.
    Edited e;
    const auto project = e.open (
        [] (juce::XmlElement& song)
        {
            auto* clip = Edited::findTrack (song, "Lead")->getChildByName ("CLIP");
            REQUIRE (clip != nullptr);
            auto* wheel = clip->createNewChildElement ("CONTROL");
            wheel->setAttribute ("kind", "pitchWheel");
            wheel->setAttribute ("number", 64);
            wheel->setAttribute ("beat", 0.5);
            wheel->setAttribute ("value", 9000);
            auto* mod = clip->createNewChildElement ("CONTROL");
            mod->setAttribute ("kind", "controller");
            mod->setAttribute ("number", 1);
            mod->setAttribute ("beat", 1.0);
            mod->setAttribute ("value", 16383);
        });
    REQUIRE (project != nullptr); // checked as it opened
    const auto clips = phazite::getClips (project->getSong(), e.lead);
    REQUIRE (clips.size() == 1);
    const auto controls = phazite::getClipNotesValue (project->getSong(), clips.front()).controls;
    REQUIRE (controls.size() == 2);
    CHECK (controls[0].kind == phazite::ControlKind::pitchWheel);
    CHECK (controls[0].number == 0);
    CHECK (controls[0].value == 9000);
    CHECK (controls[1].kind == phazite::ControlKind::controller);
    CHECK (controls[1].number == 1);
    CHECK (controls[1].value == 127);
}

TEST_CASE ("Sends that can't be are left out as a song opens: a second to one channel, to or on a plain folder, to itself; and of a "
           "loop through an output and a send, the output goes")
{
    // Two of Lead's to the reverb: the first stays. Audio's into the plain folder it is in, the folder's own, and the
    // reverb's to itself: none. Drums into Lead by its output, Lead into Drums by a send: the output lets go, first of the
    // two whatever their order, and the send stays. And a bus that sends to a track in it, whose sound comes back by the
    // bus alone: that send goes.
    Edited edited;
    const auto reverb = edited.s.addEffectTrack (edited.lead, phazite::devices::Equalizer::typeID);
    const auto inBus = edited.s.addTrack ("In the bus");
    const auto bus = edited.s.addBus ("Bus", { inBus });
    const auto folder = edited.s.addBus ("Folder", { edited.audio });
    phazite::setMixedAsBus (*phazite::findSong (edited.s.context), folder, false);
    REQUIRE (edited.s.getProject().save().wasOk());
    const auto idOf = [] (phazite::TrackID track) { return juce::String ((juce::int64) track.getRaw()); };
    auto nextID = 900001;
    const auto project = edited.open (
        [&] (juce::XmlElement& xml)
        {
            const auto send = [&] (juce::XmlElement& from, phazite::TrackID to)
            {
                auto* element = from.createNewChildElement ("SEND");
                element->setAttribute ("id", nextID++);
                element->setAttribute ("to", idOf (to));
            };

            const std::function<void (juce::XmlElement&)> visit = [&] (juce::XmlElement& element)
            {
                for (auto* child : element.getChildIterator())
                {
                    if (child->hasTagName ("TRACK"))
                    {
                        const auto id = child->getStringAttribute ("id");

                        if (id == idOf (edited.lead))
                        {
                            send (*child, reverb);
                            send (*child, edited.drums);
                        }
                        else if (id == idOf (edited.drums))
                            child->setAttribute ("output", idOf (edited.lead));
                        else if (id == idOf (edited.audio))
                            send (*child, folder);
                        else if (id == idOf (folder))
                            send (*child, reverb);
                        else if (id == idOf (reverb))
                            send (*child, reverb);
                        else if (id == idOf (bus))
                            send (*child, inBus);
                    }

                    visit (*child);
                }
            };

            visit (xml);
        });
    REQUIRE (project != nullptr);
    const auto& song = project->getSong();
    checkSong (project->getSong());
    const auto sends = phazite::getSendValues (song, edited.lead);
    REQUIRE (sends.size() == 2);
    CHECK (sends[0].to == reverb);
    CHECK (sends[0].id.getRaw() < 900001u); // the one made in the song, not the file's second
    CHECK (sends[1].to == edited.drums);
    CHECK_FALSE (phazite::getOutput (song, edited.drums).isValid());

    for (const auto track : { edited.audio, folder, reverb, bus })
        CHECK (phazite::getSends (song, track).empty());
}

TEST_CASE ("Tracks that send to each other open with the send that closes the loop in the song's order gone")
{
    // Reverb sends to Delay, as the model lets it; the file has Delay send to Reverb too, which only a file (or a merge) can
    // hold: Reverb's send, first in the song, stays, and Delay's goes.
    Edited edited;
    const auto reverb = edited.s.addEffectTrack (edited.lead, phazite::devices::Equalizer::typeID);
    const auto delay = edited.s.addEffectTrack (edited.lead, phazite::devices::Equalizer::typeID);
    edited.s.addSend (reverb, delay, -6.0f);
    REQUIRE (phazite::getSends (*phazite::findSong (edited.s.context), reverb).size() == 1);
    REQUIRE (edited.s.getProject().save().wasOk());
    const auto idOf = [] (phazite::TrackID track) { return juce::String ((juce::int64) track.getRaw()); };
    const auto project = edited.open (
        [&] (juce::XmlElement& xml)
        {
            const std::function<void (juce::XmlElement&)> visit = [&] (juce::XmlElement& element)
            {
                for (auto* child : element.getChildIterator())
                {
                    if (child->hasTagName ("TRACK") && child->getStringAttribute ("id") == idOf (delay))
                    {
                        auto* send = child->createNewChildElement ("SEND");
                        send->setAttribute ("id", "900001");
                        send->setAttribute ("level", "-6");
                        send->setAttribute ("to", idOf (reverb));
                    }

                    visit (*child);
                }
            };

            visit (xml);
        });
    REQUIRE (project != nullptr);
    const auto& song = project->getSong();
    REQUIRE (phazite::getSends (song, reverb).size() == 1);
    CHECK (phazite::getSends (song, reverb).front() != phazite::DeviceID::fromRaw (900001));
    CHECK (phazite::getSends (song, delay).empty());
}

TEST_CASE ("The consistency check finds a saved output that closes a loop of sound, or names what can't take it")
{
    const auto made = phazite::createSong(); // a song alone, which nothing plays
    auto& song = *made;
    const auto tracks = phazite::ensureTracks (song, 2);
    const auto lead = tracks[0], pad = tracks[1];
    CHECK (phazite::test::findValueProblems (song).empty());

    // Written past the model's refusals, as only a fault could.
    const auto hasProblem = [&song] (const char* words)
    {
        const auto problems = phazite::test::findValueProblems (song);
        return std::any_of (problems.begin(), problems.end(),
                            [words] (const std::string& problem) { return problem.find (words) != std::string::npos; });
    };

    {
        const phazite::UndoStep step (song, "Loop");
        phazite::setTrackFields (song, lead, [pad] (phazite::TrackValue& value) { value.output = pad; });
        phazite::setTrackFields (song, pad, [lead] (phazite::TrackValue& value) { value.output = lead; });
    }

    CHECK (hasProblem ("closes a loop of sound"));
    phazite::undo (song);
    CHECK (phazite::test::findValueProblems (song).empty());

    {
        const phazite::UndoStep step (song, "Itself");
        phazite::setTrackFields (song, lead, [lead] (phazite::TrackValue& value) { value.output = lead; });
    }

    CHECK (hasProblem ("which it can't play into"));
    phazite::undo (song);

    // Two tracks sending to each other; then one sending twice to another.
    const auto reverb = phazite::test::addTrackNamed (song, "Reverb");
    const auto delay = phazite::test::addTrackNamed (song, "Delay");
    CHECK (phazite::test::findValueProblems (song).empty());

    {
        const phazite::UndoStep step (song, "Sends");
        auto& values = *song.getValues();
        values.setSend (song, { .id = phazite::DeviceID::fromRaw (song.makeID()), .from = reverb, .to = delay });
        values.setSend (song, { .id = phazite::DeviceID::fromRaw (song.makeID()), .from = delay, .to = reverb });
    }

    CHECK (hasProblem ("closes a loop of sound"));
    phazite::undo (song);

    {
        const phazite::UndoStep step (song, "Twice");
        auto& values = *song.getValues();
        values.setSend (song, { .id = phazite::DeviceID::fromRaw (song.makeID()), .from = reverb, .to = delay });
        values.setSend (song, { .id = phazite::DeviceID::fromRaw (song.makeID()), .from = reverb, .to = delay });
    }

    CHECK (hasProblem ("one the model never makes"));
    phazite::undo (song);

    {
        const phazite::UndoStep step (song, "Both");
        phazite::setTrackFields (song, lead,
                                 [pad] (phazite::TrackValue& value)
                                 {
                                     value.output = pad;
                                     value.noOutput = true;
                                 });
    }

    CHECK (hasProblem ("has no output where it can't"));
    phazite::undo (song);
    CHECK (phazite::test::findValueProblems (song).empty());
}

TEST_CASE ("A number with an exponent of ten digits or more opens as one past every number, before it is read; a name so stays")
{
    // Known bug 170: JUCE reads an exponent's digits into an int without a check (CharacterFunctions::readDoubleValue()),
    // which every number read from a song's XML goes through. Such a clip's length opens at its fallback, as one too large to
    // hold does; its start 0; the track named so keeps its name.
    Edited edited;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            auto* lead = Edited::findTrack (song, "Lead");
            lead->setAttribute ("name", "1e12345678901");
            auto* clip = lead->getChildByName ("CLIP");
            REQUIRE (clip != nullptr);
            clip->setAttribute ("length", "1e12345678901");
            clip->setAttribute ("start", "-2.5E-98765432109");
            lead->setAttribute ("volume", juce::String ("1e") + juce::String::charToString ((juce::juce_wchar) 0x0669));
        });
    REQUIRE (project != nullptr);
    const auto tracks = findAll (phazite::test::copyWholeSong (project->getSong()), schema::TRACK); // whole: with its clips
    const auto lead = std::find_if (tracks.begin(), tracks.end(),
                                    [] (const juce::ValueTree& track) { return track[schema::trackName].toString() == "1e12345678901"; });
    REQUIRE (lead != tracks.end());
    const auto clip = lead->getChildWithName (schema::CLIP);
    CHECK ((double) clip[schema::clipLength] == doctest::Approx (4.0));
    CHECK ((double) clip[schema::clipStart] == 0.0);
    CHECK_FALSE (lead->hasProperty (schema::channelVolume)); // past every number: none, the fader's 0 dB

    // A step sequencer's steps and the sampler's slices, numbers between spaces, each the same; nothing else changes.
    const auto readable = [] (const char* steps)
    {
        const auto text = juce::String (R"(<PHAZITE><TRACKS><TRACK><MODULATOR steps=")") + steps
                          + R"(" type="1e12345678901"/></TRACK></TRACKS></PHAZITE>)";
        auto read = phazite::xml::read (std::make_shared<const juce::MemoryBlock> (text.toRawUTF8(), text.getNumBytesAsUTF8()),
                                        schema::getNameTable());
        REQUIRE (read.problem == phazite::xml::Problem::none);
        phazite::makeExponentsReadable (read.document);
        phazite::test::TreeSink tree;
        phazite::copyElement (phazite::NodeView::root (read.document), tree);
        return tree.take().getChildWithName (schema::TRACKS).getChild (0).getChildWithName (schema::MODULATOR);
    };

    const auto modulator = readable ("0.5  1e12345678901 -1");
    CHECK (modulator[schema::modulatorSteps].toString() == "0.5  1e999 -1");
    CHECK (modulator[schema::modulatorType].toString() == "1e12345678901");
    CHECK (readable ("0.5  1")[schema::modulatorSteps].toString() == "0.5  1"); // as Phazite wrote it
}

TEST_CASE ("A step sequencer's steps open within -1 to 1, what is no finite number among them at 0; a Phazite file's as they are")
{
    // A reviewer, of known bug 170's fix: a step "1e12345678901" became "1e999", read as an infinity, which the engine took
    // as the step's value. The steps had no range as the song loaded.
    Edited edited;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            auto* modulator = Edited::findTrack (song, "Lead")->createNewChildElement ("MODULATOR");
            modulator->setAttribute ("id", "999999");
            modulator->setAttribute ("type", "steps");
            modulator->setAttribute ("steps", "0.5 1e12345678901 -3 nan 0.25");
        });
    REQUIRE (project != nullptr);
    const auto modulators = findAll (phazite::test::copyWholeSong (project->getSong()), schema::MODULATOR); // as its file holds it
    REQUIRE (modulators.size() == 1);
    // Those changed written as Phazite writes a step (juce::String of the number), the others as they were.
    CHECK (modulators.front()[schema::modulatorSteps].toString()
           == "0.5 " + juce::String (0.0) + " " + juce::String (-1.0) + " " + juce::String (0.0) + " 0.25");
}

TEST_CASE ("A version's piece with a number whose exponent JUCE's reader would overflow is joined readable, then made consistent")
{
    // Known bug 170, for the versions: a piece is anyone's, as a project file is. Its numbers made readable first, then the
    // song made consistent as a project file is as it opens (known bug 126's round: joinSong()).
    // The master's volume a 0 written with an exponent too small: made readable, the 0 it is, which the master keeps (its
    // default is -3 dB); left unreadable, no finite number, which the loader would take away as it does the track's volume.
    const auto piece =
        juce::String (R"(<PHAZITE><TRACKS><TRACK id="5" kind="track" name="1e12345678901" volume="1e12345678901" pan="5e-12345678901">)"
                      R"(<DEVICE id="7" type="phaziteSampler"><SOUNDS sampleSlices="0.25 1e12345678901"/></DEVICE>)"
                      R"(<CLIP id="6" kind="midi" start="2" length="-3e-12345678901"/></TRACK></TRACKS>)"
                      R"(<MASTER id="8" volume="5e-12345678901"/></PHAZITE>)");
    const auto song =
        phazite::test::toTree (phazite::joinSong ("song", [&piece] (const juce::String&) -> std::optional<juce::MemoryBlock>
                                                  { return juce::MemoryBlock (piece.toRawUTF8(), piece.getNumBytesAsUTF8()); }));
    REQUIRE (song.isValid());
    const auto track = song.getChildWithName (schema::TRACKS).getChild (0);
    CHECK_FALSE (track.hasProperty (schema::channelVolume));        // no finite number: its default, as a file's
    CHECK (track[schema::trackName].toString() == "1e12345678901"); // a name, as it was
    CHECK_FALSE (track.hasProperty (schema::channelPan));           // 0, as JUCE's reader takes it, written as none: the centre
    const auto master = song.getChildWithName (schema::MASTER);
    REQUIRE (master.isValid());
    REQUIRE (master.hasProperty (schema::channelVolume));
    CHECK (juce::exactlyEqual ((double) master[schema::channelVolume], 0.0)); // the 0 it is, kept: not -3 dB

    const auto slices = track.getChildWithName (schema::DEVICE).getChildWithName (schema::SOUNDS)[schema::samplerSlices].toString();
    CHECK_FALSE (slices.contains ("12345678901"));

    // And a piece joined alone, a track's, which no checks of a whole song see (makeExponentsReadable(), known bug 170): its
    // numbers made readable all the same, as JUCE's reader takes them.
    const auto trackPiece = juce::String (R"(<TRACK id="5" kind="track" name="1e12345678901" volume="1e12345678901"/>)");
    const auto alone =
        phazite::test::toTree (phazite::joinSong ("track", [&trackPiece] (const juce::String&) -> std::optional<juce::MemoryBlock>
                                                  { return juce::MemoryBlock (trackPiece.toRawUTF8(), trackPiece.getNumBytesAsUTF8()); }));
    REQUIRE (alone.isValid());
    CHECK (alone[schema::channelVolume].toString() == "1e999");
    CHECK (alone[schema::trackName].toString() == "1e12345678901");
    CHECK ((double) track.getChildWithName (schema::CLIP)[schema::clipLength] > 0.0); // brought within its range
}

TEST_CASE ("A send to a track the song hasn't is left out, with what modulated it")
{
    Edited edited;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            auto* lead = Edited::findTrack (song, "Lead");
            auto* send = lead->createNewChildElement ("SEND");
            send->setAttribute ("id", "777770");
            send->setAttribute ("to", "777771");
            auto* modulator = lead->createNewChildElement ("MODULATOR");
            modulator->setAttribute ("id", "777772");
            modulator->setAttribute ("type", "lfo");
            auto* modulates = modulator->createNewChildElement ("MODULATES");
            modulates->setAttribute ("device", "777770");
            modulates->setAttribute ("parameter", "send level");
            modulates->setAttribute ("amount", 0.5);
        });
    REQUIRE (project != nullptr);
    const auto whole = phazite::test::copyWholeSong (project->getSong()); // the sends and modulation as its file holds them
    CHECK (findAll (whole, schema::SEND).empty());                        // the song whole holds none
    CHECK (findAll (whole, schema::MODULATES).empty());
    CHECK (findAll (whole, schema::MODULATOR).size() == 1);
}

TEST_CASE ("Modulators and macros open as the song holds them, written as Phazite writes that, the same at every opening")
{
    // The loader kept what the song's held reading drops or rounds (ModulationValue.h: readHeldModulator()), so a song read
    // a modulator one way and the versions' pass and a merge's choice another, and wrote it at every apply. Now each is made
    // as the song holds it (keepModulatorAsHeld()): a value at its default goes, and so does a choice written as its
    // number's text; steps and amounts are rounded to a ten-thousandth, zeros at the end of the steps go and steps past the
    // most a step sequencer has are cut; one modulation of a parameter stays, and none of no parameter; what Phazite
    // doesn't know goes; and its VALUES come before its MODULATES.
    Edited edited;
    const auto device = juce::String (edited.synth.getRaw());
    juce::StringArray manySteps;

    for (int i = 0; i < phazite::devices::Modulator::maxSteps + 6; ++i)
        manySteps.add ("0.5");

    auto project = edited.open (
        [&] (juce::XmlElement& song)
        {
            auto* lead = Edited::findTrack (song, "Lead");
            auto* lfo = lead->createNewChildElement ("MODULATOR");
            lfo->setAttribute ("id", "880001");
            lfo->setAttribute ("type", "lfo");
            lfo->setAttribute ("shape", "round"); // a property Phazite doesn't know

            for (const auto* parameter : { "cutoff", "cutoff", "" }) // a second of one parameter, one of none
            {
                auto* modulates = lfo->createNewChildElement ("MODULATES");
                modulates->setAttribute ("device", device);
                modulates->setAttribute ("parameter", parameter);
                modulates->setAttribute ("amount", "0.123456");
            }

            auto* values = lfo->createNewChildElement ("VALUES");
            values->setAttribute ("rate", "1"); // its default
            values->setAttribute ("depth", "0.5");
            values->setAttribute ("bipolar", "Bipolar");
            values->setAttribute ("wave", "2"); // a choice by its number's text
            lfo->createNewChildElement ("OTHER");

            auto* steps = lead->createNewChildElement ("MODULATOR");
            steps->setAttribute ("id", "880002");
            steps->setAttribute ("type", "steps");
            steps->setAttribute ("steps", "0.123456 0.5 0 0");

            auto* many = lead->createNewChildElement ("MODULATOR");
            many->setAttribute ("id", "880003");
            many->setAttribute ("type", "steps");
            many->setAttribute ("steps", manySteps.joinIntoString (" "));

            auto* macro = lead->createNewChildElement ("MACRO");
            macro->setAttribute ("id", "880004");
            macro->setAttribute ("name", "Air");
            macro->setAttribute ("value", "0.30");
        });

    REQUIRE (project != nullptr);
    const auto whole = phazite::test::copyWholeSong (project->getSong()); // its modulators as its file holds them
    const auto find = [&whole] (std::uint64_t id)
    {
        for (const auto* type : { &schema::MODULATOR, &schema::MACRO })
            for (const auto& each : findAll (whole, *type))
                if (phazite::readID (each[schema::modulatorID]) == id)
                    return each;

        return juce::ValueTree();
    };

    const auto lfo = find (880001);
    REQUIRE (lfo.isValid());
    CHECK_FALSE (lfo.hasProperty ("shape"));
    REQUIRE (lfo.getNumChildren() == 2);
    const auto values = lfo.getChild (0);
    REQUIRE (values.hasType (schema::VALUES));
    CHECK_FALSE (values.hasProperty ("rate"));
    CHECK_FALSE (values.hasProperty ("wave"));
    CHECK (values["depth"].toString() == "0.5");
    CHECK (values["bipolar"].toString() == "Bipolar");
    const auto modulates = lfo.getChild (1);
    REQUIRE (modulates.hasType (schema::MODULATES));
    CHECK (modulates[schema::modulatesParameter].toString() == "cutoff");
    CHECK (modulates[schema::modulatesAmount].toString() == "0.1235");

    CHECK (find (880002)[schema::modulatorSteps].toString() == "0.1235 0.5");
    CHECK (juce::StringArray::fromTokens (find (880003)[schema::modulatorSteps].toString(), " ", {}).size()
           == phazite::devices::Modulator::maxSteps);
    CHECK (phazite::writeValue (find (880004)[schema::macroValue]) == "0.3"); // as its file writes it (SongText.h)

    // Each read as the song's code reads it the same as the song holds it.
    const std::uint64_t ids[] = { 880001, 880002, 880003, 880004 };

    for (const auto id : ids)
    {
        const auto element = find (id);
        REQUIRE (element.isValid());
        const auto place = phazite::readModulatorPlace (element);
        const auto held = phazite::readHeldModulator (element, place);
        REQUIRE (held.has_value());
        CHECK (phazite::readModulatorValue (element, place) == held);
    }

    // Saved, and opened and saved again, twice: the same text each time.
    REQUIRE (project->save().wasOk());
    const auto file = project->getFile();
    project = nullptr;
    const auto saved = file.loadFileAsString();

    for (int opening = 0; opening < 2; ++opening)
    {
        juce::String error;
        const auto reopened = phazite::Project::open (file, false, error);
        REQUIRE (reopened != nullptr);
        checkSong (reopened->getSong());
        REQUIRE (reopened->save().wasOk());
        CHECK (file.loadFileAsString() == saved);
    }
}

TEST_CASE ("Sends open as the song holds them, written as Phazite writes that, the same at every opening")
{
    // The loader kept what the song's held reading rounds or drops (SendsValue.h: readHeldSend()), so a song read a send one
    // way and the versions' pass and a merge's choice another. Now each is made as the song holds it (keepSendAsHeld()): a
    // level finer than a ten-thousandth is rounded to one, as setSendLevel() keeps one; a level of 0 dB and a preFader that is
    // off are written as none; a level in more digits than a float keeps is written as the float's; what Phazite doesn't
    // know on a send or in it goes. A send without an ID, and one with another's, are each given one of their own, as before.
    Edited edited;
    auto& song = *phazite::findSong (edited.s.context);
    std::vector<phazite::TrackID> verbs; // one for each send: a channel sends once to another

    {
        const phazite::UndoStep step (song, "Add Tracks");

        for (int i = 0; i < 7; ++i)
            verbs.push_back (phazite::test::addTrackNamed (song, "Verb " + juce::String (i)));
    }

    REQUIRE (edited.s.getProject().save().wasOk());
    size_t next = 0;

    auto project = edited.open (
        [&] (juce::XmlElement& file)
        {
            auto* lead = Edited::findTrack (file, "Lead");
            const auto add = [lead, &verbs, &next] (const juce::String& id)
            {
                auto* send = lead->createNewChildElement ("SEND");

                if (id.isNotEmpty())
                    send->setAttribute ("id", id);

                send->setAttribute ("to", juce::String ((juce::int64) verbs[next++].getRaw()));
                return send;
            };

            add ("880101")->setAttribute ("level", "-6.123456"); // finer than a ten-thousandth
            auto* atZero = add ("880102");
            atZero->setAttribute ("level", "0");
            atZero->setAttribute ("preFader", "0");
            add ("880103")->setAttribute ("level", "-6.0000001"); // more digits than a float keeps
            auto* unknown = add ("880104");
            unknown->setAttribute ("level", "-12");
            unknown->setAttribute ("shape", "round"); // a property Phazite doesn't know
            unknown->createNewChildElement ("OTHER");
            auto* beyond = add ("880105");
            beyond->setAttribute ("level", "7"); // past a fader's top
            beyond->setAttribute ("preFader", "1");
            add ({})->setAttribute ("level", "-3");       // no ID
            add ("880101")->setAttribute ("level", "-4"); // another's ID
        });

    REQUIRE (project != nullptr);
    const auto sends = phazite::getSendValues (project->getSong(), edited.lead);
    REQUIRE (sends.size() == 7);
    const auto whole = phazite::test::copyWholeSong (project->getSong()); // its sends as its file holds them
    const auto find = [&whole] (std::uint64_t id)
    {
        for (const auto& each : findAll (whole, schema::SEND))
            if (phazite::readID (each[schema::sendID]) == id)
                return each;

        return juce::ValueTree();
    };

    CHECK (phazite::writeValue (find (880101)[schema::sendLevel]) == "-6.1235");
    CHECK (find (880102).getNumProperties() == 2); // its ID and where it goes
    CHECK (phazite::writeValue (find (880103)[schema::sendLevel]) == "-6");
    CHECK_FALSE (find (880104).hasProperty ("shape"));
    CHECK (find (880104).getNumChildren() == 0);
    CHECK (phazite::writeValue (find (880105)[schema::sendLevel]) == "6");
    CHECK ((bool) find (880105)[schema::sendPreFader]);

    // Each held once, read by the song's code the same as the song holds it, and written as it is held.
    std::set<std::uint64_t> ids;

    for (const auto& element : findAll (whole, schema::SEND))
    {
        ids.insert (phazite::readID (element[schema::sendID]));
        REQUIRE (phazite::readHeldSend (element, edited.lead).has_value());
        CHECK (phazite::readSendValue (element, edited.lead) == *phazite::readHeldSend (element, edited.lead));
        CHECK (phazite::isSendWrittenAsHeld (element));
    }

    CHECK (ids.size() == 7);

    // Saved, and opened and saved again, twice: the same text each time.
    REQUIRE (project->save().wasOk());
    const auto file = project->getFile();
    project = nullptr;
    const auto saved = file.loadFileAsString();

    for (int opening = 0; opening < 2; ++opening)
    {
        juce::String error;
        const auto reopened = phazite::Project::open (file, false, error);
        REQUIRE (reopened != nullptr);
        checkSong (reopened->getSong());
        REQUIRE (reopened->save().wasOk());
        CHECK (file.loadFileAsString() == saved);
    }
}

TEST_CASE ("A send's level is kept by one rule, set by its knob or read from a file: in ten-thousandths, none written where it "
           "rounds to 0")
{
    // The setter (Mixer.cpp: setSendLevel()) and the as-held reader (SendsValue.h: readHeldSend(), which the loader, the
    // versions' pass and a merge's choice read through) keep a level alike (SendsValue.h: keepSendLevel()).
    Edited edited;
    auto& song = *phazite::findSong (edited.s.context);
    phazite::TrackID verb;
    phazite::DeviceID send;

    {
        const phazite::UndoStep step (song, "Add Send");
        verb = phazite::test::addTrackNamed (song, "Verb");
        send = phazite::addSend (song, edited.lead, verb, false);
    }

    REQUIRE (send.isValid());
    const auto findIn = [] (const juce::ValueTree& whole, std::uint64_t id)
    {
        for (const auto& each : findAll (whole, schema::SEND))
            if (phazite::readID (each[schema::sendID]) == id)
                return each;

        return juce::ValueTree();
    };

    // Set by its knob, each written as the whole song holds it.
    // The last two a ten-thousandth and a half as a double, a little less as the float the song holds.
    const std::vector<std::pair<const char*, float>> levels { { "-0.00004", -0.00004f },
                                                              { "0.00004", 0.00004f },
                                                              { "-12.34565", -12.34565f },
                                                              { "0.00005", 0.00005f },
                                                              { "1.23455", 1.23455f } };
    std::vector<juce::ValueTree> set;

    for (const auto& level : levels)
    {
        {
            const phazite::UndoStep step (song, "Change Send Level");
            phazite::setSendLevel (song, send, level.second);
        }

        set.push_back (findIn (phazite::test::copyWholeSong (song), send.getRaw()).createCopy());
        REQUIRE (set.back().isValid());
    }

    std::vector<phazite::TrackID> others; // one for each send of the file's: a channel sends once to another

    {
        const phazite::UndoStep step (song, "Add Tracks");

        for (size_t i = 0; i < levels.size(); ++i)
            others.push_back (phazite::test::addTrackNamed (song, "Verb " + juce::String (i)));
    }

    REQUIRE (edited.s.getProject().save().wasOk());

    // Read from a file, each a send of its own.
    auto project = edited.open (
        [&] (juce::XmlElement& file)
        {
            auto* lead = Edited::findTrack (file, "Lead");

            for (size_t i = 0; i < levels.size(); ++i)
            {
                auto* element = lead->createNewChildElement ("SEND");
                element->setAttribute ("id", (int) (880201 + i));
                element->setAttribute ("to", juce::String ((juce::int64) others[i].getRaw()));
                element->setAttribute ("level", levels[i].first);
            }
        });

    REQUIRE (project != nullptr);
    const auto whole = phazite::test::copyWholeSong (project->getSong());

    for (size_t i = 0; i < levels.size(); ++i)
    {
        INFO (std::string (levels[i].first));
        const auto read = findIn (whole, (std::uint64_t) (880201 + i));
        REQUIRE (read.isValid());
        CHECK (read.hasProperty (schema::sendLevel) == set[i].hasProperty (schema::sendLevel));
        CHECK (phazite::writeValue (read[schema::sendLevel]) == phazite::writeValue (set[i][schema::sendLevel]));
    }

    CHECK_FALSE (set[0].hasProperty (schema::sendLevel)); // -0.00004 is 0
    CHECK_FALSE (set[1].hasProperty (schema::sendLevel)); // 0.00004 is 0
    CHECK (phazite::writeValue (set[2][schema::sendLevel]) == "-12.3456");
    CHECK_FALSE (set[3].hasProperty (schema::sendLevel)); // 0.00005 as a float is less: 0
    CHECK (phazite::writeValue (set[4][schema::sendLevel]) == "1.2345");
}

TEST_CASE ("A track preset's volume beyond any fader's loads at the top of its range, and its sounds that aren't audio files stay out")
{
    TestSong s;
    TemporaryFolder temporary;
    auto& song = *phazite::findSong (s.context);
    const auto track = s.addTrack ("Keys");
    s.setInstrument (track, phazite::devices::DrumSampler::typeID);
    auto preset = phazite::makeTrackPreset (song, track);
    const auto saved = preset["track"];
    REQUIRE (saved.isObject());
    saved.getDynamicObject()->setProperty ("volume", 150.0);

    // A pad that names a file that isn't audio (copied into the project, it would go wherever the project goes), and one
    // on the network (which Windows would connect to as it looks).
    const auto secret = temporary.folder.getChildFile ("secret.txt");
    REQUIRE (secret.replaceWithText ("not a sound"));
    auto sounds = juce::var (new juce::DynamicObject());
    sounds.getDynamicObject()->setProperty ("pad36SoundFile", secret.getFullPathName());
    sounds.getDynamicObject()->setProperty ("pad38SoundFile", "\\\\fuzz.invalid\\share\\Snare.wav");
    REQUIRE (saved["instrument"].isObject());
    saved["instrument"].getDynamicObject()->setProperty ("sounds", sounds);

    const auto file = temporary.folder.getChildFile ("Loud.phazitepreset");
    REQUIRE (phazite::writePreset (preset, file));
    REQUIRE (phazite::loadPreset (s.context, file, track));

    const auto added = phazite::getTrackIDs (song).back();
    CHECK (phazite::getChannelVolume (song, added) == doctest::Approx (phazite::highestVolume));
    CHECK (s.getProject().getAudioFolder().findChildFiles (juce::File::findFiles, true, "*.txt").isEmpty());
    checkSong (song);
}

TEST_CASE ("A DAWproject whose files share their compressed bytes unpacks no more than an archive of its size can hold")
{
    TemporaryFolder temporary;

    // Phazite's own project.xml of a song with an audio clip, its clip there ten times, each of a file of its own name.
    juce::String project;
    juce::StringArray names;

    {
        TestSong s;
        const auto drums = s.addTrack ("Drums");
        s.addAudioClip (drums, writeSound (s.getSoundsFolder().getChildFile ("Loop.wav"), 0.25), 0.0);
        auto content = phazite::describeDawProject (*phazite::findSong (s.context), "Sharing", {});
        content.bounces.clear();
        juce::XmlElement* clip = nullptr;
        const std::function<void (juce::XmlElement&)> find = [&] (juce::XmlElement& element)
        {
            for (auto* child : element.getChildIterator())
            {
                if (child->hasTagName ("Clip") && child->getChildByName ("Audio") != nullptr)
                    clip = child;

                find (*child);
            }
        };

        find (*content.project);
        REQUIRE (clip != nullptr);
        auto* clips = content.project->findParentElementOf (clip);

        for (int i = 0; i < 10; ++i)
        {
            names.add ("audio/Zeros" + juce::String (i) + ".wav");
            auto* copy = i == 0 ? clip : new juce::XmlElement (*clip);
            copy->getChildByName ("Audio")->getChildByName ("File")->setAttribute ("path", names[i]);

            if (i > 0)
                clips->addChildElement (copy);
        }

        project = content.project->toString();
    }

    // The zip by hand: project.xml stored, then one entry of 16 MB of zeros, deflated, whose bytes every file's entry names.
    constexpr juce::int64 sharedSize = 16 << 20;
    constexpr int dosDate = ((2026 - 1980) << 25) | (1 << 21) | (1 << 16); // 1 January 2026, at midnight
    juce::MemoryOutputStream zip, central;
    int entries = 0;

    const auto writeName = [] (juce::OutputStream& out, const juce::String& name)
    { out.write (name.toRawUTF8(), name.getNumBytesAsUTF8()); };

    const auto writeLocal = [&] (const juce::String& name, const void* data, size_t size, int method, juce::int64 uncompressed)
    {
        const auto offset = (int) zip.getPosition();
        zip.writeInt (0x04034b50);
        zip.writeShort (20);
        zip.writeShort (0);
        zip.writeShort ((short) method);
        zip.writeInt (dosDate);
        zip.writeInt (0); // the checksum, which no reader here checks
        zip.writeInt ((int) size);
        zip.writeInt ((int) uncompressed);
        zip.writeShort ((short) name.getNumBytesAsUTF8());
        zip.writeShort (0);
        writeName (zip, name);
        zip.write (data, size);
        return offset;
    };

    const auto writeCentral = [&] (const juce::String& name, int offset, int method, juce::int64 compressed, juce::int64 uncompressed)
    {
        central.writeInt (0x02014b50);
        central.writeShort (20);
        central.writeShort (20);
        central.writeShort (0);
        central.writeShort ((short) method);
        central.writeInt (dosDate);
        central.writeInt (0);
        central.writeInt ((int) compressed);
        central.writeInt ((int) uncompressed);
        central.writeShort ((short) name.getNumBytesAsUTF8());
        central.writeShort (0);
        central.writeShort (0);
        central.writeShort (0);
        central.writeShort (0);
        central.writeInt (0);
        central.writeInt (offset);
        writeName (central, name);
        ++entries;
    };

    const auto text = project.toStdString();
    writeCentral ("project.xml", writeLocal ("project.xml", text.data(), text.size(), 0, (juce::int64) text.size()), 0,
                  (juce::int64) text.size(), (juce::int64) text.size());

    juce::MemoryOutputStream deflated;

    {
        juce::GZIPCompressorOutputStream compressor (deflated, 9, juce::GZIPCompressorOutputStream::windowBitsRaw);
        const juce::HeapBlock<char> zeros ((size_t) (1 << 20), true);

        for (juce::int64 written = 0; written < sharedSize; written += 1 << 20)
            compressor.write (zeros, (size_t) (1 << 20));
    }

    const auto shared = writeLocal (names[0], deflated.getData(), deflated.getDataSize(), 8, sharedSize);

    for (const auto& name : names)
        writeCentral (name, shared, 8, (juce::int64) deflated.getDataSize(), sharedSize);

    const auto centralStart = (int) zip.getPosition();
    zip.write (central.getData(), central.getDataSize());
    zip.writeInt (0x06054b50);
    zip.writeShort (0);
    zip.writeShort (0);
    zip.writeShort ((short) entries);
    zip.writeShort ((short) entries);
    zip.writeInt ((int) central.getDataSize());
    zip.writeInt (centralStart);
    zip.writeShort (0);
    const auto file = temporary.folder.getChildFile ("Sharing.dawproject");
    REQUIRE (file.replaceWithData (zip.getData(), zip.getDataSize()));
    REQUIRE (file.getSize() * 1100 < 10 * sharedSize); // what it would unpack to is far past what it can hold

    // Taken into a new song: the files come out as far as the archive can hold them, and no further.
    const auto read = phazite::readDawProject (file);
    REQUIRE (read.project != nullptr);
    const auto into = temporary.folder.getChildFile ("Imported").getChildFile ("Imported.phazite");
    REQUIRE (into.getParentDirectory().createDirectory());
    auto song = phazite::createSong (into);
    const auto said = phazite::takeDawProject (*song, read);
    juce::int64 unpacked = 0;

    for (const auto& audio : into.getSiblingFile ("Audio").findChildFiles (juce::File::findFiles, true))
    {
        CHECK (audio.getSize() == sharedSize); // whole, and none left empty where one was refused
        unpacked += audio.getSize();
    }

    CHECK (unpacked <= phazite::getUnpackLimit (file));
    CHECK (unpacked >= 3 * sharedSize); // the first files, whole, until the limit
    CHECK (said.joinIntoString ("\n").contains ("audio clips whose files aren't in it"));
    checkSong (*song);
}

//==============================================================================
// Projects Phazite saved itself open as they were saved: makeConsistent() repairs only what no Phazite writes.

namespace
{
// A track's audio clip, as the song keeps it (its file by its path: Schema.h, clipFile); one of no clip's, without a file,
// for a track without one.
phazite::ClipValue findAudioClip (const phazite::Song& song, phazite::TrackID track)
{
    for (const auto& clip : phazite::getClipValues (song, track))
        if (clip.isAudio())
            return clip;

    return {};
}

// A track's audio clip given another path for its file, in the song's history.
void setAudioClipFile (phazite::Song& song, phazite::TrackID track, const juce::String& path)
{
    auto clip = findAudioClip (song, track);
    clip.sound.file = path;
    phazite::setClip (song, clip);
}
} // namespace

TEST_CASE ("A sampler's instrument in the pack's form opens as its judge reads it: one that climbs, is empty, or has a drive, a "
           "backslash or another case of \"pack:\" is taken off")
{
    // Saved with an instrument in the pack's form, then opened with each name written in its place, as another program
    // might write it. The pack needn't be here: the loader judges the name by its text alone.
    TestSong s;
    const auto track = s.addTrack ("Piano");
    const auto sampler = s.setInstrument (track, "phaziteSampler");
    REQUIRE (sampler.isValid());
    const juce::String kept = "pack:Phazite Grand Piano/Grand Piano.sfz";
    {
        auto& song = *phazite::findSong (s.context);
        const phazite::UndoStep step (song, "Name the Piano");
        phazite::setDeviceSound (song, sampler, schema::samplerInstrument, kept);
    }
    REQUIRE (s.getProject().save().wasOk());

    TemporaryFolder temporary;
    const auto file = temporary.folder.getChildFile ("Edited").getChildFile ("Edited.phazite");
    REQUIRE (file.getParentDirectory().createDirectory());

    const auto openWith = [&] (const juce::String& name) -> juce::String
    {
        auto xml = juce::parseXML (s.getProject().getFile());
        REQUIRE (xml != nullptr);
        auto named = 0;
        const std::function<void (juce::XmlElement&)> rename = [&] (juce::XmlElement& element)
        {
            if (element.hasTagName ("SOUNDS") && element.getStringAttribute ("instrument") == kept)
            {
                element.setAttribute ("instrument", name);
                ++named;
            }

            for (auto* child : element.getChildIterator())
                rename (*child);
        };
        rename (*xml);
        REQUIRE (named == 1);
        REQUIRE (file.replaceWithText (xml->toString()));

        juce::String error;
        const auto project = phazite::Project::open (file, false, error);
        REQUIRE (project != nullptr);
        checkSong (project->getSong());
        const auto* device = phazite::findDevice (project->getSong(), sampler);
        REQUIRE (device != nullptr);
        return phazite::getDeviceSound (*device, schema::samplerInstrument);
    };

    for (const juce::String& name : { kept, juce::String ("pack:Phazite Grand Piano/Keys/Soft Piano.sfz") })
    {
        INFO (name.toStdString());
        CHECK (openWith (name) == name);
    }

    // "PACK:" in capitals (or "Pack:") is no pack's form, which is "pack:" alone: refused, as a name in the pack's form the
    // judge refuses is, rather than read as a file in the project's folder, which on Windows names a hidden stream of a
    // file called "PACK", and anywhere is the form mistyped.
    for (const juce::String name : { "pack:Phazite Grand Piano/../Grand Piano.sfz", "pack:../Grand Piano.sfz", "pack:Grand Piano.sfz",
                                     "pack:", "pack:.sfz", "pack:/Phazite Grand Piano/Grand Piano.sfz",
                                     "pack:Phazite Grand Piano//Grand Piano.sfz", "pack:C:/Packs/Phazite Grand Piano/Grand Piano.sfz",
                                     "pack:Phazite Grand Piano\\Grand Piano.sfz", "pack:\\\\server\\share\\Grand Piano.sfz",
                                     "PACK:Phazite Grand Piano/Grand Piano.sfz", "Pack:Phazite Grand Piano/Grand Piano.sfz" })
    {
        INFO (name.toStdString());
        CHECK (openWith (name).isEmpty());
    }
}

TEST_CASE ("A sound file's name with a ':' in it, which Linux allows, opens as it was saved")
{
    TestSong s;
    const auto track = s.addTrack ("Loop");
    s.addAudioClip (track, writeSound (s.getSoundsFolder().getChildFile ("Loop.wav"), 0.25), 0.0);
    setAudioClipFile (*phazite::findSong (s.context), track, "Audio/Loop 1:2.wav");
    s.reopen();
    CHECK (findAudioClip (*phazite::findSong (s.context), track).sound.file == "Audio/Loop 1:2.wav");
}

TEST_CASE ("A full path Phazite keeps where it couldn't copy a sound in opens as it was saved, its name whatever it is")
{
    // As copyIntoProject() leaves an audio clip's file when the copy fails, and as Swap saved with Save a Copy leaves a pad's.
    TestSong s;
    const auto track = s.addTrack ("Loop");
    s.addAudioClip (track, writeSound (s.getSoundsFolder().getChildFile ("Loop.wav"), 0.25), 0.0);
    const auto outside = writeSound (s.getSoundsFolder().getChildFile ("Kick #1, @home; take.wav"), 0.25).getFullPathName();
    setAudioClipFile (*phazite::findSong (s.context), track, outside);
    s.reopen();
    auto& song = *phazite::findSong (s.context);
    const auto clip = findAudioClip (song, track);
    CHECK (clip.sound.file == outside);
    CHECK (phazite::findProjectFile (song, clip.sound.file).existsAsFile());
}

TEST_CASE ("A file on a network share is looked for in the Audio folder by its own name, whatever it holds")
{
    Edited edited;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            Edited::findTrack (song, "Audio")
                ->getChildByName ("CLIP")
                ->setAttribute ("file", "\\\\fuzz.invalid\\share\\Kick #1, @home; take.wav");
        });
    REQUIRE (project != nullptr);
    CHECK (findAudioClip (project->getSong(), edited.audio).sound.file == "Audio/Kick #1, @home; take.wav");
}

TEST_CASE ("Notes a tempo change made shorter than the shortest a note is drawn open as long as they were saved")
{
    // With Patterns Follow Tempo off, a slower tempo leaves the notes at their times: a 64th note becomes a 128th.
    TestSong s;
    auto& song = *phazite::findSong (s.context);
    const auto track = s.addTrack ("Hats");
    const auto clip = s.addMidiClip (track, 0.0, 4.0);
    s.addNote (clip, 42, 0.0, 1.0 / 64.0);
    phazite::togglePatternsFollowTempo (song);
    REQUIRE_FALSE (phazite::doPatternsFollowTempo (song));
    s.setTempo (60.0);
    const auto note = phazite::copyWholeClip (song, clip).getChildWithName (schema::NOTE);
    const auto length = (double) note[schema::noteLength];
    REQUIRE (length < 1.0 / 64.0);

    s.reopen();
    const auto& reopenedSong = *phazite::findSong (s.context);
    const auto reopened = phazite::copyWholeClip (reopenedSong, clip).getChildWithName (schema::NOTE);
    CHECK ((double) reopened[schema::noteLength] == doctest::Approx (length));
}

TEST_CASE ("A chain's crossover's automation stays while its container isn't split into bands")
{
    TestSong s;
    auto& song = *phazite::findSong (s.context);
    const auto track = s.addTrack ("Bus");
    const auto container = phazite::addContainer (song, track);
    REQUIRE (container.isValid());
    const auto second = phazite::addChain (song, container);
    phazite::setContainerSplit (song, container, phazite::ContainerSplit::bands);
    const phazite::ParameterRef crossover { second, schema::crossoverParameter };
    s.addAutomation (crossover, { { at (0.0), 500.0f }, { at (4.0), 2000.0f } });
    phazite::setContainerSplit (song, container, phazite::ContainerSplit::layers);
    REQUIRE (phazite::getPoints (song, crossover).size() == 2);

    s.reopen();
    CHECK (phazite::getPoints (*phazite::findSong (s.context), crossover).size() == 2);
}

TEST_CASE ("Elements and properties Phazite doesn't know stay where they are, as they are, and are saved again, but at the song's root, "
           "on a track and in a clip's notes")
{
    Edited edited;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            auto* future = song.createNewChildElement ("FUTURE");
            future->setAttribute ("kept", "yes");
            future->createNewChildElement ("TRACK")->setAttribute ("id", Edited::findTrack (song, "Lead")->getStringAttribute ("id"));
            future->createNewChildElement ("NOTE")->setAttribute ("pitch", "500");
            auto* lead = Edited::findTrack (song, "Lead");
            lead->setAttribute ("laterProperty", "1");
            lead->createNewChildElement ("TOOLDATA")->setAttribute ("by", "another tool");
            lead->getChildByName ("CLIP")->getChildByName ("NOTE")->createNewChildElement ("EXPRESSION")->setAttribute ("x", "2");
        });
    REQUIRE (project != nullptr);
    REQUIRE (project->save().wasOk());
    const auto saved = juce::parseXML (project->getFile());
    REQUIRE (saved != nullptr);

    // At the song's root, what Phazite doesn't know goes as the song opens, with everything in it (the song holds its root's own
    // as values, and nothing else of it: SongOwnArea.h).
    CHECK (saved->getChildByName ("FUTURE") == nullptr);
    // And a track's: what Phazite doesn't know on a TRACK (or the MASTER) isn't kept, as a track is a value beside the song's
    // tree, which holds its own fields alone (named, roadmap step S5.20, the tracks' switch: docs/project-format.md); nor a
    // note's and a controller's value: what Phazite doesn't know on a NOTE or a CONTROL isn't kept, as a clip's notes are
    // values beside the song's tree.
    const auto* lead = Edited::findTrack (*saved, "Lead");
    REQUIRE (lead != nullptr);
    CHECK_FALSE (lead->hasAttribute ("laterProperty"));
    CHECK (lead->getChildByName ("TOOLDATA") == nullptr);
    CHECK (lead->getChildByName ("CLIP")->getChildByName ("NOTE")->getChildByName ("EXPRESSION") == nullptr);
}

TEST_CASE ("A DAWproject's project.xml with a byte order mark and no XML declaration is read")
{
    TemporaryFolder temporary;
    juce::String text;

    {
        TestSong s;
        const auto lead = s.addTrack ("Lead");
        s.addNote (s.addMidiClip (lead, 0.0, 4.0), 60, 0.0, 1.0);
        auto content = phazite::describeDawProject (*phazite::findSong (s.context), "Marked", {});
        content.bounces.clear();
        text = content.project->toString (juce::XmlElement::TextFormat().withoutHeader());
    }

    const auto file = temporary.folder.getChildFile ("Marked.dawproject");

    {
        juce::MemoryOutputStream xml;
        xml.write ("\xef\xbb\xbf", 3); // UTF-8's byte order mark
        xml << text;
        juce::ZipFile::Builder builder;
        builder.addEntry (std::make_unique<juce::MemoryInputStream> (xml.getMemoryBlock(), true), 0, "project.xml",
                          juce::Time (2026, 0, 1, 0, 0));
        juce::FileOutputStream out (file);
        REQUIRE (builder.writeToStream (out, nullptr));
    }

    const auto read = phazite::readDawProject (file);
    CHECK (read.project != nullptr);
}

TEST_CASE ("A MIDI link to what the song hasn't, a controller's or a parameter's second link, and a controller out of range go as the "
           "song opens")
{
    Edited edited;

    // Two links, a device's parameter's and a fader's, saved.
    {
        auto& song = *phazite::findSong (edited.s.context);
        const phazite::UndoStep step (song, "Link MIDI Controllers");
        phazite::linkMidiController (song, { 1, 21 }, { edited.synth, "cutoff" });
        phazite::linkMidiController (song, { 2, 7 }, edited.s.getVolumeParameter (edited.lead));
    }

    REQUIRE (edited.s.getProject().save().wasOk());
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            auto* links = song.getChildByName ("MIDILINKS");
            REQUIRE (links != nullptr);
            REQUIRE (links->getNumChildElements() == 2);
            const auto* first = links->getChildElement (0);
            auto* second = links->getChildElement (1);

            auto* gone = new juce::XmlElement (*first); // a link of a device the song hasn't
            gone->setAttribute ("device", "777777");
            gone->setAttribute ("number", "50");

            auto* sameController = new juce::XmlElement (*second); // the first's controller, another parameter
            sameController->setAttribute ("channel", first->getStringAttribute ("channel"));
            sameController->setAttribute ("number", first->getStringAttribute ("number"));

            auto* sameParameter = new juce::XmlElement (*first); // the first's parameter, another controller
            sameParameter->setAttribute ("number", "60");

            for (auto* added : { gone, sameController, sameParameter })
                links->addChildElement (added);

            // No controller a link takes: brought within range, it would be another controller (16 and 119).
            second->setAttribute ("channel", "40");
            second->setAttribute ("number", "125");
        });
    REQUIRE (project != nullptr);
    const auto links = phazite::getMidiLinksValue (project->getSong()).links;
    REQUIRE (links.size() == 1);
    CHECK (links[0].channel == 1);
    CHECK (links[0].number == 21);
    CHECK (links[0].parameter == "cutoff");
}

TEST_CASE ("Damaged sections open as a whole value, each section as its description reads it, saved and opened again the same file")
{
    // The song takes in its file's sections as it opens (SongState.h, readSongElements(): SectionsValue.h, readHeldSections()):
    // numbers written as text, an ID as text, what Phazite doesn't know on the SECTIONS and a section, a child of another type, a
    // section without a length (four beats, its description's fallback), an energy beyond its range, a colour written empty, two
    // at one start (in the file's order), two of one ID and one without an ID (each kept, given an ID of its own), and an empty
    // SECTIONS. Each opens holding together (the check, in Edited::open()), holds what its description reads, in the file's
    // order, each section with an ID of its own, and is the same once saved and opened again, its SECTIONS written without what
    // Phazite doesn't know, and the same file saved twice. An empty SECTIONS stays one.
    struct Case
    {
        const char* about;
        const char* sections;
        std::vector<juce::String> expected;
    };

    // The sections' IDs, each once and none 0: every section opens with an ID of its own (the loader gives one where its file
    // names none, or one another section holds: SongLoader.cpp, keepIDs()).
    const auto idsOf = [] (const phazite::Song& song)
    {
        std::set<std::uint64_t> ids;

        for (const auto& section : phazite::getSectionsValue (song).sections)
            if (section.id.getRaw() != 0)
                ids.insert (section.id.getRaw());

        return ids;
    };

    const auto describe = [] (const phazite::Song& song)
    {
        std::vector<juce::String> lines;

        if (! phazite::test::copyWholeSong (song).getChildWithName (schema::SECTIONS).isValid())
            return lines;

        lines.push_back ("sections");

        for (const auto& section : phazite::getSectionsValue (song).sections)
            lines.push_back (section.name + " " + juce::String (section.start.inBeats(), 3) + " "
                             + juce::String (section.length.inBeats(), 3) + " " + juce::String (section.energy, 2) + " "
                             + (section.colour.has_value() ? "\"" + juce::String (phazite::getTrackColourWord (*section.colour)) + "\""
                                                           : juce::String ("none")));

        return lines;
    };

    const Case cases[] = {
        { "numbers as text, and an ID",
          R"(<SECTIONS><SECTION id=" 900001 " start=" 16 " length="8.0" name="Verse" energy="0.25"/></SECTIONS>)",
          { "sections", "Verse 16.000 8.000 0.25 none" } },
        { "what Phazite doesn't know",
          R"(<SECTIONS colour="red"><LINE/><SECTION id="900002" start="0" length="4" name="Intro" shape="round"/></SECTIONS>)",
          { "sections", "Intro 0.000 4.000 0.50 none" } },
        { "no length, an energy beyond its range, a colour written empty (no colour's word: none)",
          R"(<SECTIONS><SECTION id="900003" start="4" name="Short" energy="3" colour=""/></SECTIONS>)",
          { "sections", "Short 4.000 4.000 1.00 none" } },
        { "two at one start, in the file's order",
          R"(<SECTIONS><SECTION id="900005" start="8" length="4" name="Second" colour="skyBlue"/>)"
          R"(<SECTION id="900004" start="8" length="2" name="First"/></SECTIONS>)",
          { "sections", "Second 8.000 4.000 0.50 \"skyBlue\"", "First 8.000 2.000 0.50 none" } },
        { "two of one ID, and one without an ID: each given an ID of its own",
          R"(<SECTIONS><SECTION id="900006" start="0" length="4" name="A"/><SECTION id="900006" start="4" length="4" name="B"/>)"
          R"(<SECTION start="8" length="4" name="C"/><SECTION id="" start="12" length="4" name="D"/></SECTIONS>)",
          { "sections", "A 0.000 4.000 0.50 none", "B 4.000 4.000 0.50 none", "C 8.000 4.000 0.50 none", "D 12.000 4.000 0.50 none" } },
        { "an empty SECTIONS: none", R"(<SECTIONS/>)", {} },
    };

    for (const auto& each : cases)
    {
        INFO (juce::String (each.about));
        Edited edited;
        const auto project = edited.open (
            [&each] (juce::XmlElement& song)
            {
                auto sections = juce::parseXML (juce::String (each.sections));
                REQUIRE (sections != nullptr);
                song.addChildElement (sections.release());
            });
        REQUIRE (project != nullptr);
        CHECK (describe (project->getSong()) == each.expected);
        CHECK (idsOf (project->getSong()).size() == phazite::getSectionsValue (project->getSong()).sections.size());

        const auto sections = phazite::test::copyWholeSong (project->getSong()).getChildWithName (schema::SECTIONS);
        REQUIRE (sections.isValid() == ! each.expected.empty()); // an empty SECTIONS is none
        CHECK (sections.getNumProperties() == 0);

        for (const auto& child : sections)
        {
            CHECK (child.hasType (schema::SECTION));
            CHECK_FALSE (child.hasProperty ("shape"));
        }

        REQUIRE (project->save().wasOk());
        const auto firstSave = edited.file.loadFileAsString();
        juce::String error;
        const auto again = phazite::Project::open (edited.file, false, error);
        REQUIRE_MESSAGE (again != nullptr, error.toStdString());
        checkSong (again->getSong());
        CHECK (describe (again->getSong()) == each.expected);
        CHECK (idsOf (again->getSong()) == idsOf (project->getSong()));
        CHECK (phazite::test::copyWholeSong (again->getSong()).getChildWithName (schema::SECTIONS).isEquivalentTo (sections));
        REQUIRE (again->save().wasOk());
        CHECK (edited.file.loadFileAsString() == firstSave);
    }
}

TEST_CASE ("Damaged MIDI links open as a whole value, each link as its description reads it, saved and opened again the same file")
{
    // The song takes in its file's links as it opens (SongState.h, readSongElements(): MidiLinksValue.h, readHeldMidiLinks()):
    // numbers written as text, or not whole, a device's ID as a number, what Phazite doesn't know on the MIDILINKS and a link, a
    // child of another type, a second link of one parameter (the first stays), a controller's link to what the song hasn't
    // before its link to what it has (which stays), and an empty MIDILINKS. Each opens holding
    // together (the check, in Edited::open()), holds what its description reads, in the file's order, and is the same once saved
    // and opened again, its MIDILINKS written without what Phazite doesn't know, and the same file saved twice. An empty
    // MIDILINKS stays one.
    struct Case
    {
        const char* about;
        const char* links; // "SYNTH" stands for the synth's ID
        std::vector<juce::String> expected;
    };

    const auto describe = [] (const phazite::Song& song)
    {
        std::vector<juce::String> lines;

        if (! phazite::test::copyWholeSong (song).getChildWithName (schema::MIDILINKS).isValid())
            return lines;

        lines.push_back ("links");

        for (const auto& link : phazite::getMidiLinksValue (song).links)
            lines.push_back (juce::String (link.channel) + " " + juce::String (link.number) + " " + link.parameter);

        return lines;
    };

    const Case cases[] = {
        { "numbers as text, and not whole",
          R"(<MIDILINKS><MIDILINK channel=" 2 " number="7.4" device="SYNTH" parameter="cutoff"/></MIDILINKS>)",
          { "links", "2 7 cutoff" } },
        { "what Phazite doesn't know",
          R"(<MIDILINKS colour="red"><LINE/><MIDILINK channel="1" number="21" device="SYNTH" parameter="drive" swing="0.2"/>)"
          R"(</MIDILINKS>)",
          { "links", "1 21 drive" } },
        { "a second link of one parameter, after another of another, in the file's order",
          R"(<MIDILINKS><MIDILINK channel="3" number="3" device="SYNTH" parameter="resonance"/>)"
          R"(<MIDILINK channel="1" number="1" device="SYNTH" parameter="cutoff"/>)"
          R"(<MIDILINK channel="1" number="2" device="SYNTH" parameter="resonance"/></MIDILINKS>)",
          { "links", "3 3 resonance", "1 1 cutoff" } },
        { "a controller's link to a device the song hasn't, before its link to one it has",
          R"(<MIDILINKS><MIDILINK channel="1" number="21" device="777777" parameter="cutoff"/>)"
          R"(<MIDILINK channel="1" number="21" device="SYNTH" parameter="cutoff"/></MIDILINKS>)",
          { "links", "1 21 cutoff" } },
        { "an empty MIDILINKS: none", R"(<MIDILINKS/>)", {} },
    };

    for (const auto& each : cases)
    {
        INFO (juce::String (each.about));
        Edited edited;
        const auto synth = juce::String ((juce::int64) edited.synth.getRaw());
        const auto project = edited.open (
            [&each, &synth] (juce::XmlElement& song)
            {
                auto links = juce::parseXML (juce::String (each.links).replace ("SYNTH", synth));
                REQUIRE (links != nullptr);
                song.addChildElement (links.release());
            });
        REQUIRE (project != nullptr);
        CHECK (describe (project->getSong()) == each.expected);

        const auto links = phazite::test::copyWholeSong (project->getSong()).getChildWithName (schema::MIDILINKS);
        REQUIRE (links.isValid() == ! each.expected.empty()); // an empty MIDILINKS is none
        CHECK (links.getNumProperties() == 0);

        for (const auto& child : links)
        {
            CHECK (child.hasType (schema::MIDILINK));
            CHECK (child.getNumProperties() == 4);
        }

        REQUIRE (project->save().wasOk());
        const auto firstSave = edited.file.loadFileAsString();
        juce::String error;
        const auto again = phazite::Project::open (edited.file, false, error);
        REQUIRE_MESSAGE (again != nullptr, error.toStdString());
        checkSong (again->getSong());
        CHECK (describe (again->getSong()) == each.expected);
        CHECK (phazite::test::copyWholeSong (again->getSong()).getChildWithName (schema::MIDILINKS).isEquivalentTo (links));
        REQUIRE (again->save().wasOk());
        CHECK (edited.file.loadFileAsString() == firstSave);
    }
}

namespace
{
// An alias group of three MIDI clips on the Lead's track, written into a project's file: the Lead's clip (800001, from beat 0)
// given notes 900001 and 900002 and a mod wheel's value besides the note it holds, and two copies of it (800002 at beat 8 and
// 800003 at beat 16), all three in the group 800010. Returns the three, in the song's order.
std::vector<juce::XmlElement*> writeGroupOfThree (juce::XmlElement& song)
{
    auto* lead = Edited::findTrack (song, "Lead");
    auto* clip = lead->getChildByName ("CLIP");
    REQUIRE (clip != nullptr);
    clip->setAttribute ("id", "800001");
    clip->setAttribute ("link", "800010");

    for (const auto& [id, pitch, start] : { std::tuple { "900001", "64", "1" }, std::tuple { "900002", "67", "2" } })
    {
        auto* note = clip->createNewChildElement ("NOTE");
        note->setAttribute ("id", id);
        note->setAttribute ("pitch", pitch);
        note->setAttribute ("start", start);
        note->setAttribute ("length", "0.5");
        note->setAttribute ("velocity", "90");
    }

    auto* control = clip->createNewChildElement ("CONTROL");
    control->setAttribute ("kind", "controller");
    control->setAttribute ("number", "1");
    control->setAttribute ("beat", "0.5");
    control->setAttribute ("value", "40");

    std::vector<juce::XmlElement*> clips { clip };

    for (const auto& [id, start] : { std::pair { "800002", "8" }, std::pair { "800003", "16" } })
    {
        auto* copy = new juce::XmlElement (*clip);
        copy->setAttribute ("id", id);
        copy->setAttribute ("start", start);
        lead->addChildElement (copy);
        clips.push_back (copy);
    }

    return clips;
}

// A clip's NOTE and CONTROL elements, in order.
std::vector<juce::XmlElement*> getEvents (juce::XmlElement& clip)
{
    std::vector<juce::XmlElement*> events;

    for (auto* child : clip.getChildIterator())
        if (child->hasTagName ("NOTE") || child->hasTagName ("CONTROL"))
            events.push_back (child);

    return events;
}

// An opened song's clip by its ID, its alias group (empty for none), and its notes as the model reads them.
// A clip of the song, whole (model/base/internal/WholeState.h): its notes as a save writes them.
juce::ValueTree findClipByID (const phazite::Song& song, std::uint64_t id)
{
    return phazite::copyWholeClip (song, phazite::ClipID::fromRaw (id));
}

juce::String getLink (const phazite::Song& song, std::uint64_t id)
{
    const auto clip = findClipByID (song, id);
    REQUIRE (clip.isValid());
    return clip[schema::clipLink].toString();
}

juce::String describeNotesOf (const phazite::Song& song, std::uint64_t id)
{
    return describeClipNotes (song, phazite::ClipID::fromRaw (id));
}
} // namespace

TEST_CASE ("A clip alone in its alias group opens without its link")
{
    Edited edited;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            auto* clip = Edited::findTrack (song, "Lead")->getChildByName ("CLIP");
            REQUIRE (clip != nullptr);
            clip->setAttribute ("id", "800001");
            clip->setAttribute ("link", "800010");
        });
    REQUIRE (project != nullptr);
    CHECK (getLink (project->getSong(), 800001).isEmpty());
    CHECK (phazite::getClipNotes (project->getSong(), phazite::ClipID::fromRaw (800001)).size() == 1);
}

TEST_CASE ("A clip of an alias group whose notes or values differ from the group's first clip's opens as a clip of its own, its "
           "notes kept")
{
    // Three clips of a group; the one that differs, by a note's value, a note more, the notes' order or a controller's value,
    // made a clip of its own, holding what it held; the other two still a group, under its link. With the first clip the one
    // that differs, the other two, which hold the same as each other, each differ from it: all three of their own.
    struct Difference
    {
        const char* what;
        std::function<void (juce::XmlElement& clip)> make;
        size_t notes; // the clip that differs holds as many
    };

    const std::vector<Difference> differences {
        { "a note's value", [] (juce::XmlElement& clip) { getEvents (clip)[1]->setAttribute ("velocity", "91"); }, 3 },
        { "a note more",
          [] (juce::XmlElement& clip)
          {
              auto* note = new juce::XmlElement (*getEvents (clip)[1]);
              note->setAttribute ("id", "900003");
              clip.addChildElement (note);
          },
          4 },
        { "the notes' order",
          [] (juce::XmlElement& clip)
          {
              auto* first = getEvents (clip)[0];
              clip.removeChildElement (first, false);
              clip.addChildElement (first);
          },
          3 },
        { "a controller's value", [] (juce::XmlElement& clip) { getEvents (clip)[3]->setAttribute ("value", "41"); }, 3 },
    };

    for (const auto& difference : differences)
    {
        for (const auto differing : { 1, 0 })
        {
            INFO (difference.what << ", in the group's " << (differing == 0 ? "first" : "second") << " clip");
            Edited edited;
            const auto project = edited.open (
                [&] (juce::XmlElement& song)
                {
                    auto clips = writeGroupOfThree (song);
                    REQUIRE (getEvents (*clips[0]).size() == 4);
                    difference.make (*clips[(size_t) differing]);
                });
            REQUIRE (project != nullptr);
            const auto& song = project->getSong();
            const std::uint64_t odd = differing == 0 ? 800001 : 800002;
            CHECK (getLink (song, odd).isEmpty());

            if (differing == 0)
            {
                CHECK (getLink (song, 800002).isEmpty());
                CHECK (getLink (song, 800003).isEmpty());
            }
            else
            {
                CHECK (getLink (song, 800001) == "800010");
                CHECK (getLink (song, 800003) == "800010");
                CHECK (describeNotesOf (song, 800001) == describeNotesOf (song, 800003));
            }

            CHECK (phazite::getClipNotes (song, phazite::ClipID::fromRaw (odd)).size() == difference.notes); // its notes kept
        }
    }
}

TEST_CASE ("An audio clip and MIDI clips under one link open with the audio clip on its own")
{
    // The Lead's two MIDI clips of a group, and the Audio track's clip, after them in the song's order, under the same link:
    // the audio clip loses it, the MIDI clips stay a group. And an audio clip and one MIDI clip: neither keeps it.
    for (const auto midiClips : { 2, 1 })
    {
        INFO (midiClips << " MIDI clips");
        Edited edited;
        std::uint64_t audioID = 0;
        const auto project = edited.open (
            [&] (juce::XmlElement& song)
            {
                auto clips = writeGroupOfThree (song);

                for (auto i = (int) clips.size(); --i >= midiClips;)
                    Edited::findTrack (song, "Lead")->removeChildElement (clips[(size_t) i], true);

                auto* audio = Edited::findTrack (song, "Audio")->getChildByName ("CLIP");
                REQUIRE (audio != nullptr);
                audio->setAttribute ("link", "800010");
                audioID = (std::uint64_t) audio->getStringAttribute ("id").getLargeIntValue();
            });
        REQUIRE (project != nullptr);
        const auto& song = project->getSong();
        CHECK (getLink (song, audioID).isEmpty());
        CHECK (getLink (song, 800001) == (midiClips == 2 ? "800010" : ""));

        if (midiClips == 2)
            CHECK (getLink (song, 800002) == "800010");
    }
}

TEST_CASE ("An alias group that holds together opens as it was written, with its IDs, and an edit through one clip reaches all")
{
    Edited edited;
    const auto project = edited.open ([] (juce::XmlElement& song) { writeGroupOfThree (song); });
    REQUIRE (project != nullptr);
    auto& song = project->getSong();

    for (const auto id : { std::uint64_t { 800001 }, std::uint64_t { 800002 }, std::uint64_t { 800003 } })
    {
        INFO ("clip " << id);
        CHECK (getLink (song, id) == "800010");
        CHECK (describeNotesOf (song, id) == describeNotesOf (song, 800001));
        std::vector<juce::String> ids;

        for (const auto& child : findClipByID (song, id))
            if (child.hasType (schema::NOTE))
                ids.push_back (child[schema::noteID].toString());

        REQUIRE (ids.size() == 3);
        CHECK (ids[1] == "900001");
        CHECK (ids[2] == "900002");
    }

    const auto notes = phazite::getClipNotes (song, phazite::ClipID::fromRaw (800003));
    REQUIRE (notes.size() == 3);
    phazite::setNoteVelocities (song, { notes[1].getRef() }, 30);
    CHECK (describeNotesOf (song, 800001) == describeNotesOf (song, 800003));
    CHECK (phazite::getNoteData (song, phazite::NoteRef { phazite::ClipID::fromRaw (800002), notes[1].id })->velocity == 30);
    checkSong (song);
}

TEST_CASE ("An alias group whose notes' IDs are given anew as it opens stays a group, each note given the same new ID in every "
           "clip")
{
    // Three clips of a group, the same in the file, whose notes' IDs the loader gives anew in each clip (SongLoader.cpp: keepIDs()):
    // a note's given the same new ID in each, by its place and old ID, so that the group holds together. With one clip whose
    // note's pitch differs too: that one alone made a clip of its own.
    struct Wrong
    {
        const char* what;
        std::function<void (juce::XmlElement& clip)> make;
    };

    const std::vector<Wrong> wrongs {
        { "an ID of 0", [] (juce::XmlElement& clip) { getEvents (clip)[1]->setAttribute ("id", "0"); } },
        { "an ID at maxID",
          [] (juce::XmlElement& clip) { getEvents (clip)[1]->setAttribute ("id", juce::String ((juce::uint64) schema::maxID)); } },
        { "an ID twice in the clip", [] (juce::XmlElement& clip) { getEvents (clip)[2]->setAttribute ("id", "900001"); } },
    };

    for (const auto& wrong : wrongs)
    {
        for (const auto oneDiffers : { false, true })
        {
            INFO (wrong.what << (oneDiffers ? ", the second clip's first note's pitch differing" : ""));
            Edited edited;
            const auto project = edited.open (
                [&] (juce::XmlElement& song)
                {
                    const auto clips = writeGroupOfThree (song);

                    for (auto* clip : clips)
                        wrong.make (*clip);

                    if (oneDiffers)
                        getEvents (*clips[1])[0]->setAttribute ("pitch", "61");
                });
            REQUIRE (project != nullptr);
            const auto& song = project->getSong();

            // Each clip's notes' IDs, in order: each one of the song's own.
            const auto getNoteIDs = [&song] (std::uint64_t clip)
            {
                std::vector<std::uint64_t> ids;
                std::set<std::uint64_t> seen;

                for (const auto& child : findClipByID (song, clip))
                {
                    if (! child.hasType (schema::NOTE))
                        continue;

                    const auto id = phazite::readID (child[schema::noteID]);
                    CHECK (id != 0);
                    CHECK (id < schema::maxID);
                    CHECK (seen.insert (id).second);
                    ids.push_back (id);
                }

                CHECK (ids.size() == 3);
                return ids;
            };

            const auto first = getNoteIDs (800001);
            CHECK (getLink (song, 800001) == "800010");
            CHECK (getLink (song, 800003) == "800010");
            CHECK (getNoteIDs (800003) == first);
            CHECK (describeNotesOf (song, 800003) == describeNotesOf (song, 800001));

            if (oneDiffers)
            {
                CHECK (getLink (song, 800002).isEmpty());
                getNoteIDs (800002);
            }
            else
            {
                CHECK (getLink (song, 800002) == "800010");
                CHECK (getNoteIDs (800002) == first);
                CHECK (describeNotesOf (song, 800002) == describeNotesOf (song, 800001));
            }

            checkSong (song);
        }
    }
}

namespace
{
// An alias group of three audio clips on the Audio track, written into a project's file: the track's clip (800101, from beat
// 4) following the tempo, played at 120 BPM, pitched 2 semitones up and with two warp markers, and two copies of it (800102
// at beat 8 and 800103 at beat 16), all three in the group 800110. Returns the three, in the song's order.
std::vector<juce::XmlElement*> writeAudioGroupOfThree (juce::XmlElement& song)
{
    auto* audio = Edited::findTrack (song, "Audio");
    auto* clip = audio->getChildByName ("CLIP");
    REQUIRE (clip != nullptr);
    clip->setAttribute ("id", "800101");
    clip->setAttribute ("link", "800110");
    clip->setAttribute ("tempo", "120");
    clip->setAttribute ("pitch", "2");

    for (const auto& [time, playsAt] : { std::pair { "0", "0" }, std::pair { "0.125", "0.15" } })
    {
        auto* marker = clip->createNewChildElement ("WARP");
        marker->setAttribute ("time", time);
        marker->setAttribute ("playsAt", playsAt);
    }

    std::vector<juce::XmlElement*> clips { clip };

    for (const auto& [id, start] : { std::pair { "800102", "8" }, std::pair { "800103", "16" } })
    {
        auto* copy = new juce::XmlElement (*clip);
        copy->setAttribute ("id", id);
        copy->setAttribute ("start", start);
        audio->addChildElement (copy);
        clips.push_back (copy);
    }

    return clips;
}

// A clip's WARP elements, in order.
std::vector<juce::XmlElement*> getMarkers (juce::XmlElement& clip)
{
    std::vector<juce::XmlElement*> markers;

    for (auto* child : clip.getChildIterator())
        if (child->hasTagName ("WARP"))
            markers.push_back (child);

    return markers;
}

// What an opened song's audio clip shares with the others of its group, as the model reads it: its tempo, pitch and
// direction, and its warp markers in their order, each a time of the file with where it plays straight.
juce::String describeSoundOf (const phazite::Song& song, std::uint64_t id)
{
    const auto clip = phazite::ClipID::fromRaw (id);
    juce::StringArray markers;

    for (const auto& child : findClipByID (song, id))
        if (child.hasType (schema::WARP))
            markers.add (juce::String ((double) child[schema::warpTime], 3) + ":" + juce::String ((double) child[schema::warpPlaysAt], 3));

    return "tempo " + juce::String (phazite::getClipTempo (song, clip), 1) + ", pitch "
           + juce::String ((double) phazite::getClipPitch (song, clip), 1)
           + (phazite::isClipReversed (song, clip) ? ", backwards" : ", forwards") + ", markers " + markers.joinIntoString (" ");
}
} // namespace

TEST_CASE ("An audio clip of an alias group whose tempo, pitch, direction or warp markers differ from the group's first clip's "
           "opens as a clip of its own, playing as it was written")
{
    // Three audio clips of a group; the one that differs, by each value the group's audio clips share in turn and by its
    // warp markers, made a clip of its own, playing as it was written; the other two still a group, under its link. With the
    // first clip the one that differs, the other two each differ from it: all three of their own.
    struct Difference
    {
        const char* what;
        std::function<void (juce::XmlElement& clip)> make;
        const char* sound; // what the clip that differs plays
    };

    const std::vector<Difference> differences {
        { "its tempo", [] (juce::XmlElement& clip) { clip.setAttribute ("tempo", "100"); },
          "tempo 100.0, pitch 2.0, forwards, markers 0.000:0.000 0.125:0.150" },
        { "its pitch", [] (juce::XmlElement& clip) { clip.setAttribute ("pitch", "3"); },
          "tempo 120.0, pitch 3.0, forwards, markers 0.000:0.000 0.125:0.150" },
        { "its pitch, none of its own", [] (juce::XmlElement& clip) { clip.removeAttribute ("pitch"); },
          "tempo 120.0, pitch 0.0, forwards, markers 0.000:0.000 0.125:0.150" },
        { "its direction", [] (juce::XmlElement& clip) { clip.setAttribute ("reversed", "1"); },
          "tempo 120.0, pitch 2.0, backwards, markers 0.000:0.000 0.125:0.150" },
        { "a warp marker's place", [] (juce::XmlElement& clip) { getMarkers (clip)[1]->setAttribute ("playsAt", "0.2"); },
          "tempo 120.0, pitch 2.0, forwards, markers 0.000:0.000 0.125:0.200" },
        { "a warp marker more",
          [] (juce::XmlElement& clip)
          {
              auto* marker = clip.createNewChildElement ("WARP");
              marker->setAttribute ("time", "0.2");
              marker->setAttribute ("playsAt", "0.22");
          },
          "tempo 120.0, pitch 2.0, forwards, markers 0.000:0.000 0.125:0.150 0.200:0.220" },
        { "the warp markers' order",
          [] (juce::XmlElement& clip)
          {
              auto* first = getMarkers (clip)[0];
              clip.removeChildElement (first, false);
              clip.addChildElement (first);
          },
          "tempo 120.0, pitch 2.0, forwards, markers 0.125:0.150 0.000:0.000" },
    };

    for (const auto& difference : differences)
    {
        for (const auto differing : { 1, 0 })
        {
            INFO (difference.what << ", in the group's " << (differing == 0 ? "first" : "second") << " clip");
            Edited edited;
            const auto project = edited.open (
                [&] (juce::XmlElement& song)
                {
                    auto clips = writeAudioGroupOfThree (song);
                    REQUIRE (getMarkers (*clips[0]).size() == 2);
                    difference.make (*clips[(size_t) differing]);
                });
            REQUIRE (project != nullptr);
            const auto& song = project->getSong();
            const std::uint64_t odd = differing == 0 ? 800101 : 800102;
            CHECK (getLink (song, odd).isEmpty());

            if (differing == 0)
            {
                CHECK (getLink (song, 800102).isEmpty());
                CHECK (getLink (song, 800103).isEmpty());
            }
            else
            {
                CHECK (getLink (song, 800101) == "800110");
                CHECK (getLink (song, 800103) == "800110");
                CHECK (describeSoundOf (song, 800101) == describeSoundOf (song, 800103));
            }

            CHECK (describeSoundOf (song, odd) == difference.sound); // as it was written
            checkSong (song);
        }
    }
}

TEST_CASE ("An audio alias group that holds together opens as it was written, each clip's own values its own, and an edit through "
           "one clip reaches all")
{
    // The second clip's gain, fade and the part of the file it plays its own; the third's direction written as forwards, as
    // a clip without one plays: none differs from the first's in what they share.
    Edited edited;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            const auto clips = writeAudioGroupOfThree (song);
            clips[1]->setAttribute ("gain", "-6");
            clips[1]->setAttribute ("fadeIn", "0.05");
            clips[1]->setAttribute ("fileStart", "0.05");
            clips[2]->setAttribute ("reversed", "0");
        });
    REQUIRE (project != nullptr);
    auto& song = project->getSong();

    for (const auto id : { std::uint64_t { 800101 }, std::uint64_t { 800102 }, std::uint64_t { 800103 } })
    {
        INFO ("clip " << id);
        CHECK (getLink (song, id) == "800110");
        CHECK (describeSoundOf (song, id) == "tempo 120.0, pitch 2.0, forwards, markers 0.000:0.000 0.125:0.150");
    }

    CHECK (phazite::getClipGain (song, phazite::ClipID::fromRaw (800102)) == doctest::Approx (-6.0f));
    CHECK (phazite::getClipGain (song, phazite::ClipID::fromRaw (800101)) == doctest::Approx (0.0f));

    {
        const phazite::UndoStep step (song, "Change Clip Pitch");
        phazite::setClipPitch (song, phazite::ClipID::fromRaw (800103), -5.0f);
    }

    for (const auto id : { std::uint64_t { 800101 }, std::uint64_t { 800102 } })
        CHECK (describeSoundOf (song, id) == describeSoundOf (song, 800103));

    CHECK (phazite::getClipPitch (song, phazite::ClipID::fromRaw (800101)) == doctest::Approx (-5.0f));
    checkSong (song);
}

TEST_CASE ("An audio clip of an alias group that plays another file than the group's first clip opens as a clip of its own, "
           "playing its file")
{
    // Three audio clips of a group, alike but for the file one of them names: another file of the project's Audio folder,
    // there to play. Warp markers are times in one file, so a clip of another file can't share them: it is made a clip of its
    // own, its file kept; the other two stay a group. With the first clip the one that names another, each other differs
    // from it: all three of their own.
    for (const auto differing : { 2, 0 })
    {
        INFO ("the group's " << (differing == 0 ? "first" : "third") << " clip names another file");
        Edited edited;
        const auto project = edited.open (
            [&] (juce::XmlElement& song)
            {
                auto clips = writeAudioGroupOfThree (song);
                writeSound (edited.s.getProject().getAudioFolder().getChildFile ("Other.wav"), 0.25);
                REQUIRE (clips[0]->getStringAttribute ("file") == "Audio/Loop.wav");
                clips[(size_t) differing]->setAttribute ("file", "Audio/Other.wav");
            });
        REQUIRE (project != nullptr);
        const auto& song = project->getSong();
        const std::uint64_t odd = differing == 0 ? 800101 : 800103;
        CHECK (getLink (song, odd).isEmpty());
        CHECK (findClipByID (song, odd)[schema::clipFile].toString() == "Audio/Other.wav");
        CHECK (phazite::getClipFile (song, phazite::ClipID::fromRaw (odd)).existsAsFile());
        CHECK (describeSoundOf (song, odd) == "tempo 120.0, pitch 2.0, forwards, markers 0.000:0.000 0.125:0.150");

        if (differing == 0)
        {
            CHECK (getLink (song, 800102).isEmpty());
            CHECK (getLink (song, 800103).isEmpty());
        }
        else
        {
            CHECK (getLink (song, 800101) == "800110");
            CHECK (getLink (song, 800102) == "800110");
            CHECK (findClipByID (song, 800102)[schema::clipFile].toString() == "Audio/Loop.wav");
        }

        checkSong (song);
    }
}

TEST_CASE ("A file that gives an attribute twice opens with the first alone, and its save writes it once")
{
    // XML may not give an attribute twice, yet a file can: Phazite's reader keeps its first (XmlReader.h), so that nothing
    // reads or takes out another, and a save writes it once.
    Edited edited;
    const auto text = edited.s.getProject().getFile().loadFileAsString();
    REQUIRE (text.contains ("name=\"Lead\""));
    const auto twice = text.replace ("name=\"Lead\"", "name=\"Lead\" pan=\"0.25\" name=\"Other\" pan=\"-1\" name=\"Third\"");
    edited.file.getParentDirectory().createDirectory();
    edited.s.getProject().getAudioFolder().copyDirectoryTo (edited.file.getSiblingFile ("Audio"));
    REQUIRE (edited.file.replaceWithText (twice));

    juce::String error;
    auto project = phazite::Project::open (edited.file, false, error);
    REQUIRE (project != nullptr);
    auto& song = project->getSong();
    checkSong (song);
    CHECK (phazite::getTrackName (song, edited.lead) == "Lead");
    CHECK (phazite::getChannelPan (song, edited.lead) == doctest::Approx (0.25f));

    // Each property once, in the song's element and in what it saves.
    const auto countOf = [] (const juce::ValueTree& element, const juce::Identifier& name)
    {
        int count = 0;

        for (int i = 0; i < element.getNumProperties(); ++i)
            if (element.getPropertyName (i) == name)
                ++count;

        return count;
    };

    const auto track = phazite::test::copyTrack (song, edited.lead);
    REQUIRE (track.isValid());
    CHECK (countOf (track, schema::trackName) == 1);
    CHECK (countOf (track, schema::channelPan) == 1);

    REQUIRE (project->save().wasOk());
    const auto saved = edited.file.loadFileAsString();
    CHECK (saved.contains ("name=\"Lead\""));
    CHECK_FALSE (saved.contains ("name=\"Other\""));
    CHECK_FALSE (saved.contains ("name=\"Third\""));
    CHECK_FALSE (saved.contains ("pan=\"-1\""));
}

TEST_CASE (
    "A tempo, a time signature and a key change at a beat written two ways (0 and -0) open once, and the song opened again is the same")
{
    // Each kind's key is its beat as the song reads it, zero positive (Schema.h: getBeatKey()); the first of each stays.
    Edited edited;
    const auto project = edited.open (
        [] (juce::XmlElement& song)
        {
            auto* map = song.getChildByName ("TEMPOMAP");
            REQUIRE (map != nullptr);
            auto* tempo = map->createNewChildElement ("TEMPO");
            tempo->setAttribute ("beat", "-0");
            tempo->setAttribute ("bpm", "140");
            auto* signature = map->createNewChildElement ("TIMESIGNATURE");
            signature->setAttribute ("beat", "-0.0");
            signature->setAttribute ("numerator", "3");
            signature->setAttribute ("denominator", "4");

            auto* lane = song.createNewChildElement ("CHORDLANE");

            for (const auto* start : { "0", "-0" })
            {
                auto* key = lane->createNewChildElement ("CHORDKEY");
                key->setAttribute ("start", start);
                key->setAttribute ("keyRoot", juce::String (start).startsWith ("-") ? "5" : "2");
                key->setAttribute ("keyScale", "major");
            }
        });
    REQUIRE (project != nullptr);
    auto& song = project->getSong();

    const auto& map = phazite::getTempoMapValue (song);
    REQUIRE (map.tempos.size() == 1);
    CHECK_FALSE (juce::exactlyEqual (map.tempos[0].bpm, 140.0));
    REQUIRE (map.signatures.size() == 1);
    CHECK (map.signatures[0].numerator == 4);
    CHECK_FALSE (std::signbit (map.tempos[0].beat.inBeats()));

    const auto lane = phazite::getChordLaneValue (song);
    REQUIRE (lane.keys.size() == 1);
    CHECK (lane.keys[0].root == 2);

    for (const auto& problem : findReopenedProblems (song))
        FAIL_CHECK (problem);
}

TEST_CASE ("Two of a plug-in's values set by hand for one parameter, its name written two ways, open as one, the first")
{
    // The golden project's plug-in with a value for parameter "0", and another for it written as a character reference.
    auto text = getGoldenFolder().getChildFile ("projects/representative.xml").loadFileAsString();
    const juce::String value ("<VALUE parameter=\"0\"\n               value=\"0.25\"/>");
    REQUIRE (text.contains (value));
    text = text.replace (value, value + "\n        <VALUE parameter=\"&#48;\" value=\"0.75\"/>");
    const juce::MemoryBlock bytes (text.toRawUTF8(), text.getNumBytesAsUTF8());

    TemporaryFolder temporary;
    juce::String whyNot;
    const auto state = phazite::readSongText (std::make_shared<const juce::MemoryBlock> (bytes), temporary.folder, whyNot);
    REQUIRE (state.has_value());

    auto values = 0;
    auto held = -1.0f;

    for (const auto& [key, entry] : state->deviceStore.pluginValues)
    {
        if (key.parameter == "0")
        {
            ++values;
            held = entry.value;
        }
    }

    CHECK (values == 1);
    CHECK (juce::exactlyEqual (held, 0.25f));

    // And the song opened again is the same.
    juce::MemoryOutputStream written;
    phazite::writeProjectText (written, *state);
    const auto again =
        phazite::readSongText (std::make_shared<const juce::MemoryBlock> (written.getMemoryBlock()), temporary.folder, whyNot);
    REQUIRE (again.has_value());
    juce::MemoryOutputStream rewritten;
    phazite::writeProjectText (rewritten, *again);
    CHECK (rewritten.toString() == written.toString());
}

TEST_CASE ("A commit's song whose IDs are given anew, with a merge waiting and the names of where it stood, loads without them, "
           "the same whether read whole as a state or as the song the versions make like it")
{
    // The representative project's song as another computer's commit might hold it (an import as a branch): an ID past the
    // mark, so that its IDs are given anew as it loads, a merge waiting (MERGING) and where it stood (versionsBranch,
    // versionsBase), which no version's song keeps (SongPieces.h: loadCommitDocument(), one order for every reader).
    TemporaryFolder temporary;
    const auto file = temporary.folder.getChildFile ("Commit.phazite");
    REQUIRE (getGoldenFolder().getChildFile ("projects/representative.xml").copyFileTo (file));
    juce::String error;
    const auto project = phazite::Project::open (file, false, error);
    REQUIRE (project != nullptr);

    for (const auto renumbered : { false, true })
    {
        CAPTURE (renumbered);
        auto song = phazite::test::copyWholeSong (project->getSong());
        song.setProperty (schema::versionsBranch, "0123456789abcdef", nullptr);
        song.setProperty (schema::versionsBase, "fedcba9876543210", nullptr);
        juce::ValueTree merging (schema::MERGING);
        merging.setProperty (schema::mergingVersion, "0011223344556677", nullptr);
        song.appendChild (merging, nullptr);
        auto track = song.getChildWithName (schema::TRACKS).getChild (0);
        REQUIRE (track.isValid());
        const auto marked = (juce::int64) (schema::renumberMark + 5);

        if (renumbered)
            track.setProperty (schema::trackID, marked, nullptr);

        const auto pieces = phazite::splitSong (song);
        const phazite::ReadPiece read = [&pieces] (const juce::String& name) -> std::optional<juce::MemoryBlock>
        {
            if (const auto found = pieces.pieces.find (name); found != pieces.pieces.end())
                return found->second;

            return std::nullopt;
        };

        auto joined = phazite::joinSongDocument (pieces.song, read);
        REQUIRE (joined.has_value());
        const auto state = phazite::loadCommitDocument (*joined, temporary.folder);
        REQUIRE (state.has_value());

        CHECK_FALSE (state->songOwn.merging.has_value());
        CHECK (state->songStanding.versionsBranch.isEmpty());
        CHECK (state->songStanding.versionsBase.isEmpty());
        const auto* first = state->tracks.findList ({}) != nullptr && ! state->tracks.findList ({})->empty()
                                ? state->tracks.find (state->tracks.findList ({})->front())
                                : nullptr;
        REQUIRE (first != nullptr);
        CHECK (first->id.getRaw() < schema::renumberMark); // given anew where it was past the mark

        // The same song as the versions make one like it (VersionStore::readSong(): joinSong() as a commit's).
        const auto asTree = phazite::test::toTree (
            phazite::joinSong (pieces.song, read, nullptr, nullptr, temporary.folder, nullptr, phazite::JoinedAs::commit));
        REQUIRE (asTree.isValid());
        juce::MemoryOutputStream a, b;
        phazite::writeProjectText (a, *state);
        phazite::writeProjectText (b, asTree);
        CHECK (a.toString() == b.toString());
        CHECK_FALSE (asTree.getChildWithName (schema::MERGING).isValid());
    }
}

TEST_CASE ("Deep valid songs open as they were written: folders in folders, a container, an alias group, tempo ramps, numbers "
           "at their ranges' ends")
{
    phazite::test::TestSong s;
    auto& song = *phazite::findSong (s.context);

    {
        const phazite::UndoStep step (song, "Deep");
        auto inside = s.addTrack ("Deepest");

        for (int level = 0; level < 5; ++level)
        {
            const auto folder = phazite::insertFolder (song, inside, nullptr);
            REQUIRE (folder.isValid());
            phazite::moveTrackIntoFolder (song, inside, folder);
            inside = folder;
        }

        const auto lead = s.addTrack ("Lead");
        s.setInstrument (lead, phazite::devices::Synth::typeID);
        const auto first = s.addEffect (lead, phazite::devices::Equalizer::typeID);
        const auto second = s.addEffect (lead, phazite::devices::Compressor::typeID);
        CHECK (phazite::groupIntoContainer (song, { first, second }).isValid());
        const auto clip = s.addMidiClip (lead, 0.0, 4.0);
        s.addNote (clip, 60, 0.0, 1.0);
        phazite::copyClips (song, { clip }, true);
        phazite::copyClips (song, { clip }, true);

        const auto ramp = phazite::addTempoChange (song, phazite::BeatPosition::fromBeats (8.0), 999.0);
        phazite::setTempoCurve (song, ramp, 0.0f);
        phazite::addTempoChange (song, phazite::BeatPosition::fromBeats (16.0), 1.0);
        s.setVolume (lead, 6.0f);
        s.setPan (lead, -1.0f);
    }

    juce::MemoryOutputStream text;
    phazite::writeProjectText (text, phazite::getSongState (song));
    juce::String whyNot;
    const auto opened = phazite::readSongText (std::make_shared<const juce::MemoryBlock> (text.getMemoryBlock()), {}, whyNot);
    REQUIRE (opened.has_value());
    CHECK (findStateDifferences (phazite::getSongState (song), *opened).empty());
    juce::MemoryOutputStream again;
    phazite::writeProjectText (again, *opened);
    CHECK (again.toString() == text.toString());
}
