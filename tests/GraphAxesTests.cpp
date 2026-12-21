// SPDX-License-Identifier: AGPL-3.0-or-later
// The numbers along the axes of every graph whose x is frequency in hertz and whose y is a level in decibels (the EQ's, the
// Filter's, the synths' filter, Motion's three pictures, the Multiband's bands, the Saturator's band and the Vocoder's bands:
// graph::placeAxisLabels(), src/ui/devices/DeviceGraph.h), in every view of each editor, at a third of the dock, at the
// default dock and at a 1920 by 1080 window's: none meeting another, past its graph's edge or under what the graph draws
// along its top; and at the default dock, both axes named and numbered.
#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "devices/dsp/MultimodeFilter.h"
#include "devices/dynamics/Multiband.h"
#include "devices/eq/Equalizer.h"
#include "devices/filter/FilterEffect.h"
#include "devices/fm/FmSynth.h"
#include "devices/motion/Motion.h"
#include "devices/saturation/Saturator.h"
#include "devices/synth/Synth.h"
#include "devices/vocoder/Vocoder.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/Devices.h"
#include "model/project/internal/Project.h"
#include "ui/components/DisplayTicker.h"
#include "ui/devices/DeviceEditorBase.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/DeviceGraph.h"
#include "ui/devices/DeviceLayout.h"
#include "ui/devices/VocoderEditor.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace
{
using phazite::test::AppLook;
using phazite::test::forEveryView;
using phazite::test::SongWithDevice;
using phazite::ui::graph::AxisLabels;
using phazite::ui::graph::PlacedText;

// What a label is: an axis's unit, a level's number (0, or signed: "+12", "-24"), or a frequency's ("50", "1k").
bool isUnit (const juce::String& text)
{
    return text == "Hz" || text == "dB";
}

bool isLevel (const juce::String& text)
{
    return text == "0" || text.startsWithChar ('+') || text.startsWithChar ('-');
}

juce::StringArray getTexts (const std::vector<PlacedText>& labels)
{
    juce::StringArray texts;

    for (const auto& label : labels)
        texts.add (label.text);

    return texts;
}

// The devices whose editors have such graphs, and the kind of each graph's levels: an EQ's gains, a response's, or a level
// alone (a spectrum's, the Vocoder's lights).
enum class Levels
{
    gains,
    response,
    levelAlone
};

const std::map<std::string, Levels> graphed {
    { phazite::devices::Equalizer::typeID, Levels::gains },      { phazite::devices::FilterEffect::typeID, Levels::response },
    { phazite::devices::Synth::typeID, Levels::response },       { phazite::devices::FmSynth::typeID, Levels::response },
    { phazite::devices::Motion::typeID, Levels::response },      { phazite::devices::Multiband::typeID, Levels::response },
    { phazite::devices::Saturator::typeID, Levels::levelAlone }, { phazite::devices::Vocoder::typeID, Levels::levelAlone },
};
} // namespace

TEST_CASE ("Every graph of frequency against level numbers both its axes, each number clear of the others, of its graph's edges "
           "and of what the graph draws along its top, in every view at three dock sizes")
{
    AppLook look;
    std::set<std::string> seen;

    for (const auto* info : phazite::getOwnDevices())
    {
        const auto typeID = std::string (info->typeID);
        CAPTURE (typeID);
        SongWithDevice song (typeID.c_str());
        auto editor = phazite::ui::createDeviceEditor (song.getDevice());
        auto* base = dynamic_cast<phazite::ui::DeviceEditorBase*> (editor.get());

        if (base == nullptr)
        {
            editor = nullptr;
            continue;
        }

        // The dock's sizes in a 1280 by 800 window and a 1920 by 1080 one, and a third of the first.
        for (const auto& [width, height] : { std::pair { 184, 272 }, std::pair { 552, 272 }, std::pair { 1192, 398 } })
        {
            CAPTURE (width);
            const auto atDefault = width == 552;
            phazite::test::TestWindow window (*editor, width, std::max (height, base->getMinimumHeightAtWidth (width)));

            forEveryView (*base,
                          [&]
                          {
                              for (auto* graph : phazite::test::findAll<AxisLabels> (*base))
                              {
                                  auto* component = dynamic_cast<juce::Component*> (graph);
                                  REQUIRE (component != nullptr);

                                  if (! component->isShowing())
                                      continue;

                                  seen.insert (typeID);
                                  CHECK (graphed.contains (typeID)); // only these have such graphs
                                  const auto& labels = graph->getAxisLabels();
                                  const auto texts = getTexts (labels);
                                  CAPTURE (component->getTitle());
                                  CAPTURE (component->getWidth());
                                  CAPTURE (component->getHeight());
                                  CAPTURE (texts.joinIntoString (" "));

                                  // Inside the graph, under the band along its top its readouts and controls take, clear of its
                                  // controls there (its types, its slopes), and none meeting another.
                                  const auto bounds = component->getLocalBounds().toFloat();

                                  for (size_t i = 0; i < labels.size(); ++i)
                                  {
                                      CAPTURE (labels[i].text);
                                      CHECK (bounds.contains (labels[i].box));
                                      CHECK_FALSE (labels[i].box.intersects (graph->getTakenTop()));

                                      for (auto* child : component->getChildren())
                                          if (child->isVisible())
                                              CHECK_FALSE (labels[i].box.intersects (child->getBounds().toFloat()));

                                      for (auto j = i + 1; j < labels.size(); ++j)
                                          CHECK_FALSE (labels[i].box.intersects (labels[j].box));
                                  }

                                  // A unit never alone: "dB" only with a level's number, "Hz" only with a frequency's.
                                  const auto levels =
                                      std::count_if (texts.begin(), texts.end(), [] (const auto& t) { return isLevel (t); });
                                  const auto frequencies = std::count_if (texts.begin(), texts.end(),
                                                                          [] (const auto& t) { return ! isLevel (t) && ! isUnit (t); });
                                  CHECK ((texts.contains ("dB") ? levels > 0 : true));
                                  CHECK ((texts.contains ("Hz") ? frequencies > 0 : true));

                                  if (! atDefault)
                                      continue;

                                  // At the default dock, both axes named and 1 kHz numbered; 0 dB wherever a number fits
                                  // between its line and the band along the graph's top (not on the synths' filter, 60 px
                                  // tall there, whose 0 is 24 px down, nor on the Saturator's band, whose 0 is 6 dB under
                                  // its top: each in its readout's row's reach); the EQ's ±12, and every other response a
                                  // level besides 0.
                                  for (const auto* mustShow : { "Hz", "dB", "1k" })
                                  {
                                      CAPTURE (std::string (mustShow));
                                      CHECK (texts.contains (mustShow));
                                  }

                                  const auto zeroRoom = graph->getNumberedLevels().yFor (0.0f) - graph->getTakenTop().getBottom();
                                  CAPTURE (zeroRoom);

                                  if (zeroRoom >= (float) (phazite::ui::TextSize::small + phazite::ui::Space::xs))
                                      CHECK (texts.contains ("0"));

                                  const auto kind = graphed.contains (typeID) ? graphed.at (typeID) : Levels::response;

                                  if (kind == Levels::gains)
                                  {
                                      CHECK (texts.contains ("+12"));
                                      CHECK (texts.contains ("-12"));
                                  }
                                  else if (kind == Levels::response)
                                  {
                                      CHECK (levels - (texts.contains ("0") ? 1 : 0) >= 1);
                                  }
                              }
                          });
        }

        editor = nullptr; // before its song
    }

    std::set<std::string> expected;

    for (const auto& [typeID, kind] : graphed)
        expected.insert (typeID);

    CHECK (seen == expected);
}

TEST_CASE ("A graph too small for any level's number shows no dB, and one too narrow for any frequency's shows no Hz")
{
    AppLook look;
    SongWithDevice song (phazite::devices::FilterEffect::typeID);
    auto editor = phazite::ui::createDeviceEditor (song.getDevice());
    REQUIRE (editor != nullptr);
    phazite::test::TestWindow window (*editor, 552, 272);
    auto* graph = phazite::test::findAll<AxisLabels> (*editor).getFirst();
    REQUIRE (graph != nullptr);
    auto* component = dynamic_cast<juce::Component*> (graph);
    REQUIRE (component != nullptr);

    // Short: under the types' rows no room for a level's number, nor for its unit, which never stands alone.
    component->setSize (component->getWidth(), 60);
    auto texts = getTexts (graph->getAxisLabels());
    CAPTURE (texts.joinIntoString (" "));
    CHECK_FALSE (std::any_of (texts.begin(), texts.end(), [] (const auto& t) { return isLevel (t); }));
    CHECK_FALSE (texts.contains ("dB"));

    // Narrow: no frequency's number, and no "Hz".
    component->setSize (12, 240);
    texts = getTexts (graph->getAxisLabels());
    CAPTURE (texts.joinIntoString (" "));
    CHECK_FALSE (std::any_of (texts.begin(), texts.end(), [] (const auto& t) { return ! isLevel (t) && ! isUnit (t); }));
    CHECK_FALSE (texts.contains ("Hz"));
}

TEST_CASE ("The numbers of a graph come in their order: Hz with its first number, 0, the decades, the levels, dB after the top "
           "one, then the rest of the frequencies")
{
    using namespace phazite::ui::graph;
    AppLook look;

    // Roomy: every number and both units, the levels every 12 dB inside the axis (not at its ends), the frequencies of the
    // 1-2-5 series inside it, bare; 10k left of "Hz" at the row's right end, and "dB" after the top level, on its row.
    const juce::Rectangle<float> area { 0.0f, 0.0f, 1200.0f, 600.0f };
    auto labels = placeAxisLabels ({ area }, { area, -48.0f, 24.0f }, 12.0f, area);
    auto texts = getTexts (labels);
    CAPTURE (texts.joinIntoString (" "));
    CHECK (texts.joinIntoString (" ") == "Hz 100 0 1k 10k -24 +12 -12 -36 dB 50 500 5k 200 2k");
    const auto find = [&labels] (const char* text)
    {
        const auto found = std::find_if (labels.begin(), labels.end(), [text] (const PlacedText& label) { return label.text == text; });
        REQUIRE_MESSAGE (found != labels.end(), text);
        return found->box;
    };
    CHECK (find ("10k").getRight() < find ("Hz").getX());
    CHECK (find ("Hz").getRight() <= area.getRight());
    CHECK (find ("dB").getY() == find ("+12").getY());
    CHECK (find ("dB").getX() > find ("+12").getRight());

    // The EQ's every 6 dB: 0, then ±12, then ±6 and ±18; and an axis from 50 Hz writes no 50.
    labels = placeAxisLabels ({ area, 50.0, 20000.0 }, { area, -24.0f, 24.0f }, 6.0f, area);
    texts = getTexts (labels);
    CAPTURE (texts.joinIntoString (" "));
    CHECK (texts.joinIntoString (" ") == "Hz 100 0 1k 10k +12 -12 +6 -6 +18 -18 dB 500 5k 200 2k");
    CHECK (find ("dB").getY() == find ("+18").getY());

    // Each level's number just above its line, never moved off it.
    const LevelAxis eqGains { area, -24.0f, 24.0f };

    for (const auto& label : labels)
        if (isLevel (label.text))
            CHECK (label.box.getBottom()
                   == doctest::Approx (eqGains.yFor ((float) label.text.trimCharactersAtStart ("+").getIntValue()) - 2.0f));

    // The Vocoder's lights, from -60 to 0 dB, at their top: 0 numbered there too.
    CHECK (getLevelSteps ({ area, -60.0f, 0.0f }, 12.0f) == std::vector<float> { -48.0f, -36.0f, -24.0f, -12.0f, 0.0f });
    CHECK (getLevelSteps ({ area, -90.0f, 6.0f }, 12.0f)
           == std::vector<float> { -84.0f, -72.0f, -60.0f, -48.0f, -36.0f, -24.0f, -12.0f, 0.0f });
}

TEST_CASE ("Where a graph has room for a unit but for none of its numbers, the unit gives way too")
{
    using namespace phazite::ui::graph;
    AppLook look;

    // "Hz" fits at the row's right end of a graph a pixel too narrow for it, its gaps and the narrowest frequency's number
    // (each box as wide as placeLabel() makes it): "Hz" is taken back, and the room goes to a number (left there, it would
    // have kept every number out).
    const juce::Font font { juce::FontOptions (phazite::ui::TextSize::small) };
    const auto widthOf = [&font] (const char* text) { return std::ceil (juce::GlyphArrangement::getStringWidth (font, text)) + 1.0f; };
    auto narrowest = widthOf ("50");

    for (const auto* number : { "100", "200", "500", "1k", "2k", "5k", "10k" })
        narrowest = std::min (narrowest, widthOf (number));

    const juce::Rectangle<float> narrow { 0.0f, 0.0f, widthOf ("Hz") + 2.0f * (float) phazite::ui::Space::xs + narrowest - 1.0f, 60.0f };
    CAPTURE (narrow.getWidth());
    auto labels = placeAxisLabels ({ narrow }, { narrow, 1.0f, 11.0f }, 12.0f, narrow);
    auto texts = getTexts (labels);
    CAPTURE (texts.joinIntoString (" "));
    CHECK_FALSE (texts.contains ("Hz"));
    CHECK (std::any_of (texts.begin(), texts.end(), [] (const auto& t) { return ! isLevel (t) && ! isUnit (t); }));

    // A graph 40 px tall whose one level, 0, has its line under the top of the frequencies' row: its number doesn't fit above
    // the line (and never moves up off it), so "dB", which would fit at the column's top, shows nowhere either.
    const juce::Rectangle<float> shortArea { 0.0f, 0.0f, 300.0f, 40.0f };
    const LevelAxis levels { shortArea, -2.0f, 10.0f };
    REQUIRE (getLevelSteps (levels, 12.0f) == std::vector<float> { 0.0f });
    REQUIRE (levels.yFor (0.0f) - 2.0f > getFrequencyNumbersRow ({ shortArea }).getY());
    labels = placeAxisLabels ({ shortArea }, levels, 12.0f, shortArea);
    texts = getTexts (labels);
    CAPTURE (texts.joinIntoString (" "));
    CHECK_FALSE (std::any_of (texts.begin(), texts.end(), [] (const auto& t) { return isLevel (t); }));
    CHECK_FALSE (texts.contains ("dB"));
    CHECK (texts.contains ("Hz"));
}

TEST_CASE ("Sample & Hold's words stand at the right end of the band it folds back, and give way to the graph's numbers")
{
    using namespace phazite::ui::graph;
    AppLook look;
    const juce::Rectangle<float> area { 0.0f, 0.0f, 600.0f, 200.0f };
    const FrequencyAxis frequencies { area };
    const auto band = getFoldBand (frequencies, 2000.0);
    REQUIRE_FALSE (band.isEmpty());

    // Clear of everything: at the band's right end, a gap in from its edge, on the row over the frequencies' numbers.
    const auto box = getFoldWordsBox (frequencies, 2000.0, {});
    REQUIRE (box.has_value());
    CHECK (box->getRight() == doctest::Approx (band.getRight() - (float) phazite::ui::Space::xs));
    CHECK (box->getBottom() < getFrequencyNumbersRow (frequencies).getY());
    CHECK (box->getX() >= band.getX());

    // A number where they would stand (a level's, near the graph's foot): none.
    CHECK_FALSE (
        getFoldWordsBox (frequencies, 2000.0, { PlacedText { "-36", box->translated (-10.0f, 0.0f).withWidth (20.0f) } }).has_value());

    // The graph's own labels, which keep to the levels' column at the left and the frequencies' row: the words stay.
    const auto labels = placeAxisLabels (frequencies, { area, -36.0f, 24.0f }, 12.0f, area);
    CHECK (getFoldWordsBox (frequencies, 2000.0, labels).has_value());

    // A band too narrow for them, and none: none.
    CHECK_FALSE (getFoldWordsBox (frequencies, 18000.0, {}).has_value());
    CHECK_FALSE (getFoldWordsBox (frequencies, 0.0, {}).has_value());
}

TEST_CASE ("The vocoder's bands at rest are drawn on its lights' scale, their foot at -30 dB half-way down it")
{
    AppLook look;
    SongWithDevice song (phazite::devices::Vocoder::typeID);
    phazite::ui::VocoderEditor editor (song.getDevice());
    phazite::test::TestWindow window (editor, 552, 272);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker;
    ticker->tickNow();

    const auto levels = editor.getLevels();
    REQUIRE_FALSE (editor.getBandShapes().empty());

    for (const auto& shape : editor.getBandShapes())
    {
        const auto bounds = shape.getBounds();
        CHECK (bounds.getBottom() == doctest::Approx (levels.yFor (-30.0f)).epsilon (0.01));
        CHECK (bounds.getY() == doctest::Approx (levels.yFor (0.0f)).epsilon (0.05));
    }
}
