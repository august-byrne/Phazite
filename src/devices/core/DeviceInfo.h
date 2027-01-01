// SPDX-License-Identifier: AGPL-3.0-or-later
// What a device is and what its parameters are, without any engine (docs/design.md, section 24). The DSP of each of
// Phazite's devices describes itself with these: the model names its parameters by them (src/model/devices/), which
// automation and modulators move, editors show them, and the DSP reads their current values from its runner
// (engine/nodes/DeviceRunner.h). Type and parameter IDs are saved in projects (model/base/internal/Schema.h).
#pragma once

#include "DeviceParameter.h"

#include <juce_core/juce_core.h>

#include <optional>
#include <span>
#include <string_view>

namespace phazite::devices
{
// What a parameter's value means, so that editors can show it ("-6.0 dB", "1.20 kHz", "35 %") and move it well.
enum class Unit
{
    none, // a plain number
    decibels,
    hertz,
    milliseconds,
    seconds,
    percent, // a fraction shown as a percentage: 0.35 is "35 %"
    semitones,
    cents,
    note,   // a note's number, in whole steps: 60 is middle C, shown as "C4"
    ratio,  // a compressor's ratio: 4 is "4:1"
    pan,    // from -1 (left) to 1 (right): "Center", "30% left"
    choice, // a whole number that picks one of the parameter's choices
    toggle, // 0 (off) or 1 (on)
    degrees // an angle, as a part of a turn: 90 is "90°", a quarter of a cycle
};

// How a knob's travel spreads a parameter's range, which automation and modulation follow too (a straight automation line
// is an even turn of the knob).
enum class Scale
{
    linear,     // evenly, or skewed so that a midpoint is halfway along (ParameterInfo::midpoint)
    logarithmic // evenly in ratios, from a minimum above 0: each part of the travel multiplies the value as much, as a
                // frequency knob goes through as many octaves in each (Ableton Live's filters, FabFilter's)
};

struct ParameterInfo
{
    std::string_view id {};   // saved in projects
    std::string_view name {}; // what editors call it, such as "Cutoff"
    float minimum = 0.0f;
    float maximum = 1.0f;
    float defaultValue = 0.0f;
    Unit unit = Unit::none;

    // For a skewed linear range, such as a time: the value halfway along a knob's travel.
    std::optional<float> midpoint {};

    // For Unit::choice: what each whole number from the minimum up means.
    std::span<const std::string_view> choices {};

    // For a parameter that moves in steps of its own (a count, say), from its minimum: the step. Choices and toggles move
    // in whole numbers without one.
    std::optional<float> step {};

    // For Unit::choice: the name each choice is saved by in projects and presets (model/base/internal/Schema.h: VALUES), as
    // many as there are choices: so that what editors show can change (or be translated) without changing what songs hold.
    // Every choice has them (isValid() holds it to that): a list of numbers or signs that reads the same in every language
    // ("1", "2x") may be its own. After what descriptions give in order.
    std::span<const std::string_view> choiceIDs {};

    // How the knob's travel spreads the range. Every parameter in hertz whose range starts above 0 is logarithmic (isValid()
    // holds it to that), without a midpoint. After what descriptions give in order.
    Scale scale = Scale::linear;

    // For Unit::choice: whether its choices are a scale, each a number or a note length, in order (8, 12, 16 bands; 1/16,
    // 1/8, 1/4), which an editor shows as buttons where they are two or three and as a knob that steps through them where
    // they are more. After what descriptions give in order.
    bool choicesAreAScale = false;

    // What it does, as its control's tooltip says it after its name: a sentence's worth, without its name and without a full
    // stop ("how fast the gain goes down: a compressor gripping, a gate closing"); empty where its name says enough. Not
    // saved. Last, after what descriptions give in order.
    std::string_view help {};
};

// Whether a description holds together: a range with the default in it, a midpoint strictly inside it, whole numbers
// for choices and toggles, as many choices as the range has whole numbers, and a step above 0; and a logarithmic scale for
// one in hertz from above 0, with neither a midpoint nor a step; and a scale of choices only among choices.
bool isValid (const ParameterInfo&);

// A choice's description with its choices marked as a scale (choicesAreAScale).
constexpr ParameterInfo asScale (ParameterInfo parameter)
{
    parameter.choicesAreAScale = true;
    return parameter;
}

// A knob's travel over a parameter's range as plain numbers, which the audio thread copies and uses without allocating:
// where a value is along it, from 0 to 1, and the value at a place along it (within the range, not yet on its steps), and
// a value put on its steps. The same mapping as getRange()'s.
struct Travel
{
    float minimum = 0.0f, maximum = 1.0f;
    float skew = 1.0f; // a linear scale's, as juce::NormalisableRange's: 1 for none
    float step = 0.0f; // 0 for none
    bool logarithmic = false;

    float toPosition (float value) const noexcept;
    float fromPosition (float position) const noexcept;
    float snap (float value) const noexcept;
};

Travel getTravel (const ParameterInfo&);

// The range a knob moves through, as JUCE's controls take it: along its scale (skewed so that the midpoint is halfway
// along, or logarithmic), in whole steps for choices and toggles, and in its steps for one that has them.
juce::NormalisableRange<float> getRange (const ParameterInfo&);

// A value as the parameter allows it: within its range, whole for choices and toggles, and on a step for one that has
// them.
float constrain (const ParameterInfo&, float value);

// For Unit::choice: the name a choice is saved by (its choiceIDs), by its index from the minimum; empty for an index
// that isn't one. And the index of the choice a name names, or nothing.
std::string_view getChoiceName (const ParameterInfo&, int index);
std::optional<int> findChoice (const ParameterInfo&, std::string_view name);

//==============================================================================
enum class DeviceKind
{
    instrument, // turns notes into sound
    effect      // changes the sound that comes in
};

// What a device does to the sound, by kind: the family it is of, as a user would group it (a compressor and a limiter are both
// dynamics). Every description says its own: there is no default.
enum class DeviceFamily
{
    instrument, // an instrument, or a device of none of these kinds (a plug-in)
    dynamics,   // the Compressor, the Multiband, the Limiter
    tone,       // the EQ, the Filter
    drive,      // the Saturator, the Amp, Age
    space,      // the Delay, the Reverb
    motion,     // Motion
    stereo,     // the utilities, which leave the sound's character alone: Stereo, the Tuner
    voice       // the Vocoder
};

// How a kind of device is played, which never changes while it lives, read by what plays it (engine/nodes/DeviceRunner.h,
// engine/core/Engine.cpp) without asking the device: none of them for most devices, which leave these as they are.
struct DeviceTraits
{
    // It takes a block whole, with its moved parameters' values as changes at their samples (ProcessContext::changes),
    // rather than a stretch at a time with their values: a plug-in in a helper process, to which each call is a round trip.
    bool takesWholeBlocks = false;

    // An instrument that takes its blocks whole may be handed a block early, before the engine plays the tracks, so that it
    // plays meanwhile beside the others (a plug-in instrument, in its helper process): Processor::start() takes the block as
    // process() would, and the next process(), of the same block, only takes what it played into its channels.
    bool startsEarly = false;

    // An instrument plays each MIDI channel's notes apart (a plug-in), rather than take every channel as one (Phazite's own,
    // which let go of a pitch at its first note-off): its runner hands one of those a note-off only where no other channel
    // still holds the pitch.
    bool playsChannelsApart = false;

    // An effect delays the copy of what came in for its mix (ProcessContext::dry) itself, as much as it delays its own
    // sound, rather than leave that to its runner: an effect that plays at twice the rate, whose filters there and back turn
    // the phase of the top octave as they delay the sound, passes the copy through the same filters, so that the two meet
    // in phase at any mix (merely delayed, the copy cancelled the highs: 10 dB down at 18 kHz, half and half).
    bool delaysDry = false;
};

struct DeviceInfo
{
    std::string_view typeID; // saved in projects as the device's type
    // The folder its presets are kept in, among Phazite's and the user's presets ("EQ": resources/presets/EQ), a literal of
    // its own beside its name, so that changing (or translating) the name a user reads moves no preset.
    std::string_view presetFolder {};
    std::string_view name; // what menus and the mixer call it, such as "Synth"
    DeviceKind kind = DeviceKind::effect;
    // No default: CI's GCC builds refuse a description by name without it (-Wmissing-field-initializers, as an error), where
    // MSVC takes the first, instrument; tests/DeviceEditorTests.cpp checks that each of Phazite's own effects says another.
    DeviceFamily family;
    std::span<const ParameterInfo> parameters {};

    // Whether the device listens to a sidechain: another track's sound, such as a kick that a compressor turns a bass
    // down to. Its runner hands it the sound of the track picked as the source (ProcessContext::sidechain).
    bool hasSidechain = false;

    // For a device with many parameters, such as the drum sampler's thousands: how it finds one by its ID at once, rather than
    // by a search through them all (findParameter()); -1 for none. Nothing for the others.
    int (*findByID) (std::string_view id) = nullptr;

    // How it is played (DeviceTraits): last, so that a device without any writes nothing.
    DeviceTraits traits {};
};

// An effect's parameter with this ID is its mix: how much of what it puts out is its effect, from 0 (only what comes
// in) to 1. Its runner applies it (engine/nodes/DeviceRunner.h), so the DSP itself ignores it.
inline constexpr std::string_view mixParameterID = "mix";

// The index of the parameter with that ID among the device's parameters, or -1.
int findParameter (const DeviceInfo&, std::string_view id);

// Whether the device has a type ID and a name, and parameters that are valid, with IDs that are unique and not empty; and
// traits that hold together as its runner and the engine take them: one that starts early takes its blocks whole (what it
// is handed early is a whole block's changes) and is an instrument (the engine hands its blocks early only to a track's
// instrument); one that delays its copy for the mix is an effect (an instrument has no mix).
bool isValid (const DeviceInfo&);
} // namespace phazite::devices
