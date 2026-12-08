// SPDX-License-Identifier: AGPL-3.0-or-later
// How devices describe themselves and their parameters, without any engine (src/devices/core/DeviceInfo.h).
#include "TestHelpers.h"
#include "devices/core/DeviceInfo.h"
#include "devices/core/DeviceParameter.h"
#include "devices/core/ParameterTable.h"
#include "devices/core/ParameterTexts.h"
#include "devices/core/Values.h"
#include "devices/drums/DrumSampler.h"
#include "devices/dynamics/Multiband.h"
#include "devices/eq/Equalizer.h"
#include "devices/fm/FmSynth.h"
#include "devices/stereo/Stereo.h"
#include "devices/synth/Synth.h"

#include <array>
#include <cstddef>
#include <limits>
#include <type_traits>
#include <utility>

namespace
{
namespace devices = phazite::devices;

constexpr std::string_view shapes[] = { "Sine", "Saw", "Square" };

constexpr devices::ParameterInfo cutoff { .id = "cutoff",
                                          .name = "Cutoff",
                                          .minimum = 20.0f,
                                          .maximum = 20000.0f,
                                          .defaultValue = 2000.0f,
                                          .unit = devices::Unit::hertz,
                                          .scale = devices::Scale::logarithmic };

constexpr devices::ParameterInfo release { .id = "release",
                                           .name = "Release",
                                           .minimum = 1.0f,
                                           .maximum = 1000.0f,
                                           .defaultValue = 100.0f,
                                           .unit = devices::Unit::milliseconds,
                                           .midpoint = 100.0f };

constexpr devices::ParameterInfo shape { .id = "shape",
                                         .name = "Shape",
                                         .minimum = 0.0f,
                                         .maximum = 2.0f,
                                         .defaultValue = 1.0f,
                                         .unit = devices::Unit::choice,
                                         .choices = shapes,
                                         .choiceIDs = shapes };

constexpr devices::ParameterInfo bypass { .id = "bypass", .name = "Bypass", .unit = devices::Unit::toggle };

// The texts of parts that repeat (devices/core/ParameterTexts.h), made as the program compiles: each part's fields in order,
// after its number, from the first number given on.
constexpr std::string_view bandFields[] = { "On", "Gain" };
constexpr auto bandIDs = devices::makePartTexts<8> ("band", 1, "", bandFields);
constexpr auto bandNames = devices::makePartTexts<8> ("Band ", 1, " ", bandFields);
static_assert (bandIDs.size() == 16);
static_assert (bandIDs[0].view() == "band1On" && bandIDs[1].view() == "band1Gain" && bandIDs[15].view() == "band8Gain");
static_assert (bandNames[0].view() == "Band 1 On" && bandNames[14].view() == "Band 8 On");

constexpr std::string_view padFields[] = { "Level", "VelocityToCutoff" };
constexpr auto padIDs = devices::makePartTexts<128> ("pad", 0, "", padFields);
static_assert (padIDs[0].view() == "pad0Level" && padIDs[20].view() == "pad10Level" && padIDs[72].view() == "pad36Level");
static_assert (padIDs[255].view() == "pad127VelocityToCutoff");

// A device's table (devices/core/ParameterTable.h), each parameter at the place its enum names, in any order; a part's fields
// by the part's own enum, from where the part starts. Only a complete table is made: the compiler refuses the others, which
// these predicates show (a place left out: not complete; a place set twice, one outside the table, a parameter without an
// ID: not valid).
enum TableParameter
{
    tableGain,
    tableBand,
    numTableParameters = tableBand + 2
};

enum TableBandField
{
    tableBandOn,
    tableBandGain
};

constexpr devices::ParameterInfo described (std::string_view id)
{
    return { .id = id, .name = id };
}

template <typename Fill>
constexpr devices::ParameterTable<numTableParameters> fillTable (Fill&& filler)
{
    devices::ParameterTable<numTableParameters> table;
    filler (table);
    return table;
}

constexpr auto tableComplete = fillTable (
    [] (auto& table)
    {
        table.template set<TableBandField> ({ { tableBandGain, described ("bandGain") }, { tableBandOn, described ("bandOn") } },
                                            tableBand);
        table.set ({ { tableGain, described ("gain") } });
    });
static_assert (tableComplete.isValid() && tableComplete.isComplete());
static_assert (tableComplete.make()[tableGain].id == "gain" && tableComplete.make()[tableBand].id == "bandOn"
               && tableComplete.make()[tableBand + (int) tableBandGain].id == "bandGain");

constexpr auto tableWithHole =
    fillTable ([] (auto& table) { table.set ({ { tableGain, described ("gain") }, { tableBand, described ("bandOn") } }); });
static_assert (tableWithHole.isValid() && ! tableWithHole.isComplete());

constexpr auto tableSetTwice = fillTable (
    [] (auto& table)
    {
        table.set ({ { tableGain, described ("gain") }, { tableBand, described ("bandOn") }, { tableBand, described ("bandGain") } });
        table.set (tableBand + (int) tableBandGain, described ("bandGain"));
    });
static_assert (! tableSetTwice.isValid() && ! tableSetTwice.isComplete());

constexpr auto tableOutside = fillTable (
    [] (auto& table)
    {
        table.set ({ { tableGain, described ("gain") }, { numTableParameters, described ("beyond") } });
        table.template set<TableBandField> ({ { tableBandOn, described ("bandOn") }, { tableBandGain, described ("bandGain") } },
                                            tableBand);
    });
static_assert (! tableOutside.isValid());

constexpr auto tableWithoutID = fillTable (
    [] (auto& table)
    {
        table.set ({ { tableGain, described ({}) } });
        table.template set<TableBandField> ({ { tableBandOn, described ("bandOn") }, { tableBandGain, described ("bandGain") } },
                                            tableBand);
    });
static_assert (! tableWithoutID.isValid() && ! tableWithoutID.isComplete());

constexpr auto tableMade =
    devices::makeParameterTable<numTableParameters> ({ { tableBand, described ("bandOn") },
                                                       { tableGain, described ("gain") },
                                                       { TableParameter (tableBand + (int) tableBandGain), described ("bandGain") } });
static_assert (tableMade.size() == numTableParameters && tableMade[tableGain].id == "gain"
               && tableMade[tableBand + (int) tableBandGain].id == "bandGain");
} // namespace

TEST_CASE ("A frequency's knob travels logarithmically, a time's is skewed around its midpoint, and a choice's is whole")
{
    // A frequency goes through as many octaves in each part of its knob's travel: 20 Hz to 20 kHz is 20 * 1000^p at p.
    REQUIRE (devices::isValid (cutoff));
    const auto range = devices::getRange (cutoff);
    const auto travel = devices::getTravel (cutoff);
    CHECK (travel.logarithmic);

    for (const auto& [position, hertz] : { std::pair { 0.0f, 20.0f }, std::pair { 0.25f, 112.468f }, std::pair { 0.5f, 632.456f },
                                           std::pair { 0.75f, 3556.56f }, std::pair { 1.0f, 20000.0f } })
    {
        CAPTURE (position);
        CHECK (range.convertFrom0to1 (position) == doctest::Approx (hertz).epsilon (0.0001));
        CHECK (travel.fromPosition (position) == doctest::Approx (hertz).epsilon (0.0001));
        CHECK (range.convertTo0to1 (hertz) == doctest::Approx (position).epsilon (0.0001));
        CHECK (travel.toPosition (hertz) == doctest::Approx (position).epsilon (0.0001));
    }

    // A time's is skewed around its midpoint, as JUCE's range skews it, and the travel the engine holds is the same.
    REQUIRE (devices::isValid (release));
    const auto times = devices::getRange (release);
    const auto timeTravel = devices::getTravel (release);
    CHECK_FALSE (timeTravel.logarithmic);
    CHECK (times.convertFrom0to1 (0.5f) == doctest::Approx (100.0f).epsilon (0.001));

    for (const auto position : { 0.0f, 0.1f, 0.33f, 0.5f, 0.9f, 1.0f })
    {
        CHECK (timeTravel.fromPosition (position) == doctest::Approx (times.convertFrom0to1 (position)).epsilon (1.0e-6));
        CHECK (timeTravel.toPosition (times.convertFrom0to1 (position)) == doctest::Approx (position).epsilon (1.0e-5));
    }

    REQUIRE (devices::isValid (shape));
    CHECK (devices::getRange (shape).interval == doctest::Approx (1.0f));
    CHECK (devices::constrain (shape, 1.4f) == doctest::Approx (1.0f));
    CHECK (devices::constrain (shape, 7.0f) == doctest::Approx (2.0f));
    CHECK (devices::constrain (cutoff, 5.0f) == doctest::Approx (20.0f));
    CHECK (devices::constrain (cutoff, std::numeric_limits<float>::quiet_NaN()) == doctest::Approx (2000.0f));

    REQUIRE (devices::isValid (bypass));
    CHECK (devices::constrain (bypass, 0.7f) == doctest::Approx (1.0f));
}

TEST_CASE ("A device parameter's description must hold together")
{
    auto p = cutoff;
    p.defaultValue = 30000.0f; // outside the range
    CHECK_FALSE (devices::isValid (p));

    p = release;
    p.midpoint = 1.0f; // not strictly inside
    CHECK_FALSE (devices::isValid (p));

    p = cutoff;
    p.midpoint = 632.0f; // a frequency's knob is logarithmic, with no midpoint
    CHECK_FALSE (devices::isValid (p));

    p = cutoff;
    p.scale = devices::Scale::linear; // a frequency's knob is logarithmic
    CHECK_FALSE (devices::isValid (p));

    p = release;
    p.midpoint = {};
    p.scale = devices::Scale::logarithmic; // only a frequency's
    CHECK_FALSE (devices::isValid (p));

    p = cutoff;
    p.minimum = 20000.0f; // an empty range
    CHECK_FALSE (devices::isValid (p));

    p = cutoff;
    p.id = {};
    CHECK_FALSE (devices::isValid (p));

    p = shape;
    p.maximum = 3.0f; // four values, three choices
    CHECK_FALSE (devices::isValid (p));

    p = shape;
    p.defaultValue = 0.5f; // not a whole number
    CHECK_FALSE (devices::isValid (p));

    p = shape;
    p.midpoint = 1.0f; // whole steps can't be skewed
    CHECK_FALSE (devices::isValid (p));

    p = cutoff;
    p.choices = shapes; // only choices have choices
    CHECK_FALSE (devices::isValid (p));

    p = bypass;
    p.maximum = 2.0f; // a toggle is 0 or 1
    CHECK_FALSE (devices::isValid (p));
}

TEST_CASE ("A device finds its parameters by ID, and their IDs must be unique")
{
    const std::array parameters { cutoff, shape, bypass };
    devices::DeviceInfo device { .typeID = "phaziteTest",
                                 .name = "Test",
                                 .kind = devices::DeviceKind::effect,
                                 .family = devices::DeviceFamily::instrument,
                                 .parameters = parameters };

    CHECK (devices::isValid (device));
    CHECK (devices::findParameter (device, "cutoff") == 0);
    CHECK (devices::findParameter (device, "bypass") == 2);
    CHECK (devices::findParameter (device, "resonance") == -1);

    const std::array twice { cutoff, shape, cutoff };
    device.parameters = twice;
    CHECK_FALSE (devices::isValid (device));

    device.parameters = parameters;
    device.typeID = {};
    CHECK_FALSE (devices::isValid (device));
}

TEST_CASE ("A device's traits must hold together: one that starts early is an instrument that takes its blocks whole")
{
    // As the runner and the engine take them (engine/nodes/DeviceRunner.cpp: start(); engine/core/Engine.cpp): what an
    // instrument is handed early is a whole block's changes, and only a track's instrument is; only an effect has a mix,
    // whose copy one may delay itself.
    using Kind = devices::DeviceKind;
    const auto valid = [] (Kind kind, devices::DeviceTraits traits)
    {
        return devices::isValid (devices::DeviceInfo { .typeID = "phaziteTest",
                                                       .name = "Test",
                                                       .kind = kind,
                                                       .family = devices::DeviceFamily::instrument,
                                                       .traits = traits });
    };

    CHECK (valid (Kind::effect, {}));
    CHECK (valid (Kind::instrument, {}));
    CHECK (valid (Kind::instrument, { .takesWholeBlocks = true, .startsEarly = true, .playsChannelsApart = true }));
    CHECK (valid (Kind::effect, { .takesWholeBlocks = true, .playsChannelsApart = true }));
    CHECK (valid (Kind::effect, { .delaysDry = true }));

    CHECK_FALSE (valid (Kind::instrument, { .startsEarly = true }));
    CHECK_FALSE (valid (Kind::effect, { .takesWholeBlocks = true, .startsEarly = true }));
    CHECK_FALSE (valid (Kind::instrument, { .delaysDry = true }));
}

TEST_CASE ("A switch reads as on or off and a choice as its enum, kept within its choices where asked")
{
    enum class Shape
    {
        sine,
        saw,
        square
    };

    const std::array values { 0.0f, 1.0f, 2.0f, 7.0f, -1.0f };
    CHECK_FALSE (devices::isOn (values, 0));
    CHECK (devices::isOn (values, 1));
    CHECK (devices::choice<Shape> (values, 0) == Shape::sine);
    CHECK (devices::choice<Shape> (values, 2) == Shape::square);
    CHECK (devices::choice<int> (values, 3) == 7);
    CHECK (devices::choice<Shape> (values, 3, 3) == Shape::square);
    CHECK (devices::choice<Shape> (values, 4, 3) == Shape::sine);

    // What its runner hands it is whole, but a value between two choices reads as the nearer.
    const std::array between { 0.4f, 1.6f };
    CHECK (devices::choice<Shape> (between, 0) == Shape::sine);
    CHECK (devices::choice<Shape> (between, 1) == Shape::square);

    // A value its runner didn't constrain (one an editor holds) reads, with the count, as one of the choices whatever it is:
    // the nearest, the last above them, the first below them or for no number at all. A switch is on above a half.
    constexpr auto infinity = std::numeric_limits<float>::infinity();
    const std::array unconstrained { 1.5f, 7.0f, -3.0f, std::numeric_limits<float>::quiet_NaN(), infinity, -infinity, 1.0e30f, 0.5f };
    const auto read = [&unconstrained] (int place) { return devices::choice<Shape> (unconstrained, place, 3); };
    CHECK (read (0) == Shape::square); // 1.5 rounds away from 0, to the third
    CHECK (read (1) == Shape::square);
    CHECK (read (2) == Shape::sine);
    CHECK (read (3) == Shape::sine);
    CHECK (read (4) == Shape::square);
    CHECK (read (5) == Shape::sine);
    CHECK (read (6) == Shape::square);
    CHECK (devices::choice<int> (unconstrained, 0, 2) == 1);
    CHECK (devices::isOn (unconstrained, 0));
    CHECK_FALSE (devices::isOn (unconstrained, 3));
    CHECK_FALSE (devices::isOn (unconstrained, 7));

    // A value read alone (a parameter's handle's, as an editor reads it): a switch on above a half, a choice the nearest whole
    // number, a half away from 0; with the count, kept within the choices, and the first for no number at all.
    constexpr auto noNumber = std::numeric_limits<float>::quiet_NaN();
    CHECK_FALSE (devices::isOn (0.0f));
    CHECK_FALSE (devices::isOn (0.49f));
    CHECK_FALSE (devices::isOn (0.5f));
    CHECK (devices::isOn (0.51f));
    CHECK (devices::isOn (1.0f));
    CHECK_FALSE (devices::isOn (noNumber));
    CHECK (devices::choice<int> (0.0f) == 0);
    CHECK (devices::choice<int> (0.49f) == 0);
    CHECK (devices::choice<int> (0.5f) == 1);
    CHECK (devices::choice<int> (0.51f) == 1);
    CHECK (devices::choice<int> (1.0f) == 1);
    CHECK (devices::choice<int> (2.5f) == 3);
    CHECK (devices::choice<Shape> (2.0f) == Shape::square);
    CHECK (devices::choice<Shape> (0.5f, 3) == Shape::saw);
    CHECK (devices::choice<Shape> (2.6f, 3) == Shape::square);
    CHECK (devices::choice<Shape> (-0.5f, 3) == Shape::sine);
    CHECK (devices::choice<Shape> (noNumber, 3) == Shape::sine);
}

namespace
{
// Whether a value and a Count read as a choice with that count: an int does, a parameter's enumerator doesn't.
template <typename Count>
concept ReadsAsCount = requires (float value, Count count) { devices::choice<int> (value, count); };

static_assert (ReadsAsCount<int>);
static_assert (! ReadsAsCount<devices::Stereo::Parameter>);
static_assert (! ReadsAsCount<devices::Equalizer::Parameter>);
static_assert (! ReadsAsCount<devices::DeviceParameter>);
} // namespace

TEST_CASE ("A device's parameter is made from its enum or its own function, never from a field, a band's number or a number")
{
    using devices::DeviceParameter, devices::DrumSampler, devices::Equalizer, devices::FmSynth, devices::Multiband, devices::Stereo,
        devices::Synth;

    // From the device's enum of its parameters, and from what its function that works one out from a part gives.
    static_assert (std::is_convertible_v<Stereo::Parameter, DeviceParameter>);
    static_assert (std::is_convertible_v<Synth::Parameter, DeviceParameter>);
    static_assert (std::is_convertible_v<Equalizer::Parameter, DeviceParameter>);
    static_assert (std::is_convertible_v<DrumSampler::Parameter, DeviceParameter>);
    static_assert (std::is_convertible_v<Multiband::Global, DeviceParameter>);
    static_assert (std::is_same_v<decltype (Equalizer::getParameterIndex (0, Equalizer::gain)), DeviceParameter>);
    static_assert (std::is_same_v<decltype (DrumSampler::getParameterIndex (0, DrumSampler::level)), DeviceParameter>);
    static_assert (std::is_same_v<decltype (FmSynth::getParameterIndex (0, FmSynth::ratio)), DeviceParameter>);
    static_assert (std::is_same_v<decltype (Synth::getParameter (0, Synth::oscPitch)), DeviceParameter>);
    static_assert (std::is_same_v<decltype (Synth::getEnvelopeParameter (0, Synth::envAttack)), DeviceParameter>);
    static_assert (std::is_same_v<decltype (Synth::getLfoParameter (0, Synth::lfoRate)), DeviceParameter>);
    static_assert (std::is_same_v<decltype (Synth::getModParameter (0, Synth::modAmount)), DeviceParameter>);
    static_assert (std::is_same_v<decltype (Multiband::getBandParameter (0, Multiband::post)), DeviceParameter>);
    static_assert (std::is_same_v<decltype (Multiband::getPointParameter (0, 0, devices::curves::pointX)), DeviceParameter>);
    static_assert (std::is_same_v<decltype (Multiband::getSoloParameter (0)), DeviceParameter>);

    // Never from a part's field, a band's number or a plain number, made or passed.
    static_assert (! std::is_constructible_v<DeviceParameter, Equalizer::Field>);
    static_assert (! std::is_convertible_v<Equalizer::Field, DeviceParameter>);
    static_assert (! std::is_constructible_v<DeviceParameter, DrumSampler::Field>);
    static_assert (! std::is_constructible_v<DeviceParameter, FmSynth::Field>);
    static_assert (! std::is_constructible_v<DeviceParameter, Synth::OscillatorField>);
    static_assert (! std::is_constructible_v<DeviceParameter, Synth::EnvelopeField>);
    static_assert (! std::is_constructible_v<DeviceParameter, Synth::LfoField>);
    static_assert (! std::is_constructible_v<DeviceParameter, Synth::ModField>);
    static_assert (! std::is_constructible_v<DeviceParameter, Multiband::BandField>);
    static_assert (! std::is_constructible_v<DeviceParameter, Multiband::Band>);
    static_assert (! std::is_constructible_v<DeviceParameter, devices::curves::PointField>);
    static_assert (! std::is_constructible_v<DeviceParameter, int>);
    static_assert (! std::is_convertible_v<int, DeviceParameter>);
    static_assert (! std::is_constructible_v<DeviceParameter, std::size_t>);
    static_assert (std::is_trivially_copyable_v<DeviceParameter>);

    // At the place its enum or the device's function names, which it reads as.
    CHECK (DeviceParameter (Stereo::gain).getIndex() == (int) Stereo::gain);
    CHECK (Equalizer::getParameterIndex (2, Equalizer::gain).getIndex() == 2 * Equalizer::fieldsPerBand + (int) Equalizer::gain);
    CHECK (Multiband::getSoloParameter (Multiband::mid).getIndex() == (int) Multiband::midSolo);
    CHECK ((int) DeviceParameter::atIndex (7) == 7);
}
