// SPDX-License-Identifier: AGPL-3.0-or-later
#include "FilterEditor.h"
#include "DeviceGraph.h"
#include "DeviceTint.h"
#include "GraphChoice.h"
#include "GraphDot.h"
#include "devices/core/Values.h"
#include "devices/dsp/MultimodeFilter.h"
#include "devices/filter/FilterEffect.h"
#include "model/base/Utf8.h"
#include "player/devices/PlayedDevice.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/ui-devices.h>
#include <PhaziteText/units.h>

#include <algorithm>
#include <vector>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::devices;
namespace units = ::phazite::text::units;

namespace
{
    using devices::FilterEffect;

    constexpr float lowestGain = -48.0f, highestGain = 24.0f; // the curve's levels, in decibels
    constexpr float gainStep = 12.0f;                         // its grid's lines and numbers, every so many: a 12 dB slope's octave
    constexpr float driveStep = 1.0f;                         // decibels a notch of the wheel turns the drive

    const devices::ParameterInfo& getInfo (int index)
    {
        return FilterEffect::info.parameters[(size_t) index];
    }

} // namespace

// The response, which shows the values its editor read last (FilterEditor::refresh()), with the types on it at its top left.
class FilterEditor::Graph : public juce::Component,
                            public juce::TooltipClient,
                            public graph::AxisLabels
{
public:
    Graph (FilterEditor& e, GraphChoice& typeChoice)
        : editor (e),
          device (e.device),
          values (e.values),
          types (typeChoice),
          cutoff (getParameterOf (device, FilterEffect::cutoff)),
          resonance (getParameterOf (device, FilterEffect::resonance)),
          drive (getParameterOf (device, FilterEffect::drive))
    {
        setTitle (words::filterEditor::titles::filterResponse);
        setDescription (words::filterEditor::descriptions::howTheFilterShapes);
        addAndMakeVisible (types);
        makeLegend();

        // A drag moves the dot, the cutoff with it sideways and the resonance up and down, as one undo step: the resonance from
        // none at the curve's bottom to all at its top, as far as the pointer goes (the dot itself rides the curve).
        dot.setDrag ({ &cutoff, [this] (float hertz) { return getFrequencies().xFor (hertz); },
                       [this] (float x) { return (float) getFrequencies().frequencyAt (x); } },
                     { &resonance, [this] (float amount) { return getCurveArea().getBottom() - amount * getCurveArea().getHeight(); },
                       [this] (float y) { return (getCurveArea().getBottom() - y) / std::max (1.0f, getCurveArea().getHeight()); } },
                     [this]
                     {
                         editor.readValues();
                         repaint();
                     });
        dot.setWheel ([this] { return &drive; });
    }

    ~Graph() override
    {
        if (auto* scope = findScope (device))
            scope->setListening (false);
    }

    // Its frame; the area its curve is drawn in, under the types' row, so that no curve or dot goes under the pictures; and
    // its frequencies, across the whole frame.
    juce::Rectangle<float> getFrame() const { return getLocalBounds().toFloat().reduced (1.0f); }
    juce::Rectangle<float> getCurveArea() const { return getFrame().withTrimmedTop ((float) (Space::xs + GraphChoice::rowHeight)); }
    graph::FrequencyAxis getFrequencies() const { return { getCurveArea() }; }
    graph::LevelAxis getLevels() const { return { getCurveArea(), lowestGain, highestGain }; }

    // The dot on the curve at the cutoff (Sample & Hold's at its peak there), as high as the curve is: kept inside the area.
    juce::Point<float> getDotPosition() const
    {
        const auto hertz = (double) values[FilterEffect::cutoff];
        return graph::placeOnCurve (getCurveArea(), getFrequencies().xFor (hertz), getLevels().yFor (getCurveDecibels (hertz)),
                                    GraphTint::dotRadius);
    }

    // The band along its top that the types' row and the row under it take: the readout, the legend and the drive's words,
    // which go there where the types' row has no room for them, as the values set them.
    juce::Rectangle<float> getTopRows() const
    {
        return getFrame().withBottom ((float) (typesRow.getBottom() + Space::xs) + TextSize::small);
    }

    // Its numbers, placed again only where they could move: at a new size (under the types placed again), and with another
    // look's fonts.
    void resized() override
    {
        typesRow = types.placeIn (getLocalBounds().reduced (1));
        placeLabels();
    }

    void lookAndFeelChanged() override
    {
        makeLegend();
        placeLabels();
    }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto tint = getDeviceTint (*this);
        const auto frame = getFrame();
        const auto area = getCurveArea();
        const auto frequencies = getFrequencies();
        const auto levels = getLevels();
        graph::paintBackground (g, p, getLook (*this), frame);
        graph::paintFrequencyGrid (g, p, frequencies);
        graph::paintLevelLines (g, p, levels, gainStep, false);

        // What comes in, faint; what goes out, lit; then 0, which the response is measured from, and the response, over them.
        const auto spectrumLevels = graph::SpectrumTrace::getLevels (frame);
        input.paint (g, frequencies, spectrumLevels, p.textMuted.withAlpha (GraphTint::spectrumFill),
                     p.textMuted.withAlpha (GraphTint::spectrumLine));
        output.paint (g, frequencies, spectrumLevels, tint.withAlpha (GraphTint::spectrumFill), tint.withAlpha (GraphTint::spectrumLine));
        graph::paintZeroLine (g, p, levels);

        // Sample & Hold's band above its cutoff, folded back, as what it is; the curve up to it.
        const auto fold = FilterEffect::getFoldFrequency (values, getSampleRate());
        graph::paintFoldBand (g, p, frequencies, fold, tint, getAxisLabels());
        const auto band = graph::getFoldBand (frequencies, fold);
        paintAxisLabels (g, p);

        // What is heard: the response with what came in mixed back in at the Mix (FilterEffect::getHeardMagnitude()).
        const auto curve = graph::makeCurve (band.isEmpty() ? area : area.withRight (band.getX()),
                                             [&] (float x) { return levels.yFor (getCurveDecibels (frequencies.frequencyAt (x))); });
        g.setColour (tint);
        g.strokePath (curve, juce::PathStrokeType (GraphTint::curveWidth));

        // The dot, on the curve at the cutoff.
        dot.paint (g, p, tint);

        paintWords (g, p, tint);
    }

    // Where the readout and the legend are drawn now (for tests): empty where one doesn't fit.
    juce::Rectangle<float> getReadoutBox() const { return placeWords().readout; }
    juce::Rectangle<float> getLegendBox() const { return placeWords().legend; }

    // The drive, which the curve doesn't draw: while it is up, and while the wheel turns it, at 0 dB too.
    juce::String getRightReadout() const
    {
        if (values[FilterEffect::drive] > 0.05f || wheelGesture.isTurning())
            return words::filterEditor::readouts::drive (graph::formatDecibels (values[FilterEffect::drive]));

        return {};
    }

    // The curve's level at a frequency, in decibels, as drawn (down to just under its bottom).
    float getCurveDecibels (double frequency) const
    {
        const auto magnitude = FilterEffect::getHeardMagnitude (values, frequency, getSampleRate());
        return (float) juce::Decibels::gainToDecibels (magnitude, (double) lowestGain - 1.0);
    }

    float getSpectrumLevel (double frequency) const { return output.getLevelAt (frequency); }

    // The type, Driven, the cutoff and the resonance; and for a type whose curve can't show the Mix (Sample & Hold, which has
    // no single response), the Mix under 100 %.
    juce::String getReadout() const
    {
        const auto type =
            phazite::toString (getInfo (FilterEffect::filterType).choices[devices::choice<size_t> (values, FilterEffect::filterType)]);
        const auto mix = values[FilterEffect::mix];
        const auto showsMix = mix < 0.995f && ! FilterEffect::getResponse (values, 1000.0, getSampleRate()).has_value();
        namespace readouts = words::filterEditor::readouts;
        const auto cutoffText = graph::formatFrequency (values[FilterEffect::cutoff]);
        const juce::String resonanceText (units::percent (juce::roundToInt (values[FilterEffect::resonance] * 100.0f)));
        const auto driven = FilterEffect::isDriven (values);

        if (showsMix)
        {
            const juce::String mixed (units::percent (juce::roundToInt (mix * 100.0f)));
            return driven ? readouts::drivenWithMix (type, cutoffText, resonanceText, mixed)
                          : readouts::cleanWithMix (type, cutoffText, resonanceText, mixed);
        }

        return driven ? readouts::driven (type, cutoffText, resonanceText) : readouts::clean (type, cutoffText, resonanceText);
    }

    juce::String getTooltip() override { return dot.getDrag().getTooltip(); }

    // Anywhere on it, the wheel turns the drive, in finer steps with Shift.
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        if (! wheelGesture.takes (e, wheel))
            return;

        const auto range = drive.getRange();
        const auto step = (wheel.deltaY > 0.0f ? driveStep : -driveStep) * graph::getFineFactor (e.mods);
        wheelGesture.turn (drive, juce::jlimit (range.start, range.end, drive.getBaseValue() + step));
        editor.readValues();
        repaint();
    }

    // Shown again: the spectra of the sound now, not of what played while nobody looked.
    void clearSpectra()
    {
        if (auto* scope = findScope (device))
            scope->drain();

        input.clear();
        output.clear();
    }

    // The spectra brought up to date, and the response repainted when what it draws moved: the values, the rate, the spectra,
    // and whether the wheel turns the drive (its readout).
    void update()
    {
        auto spectraMoved = false;

        if (auto* scope = findScope (device))
        {
            scope->setListening (true);
            input.setSampleRate (scope->getSampleRate());
            output.setSampleRate (scope->getSampleRate());

            if (auto* tap = scope->getInput())
                input.pull (*tap);

            if (auto* tap = scope->getOutput())
                output.pull (*tap);

            spectraMoved = input.update();
            spectraMoved = output.update() || spectraMoved;
        }

        auto numbers = values;
        numbers.push_back ((float) getSampleRate());
        numbers.push_back (wheelGesture.isTurning() ? 1.0f : 0.0f);

        if (drawn.changed (std::move (numbers)) || spectraMoved)
            repaint();
    }

private:
    FilterEditor& editor;
    DeviceHandle device;
    const std::vector<float>& values; // the editor's
    GraphChoice& types;               // the editor's
    juce::Rectangle<int> typesRow;    // their row across the frame, as placed
    ParameterHandle cutoff, resonance, drive;
    graph::SpectrumTrace input, output;
    DrawnNumbers drawn;
    GraphDot dot { *this, [this] { return getDotPosition(); } }; // after the handles it drags
    graph::WheelGesture wheelGesture { dot.getDrag() };          // and the dot, whose press ends it
    juce::String legendIn, legendOut;                            // the spectra's legend, made once, again with the look
    juce::Font legendFont { juce::FontOptions (TextSize::small) };
    float legendInWidth = 0.0f, legendWidth = 0.0f;

    double getSampleRate() const
    {
        auto* scope = findScope (device);
        return scope != nullptr ? scope->getSampleRate() : 48000.0;
    }

    // The response's numbers, every 12 dB (graph::placeAxisLabels()), under the types' rows.
    void placeLabels() { placeAxisLabels (getFrequencies(), getLevels(), gainStep, getCurveArea(), getTopRows()); }

    void makeLegend()
    {
        legendIn = words::filterEditor::texts::spectrumIn;
        legendOut = words::filterEditor::texts::spectrumOut;
        legendFont = juce::Font (juce::FontOptions (TextSize::small));
        legendInWidth = juce::GlyphArrangement::getStringWidth (legendFont, legendIn);
        legendWidth = legendInWidth + (float) Space::s + juce::GlyphArrangement::getStringWidth (legendFont, legendOut);
    }

    float getTextWidth (const juce::String& text) const
    {
        return std::ceil (juce::GlyphArrangement::getStringWidth (legendFont, text)) + 1.0f;
    }

    // The words around the types, each where it fits, else not drawn: the readout (the type, its cutoff and resonance) right
    // after them on their row, or under it where the row has no room; the spectra's legend, what comes in in its pale and what
    // goes out in the device's colour, at the right end of the row it fits on; the drive, while it is up, at the right of the
    // row under the types, beside what is there. None goes under the pictures.
    struct Words
    {
        juce::Rectangle<float> readout, legend, right;
    };

    Words placeWords() const
    {
        // The rest of the types' row after them, and the row under it.
        auto rest = typesRow.toFloat().withLeft ((float) (types.getRight() + Space::s));
        auto under = typesRow.toFloat().withY ((float) (typesRow.getBottom() + Space::xs)).withHeight (TextSize::small);
        const auto readoutWidth = getTextWidth (getReadout());
        const auto readoutBeside = readoutWidth + (float) Space::s + legendWidth <= rest.getWidth();
        Words words;

        if (readoutBeside)
            words.readout = rest.removeFromLeft (readoutWidth);
        else if (readoutWidth <= under.getWidth())
            words.readout = under.removeFromLeft (readoutWidth), under.removeFromLeft ((float) Space::m);

        if (legendWidth <= rest.getWidth())
            words.legend = rest.removeFromRight (legendWidth);
        else if (legendWidth <= under.getWidth())
            words.legend = under.removeFromRight (legendWidth), under.removeFromRight ((float) Space::m);

        if (const auto right = getRightReadout(); right.isNotEmpty() && getTextWidth (right) <= under.getWidth())
            words.right = under;

        return words;
    }

    void paintWords (juce::Graphics& g, const Palette& p, juce::Colour tint) const
    {
        const auto words = placeWords();
        g.setFont (legendFont);
        g.setColour (p.textMuted);

        if (! words.readout.isEmpty())
            g.drawText (getReadout(), words.readout, juce::Justification::centredLeft, false);

        if (! words.right.isEmpty())
            g.drawText (getRightReadout(), words.right, juce::Justification::centredRight, false);

        if (! words.legend.isEmpty())
        {
            auto legend = words.legend;
            g.drawText (legendIn, legend.removeFromLeft (legendInWidth), juce::Justification::centredLeft, false);
            legend.removeFromLeft ((float) Space::s);
            g.setColour (tint);
            g.drawText (legendOut, legend, juce::Justification::centredLeft, false);
        }
    }
};

//==============================================================================
FilterEditor::FilterEditor (const DeviceHandle& handle)
    : DeviceEditorBase (handle),
      DisplayTicker::Display (static_cast<juce::Component&> (*this))
{
    parameters = getAllParameters (device, FilterEffect::info);
    values = getDefaultValues (FilterEffect::info);
    readValues();

    // The types, as pictures, on the response they change.
    auto& types = keep (std::make_unique<GraphChoice> (device, FilterEffect::filterType, graph::makeFilterTypePicture));
    typeChoice = &types;
    addControl (FilterEffect::filterType, types);

    auto& shown = keep (std::make_unique<Graph> (*this, types));
    graph = &shown;

    // The response first, taking the width there is; then the Cutoff and the Resonance, large, over the Slope; then the drive:
    // Clean or Driven, the Drive and its Quality. Each faint and still where it does nothing as the filter is set. Where a
    // part shows alone (a third of the dock), the Response and the Saturation name theirs, and the Shape the page of the
    // Cutoff, the Resonance and the Slope, which the Sweep and the Roll-Off name where they show under tabs (a shorter dock).
    const auto hasSlope = [] (const std::vector<float>& shownValues)
    { return devices::dsp::hasSlope (devices::dsp::toFilterMode (shownValues[FilterEffect::filterType])); };
    const auto hasDriven = [] (const std::vector<float>& shownValues) { return FilterEffect::hasDrivenType (shownValues); };
    const auto usesQuality = [] (const std::vector<float>& shownValues) { return FilterEffect::usesQuality (shownValues); };
    using Shown = ParameterEntry::Shown;

    const DeviceLayout::Part responsePart { .name = words::filterEditor::parts::response,
                                            .content = &shown,
                                            .width = 260,
                                            .height = 196,
                                            .minimumHeight = 100,
                                            .grows = true,
                                            .minimumWidth = GraphTint::minimumWidth,
                                            .takesWidth = true };
    const auto sweep = makeControlsPart ({}, { FilterEffect::cutoff, FilterEffect::resonance }, 2, ParameterControls::Size::large)
                           .withName (words::filterEditor::parts::sweep);
    const auto slope =
        makeControlsPart ({}, { ParameterEntry (FilterEffect::filterSlope).showAs (Shown::buttons).doingSomethingWhile (hasSlope) }, 1)
            .withName (words::filterEditor::parts::rollOff);
    const auto drive =
        makeControlsPart ({},
                          { ParameterEntry (FilterEffect::character).showAs (Shown::buttons).doingSomethingWhile (hasDriven),
                            ParameterEntry (FilterEffect::drive),
                            ParameterEntry (FilterEffect::quality).showAs (Shown::buttons).doingSomethingWhile (usesQuality) },
                          1)
            .withName (words::filterEditor::parts::saturation);

    // What Clean and Driven each do, in their buttons' tooltips.
    if (auto* characters = dynamic_cast<ChoiceButtons*> (findControl (FilterEffect::character)))
    {
        characters->getButton (0).setTooltip (words::filterEditor::texts::cleanTheFilterIs);
        characters->getButton (1).setTooltip (words::filterEditor::texts::drivenTheDrivePushes);
    }

    setParts ({ { responsePart }, { sweep, slope }, { drive } });
    nameColumnOf (*sweep.content, words::filterEditor::parts::shape);
    refresh();
}

FilterEditor::~FilterEditor() = default;

juce::Component& FilterEditor::getGraph() const noexcept
{
    return *graph;
}

juce::Button& FilterEditor::getTypeButton (int type)
{
    return typeChoice->getButtons().getButton (type);
}

GraphChoice& FilterEditor::getTypeChoice() const noexcept
{
    return *typeChoice;
}

juce::Rectangle<float> FilterEditor::getReadoutBox() const
{
    return graph->getReadoutBox();
}

juce::Rectangle<float> FilterEditor::getLegendBox() const
{
    return graph->getLegendBox();
}

void FilterEditor::readValues()
{
    ui::readValues (parameters, values);
}

void FilterEditor::refresh()
{
    readValues();
    refreshControls (values);

    if (graph->isShowing())
        graph->update();
}

void FilterEditor::shownAgain()
{
    graph->clearSpectra();
}

juce::Point<float> FilterEditor::getDotPosition() const
{
    return graph->getDotPosition();
}

float FilterEditor::getCurveDecibels (double frequency) const
{
    return graph->getCurveDecibels (frequency);
}

juce::String FilterEditor::getReadout() const
{
    return graph->getReadout();
}

juce::String FilterEditor::getRightReadout() const
{
    return graph->getRightReadout();
}

float FilterEditor::getSpectrumLevel (double frequency) const
{
    return graph->getSpectrumLevel (frequency);
}
} // namespace phazite::ui
