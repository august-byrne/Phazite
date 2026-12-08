// SPDX-License-Identifier: AGPL-3.0-or-later
// The model's own tree (model/base/internal/ElementTree.h), what its callers need of it beyond a whole song's.
#include "TestHelpers.h"
#include "TreeForm.h"
#include "model/base/internal/ElementSink.h"
#include "model/base/internal/ElementTree.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongState.h"
#include "model/project/internal/Project.h"

#include <juce_core/juce_core.h>

#include <cstdint>
#include <thread>

namespace schema = phazite::schema;

TEST_CASE ("An element written through a sink of its own is the model's tree of what it wrote, and isn't counted as a song's")
{
    // As a chooser writes the element of one held value (Modulation.cpp: a modulator's), through the writers' sink.
    const auto before = phazite::countElementsWritten();
    const auto clip = phazite::writeElementTreeOf (
        [] (phazite::VirtualSink& sink)
        {
            sink.begin (schema::CLIP);
            sink.set (schema::clipID, (std::uint64_t) 12);
            sink.set (schema::clipName, juce::String ("Riff"));
            sink.begin (schema::NOTE);
            sink.set (schema::noteID, (std::uint64_t) 3);
            sink.set (schema::notePitch, 40);
            sink.end();
            sink.begin (schema::NOTE);
            sink.set (schema::noteID, (std::uint64_t) 4);
            sink.end();
            sink.end();
        });

    REQUIRE (clip.isValid());
    CHECK (clip.hasType (schema::CLIP));
    CHECK_FALSE (clip.getParent().isValid());
    CHECK (clip[schema::clipID].id() == 12);
    CHECK (clip.getValue (schema::clipName).toString() == "Riff");
    REQUIRE (clip.getNumChildren() == 2);
    CHECK (clip.getChild (0).hasType (schema::NOTE));
    CHECK (clip.getChild (0)[schema::noteID].id() == 3);
    CHECK ((int) clip.getChild (0).getValue (schema::notePitch) == 40);
    CHECK (clip.getChild (1)[schema::noteID].id() == 4);
    CHECK_FALSE (clip.getChild (1).hasProperty (schema::notePitch));
    CHECK (clip.getChild (1).getParent() == clip);

    // Not a song written for a merge or a version: the counts the gates read don't move (PerformanceGateTests.cpp).
    CHECK (phazite::countElementsWritten() == before);
}

TEST_CASE ("An element written into is given what the writer sets and begins, and the trees made are counted, on this thread too")
{
    // As the devices' store writes its values into a device's element (DeviceStoreValue.h: writeStoreInto()): a property it
    // holds set again in its place, a new one after it, an int kept an int and a whole number an int64, the elements begun
    // appended after those it holds; and no tree made.
    phazite::ElementTree device (schema::DEVICE);
    device.setProperty (schema::deviceID, (juce::int64) 5);
    device.setProperty (schema::pluginName, juce::String ("Old"));
    phazite::ElementTree sounds (schema::SOUNDS);
    device.appendChild (sounds);
    const auto madeBefore = phazite::countTreesMade();
    const auto madeHereBefore = phazite::countTreesMadeOnThisThread();

    phazite::writeElementTreeInto (device,
                                   [] (phazite::VirtualSink& sink)
                                   {
                                       sink.set (schema::pluginName, juce::String ("New"));
                                       sink.set (schema::pluginProgram, 3);
                                       sink.set (schema::deviceID, (std::uint64_t) 6);
                                       sink.begin (schema::VALUES);
                                       sink.end();
                                   });

    REQUIRE (device.getNumProperties() == 3);
    CHECK (device.getPropertyName (0) == schema::deviceID.getName());
    CHECK (device.getPropertyName (1) == schema::pluginName.getName());
    CHECK (device.getPropertyName (2) == schema::pluginProgram.getName());
    CHECK (device.getValue (schema::pluginName).toString() == "New");
    CHECK (device.getValue (schema::pluginProgram).isInt());
    CHECK ((int) device.getValue (schema::pluginProgram) == 3);
    CHECK (device.getValue (schema::deviceID).isInt64());
    CHECK (device[schema::deviceID].id() == 6);
    REQUIRE (device.getNumChildren() == 2);
    CHECK (device.getChild (0) == sounds);
    CHECK (device.getChild (1).hasType (schema::VALUES));
    CHECK (device.getChild (1).getParent() == device);
    CHECK (phazite::countTreesMade() == madeBefore);
    CHECK (phazite::countTreesMadeOnThisThread() == madeHereBefore);

    // A tree made of a writer, and a song's, each one more, on this thread and on any; one made on another thread on any alone.
    phazite::writeElementTreeOf (
        [] (phazite::VirtualSink& sink)
        {
            sink.begin (schema::CLIP);
            sink.end();
        });
    CHECK (phazite::countTreesMade() == madeBefore + 1);
    CHECK (phazite::countTreesMadeOnThisThread() == madeHereBefore + 1);

    const auto song = phazite::createSong();
    phazite::writeElementTree (phazite::getSongState (*song));
    CHECK (phazite::countTreesMade() == madeBefore + 2);
    CHECK (phazite::countTreesMadeOnThisThread() == madeHereBefore + 2);

    std::thread elsewhere (
        []
        {
            phazite::writeElementTreeOf (
                [] (phazite::VirtualSink& sink)
                {
                    sink.begin (schema::CLIP);
                    sink.end();
                });
        });
    elsewhere.join();
    CHECK (phazite::countTreesMade() == madeBefore + 3);
    CHECK (phazite::countTreesMadeOnThisThread() == madeHereBefore + 2);
}

TEST_CASE ("The model's tree behaves as a tree of the file's form where a merge leans on it: handles, properties in their "
           "places, children added, moved and taken out, copies")
{
    // A handle that several hold: two handles of one element are equal; none is invalid, of no type.
    const phazite::ElementTree none;
    CHECK_FALSE (none.isValid());
    CHECK (none.getType() == juce::Identifier());
    CHECK_FALSE (none.getParent().isValid());

    phazite::ElementTree track (schema::TRACK);
    const auto same = track;
    CHECK (same == track);

    // A property set again keeps its place; a new one goes last; one taken out is none.
    track.setProperty (schema::trackName, juce::String ("Bass"));
    track.setProperty (schema::trackID, (juce::int64) 7);
    track.setProperty (schema::trackName, juce::String ("Lead"));
    REQUIRE (track.getNumProperties() == 2);
    CHECK (track.getPropertyName (0) == schema::trackName.getName());
    CHECK (same.getValue (schema::trackName).toString() == "Lead");
    track.removeProperty (schema::trackName);
    CHECK_FALSE (track.hasProperty (schema::trackName));
    CHECK (track.getValue (schema::trackName).isVoid());
    CHECK (track.getPropertyPointer (schema::trackName) == nullptr);

    // Children at their places; one taken out is still there for whoever holds it, its parent none.
    phazite::ElementTree a (schema::CLIP), b (schema::CLIP), c (schema::CLIP);
    track.appendChild (a);
    track.appendChild (c);
    track.addChild (b, 1);
    REQUIRE (track.getNumChildren() == 3);
    CHECK (track.indexOf (b) == 1);
    CHECK (b.getParent() == track);
    CHECK (a.getSibling (2) == c);
    CHECK_FALSE (a.getSibling (-1).isValid());
    CHECK (b.isAChildOf (track));
    track.moveChild (2, 0);
    CHECK (track.getChild (0) == c);
    CHECK (track.indexOf (a) == 1);
    CHECK (c.getParent() == track);
    track.removeChild (b);
    CHECK (track.getNumChildren() == 2);
    CHECK_FALSE (b.getParent().isValid());
    CHECK_FALSE (b.isAChildOf (track));
    CHECK (track.getChild (1) == a);

    for (int i = 0; i < track.getNumChildren(); ++i)
        CHECK (track.indexOf (track.getChild (i)) == i);
    CHECK (b.hasType (schema::CLIP));
    CHECK (track.indexOf (b) == -1);

    // A copy holds the same, deep, and is another element with no parent; a change to it leaves the first as it was.
    a.setProperty (schema::clipName, juce::String ("Riff"));
    const auto copy = track.createCopy();
    CHECK (copy != track);
    CHECK_FALSE (copy.getParent().isValid());
    CHECK (copy.isEquivalentTo (track));
    REQUIRE (copy.getNumChildren() == track.getNumChildren());

    for (int i = 0; i < copy.getNumChildren(); ++i)
    {
        CHECK (copy.getChild (i) != track.getChild (i)); // its own, not the first's shared
        CHECK (copy.getChild (i).getParent() == copy);
        CHECK (track.getChild (i).getParent() == track);
        CHECK (copy.indexOf (copy.getChild (i)) == i);
    }

    copy.getChild (1).setProperty (schema::clipName, juce::String ("Other"));
    CHECK (a.getValue (schema::clipName).toString() == "Riff");
    CHECK_FALSE (copy.isEquivalentTo (track));

    // Its properties and children those of another, the children copies.
    phazite::ElementTree into (schema::TRACK);
    into.setProperty (schema::trackName, juce::String ("Gone"));
    into.copyPropertiesAndChildrenFrom (track);
    CHECK (into.isEquivalentTo (track));
    CHECK_FALSE (into.hasProperty (schema::trackName));
    CHECK (into.getChild (1) != a);
    CHECK (into.getChild (1).getParent() == into);
    CHECK (a.getParent() == track);
}

TEST_CASE ("A tree of the tests' read through the model's readers is read again after any change in it, deep in it too")
{
    // The wrappers that only read keep the model's copy of the tree they were given until anything in it changes
    // (TreeForm.cpp: readInPlace()): each read below sees the change before it, where the element read stands.
    const auto trackOf = [] (juce::int64 id) { return juce::ValueTree (schema::TRACK, { { schema::trackID, id } }); };
    const auto idOf = [] (const juce::ValueTree& track) { return (int) phazite::readTrackElementID (track).getRaw(); };
    juce::ValueTree tracks (schema::TRACKS);
    tracks.appendChild (trackOf (5), nullptr);
    tracks.appendChild (trackOf (7), nullptr);
    auto second = tracks.getChild (1);
    CHECK (idOf (second) == 7);

    second.setProperty (schema::trackID, (juce::int64) 8, nullptr); // a property of an element in the tree
    CHECK (idOf (second) == 8);

    tracks.addChild (trackOf (3), 0, nullptr); // one added before it: it stands one further on
    CHECK (idOf (second) == 8);
    CHECK (idOf (tracks.getChild (0)) == 3);

    tracks.moveChild (2, 0, nullptr);
    CHECK (idOf (tracks.getChild (0)) == 8);

    tracks.removeChild (0, nullptr);
    CHECK (idOf (tracks.getChild (0)) == 3);

    juce::ValueTree song (schema::PHAZITE); // the tree put into another, whose root is then another
    song.appendChild (tracks, nullptr);
    CHECK (idOf (tracks.getChild (1)) == 5);
    tracks.getChild (1).setProperty (schema::trackID, (juce::int64) 6, nullptr);
    CHECK (idOf (song.getChild (0).getChild (1)) == 6);
}
