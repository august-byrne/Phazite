// SPDX-License-Identifier: AGPL-3.0-or-later
#include "FilterEditor.h"
#include "DeviceGraph.h"
#include "DeviceTint.h"
#include "GraphDot.h"
#include "devices/core/Values.h"
#include "devices/dsp/MultimodeFilter.h"
#include "devices/filter/FilterEffect.h"
#include "model/base/Utf8.h"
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
    constexpr float driveStep = 1.0f;                         // decibels a notch of the wheel turns the drive

    const devices::ParameterInfo& getInfo (int index)
    {
        return FilterEffect::info.parameters[(size_t) index];
    }

    // Each type's picture in the header, by its number (devices::dsp::FilterMode): its response as a small curve.
    juce::Path drawType (int type, juce::Rectangle<float> box)
    {
        using Icon = graph::ResponseIcon;
        static constexpr Icon icons[] { Icon::lowPass,   Icon::highPass, Icon::bandPass, Icon::notch,        Icon::combPlus,
                                        Icon::combMinus, Icon::vowel,    Icon::phaser,   Icon::sampleAndHold };
        static_assert (std::size (icons) == std::size (devices::dsp::filterModeIDs));
        return graph::makeResponseIcon (icons[(size_t) juce::jlimit (0, (int) std::size (icons) - 1, type)], box);
    }

    // Each type's name, as its button's tooltip says.
    std::vector<juce::String> getTypeNames()
    {
        std::vector<juce::String> names;

        for (const auto& name : getInfo (FilterEffect::filterType).choices)
            names.push_back (phazite::toString (name));

        return names;
    }
} // namespace

// The response, which shows the values its editor read last (FilterEditor::refresh()).
class FilterEditor::Graph : public juce::Component,
                            public juce::TooltipClient
{
public:
    explicit Graph (FilterEditor& e)
        : editor (e),
          device (e.device),
          values (e.values),
          cutoff (getParameterOf (device, FilterEffect::cutoff)),
          resonance (getParameterOf (device, FilterEffect::resonance)),
          drive (getParameterOf (device, FilterEffect::drive))
    {
        setTitle (words::filterEditor::titles::filterResponse);
        setDescription (words::filterEditor::descriptions::howTheFilterShapes);

        // A drag moves the dot, the cutoff with it sideways and the resonance up and down, as one undo step.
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
        if (auto* scope = device.getScope())
            scope->setListening (false);
    }

    juce::Rectangle<float> getCurveArea() const { return getLocalBounds().toFloat().reduced (1.0f); }
    graph::FrequencyAxis getFrequencies() const { return { getCurveArea() }; }

    juce::Point<float> getDotPosition() const
    {
        const auto area = getCurveArea();
        return { getFrequencies().xFor (values[FilterEffect::cutoff]),
                 area.getBottom() - values[FilterEffect::resonance] * area.getHeight() };
    }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto tint = getDeviceTint (*this);
        const auto area = getCurveArea();
        const auto frequencies = getFrequencies();
        const graph::LevelAxis levels { area, lowestGain, highestGain };
        graph::paintBackground (g, p, getLook (*this), area);
        graph::paintFrequencyGrid (g, p, frequencies, true);

        // What comes in, faint; what goes out, lit; then the response over them.
        const auto spectrumLevels = graph::SpectrumTrace::getLevels (area);
        input.paint (g, frequencies, spectrumLevels, p.textMuted.withAlpha (GraphTint::spectrumFill),
                     p.textMuted.withAlpha (GraphTint::spectrumLine));
        output.paint (g, frequencies, spectrumLevels, tint.withAlpha (GraphTint::spectrumFill), tint.withAlpha (GraphTint::spectrumLine));

        g.setColour (p.text.withAlpha (GraphTint::zeroLine));
        g.drawHorizontalLine (juce::roundToInt (levels.yFor (0.0f)), area.getX(), area.getRight());

        // What is heard: the response with what came in mixed back in at the Mix (FilterEffect::getHeardMagnitude()).
        const auto curve = graph::makeCurve (area, [&] (float x) { return levels.yFor (getCurveDecibels (frequencies.frequencyAt (x))); });
        g.setColour (tint);
        g.strokePath (curve, juce::PathStrokeType (GraphTint::curveWidth));

        // The dot: the cutoff, as high as the resonance.
        dot.paint (g, p, tint);

        graph::paintReadouts (g, p, area, getReadout(), getRightReadout());
    }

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
        if (auto* scope = device.getScope())
            scope->drain();

        input.clear();
        output.clear();
    }

    // The spectra brought up to date, and the response repainted when what it draws moved: the values, the rate, the spectra,
    // and whether the wheel turns the drive (its readout).
    void update()
    {
        auto spectraMoved = false;

        if (auto* scope = device.getScope())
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
    ParameterHandle cutoff, resonance, drive;
    graph::SpectrumTrace input, output;
    DrawnNumbers drawn;
    GraphDot dot { *this, [this] { return getDotPosition(); } }; // after the handles it drags
    graph::WheelGesture wheelGesture { dot.getDrag() };          // and the dot, whose press ends it

    double getSampleRate() const
    {
        auto* scope = device.getScope();
        return scope != nullptr ? scope->getSampleRate() : 48000.0;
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

    // The header: the types, as pictures.
    addHeaderPictures (FilterEffect::filterType, drawType, getTypeNames());

    auto& shown = keep (std::make_unique<Graph> (*this));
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
    auto* types = dynamic_cast<ChoiceButtons*> (findControl (FilterEffect::filterType));
    jassert (types != nullptr);
    return types->getButton (type);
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
