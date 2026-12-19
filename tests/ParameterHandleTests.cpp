// SPDX-License-Identifier: AGPL-3.0-or-later
// A parameter as controls use it (src/model/devices/ParameterHandle.h): its value, range and default, and its changes
// as named undo steps that the model, not the control, begins.
#include "GoldenFiles.h"
#include "TestDeviceValues.h"
#include "TestDevices.h"
#include "TestHelpers.h"
#include "TestPlugin.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "devices/reverb/Reverb.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/ParameterHandle.h"
#include "model/devices/internal/ParameterHandle.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"

#include <utility>

namespace
{
// A reverb at the end of the song's first track; its ID.
phazite::DeviceID addReverb (phazite::Song& song)
{
    const auto reverb = phazite::test::addOwnDevice (song, phazite::getTrackIDs (song)[0], phazite::devices::Reverb::typeID);
    REQUIRE (reverb.isValid());
    return reverb;
}

// A value typed, as a plug-in reads it in its helper, which it is asked without waiting: waited for here.
std::optional<float> readAsPlugin (const phazite::ParameterHandle& handle, const juce::String& text)
{
    auto read = std::make_shared<std::optional<std::optional<float>>>();
    handle.readText (text, [read] (std::optional<float> value) { *read = value; });
    REQUIRE (phazite::test::dispatchMessagesUntil ([read] { return read->has_value(); }));
    return **read;
}
} // namespace

TEST_CASE ("A parameter handle shows its parameter, and nothing once the plug-in is gone")
{
    const phazite::ParameterHandle empty;
    CHECK_FALSE (empty.isValid());
    CHECK (empty.getValue() == doctest::Approx (0.0f));

    // The plug-in plays in the session of the context that holds its song.
    phazite::test::TestPlugin testPlugin;
    auto song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::setSong (context, song.get());
    const auto plugin = phazite::test::TestPlugin::add (*song, phazite::getTrackIDs (*song)[0]);
    auto handle = phazite::makeParameterHandle (*song, { plugin, phazite::test::TestPlugin::toneID });

    REQUIRE (handle.isValid());
    CHECK (
        handle.refersToSameParameter (phazite::makeParameterHandle (*song, { plugin, phazite::test::TestPlugin::toneID }, "Another Name")));
    CHECK_FALSE (handle.refersToSameParameter (phazite::makeParameterHandle (*song, { plugin, phazite::test::TestPlugin::gainID })));
    CHECK_FALSE (handle.refersToSameParameter (empty));
    CHECK (empty.refersToSameParameter (phazite::ParameterHandle()));
    CHECK (handle.getName() == juce::String ("Tone"));
    CHECK (handle.getRange().start == doctest::Approx (0.0f));
    CHECK (handle.getRange().end == doctest::Approx (1.0f));
    CHECK (handle.getDefaultValue().value_or (-1.0f) == doctest::Approx (0.5f));
    CHECK (handle.getValue() == doctest::Approx (0.5f));
    CHECK_FALSE (handle.getInfo().has_value()); // not one of Phazite's own devices

    // As the plug-in writes it, in its helper, which it is asked without waiting: the text it wrote, once it has.
    handle.getText (0.25f);
    CHECK (phazite::test::dispatchMessagesUntil ([&handle] { return handle.getText (0.25f) == juce::String ("25 %"); }));

    // And text typed as the plug-in reads it, in its helper: a percentage, where a number alone would be the whole range's.
    CHECK (readAsPlugin (handle, "75 %").value_or (-1.0f) == doctest::Approx (0.75f));
    CHECK (readAsPlugin (handle, "40").value_or (-1.0f) == doctest::Approx (0.4f));

    // When the project closes, the handle finds nothing and changes nothing.
    phazite::setSong (context, nullptr);
    song = nullptr;
    CHECK_FALSE (handle.isValid());
    CHECK (handle.getName().isEmpty());
    handle.beginGesture();
    handle.setValue (0.5f);
    handle.endGesture();
    CHECK_FALSE (handle.isInGesture());
    CHECK_FALSE (handle.readText ("75 %").has_value());
}

TEST_CASE ("A parameter handle reads a value typed as its text writes it, in its units")
{
    auto song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::setSong (context, song.get());
    const auto track = phazite::getTrackIDs (*song)[0];
    const auto read = [] (const phazite::ParameterHandle& h, const juce::String& text) { return h.readText (text).value_or (-99.0f); };

    // A fader's decibels, as its position, kept to its range.
    const auto volume = phazite::getVolume (context, track);
    CHECK (read (volume, "-6 dB") == doctest::Approx (phazite::decibelsToFaderPosition (-6.0f)));
    CHECK (read (volume, volume.getText (phazite::decibelsToFaderPosition (-12.0f)))
           == doctest::Approx (phazite::decibelsToFaderPosition (-12.0f)).epsilon (0.001));
    CHECK (read (volume, "-inf") == doctest::Approx (0.0f));
    CHECK (read (volume, "+60") == doctest::Approx (volume.getRange().end));
    CHECK_FALSE (volume.readText ("loud").has_value());

    // A pan as it writes it, a fraction, or as a percentage.
    const auto pan = phazite::getPan (context, track);
    CHECK (read (pan, pan.getText (-0.3f)) == doctest::Approx (-0.3f));
    CHECK (read (pan, "30% left") == doctest::Approx (-0.3f));
    CHECK (read (pan, "25R") == doctest::Approx (0.25f));
    CHECK (read (pan, "-50") == doctest::Approx (-0.5f));
    CHECK (read (pan, "Centre") == doctest::Approx (0.0f));

    // Every ending the model's reader took before, in the forms a user types: with or without a space, in any case,
    // signed. A decimal comma was never read, and isn't.
    for (const auto* typed : { "-6dB", "-6 db", "-6 DB", " -6  Db " })
    {
        CAPTURE (typed);
        CHECK (read (volume, typed) == doctest::Approx (phazite::decibelsToFaderPosition (-6.0f)));
    }

    for (const auto* typed : { "-inf", "-INF", "-infinity", "-Infinity", "-inf dB", "-INFINITY DB" })
    {
        CAPTURE (typed);
        CHECK (read (volume, typed) == doctest::Approx (0.0f));
    }

    CHECK_FALSE (volume.readText ("-6,5 dB").has_value());

    const std::pair<const char*, float> typedPans[] = {
        { "30left", -0.3f }, { "30 l", -0.3f },     { "-30 LEFT", -0.3f }, { "+30 L", -0.3f }, { "30% Left", -0.3f }, { "30right", 0.3f },
        { "30 r", 0.3f },    { "-30 RIGHT", 0.3f }, { "+30 R", 0.3f },     { "30 %r", 0.3f },  { "30%", 0.3f },       { "-30 %", -0.3f },
        { "centre", 0.0f },  { "CENTER", 0.0f },    { "c", 0.0f },         { " C ", 0.0f },    { "0.3 Left", -0.3f },
    };

    for (const auto& [typed, value] : typedPans)
    {
        CAPTURE (typed);
        CHECK (read (pan, typed) == doctest::Approx (value));
    }

    // One of Phazite's devices': a choice by its name, any other as its text's number.
    const auto reverb = addReverb (*song);

    for (const auto& parameter : phazite::devices::Reverb::info.parameters)
    {
        const auto id = juce::String (parameter.id.data(), parameter.id.size());
        CAPTURE (id.toStdString());
        const auto handle = phazite::makeParameterHandle (*song, { reverb, id });
        const auto value = parameter.unit == phazite::devices::Unit::choice ? parameter.maximum : parameter.defaultValue;
        CHECK (read (handle, handle.getText (value)) == doctest::Approx (value).epsilon (0.001));
    }

    phazite::setSong (context, nullptr);
}

TEST_CASE ("Changes through a parameter handle are named undo steps: one per gesture, and one per single change")
{
    auto song = phazite::createSong();
    const auto reverb = addReverb (*song);
    song->getHistory().clear();

    auto handle = phazite::makeParameterHandle (*song, { reverb, "size" }); // its steps are called "Change Size"

    // A drag: every value it passes through is one step, however long it takes.
    handle.beginGesture();
    CHECK (handle.isInGesture());
    handle.setValue (0.4f);
    phazite::test::dispatchPendingMessages(); // turns of the message loop: nothing of a gesture reads the clock
    handle.setValue (0.6f);
    handle.setValue (0.8f);
    handle.endGesture();
    CHECK_FALSE (handle.isInGesture());
    CHECK (handle.getValue() == doctest::Approx (0.8f));
    CHECK (phazite::describeUndo (song.get()) == juce::String ("Undo Change Size"));

    phazite::undo (*song);
    CHECK (handle.getValue() == doctest::Approx (0.5f)); // where the drag began
    phazite::redo (*song);
    CHECK (handle.getValue() == doctest::Approx (0.8f));

    // A key press: a step of its own, so undo goes back that far only.
    handle.setValue (0.5f);
    CHECK (phazite::describeUndo (song.get()) == juce::String ("Undo Change Size"));
    phazite::undo (*song);
    CHECK (handle.getValue() == doctest::Approx (0.8f));

    // A name given for the steps.
    auto damping = phazite::makeParameterHandle (*song, { reverb, "damping" }, "Change Reverb Damping");
    damping.setValue (9000.0f);
    CHECK (phazite::describeUndo (song.get()) == juce::String ("Undo Change Reverb Damping"));

    // A handle that goes away during a drag keeps the drag's change.
    {
        auto width = phazite::makeParameterHandle (*song, { reverb, "width" });
        width.beginGesture();
        width.setValue (0.25f);
    }

    CHECK (phazite::makeParameterHandle (*song, { reverb, "width" }).getValue() == doctest::Approx (0.25f));
    CHECK (phazite::describeUndo (song.get()) == juce::String ("Undo Change Width"));
}

TEST_CASE ("A parameter handle describes the parameters of Phazite's own devices")
{
    auto song = phazite::createSong();
    const auto device = phazite::test::addTestDevice (*song, phazite::getTrackIDs (*song)[0], phazite::test::TestGain::typeID);

    const auto mode = phazite::makeParameterHandle (*song, { device, "mode" });
    const auto info = mode.getInfo();
    REQUIRE (info.has_value());
    CHECK (info->unit == phazite::devices::Unit::choice);
    REQUIRE (info->choices.size() == 2);
    CHECK (info->choices[1] == "Inverted");
    CHECK (mode.getRange().interval == doctest::Approx (1.0f));

    const auto gain = phazite::makeParameterHandle (*song, { device, "gain" });
    CHECK (gain.getRange().start == doctest::Approx (-60.0f));
    CHECK (gain.getInfo()->unit == phazite::devices::Unit::decibels);
}

TEST_CASE ("A gesture begun during another for the same project joins it: a drag that moves two parameters is one step")
{
    auto song = phazite::createSong();
    const auto reverb = addReverb (*song);
    song->getHistory().clear();

    auto size = phazite::makeParameterHandle (*song, { reverb, "size" }, "Move Both");
    auto damping = phazite::makeParameterHandle (*song, { reverb, "damping" });
    size.beginGesture();
    damping.beginGesture();
    CHECK (size.isInGesture());
    CHECK (damping.isInGesture());
    size.setValue (0.9f);
    damping.setValue (2000.0f);
    damping.endGesture();
    size.endGesture();
    CHECK_FALSE (damping.isInGesture());

    CHECK (phazite::describeUndo (song.get()) == juce::String ("Undo Move Both"));
    phazite::undo (*song);
    CHECK (size.getValue() == doctest::Approx (0.5f));
    CHECK (damping.getValue() == doctest::Approx (6000.0f));
}

TEST_CASE ("A gesture that joined another goes on in a step of its own once that one ends, which its cancel takes back alone")
{
    // A knob turned by the wheel while a curve's run of arrow presses goes on, the run ending first: what the knob sets
    // after goes into a gesture named after its own parameter (ParameterHandle.cpp: takeOverEndedGesture()), never into the
    // step made last, and Escape takes back that much and no more.
    auto song = phazite::createSong();
    const auto reverb = addReverb (*song);
    song->getHistory().clear();

    auto size = phazite::makeParameterHandle (*song, { reverb, "size" }); // its steps are called "Change Size"
    auto damping = phazite::makeParameterHandle (*song, { reverb, "damping" });
    size.beginGesture();
    damping.beginGesture(); // joins the size's
    damping.setValue (2000.0f);
    size.endGesture();
    CHECK (damping.isInGesture());
    CHECK (phazite::describeUndo (song.get()) == juce::String ("Undo Change Size"));

    damping.setValue (3000.0f);
    CHECK (damping.getValue() == doctest::Approx (3000.0f));
    CHECK (phazite::describeUndo (song.get()) == juce::String ("Undo Change Damping"));

    damping.cancelGesture();
    CHECK_FALSE (damping.isInGesture());
    CHECK (damping.getValue() == doctest::Approx (2000.0f)); // as the size's step left it
    CHECK (phazite::describeUndo (song.get()) == juce::String ("Undo Change Size"));
    CHECK_FALSE (phazite::canRedo (*song));

    phazite::undo (*song);
    CHECK (damping.getValue() == doctest::Approx (6000.0f));
    CHECK_FALSE (phazite::canUndo (*song));
}

TEST_CASE ("A send made by a joined gesture after the gesture it joined has ended is one step, which its cancel takes back whole")
{
    // The same for a handle whose first value makes its device (MixerModel.h: getSendLevelTo()): a press that joined another
    // control's gesture makes nothing; a value set after that one ended makes the send and sets its level in one gesture of the
    // send's making.
    phazite::test::TestSong s;
    auto& song = *phazite::findSong (s.context);
    const auto other = s.addTrack ("Other");
    const auto returnTrack = s.addReturn (other, phazite::devices::Reverb::typeID); // fed by Other: the first track sends nothing
    song.getHistory().clear();
    const auto sendStep = juce::String ("Undo Send to ") + phazite::getTrackName (song, returnTrack);

    auto volume = phazite::getVolume (s.context, s.firstTrack); // its steps are called "Change Volume"
    auto send = phazite::getSendLevelTo (s.context, s.firstTrack, returnTrack);
    REQUIRE (send.isValid());
    REQUIRE_FALSE (send.exists());
    volume.beginGesture();
    send.beginGesture(); // joins the volume's
    volume.setValue (0.6f);
    volume.endGesture();
    CHECK (send.isInGesture());
    CHECK_FALSE (send.exists());
    CHECK (phazite::describeUndo (&song) == juce::String ("Undo Change Volume"));

    send.setValue (0.3f);
    REQUIRE (send.exists());
    CHECK (send.getValue() == doctest::Approx (0.3f));
    CHECK (phazite::describeUndo (&song) == sendStep);

    SUBCASE ("Kept: the send and its level are one step")
    {
        send.endGesture();
        CHECK (phazite::describeUndo (&song) == sendStep);
        phazite::undo (song);
        CHECK_FALSE (send.exists());
        CHECK (phazite::getSends (s.context, s.firstTrack).empty());
        CHECK (volume.getValue() == doctest::Approx (0.6f));
        CHECK (phazite::describeUndo (&song) == juce::String ("Undo Change Volume"));
        phazite::redo (song);
        REQUIRE (send.exists());
        CHECK (send.getValue() == doctest::Approx (0.3f));
    }

    SUBCASE ("Cancelled: no send, the volume's step as it was, and nothing to redo")
    {
        send.cancelGesture();
        CHECK_FALSE (send.isInGesture());
        CHECK_FALSE (send.exists());
        CHECK (phazite::getSends (s.context, s.firstTrack).empty());
        CHECK (volume.getValue() == doctest::Approx (0.6f));
        CHECK (phazite::describeUndo (&song) == juce::String ("Undo Change Volume"));
        CHECK_FALSE (phazite::canRedo (song));
    }
}
