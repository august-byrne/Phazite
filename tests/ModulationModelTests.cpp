// SPDX-License-Identifier: AGPL-3.0-or-later
// Modulation by IDs and plain values (src/model/modulation/ModulationModel.h; roadmap step 2.3): a track's modulators and
// macros, added and removed as named undo steps; what they modulate, by how much, and what that does to a parameter as
// the song plays; a modulator's parameters and a step sequencer's steps; and that they are saved with the project.
#include "EnginePlayback.h"
#include "GoldenFiles.h"
#include "SongCheck.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "UndoCheck.h"
#include "devices/modulation/Modulators.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/AutomationModel.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/ContainerModel.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/modulation/ModulationModel.h"
#include "model/modulation/internal/Modulation.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "player/transport/internal/Playback.h"

#include <algorithm>
#include <functional>
#include <optional>

namespace
{
using phazite::ModulatorID;
using phazite::ModulatorType;
using phazite::ParameterRef;

// An open song with two tracks, A (with a synth, then a compressor) and B, and no undo history.
struct Song
{
    Song()
    {
        const auto tracks = phazite::ensureTracks (*song, 2);
        a = tracks[0];
        b = tracks[1];
        setSong (context, song.get());
        phazite::chooseInstrument (context, a, find ("phaziteSynth"));
        phazite::addEffect (context, a, find ("phaziteCompressor"));
        song->getHistory().clear();
    }

    ~Song() { setSong (context, nullptr); }

    phazite::DeviceType find (const char* type) const
    {
        for (const auto& each : phazite::getDeviceTypes (context))
            if (each.identity.identifier == juce::String (type))
                return each;

        FAIL ("no such device");
        return {};
    }

    // A's compressor's makeup gain, from -12 to 24 dB, and its synth's cutoff.
    ParameterRef makeup() const { return { phazite::getEffects (context, a)[0].id, "makeup" }; }
    ParameterRef cutoff() const { return { phazite::getInstrument (context, a)->id, "cutoff" }; }

    // A parameter's value as it plays now, with its modulation or without.
    float valueOf (const ParameterRef& ref, bool withModulation = true) const
    {
        return phazite::getCurrentValue (*song, ref, withModulation);
    }

    juce::String describeUndo() const { return phazite::describeUndo (song.get()); }

    std::vector<juce::String> namesOf (phazite::TrackID track) const
    {
        std::vector<juce::String> names;

        for (const auto& modulator : phazite::getModulators (context, track))
            names.push_back (modulator.name);

        return names;
    }

    phazite::Song::Ptr song = phazite::createSong(); // 120 BPM, 4/4
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::TrackID a, b;
};

// A modulator's or a macro's element as the song writes it (its whole state: TestHelpers.h), invalid for none.
juce::ValueTree findWritten (const phazite::Song& song, ModulatorID id)
{
    namespace schema = phazite::schema;
    juce::ValueTree found;
    const std::function<void (const juce::ValueTree&)> visit = [&] (const juce::ValueTree& element)
    {
        for (const auto& child : element)
        {
            if ((child.hasType (schema::MODULATOR) || child.hasType (schema::MACRO))
                && phazite::readID (child[schema::modulatorID]) == id.getRaw())
                found = child;

            visit (child);
        }
    };

    visit (phazite::test::copyWholeSong (song));
    return found;
}
} // namespace

TEST_CASE ("A track's modulators and macros are added and removed, each one named undo step")
{
    Song song;
    auto& context = song.context;
    const auto a = song.a;

    const auto lfo = phazite::addModulator (context, a, ModulatorType::lfo);
    REQUIRE (lfo.isValid());
    CHECK (song.describeUndo() == juce::String ("Undo Add LFO"));
    const auto steps = phazite::addModulator (context, a, ModulatorType::steps);
    const auto macro = phazite::addModulator (context, a, ModulatorType::macro);
    const auto secondLfo = phazite::addModulator (context, a, ModulatorType::lfo);
    REQUIRE (steps.isValid());
    REQUIRE (macro.isValid());
    REQUIRE (secondLfo.isValid());

    // Modulators in their order, then macros, each named after its kind.
    CHECK (song.namesOf (a) == std::vector<juce::String> { "LFO 1", "Step Sequencer 1", "LFO 2", "Macro 1" });
    const auto info = phazite::getModulator (context, macro);
    REQUIRE (info.has_value());
    CHECK (info->type == ModulatorType::macro);
    CHECK (info->track == a);
    CHECK (song.namesOf (song.b).empty());

    phazite::removeModulator (context, lfo);
    CHECK (song.describeUndo() == juce::String ("Undo Remove LFO 1"));
    CHECK (song.namesOf (a) == std::vector<juce::String> { "Step Sequencer 1", "LFO 1", "Macro 1" });
    phazite::undo (*song.song);
    CHECK (song.namesOf (a).size() == 4);

    // Every kind of modulator; folders and the master hold modulators, but not macros.
    for (const auto type : phazite::allModulatorTypes)
        CHECK (phazite::addModulator (context, song.b, type).isValid());

    const auto folder = phazite::groupIntoFolder (*song.song, { song.b }, nullptr);
    REQUIRE (folder.isValid());
    CHECK (phazite::addModulator (context, folder, ModulatorType::random).isValid());
    CHECK_FALSE (phazite::addModulator (context, folder, ModulatorType::macro).isValid());
    CHECK (phazite::addModulator (context, phazite::getMasterTrack (context), ModulatorType::lfo).isValid());
}

TEST_CASE ("Modulators and macros are the song's, with what they modulate")
{
    namespace schema = phazite::schema;
    Song song;
    auto& context = song.context;
    auto& s = *song.song;
    const auto a = song.a;

    // The song's LFO: its kind, as Phazite starts one (both ways); its rate, its switch and what it modulates. Read through
    // its value (Modulation.h), and as the song writes it (its whole state).
    const auto lfo = phazite::addModulator (context, a, ModulatorType::lfo);
    const auto value = [&s] (ModulatorID id) { return phazite::getModulatorValue (s, id); };
    REQUIRE (value (lfo).has_value());
    CHECK (value (lfo)->kind == phazite::devices::ModulatorKind::lfo);
    CHECK (findWritten (s, lfo)[schema::modulatorType].toString() == juce::String ("lfo"));
    CHECK (findWritten (s, lfo).getChildWithName (schema::VALUES)["bipolar"].toString()
           == juce::String ("Bipolar")); // a choice, by its name
    CHECK (phazite::isBipolar (context, lfo));

    phazite::getModulatorParameter (context, lfo, "rate").setValue (4.0f);
    const auto rate = phazite::devices::findModulatorParameter (phazite::devices::ModulatorKind::lfo, "rate");
    CHECK (value (lfo)->getParameterValue (rate) == doctest::Approx (4.0f));
    CHECK ((float) findWritten (s, lfo).getChildWithName (schema::VALUES)["rate"] == doctest::Approx (4.0f));
    phazite::setModulatorOn (context, lfo, false);
    CHECK (value (lfo)->off);
    CHECK ((bool) findWritten (s, lfo)[schema::deviceOff]);
    CHECK_FALSE (phazite::isModulatorOn (context, lfo));
    phazite::setModulatorOn (context, lfo, true);
    phazite::modulate (context, lfo, song.cutoff(), 0.5f);
    REQUIRE (value (lfo)->modulations.size() == 1);
    CHECK (value (lfo)->modulations[0].parameter == song.cutoff());
    CHECK (value (lfo)->modulations[0].amount == doctest::Approx (0.5f));
    const auto modulates = findWritten (s, lfo).getChildWithName (schema::MODULATES);
    CHECK (modulates[schema::modulatesParameter].toString() == juce::String ("cutoff"));
    CHECK ((double) modulates[schema::modulatesAmount] == doctest::Approx (0.5));
    CHECK (phazite::getModulations (context, song.cutoff()).size() == 1);
    phazite::undo (s);
    CHECK (value (lfo)->modulations.empty());
    CHECK_FALSE (findWritten (s, lfo).getChildWithName (schema::MODULATES).isValid());
    CHECK (phazite::getModulations (context, song.cutoff()).empty());
    phazite::redo (s);
    CHECK (phazite::getModulations (context, song.cutoff()).size() == 1);

    // A macro's name and value, and a step sequencer's steps, are the song's.
    const auto macro = phazite::addModulator (context, a, ModulatorType::macro);
    REQUIRE (value (macro).has_value());
    REQUIRE (value (macro)->isMacro());
    phazite::renameMacro (context, macro, "Air");
    CHECK (value (macro)->name == juce::String ("Air"));
    CHECK (findWritten (s, macro)[schema::macroName].toString() == juce::String ("Air"));
    phazite::getModulatorParameter (context, macro, phazite::getModulatorParameters (context, macro)[0].id).setValue (0.25f);
    CHECK (value (macro)->value == doctest::Approx (0.25f));
    CHECK ((float) findWritten (s, macro)[schema::macroValue] == doctest::Approx (0.25f));
    const auto steps = phazite::addModulator (context, a, ModulatorType::steps);
    phazite::setStep (context, steps, 1, 0.5f);
    REQUIRE (value (steps)->steps.size() > 1);
    CHECK (value (steps)->steps[1] == doctest::Approx (0.5f));
    CHECK (phazite::getSteps (context, steps)[1] == doctest::Approx (0.5f));

    // Removed, it goes, with what it modulates.
    phazite::removeModulator (context, lfo);
    CHECK_FALSE (value (lfo).has_value());
    CHECK_FALSE (findWritten (s, lfo).isValid());
    CHECK (phazite::getModulations (context, song.cutoff()).empty());
}

TEST_CASE ("A modulator modulates its track's parameters by an amount, each change one named undo step")
{
    Song song;
    auto& context = song.context;
    const auto a = song.a;
    const auto makeup = song.makeup();
    const auto lfo = phazite::addModulator (context, a, ModulatorType::lfo);

    CHECK (phazite::canModulate (context, lfo, makeup));
    CHECK (phazite::canModulate (context, lfo, phazite::getVolume (context, a).getRef()));
    CHECK_FALSE (phazite::canModulate (context, lfo, phazite::getVolume (context, song.b).getRef()));         // another track's
    CHECK_FALSE (phazite::canModulate (context, lfo, { phazite::DeviceID::fromRaw (lfo.getRaw()), "rate" })); // its own

    phazite::modulate (context, lfo, makeup, 0.5f);
    CHECK (song.describeUndo() == juce::String ("Undo Modulate Output"));
    auto modulations = phazite::getModulations (context, makeup);
    REQUIRE (modulations.size() == 1);
    CHECK (modulations[0].modulator == lfo);
    CHECK (modulations[0].parameter == makeup);
    CHECK (modulations[0].amount == doctest::Approx (0.5f));
    CHECK (phazite::getModulations (context, lfo).size() == 1);

    // Again: its amount changes, and amounts stay from -1 to 1.
    phazite::modulate (context, lfo, makeup, -3.0f);
    CHECK (song.describeUndo() == juce::String ("Undo Change Modulation"));
    modulations = phazite::getModulations (context, makeup);
    REQUIRE (modulations.size() == 1);
    CHECK (modulations[0].amount == doctest::Approx (-1.0f));

    // A modulator can't modulate another track's parameters.
    phazite::modulate (context, lfo, phazite::getVolume (context, song.b).getRef(), 0.5f);
    CHECK (phazite::getModulations (context, phazite::getVolume (context, song.b).getRef()).empty());

    phazite::removeModulation (context, lfo, makeup);
    CHECK (song.describeUndo() == juce::String ("Undo Remove Modulation"));
    CHECK (phazite::getModulations (context, makeup).empty());

    // Removing a modulator takes what it modulates with it, and undo puts both back.
    phazite::modulate (context, lfo, makeup, 0.25f);
    phazite::removeModulator (context, lfo);
    CHECK (phazite::getModulations (context, makeup).empty());
    phazite::undo (*song.song);
    CHECK (phazite::getModulations (context, makeup).size() == 1);
}

TEST_CASE ("A macro moves what it modulates as it turns")
{
    Song song;
    auto& context = song.context;
    const auto makeup = song.makeup();
    phazite::getParameter (context, makeup).setValue (-6.0f);
    const auto macro = phazite::addModulator (context, song.a, ModulatorType::macro);
    const auto parameters = phazite::getModulatorParameters (context, macro);
    REQUIRE (parameters.size() == 1);
    CHECK (parameters[0].name == juce::String ("Macro 1"));

    phazite::modulate (context, macro, makeup, 0.5f);
    auto knob = phazite::getModulatorParameter (context, macro, parameters[0].id);
    REQUIRE (knob.isValid());

    // As Phazite's engine plays it: a macro at 0 leaves it where it is; turned all the way, it adds half the range (18 dB).
    phazite::test::EnginePlayback playback;
    knob.setValue (0.0f);
    playback.play (0.1);
    CHECK (song.valueOf (makeup) == doctest::Approx (-6.0f).epsilon (0.01));
    knob.setValue (1.0f);
    CHECK (song.describeUndo() == juce::String ("Undo Change Macro 1"));
    playback.play (0.1);
    CHECK (song.valueOf (makeup) == doctest::Approx (12.0f).epsilon (0.01));

    // Its value, not its modulation, is what the parameter is set to.
    CHECK (phazite::getValueSetByHand (*song.song, makeup) == doctest::Approx (-6.0f));
    CHECK (song.valueOf (makeup, false) == doctest::Approx (-6.0f));
}

TEST_CASE ("A macro's value is automated as a device's parameter is: named for its track's modulators or its container, listed "
           "among its track's, its points one step each, and its curve gone with it in the step that removes it")
{
    Song song;
    auto& context = song.context;
    auto& model = *song.song;
    const auto macro = phazite::addModulator (context, song.a, ModulatorType::macro);
    auto knob = phazite::getModulatorParameter (context, macro, phazite::getModulatorParameters (context, macro)[0].id);
    REQUIRE (knob.isValid());
    const auto value = knob.getRef();
    REQUIRE (value.isValid());
    CHECK (value == ParameterRef { phazite::DeviceID::fromRaw (macro.getRaw()), juce::String (macro.getRaw()) });

    const auto target = phazite::getAutomationTarget (context, value);
    REQUIRE (target.has_value());
    CHECK (target->track == song.a);
    CHECK (target->deviceName == juce::String ("Modulators"));
    CHECK (target->name == juce::String ("Macro 1"));
    const auto isListed = [] (const std::vector<phazite::AutomationTarget>& targets, const ParameterRef& ref)
    { return std::any_of (targets.begin(), targets.end(), [&ref] (const auto& each) { return each.parameter == ref; }); };
    CHECK (isListed (phazite::getAutomationTargets (context, song.a), value));

    // Nothing modulates a macro, nor a modulator's parameters, which aren't automated; a device's parameter is both.
    CHECK_FALSE (phazite::canBeModulated (knob));
    const auto lfo = phazite::addModulator (context, song.a, ModulatorType::lfo);
    const auto rate = phazite::getModulatorParameter (context, lfo, phazite::getModulatorParameters (context, lfo)[0].id);
    REQUIRE (rate.isValid());
    CHECK_FALSE (rate.getRef().isValid());
    CHECK_FALSE (phazite::canBeModulated (rate));
    CHECK (phazite::canBeModulated (phazite::getParameter (context, song.makeup())));
    CHECK_FALSE (phazite::modulateWithNew (knob, ModulatorType::lfo, 0.5f).isValid());
    CHECK (phazite::getModulatorsFor (knob).empty());

    // A container's macros are its own: named for it, and listed with its chains in its own menu.
    const auto container = phazite::groupIntoContainer (context, { song.makeup().device });
    REQUIRE (container.isValid());
    const auto containerMacro = phazite::getContainerMacros (model, container).front();
    const ParameterRef containerValue { phazite::DeviceID::fromRaw (containerMacro.getRaw()), juce::String (containerMacro.getRaw()) };
    const auto containerTarget = phazite::getAutomationTarget (context, containerValue);
    REQUIRE (containerTarget.has_value());
    CHECK (containerTarget->track == song.a);
    CHECK (containerTarget->deviceName == phazite::getDeviceName (model, container));
    CHECK (isListed (phazite::getAutomationTargets (context, container), containerValue));
    CHECK (isListed (phazite::getAutomationTargets (context, song.a), containerValue));
    CHECK (phazite::showAutomationLane (context, containerValue) == song.a);

    // Automate shows its lane under its track, which is view state; each point one step.
    phazite::test::UndoCheck undo (model);
    undo.check ("Automate", [&] { phazite::showAutomationLane (knob); });
    const auto lanes = phazite::getAutomationLanes (context, song.a);
    const auto hasLane = [&lanes] (const ParameterRef& ref)
    { return std::any_of (lanes.begin(), lanes.end(), [&ref] (const auto& lane) { return lane.parameter == ref; }); };
    CHECK (hasLane (value));
    CHECK (hasLane (containerValue));
    undo.check ("Add Automation Point",
                [&] { phazite::addAutomationPoint (context, value, { phazite::BeatPosition::fromBeats (0.0), 0.2f }); });
    undo.check ("Add Automation Point",
                [&] { phazite::addAutomationPoint (context, value, { phazite::BeatPosition::fromBeats (4.0), 0.8f }); });
    CHECK (phazite::isAutomated (knob));
    CHECK (song.describeUndo() == juce::String ("Undo Add Automation Point"));

    // Removed, the macro takes its curve along in its step; its Undo brings both back.
    undo.check ("Remove Macro", [&] { phazite::removeModulator (context, macro); });
    CHECK (phazite::getAutomationPoints (context, value).empty());
    undo.stepBackOrForth ("Undo", [&] { phazite::undo (model); });
    CHECK (phazite::getAutomationPoints (context, value).size() == 2);
    undo.walkBackAndForth();
}

TEST_CASE ("A control's modulation: a new modulator for it, its modulators, and dragging the amount")
{
    Song song;
    auto& context = song.context;
    const auto a = song.a;
    auto handle = phazite::getParameter (context, song.makeup());
    CHECK_FALSE (phazite::getModulationRange (handle).has_value());

    const auto lfo = phazite::modulateWithNew (handle, ModulatorType::lfo, phazite::defaultModulationAmount);
    REQUIRE (lfo.isValid());
    CHECK (song.describeUndo() == juce::String ("Undo Modulate Output"));
    CHECK (song.namesOf (a) == std::vector<juce::String> { "LFO 1" });

    // One undo step took both back.
    phazite::undo (*song.song);
    CHECK (song.namesOf (a).empty());
    phazite::redo (*song.song);
    REQUIRE (phazite::getModulations (handle).size() == 1);

    const auto modulators = phazite::getModulatorsFor (handle);
    REQUIRE (modulators.size() == 1);
    CHECK (modulators[0].id == lfo);

    // The ring: a new LFO moves both ways, a quarter of the range each.
    handle.setValue (6.0f); // the middle
    const auto range = phazite::getModulationRange (handle);
    REQUIRE (range.has_value());
    CHECK (range->low == doctest::Approx (0.25f));
    CHECK (range->high == doctest::Approx (0.75f));

    {
        auto drag = phazite::beginModulationDrag (handle, lfo);
        REQUIRE (drag != nullptr);
        CHECK (drag->getStartAmount() == doctest::Approx (0.25f));
        drag->setAmount (0.4f);
        drag->setAmount (0.5f);
    }

    CHECK (phazite::getModulations (handle)[0].amount == doctest::Approx (0.5f));
    CHECK (song.describeUndo() == juce::String ("Undo Change Modulation"));
    phazite::undo (*song.song);
    CHECK (phazite::getModulations (handle)[0].amount == doctest::Approx (0.25f));

    phazite::removeModulation (handle, lfo);
    CHECK (phazite::getModulations (handle).empty());
    CHECK_FALSE (phazite::getModulationRange (handle).has_value());
}

TEST_CASE ("A modulator's parameters have names of their own, and a step sequencer's steps are edited one at a time")
{
    Song song;
    auto& context = song.context;
    const auto lfo = phazite::addModulator (context, song.a, ModulatorType::lfo);
    const auto parameters = phazite::getModulatorParameters (context, lfo);
    const auto has = [&parameters] (const char* name)
    { return std::any_of (parameters.begin(), parameters.end(), [name] (const auto& p) { return p.name == juce::String (name); }); };
    CHECK (has ("Wave"));
    CHECK (has ("Rate"));
    CHECK (has ("Depth"));
    CHECK (has ("Polarity"));
    CHECK (phazite::isBipolar (context, lfo));

    auto depth = phazite::getModulatorParameter (context, lfo, "depth");
    REQUIRE (depth.isValid());
    depth.setValue (0.5f);
    CHECK (song.describeUndo() == juce::String ("Undo Change Depth"));

    const auto steps = phazite::addModulator (context, song.a, ModulatorType::steps);
    auto values = phazite::getSteps (context, steps);
    REQUIRE (values.size() >= 2);
    CHECK (values.front() == doctest::Approx (-1.0f)); // rising, from the bottom to the top
    CHECK (values.back() == doctest::Approx (1.0f));

    phazite::setStep (context, steps, 1, 0.5f);
    CHECK (song.describeUndo() == juce::String ("Undo Change Step"));
    CHECK (phazite::getSteps (context, steps)[1] == doctest::Approx (0.5f));
    phazite::undo (*song.song);
    CHECK (phazite::getSteps (context, steps)[1] == doctest::Approx (values[1]));
}

TEST_CASE ("A modulator's value set by hand is held as the song's file holds it: on its parameter's steps, within its range, and none "
           "at its default")
{
    // Modulation's own setter, given a value off its parameter's steps, held the value as given, which a save wrote and an
    // open read on a step: the song opened wasn't the song saved (known bug 263 until 2026-12-04, which the model's fuzzer
    // found). The envelope follower's gain goes from -20 to 20 dB in thousandths, 0 by default.
    Song song;
    const auto follower = phazite::addModulator (song.context, song.a, ModulatorType::envelopeFollower);
    const auto kind = phazite::getModulatorValue (*song.song, follower).value().kind.value();
    const auto index = phazite::devices::findModulatorParameter (kind, "gainDb");
    REQUIRE (index >= 0);
    const auto& gain = phazite::devices::getModulatorParameters (kind)[(size_t) index];
    REQUIRE (gain.step.has_value());

    const auto set = [&] (float value)
    {
        const phazite::UndoStep step (*song.song, "Change Gain");
        phazite::setModulatorValueSetByHand (*song.song, follower, gain, value);
    };

    const auto held = [&]() -> std::optional<float>
    {
        const auto value = phazite::getModulatorValue (*song.song, follower).value();
        const auto* found = value.values.find ((std::uint32_t) index);
        return found != nullptr ? std::optional<float> (*found) : std::nullopt;
    };

    set (12.07005f);
    REQUIRE (held().has_value());
    CHECK (juce::exactlyEqual (*held(), phazite::devices::constrain (gain, 12.07005f)));
    CHECK_FALSE (juce::exactlyEqual (*held(), 12.07005f));
    phazite::test::checkSong (*song.song);

    set (99.0f); // past its range: its end
    REQUIRE (held().has_value());
    CHECK (juce::exactlyEqual (*held(), gain.maximum));
    phazite::test::checkSong (*song.song);

    set (0.0002f); // nearer its default than a step: none, as the song keeps a value at its default
    CHECK_FALSE (held().has_value());
    phazite::test::checkSong (*song.song);

    // A macro's value the same: within 0 to 1.
    const auto macro = phazite::addModulator (song.context, song.a, ModulatorType::macro);

    {
        const phazite::UndoStep step (*song.song, "Change Macro");
        phazite::setMacroValue (*song.song, macro, 1.5f);
    }

    CHECK (juce::exactlyEqual (phazite::getModulatorValue (*song.song, macro).value().value, 1.0f));
    phazite::test::checkSong (*song.song);
}

TEST_CASE ("An LFO moves the synth's cutoff as the song plays")
{
    Song song;
    auto& context = song.context;
    const auto cutoff = song.cutoff();
    auto handle = phazite::getParameter (context, cutoff);
    const auto lfo = phazite::modulateWithNew (handle, ModulatorType::lfo, 0.3f);
    REQUIRE (lfo.isValid());
    phazite::getModulatorParameter (context, lfo, "rate").setValue (8.0f); // fast enough to see within a second

    const auto base = phazite::getValueSetByHand (*song.song, cutoff);
    phazite::test::EnginePlayback playback;
    phazite::playOrStop (*song.song);

    // Sampled as Phazite's engine plays it: it moves, around where it is set.
    std::vector<float> seen;

    for (int i = 0; i < 20; ++i)
    {
        playback.play (0.025);
        seen.push_back (song.valueOf (cutoff));
    }

    CHECK (song.valueOf (cutoff, false) == doctest::Approx (base));
    phazite::stopAndReturn (*song.song);

    const auto [lowest, highest] = std::minmax_element (seen.begin(), seen.end());
    CHECK (*highest > *lowest);
    CHECK (phazite::getValueSetByHand (*song.song, cutoff) == doctest::Approx (base));
}

TEST_CASE ("Modulators and what they modulate are saved with the project, and playing them is no unsaved change")
{
    phazite::test::TemporaryFolder temp;
    juce::String error;
    auto project = phazite::Project::create (temp.folder, "Modulated", error);
    REQUIRE (project != nullptr);
    phazite::test::dispatchPendingMessages();

    phazite::ProjectContext context { phazite::test::getEngineContext() };
    setSong (context, &project->getSong());
    const auto track = phazite::getTrackIDs (project->getSong())[0];
    auto volume = phazite::getVolume (context, track);
    const auto lfo = phazite::modulateWithNew (volume, ModulatorType::lfo, 0.5f);
    const auto macro = phazite::addModulator (context, track, ModulatorType::macro);
    phazite::modulate (context, macro, phazite::getVolume (context, track).getRef(), 0.25f);
    REQUIRE (project->save().wasOk());

    // Played, they move the volume, which changes nothing of the song.
    {
        phazite::test::EnginePlayback playback;
        phazite::playOrStop (project->getSong());
        playback.play (0.5);
        phazite::stopAndReturn (project->getSong());
    }

    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (project->hasUnsavedChanges());

    const auto file = project->getFile();
    setSong (context, nullptr);
    project = nullptr;
    project = phazite::Project::open (file, false, error);
    REQUIRE (project != nullptr);
    setSong (context, &project->getSong());

    CHECK (phazite::getModulators (context, track).size() == 2);
    const auto modulations = phazite::getModulations (context, phazite::getVolume (context, track).getRef());
    REQUIRE (modulations.size() == 2);
    CHECK (modulations[0].modulator == lfo);
    CHECK (modulations[0].amount == doctest::Approx (0.5f));
    CHECK (modulations[1].modulator == macro);
    setSong (context, nullptr);
}

TEST_CASE ("A modulator switched off moves nothing and keeps what it modulates, one undo step either way")
{
    Song song;
    auto& context = song.context;
    const auto cutoff = song.cutoff();
    auto handle = phazite::getParameter (context, cutoff);
    const auto lfo = phazite::modulateWithNew (handle, ModulatorType::lfo, 0.3f);
    REQUIRE (lfo.isValid());
    phazite::getModulatorParameter (context, lfo, "rate").setValue (8.0f); // fast enough to see within a second
    CHECK (phazite::isModulatorOn (context, lfo));
    CHECK (phazite::getModulator (context, lfo)->isOn);
    REQUIRE (phazite::getModulationRange (handle).has_value());
    CHECK (phazite::getModulationRange (handle)->isOn);

    phazite::setModulatorOn (context, lfo, false);
    CHECK (song.describeUndo() == juce::String ("Undo Turn Modulator Off"));
    CHECK_FALSE (phazite::isModulatorOn (context, lfo));
    CHECK_FALSE (phazite::getModulator (context, lfo)->isOn);
    CHECK (phazite::getModulations (context, lfo).size() == 1);

    // Its knob's ring shows where it would move the cutoff, as switched off.
    const auto range = phazite::getModulationRange (handle);
    REQUIRE (range.has_value());
    CHECK_FALSE (range->isOn);
    CHECK (range->high > range->low);

    // Played, the cutoff stays where it is set.
    const auto base = phazite::getValueSetByHand (*song.song, cutoff);

    // As Phazite's engine plays it.
    const auto play = [&song, cutoff]
    {
        phazite::test::EnginePlayback playback;
        phazite::playOrStop (*song.song);
        std::vector<float> seen;

        for (int i = 0; i < 16; ++i)
        {
            playback.play (0.025);
            seen.push_back (song.valueOf (cutoff));
        }

        phazite::stopAndReturn (*song.song);
        return seen;
    };

    for (const auto value : play())
        CHECK (value == doctest::Approx (base));

    // Undone, it is on, and moves the cutoff again; redone, off.
    phazite::undo (*song.song);
    CHECK (phazite::isModulatorOn (context, lfo));
    const auto seen = play();
    const auto [lowest, highest] = std::minmax_element (seen.begin(), seen.end());
    CHECK (*highest > *lowest);

    phazite::redo (*song.song);
    CHECK_FALSE (phazite::isModulatorOn (context, lfo));
    phazite::setModulatorOn (context, lfo, true);
    CHECK (song.describeUndo() == juce::String ("Undo Turn Modulator On"));

    // A macro has no switch.
    const auto macro = phazite::addModulator (context, song.a, ModulatorType::macro);
    phazite::setModulatorOn (context, macro, false);
    CHECK (phazite::isModulatorOn (context, macro));
    CHECK (song.describeUndo() == juce::String ("Undo Add Macro"));
}

TEST_CASE ("Every edit of modulation is one exact undo step, and the walk back through them all and forth gives each song again")
{
    // Modulation.h's edits, each in a step as a command holds it, and ModulationModel.h's, each a step of its own: modulators
    // and a macro added, switched, a step set, a macro renamed and turned, targets set, their amounts changed and cleared, and
    // a modulator removed with what it modulates.
    Song song;
    auto& model = *song.song;
    auto& context = song.context;
    const auto cutoff = song.cutoff(), makeup = song.makeup();
    const auto volume = phazite::getVolume (context, song.a).getRef();
    phazite::test::UndoCheck undo (model);
    ModulatorID lfo, steps, macro, noise;

    const auto inStep = [&undo, &model] (const char* name, const std::function<void()>& edit)
    {
        undo.check (name,
                    [&]
                    {
                        const phazite::UndoStep step (model, name);
                        edit();
                    });
    };

    inStep ("Add LFO", [&] { lfo = phazite::addModulator (model, song.a, ModulatorType::lfo); });
    inStep ("Add Steps", [&] { steps = phazite::addModulator (model, song.a, ModulatorType::steps); });
    inStep ("Add Macro", [&] { macro = phazite::addModulator (model, song.a, ModulatorType::macro); });
    REQUIRE (lfo.isValid());
    REQUIRE (steps.isValid());
    REQUIRE (macro.isValid());
    inStep ("Rename Macro", [&] { phazite::renameMacro (model, macro, "Brightness"); });
    inStep ("Turn Off", [&] { phazite::setModulatorOn (model, steps, false); });
    inStep ("Set Step", [&] { phazite::setModulatorStep (model, steps, 3, -0.5f); });
    inStep ("Modulate", [&] { phazite::setModulation (model, lfo, cutoff, 0.5f); });
    inStep ("Change Amount", [&] { phazite::setModulation (model, lfo, cutoff, -0.25f); });
    inStep ("Modulate Another", [&] { phazite::setModulation (model, lfo, makeup, 0.3f); });
    inStep ("Macro's Target", [&] { phazite::setModulation (model, macro, volume, 0.8f); });
    inStep ("Target Cleared", [&] { phazite::removeModulation (model, lfo, makeup); });

    undo.check (
        "Turn the Macro",
        [&] { phazite::getModulatorParameter (context, macro, phazite::getModulatorParameters (context, macro)[0].id).setValue (0.6f); });
    undo.check ("Change Rate", [&]
                { phazite::getModulatorParameter (context, lfo, phazite::getModulatorParameters (context, lfo)[0].id).setValue (2.0f); });
    undo.check ("Add Random", [&] { noise = phazite::addModulator (context, song.a, ModulatorType::random); });
    undo.check ("Change Step", [&] { phazite::setStep (context, steps, 0, 0.75f); });
    undo.check ("Turn Modulator On", [&] { phazite::setModulatorOn (context, steps, true); });
    undo.check ("Rename Macro as the UI does", [&] { phazite::renameMacro (context, macro, "Air"); });
    undo.check ("Modulate as the UI does", [&] { phazite::modulate (context, noise, makeup, 0.4f); });
    undo.check ("Remove Modulation", [&] { phazite::removeModulation (context, noise, makeup); });
    undo.check ("Remove LFO", [&] { phazite::removeModulator (context, lfo); });
    CHECK (phazite::getModulations (model, cutoff).empty());
    inStep ("Remove Macro", [&] { phazite::removeModulator (model, macro); });
    CHECK (phazite::getModulations (model, volume).empty());
    CHECK (undo.getNumSteps() == 21);

    undo.walkBackAndForth();
    phazite::test::checkSong (model);
}
